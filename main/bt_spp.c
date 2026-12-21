#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <esp_log.h>
#include <esp_check.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_bt_device.h>
#include <esp_gap_bt_api.h>
#include <esp_spp_api.h>
#include <nvs_flash.h>

#include "bt_spp.h"

static const char *TAG = "bt_spp";

/* Nome com que o painel aparece para outros dispositivos */
#define BT_LOCAL_NAME     "Painel-Carro"

/* PINs do pareamento "antigo": a maioria dos ELM327 usa 1234; outros, 0000 ou 6789.
 * Se o pareamento falhar, a próxima tentativa usa o PIN seguinte da lista. */
static const char *const LEGACY_PINS[] = { "1234", "0000", "6789" };
#define NUM_LEGACY_PINS   (sizeof(LEGACY_PINS) / sizeof(LEGACY_PINS[0]))
static size_t s_pin_idx;
static bool   s_pin_asked;      /* o aparelho pediu PIN nesta tentativa */

/* Duração da busca: unidades de 1,28 s (8 -> ~10 s) */
#define BT_INQUIRY_LEN    8

/* Canal RFCOMM usado se o dispositivo não responder à consulta de serviços (SDP) */
#define BT_FALLBACK_SCN   1

static SemaphoreHandle_t s_lock;
static bt_spp_data_cb_t  s_on_data;

static bt_spp_status_t s_status;
static bt_spp_device_t s_devices[BT_SPP_MAX_DEVICES];
static size_t          s_num_devices;

static uint32_t s_handle;            /* handle da conexão SPP aberta (0 = nenhuma) */
static uint8_t  s_peer_addr[6];
static bool     s_connect_pending;   /* conectar assim que a busca terminar de parar */
static int      s_name_query_idx = -1;

/* ------------------------------------------------------------------ helpers */

#define LOCK()   xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)

void bt_spp_addr_to_str(const uint8_t a[6], char *out, size_t size)
{
    snprintf(out, size, "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
}

/* Chamar com o lock tomado */
static void set_state(bt_spp_state_t st, const char *msg)
{
    s_status.state = st;
    strlcpy(s_status.message, msg ? msg : "", sizeof(s_status.message));
}

static void set_state_locked(bt_spp_state_t st, const char *msg)
{
    LOCK();
    set_state(st, msg);
    UNLOCK();
}

static int find_device(const uint8_t addr[6])
{
    for (size_t i = 0; i < s_num_devices; i++) {
        if (memcmp(s_devices[i].addr, addr, 6) == 0) return (int)i;
    }
    return -1;
}

static void copy_name(char *dst, const uint8_t *src, size_t len)
{
    if (len >= BT_SPP_NAME_LEN) len = BT_SPP_NAME_LEN - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/* Pede o nome do próximo dispositivo que ainda não tem nome (um de cada vez) */
static void query_next_name(void)
{
    LOCK();
    int next = -1;
    for (int i = s_name_query_idx + 1; i < (int)s_num_devices; i++) {
        if (s_devices[i].name[0] == '\0') { next = i; break; }
    }
    s_name_query_idx = next;
    uint8_t addr[6];
    if (next >= 0) memcpy(addr, s_devices[next].addr, 6);
    UNLOCK();

    if (next >= 0) esp_bt_gap_read_remote_name(addr);
}

static void start_service_discovery(void)
{
    char a[18];
    bt_spp_addr_to_str(s_peer_addr, a, sizeof(a));
    ESP_LOGI(TAG, "procurando serviço SPP em %s", a);
    set_state_locked(BT_SPP_CONNECTING, "Consultando servicos...");
    esp_spp_start_discovery(s_peer_addr);
}

/* ------------------------------------------------------------------ GAP (busca e pareamento) */

static void gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_BT_GAP_DISC_RES_EVT: {
        char name[BT_SPP_NAME_LEN] = "";
        int8_t rssi = 0;

        for (int i = 0; i < param->disc_res.num_prop; i++) {
            esp_bt_gap_dev_prop_t *p = &param->disc_res.prop[i];
            if (p->type == ESP_BT_GAP_DEV_PROP_BDNAME && name[0] == '\0') {
                copy_name(name, p->val, p->len);
            } else if (p->type == ESP_BT_GAP_DEV_PROP_RSSI) {
                rssi = *(int8_t *)p->val;
            } else if (p->type == ESP_BT_GAP_DEV_PROP_EIR && name[0] == '\0') {
                uint8_t len = 0;
                uint8_t *n = esp_bt_gap_resolve_eir_data(p->val, ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &len);
                if (!n) n = esp_bt_gap_resolve_eir_data(p->val, ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &len);
                if (n) copy_name(name, n, len);
            }
        }

        LOCK();
        int idx = find_device(param->disc_res.bda);
        if (idx < 0 && s_num_devices < BT_SPP_MAX_DEVICES) {
            idx = (int)s_num_devices++;
            memset(&s_devices[idx], 0, sizeof(s_devices[idx]));
            memcpy(s_devices[idx].addr, param->disc_res.bda, 6);
        }
        if (idx >= 0) {
            if (name[0]) strlcpy(s_devices[idx].name, name, BT_SPP_NAME_LEN);
            if (rssi) s_devices[idx].rssi = rssi;
            s_status.devices_version++;
        }
        UNLOCK();
        break;
    }

    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
        if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) {
            ESP_LOGI(TAG, "busca terminada");
            if (s_connect_pending) {
                s_connect_pending = false;
                start_service_discovery();
            } else {
                LOCK();
                bool scanning = (s_status.state == BT_SPP_SCANNING);
                if (scanning) {
                    char msg[48];
                    snprintf(msg, sizeof(msg), "%u dispositivo(s) encontrado(s)", (unsigned)s_num_devices);
                    set_state(BT_SPP_IDLE, msg);
                }
                s_name_query_idx = -1;
                UNLOCK();
                if (scanning) query_next_name();
            }
        }
        break;

    case ESP_BT_GAP_READ_REMOTE_NAME_EVT:
        LOCK();
        if (param->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS) {
            int idx = find_device(param->read_rmt_name.bda);
            if (idx >= 0) {
                strlcpy(s_devices[idx].name, (const char *)param->read_rmt_name.rmt_name, BT_SPP_NAME_LEN);
                s_status.devices_version++;
            }
        }
        bool idle = (s_status.state == BT_SPP_IDLE);
        UNLOCK();
        if (idle) query_next_name();   /* não atrapalha uma conexão em andamento */
        break;

    case ESP_BT_GAP_AUTH_CMPL_EVT:
        if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "pareado com %s", param->auth_cmpl.device_name);
        } else {
            ESP_LOGW(TAG, "falha no pareamento, status %d", param->auth_cmpl.stat);
            if (s_pin_asked) {
                /* PIN errado (provavelmente): a próxima tentativa usa o seguinte */
                const char *tried = LEGACY_PINS[s_pin_idx];
                s_pin_idx = (s_pin_idx + 1) % NUM_LEGACY_PINS;
                char msg[64];
                snprintf(msg, sizeof(msg), "PIN %s recusado. Toque de novo (tenta %s)",
                         tried, LEGACY_PINS[s_pin_idx]);
                set_state_locked(BT_SPP_IDLE, msg);
            } else {
                /* Sem pedido de PIN: quase sempre é uma chave de pareamento antiga que o outro
                 * lado não tem mais (ex.: o emulador trocou de firmware). Apaga a chave guardada
                 * para a próxima tentativa parear do zero. */
                char a[18];
                bt_spp_addr_to_str(param->auth_cmpl.bda, a, sizeof(a));
                ESP_LOGW(TAG, "apagando pareamento antigo de %s", a);
                esp_bt_gap_remove_bond_device(param->auth_cmpl.bda);
                set_state_locked(BT_SPP_IDLE, "Pareamento antigo apagado. Toque de novo");
            }
        }
        break;

    case ESP_BT_GAP_PIN_REQ_EVT: {
        /* Pareamento legado (ELM327): responde com o PIN da vez */
        const char *code = LEGACY_PINS[s_pin_idx];
        s_pin_asked = true;
        ESP_LOGI(TAG, "pedido de PIN, respondendo %s", code);
        esp_bt_pin_code_t pin = {0};
        size_t n = strlen(code);
        memcpy(pin, code, n);
        esp_bt_gap_pin_reply(param->pin_req.bda, true, n, pin);
        break;
    }

    case ESP_BT_GAP_CFM_REQ_EVT:
        /* Pareamento simples (SSP, ex.: BluetoothSerial do Arduino): aceita automaticamente */
        ESP_LOGI(TAG, "confirmando pareamento, código %06" PRIu32, param->cfm_req.num_val);
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
        break;

    case ESP_BT_GAP_KEY_NOTIF_EVT:
        ESP_LOGI(TAG, "passkey %06" PRIu32, param->key_notif.passkey);
        break;

    default:
        break;
    }
}

/* ------------------------------------------------------------------ SPP (conexão e dados) */

static void spp_cb(esp_spp_cb_event_t event, esp_spp_cb_param_t *param)
{
    switch (event) {
    case ESP_SPP_INIT_EVT:
        if (param->init.status == ESP_SPP_SUCCESS) {
            esp_bt_gap_set_device_name(BT_LOCAL_NAME);
            esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
            set_state_locked(BT_SPP_IDLE, "Pronto. Toque em Procurar.");
        } else {
            ESP_LOGE(TAG, "SPP init falhou: %d", param->init.status);
            set_state_locked(BT_SPP_IDLE, "Erro ao iniciar o SPP");
        }
        break;

    case ESP_SPP_DISCOVERY_COMP_EVT: {
        uint8_t scn = BT_FALLBACK_SCN;
        if (param->disc_comp.status == ESP_SPP_SUCCESS && param->disc_comp.scn_num > 0) {
            scn = param->disc_comp.scn[0];
            ESP_LOGI(TAG, "serviço SPP no canal %u (%s)", scn,
                     param->disc_comp.service_name[0] ? param->disc_comp.service_name[0] : "?");
        } else {
            ESP_LOGW(TAG, "SDP falhou (status %d), tentando canal %u", param->disc_comp.status, scn);
        }
        set_state_locked(BT_SPP_CONNECTING, "Conectando...");
        esp_spp_connect(ESP_SPP_SEC_AUTHENTICATE, ESP_SPP_ROLE_MASTER, scn, s_peer_addr);
        break;
    }

    case ESP_SPP_OPEN_EVT:
        if (param->open.status == ESP_SPP_SUCCESS) {
            ESP_LOGI(TAG, "conectado, handle %" PRIu32, param->open.handle);
            LOCK();
            s_handle = param->open.handle;
            s_status.rx_bytes = 0;
            set_state(BT_SPP_CONNECTED, "Conectado");
            UNLOCK();
        } else {
            ESP_LOGW(TAG, "falha ao conectar: %d", param->open.status);
            LOCK();
            /* Se o pareamento já falhou, mantém aquela mensagem (diz qual PIN tentar) */
            if (s_status.state == BT_SPP_CONNECTING) set_state(BT_SPP_IDLE, "Nao foi possivel conectar");
            UNLOCK();
        }
        break;

    case ESP_SPP_CLOSE_EVT:
        ESP_LOGI(TAG, "conexão encerrada (pelo outro lado: %d)", param->close.async);
        LOCK();
        bt_spp_state_t prev = s_status.state;
        s_handle = 0;
        if (prev == BT_SPP_CONNECTED)       set_state(BT_SPP_IDLE, "Desconectado");
        else if (prev == BT_SPP_CONNECTING) set_state(BT_SPP_IDLE, "Nao foi possivel conectar");
        /* já IDLE: mantém a mensagem que explicou a falha */
        UNLOCK();
        break;

    case ESP_SPP_DATA_IND_EVT:
        LOCK();
        s_status.rx_bytes += param->data_ind.len;
        UNLOCK();
        if (s_on_data) s_on_data(param->data_ind.data, param->data_ind.len);
        break;

    default:
        break;
    }
}

/* ------------------------------------------------------------------ API */

esp_err_t bt_spp_init(bt_spp_data_cb_t on_data)
{
    s_on_data = on_data;
    s_lock = xSemaphoreCreateMutex();
    set_state(BT_SPP_IDLE, "Iniciando Bluetooth...");

    /* O Bluedroid guarda as chaves de pareamento na NVS */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(ret, TAG, "nvs");

    /* Só Bluetooth Classic: libera a memória reservada para o BLE */
    ESP_RETURN_ON_ERROR(esp_bt_controller_mem_release(ESP_BT_MODE_BLE), TAG, "mem_release");

    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_bt_controller_init(&bt_cfg), TAG, "controller_init");
    ESP_RETURN_ON_ERROR(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT), TAG, "controller_enable");

    esp_bluedroid_config_t bd_cfg = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    bd_cfg.ssp_en = true;
    ESP_RETURN_ON_ERROR(esp_bluedroid_init_with_cfg(&bd_cfg), TAG, "bluedroid_init");
    ESP_RETURN_ON_ERROR(esp_bluedroid_enable(), TAG, "bluedroid_enable");

    ESP_RETURN_ON_ERROR(esp_bt_gap_register_callback(gap_cb), TAG, "gap_cb");
    ESP_RETURN_ON_ERROR(esp_spp_register_callback(spp_cb), TAG, "spp_cb");

    /* SSP sem tela/teclado: "just works" */
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &iocap, sizeof(iocap));

    /* Pareamento legado: PIN variável, respondido em ESP_BT_GAP_PIN_REQ_EVT */
    esp_bt_pin_code_t pin = {0};
    esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_VARIABLE, 0, pin);

    esp_spp_cfg_t spp_cfg = {
        .mode = ESP_SPP_MODE_CB,
        /* Modo básico do L2CAP: é o que os ELM327 e o emulador (BTstack) usam. Com ERTM
         * ligado, o BTstack recusa a configuração e a abertura do RFCOMM falha. */
        .enable_l2cap_ertm = false,
        .tx_buffer_size = 0,
    };
    ESP_RETURN_ON_ERROR(esp_spp_enhanced_init(&spp_cfg), TAG, "spp_init");

    char a[18];
    bt_spp_addr_to_str(esp_bt_dev_get_address(), a, sizeof(a));
    ESP_LOGI(TAG, "Bluetooth pronto, endereço %s", a);
    return ESP_OK;
}

esp_err_t bt_spp_start_scan(void)
{
    LOCK();
    if (s_status.state != BT_SPP_IDLE) {
        UNLOCK();
        return ESP_ERR_INVALID_STATE;
    }
    s_num_devices = 0;
    s_name_query_idx = -1;
    s_status.devices_version++;
    set_state(BT_SPP_SCANNING, "Procurando dispositivos (~10 s)...");
    UNLOCK();

    esp_err_t err = esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, BT_INQUIRY_LEN, 0);
    if (err != ESP_OK) set_state_locked(BT_SPP_IDLE, "Erro ao iniciar a busca");
    return err;
}

esp_err_t bt_spp_connect(int device_index)
{
    LOCK();
    if (device_index < 0 || device_index >= (int)s_num_devices ||
        s_status.state == BT_SPP_CONNECTING || s_status.state == BT_SPP_CONNECTED) {
        UNLOCK();
        return ESP_ERR_INVALID_STATE;
    }
    bool scanning = (s_status.state == BT_SPP_SCANNING);
    memcpy(s_peer_addr, s_devices[device_index].addr, 6);
    if (s_devices[device_index].name[0]) {
        strlcpy(s_status.peer_name, s_devices[device_index].name, BT_SPP_NAME_LEN);
    } else {
        bt_spp_addr_to_str(s_peer_addr, s_status.peer_name, BT_SPP_NAME_LEN);
    }
    s_name_query_idx = -1;
    s_pin_asked = false;
    set_state(BT_SPP_CONNECTING, "Conectando...");
    UNLOCK();

    if (scanning) {
        /* Termina a busca primeiro; a conexão continua em ESP_BT_GAP_DISC_STATE_CHANGED_EVT */
        s_connect_pending = true;
        esp_bt_gap_cancel_discovery();
    } else {
        start_service_discovery();
    }
    return ESP_OK;
}

esp_err_t bt_spp_disconnect(void)
{
    LOCK();
    uint32_t h = s_handle;
    UNLOCK();
    if (!h) return ESP_ERR_INVALID_STATE;
    return esp_spp_disconnect(h);
}

esp_err_t bt_spp_write(const uint8_t *data, size_t len)
{
    LOCK();
    uint32_t h = s_handle;
    UNLOCK();
    if (!h) return ESP_ERR_INVALID_STATE;
    return esp_spp_write(h, (int)len, (uint8_t *)data);
}

void bt_spp_get_status(bt_spp_status_t *out)
{
    LOCK();
    *out = s_status;
    UNLOCK();
}

size_t bt_spp_get_devices(bt_spp_device_t *out, size_t max)
{
    LOCK();
    size_t n = s_num_devices < max ? s_num_devices : max;
    memcpy(out, s_devices, n * sizeof(bt_spp_device_t));
    UNLOCK();
    return n;
}
