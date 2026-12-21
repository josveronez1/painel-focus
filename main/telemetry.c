#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <freertos/stream_buffer.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <nvs.h>

#include "telemetry.h"
#include "bt_spp.h"
#include "elm327.h"

static const char *TAG = "telemetry";

#define RX_BUFFER_SIZE   4096
#define LINE_MAX_LEN     1024
#define MAX_COLUMNS      80

/* Cabeçalho do log de exemplo, usado até chegar um cabeçalho de verdade */
static const char DEFAULT_HEADER[] =
    "Date;Time;Inj.3Time;Inj.4Time;Cyl.1Adv;Cyl.2Adv;Cyl.3Adv;Cyl.4Adv;Cyl.1AdvCorr;Cyl.2AdvCorr;"
    "Cyl.3AdvCorr;Cyl.4AdvCorr;IntakeAirPressInstr;IntakeAirPress;ExternalTemp;AtmosphPress;UpO2Volt;"
    "UpO2Heat;DownO2Volt;DownO2Heat;CanisterValve;Inj.1Time;Inj.2Time;Coolant;Battery;Speed;GearB;"
    "AirCPress;FuelPressInstr;FuelPress;OilTemp;AirManifold;Revs;OilPress;TurboInstr;Turbopress;"
    "TurboInTemp;AccelPedalPos;AlternatorLoad;AirFlowInstr;AirFlow;ThrottleAngleInstr;ThrottleAngle;"
    "InCamDephaserInstr;InCamDephaser;InCamDephaserValve;TurboBlowOff;Errors;CL;BR;";

/* Colunas que o painel usa */
typedef enum {
    COL_SPEED, COL_REVS, COL_GEAR, COL_COOLANT, COL_OIL, COL_BATTERY,
    COL_MAP, COL_BARO, COL_TURBO, COL_INTAKE, COL_MAF, COL_THROTTLE, COL_PEDAL,
    COL_AMBIENT, COL_O2, COL_OIL_PRESS, COL_ADVANCE, COL_ERRORS,
    COL_COUNT
} col_id_t;
static const char *const COL_NAMES[COL_COUNT] = {
    "Speed", "Revs", "GearB", "Coolant", "OilTemp", "Battery",
    "IntakeAirPress", "AtmosphPress", "Turbopress", "AirManifold", "AirFlow", "ThrottleAngle", "AccelPedalPos",
    "ExternalTemp", "UpO2Volt", "OilPress", "Cyl.1Adv", "Errors",
};
static int s_col_index[COL_COUNT];   /* posição de cada coluna na linha, -1 = não existe */

#define NVS_NAMESPACE "painel"
#define NVS_KEY_MODE  "modo"

static StreamBufferHandle_t s_rx;
static SemaphoreHandle_t    s_lock;
static telemetry_t          s_data;
static volatile data_mode_t s_mode = DATA_MODE_DEMO;

uint32_t telemetry_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* Divide a linha em campos no lugar (troca ';' por '\0'), mantendo campos vazios */
static int split_fields(char *line, char **fields, int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        fields[n++] = p;
        char *sep = strchr(p, ';');
        if (!sep) break;
        *sep = '\0';
        p = sep + 1;
    }
    return n;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = '\0';
    return s;
}

static void parse_header(const char *header)
{
    char buf[LINE_MAX_LEN];
    char *fields[MAX_COLUMNS];
    strlcpy(buf, header, sizeof(buf));
    int n = split_fields(buf, fields, MAX_COLUMNS);

    for (int c = 0; c < COL_COUNT; c++) s_col_index[c] = -1;
    for (int i = 0; i < n; i++) {
        char *name = trim(fields[i]);
        for (int c = 0; c < COL_COUNT; c++) {
            if (strcmp(name, COL_NAMES[c]) == 0) s_col_index[c] = i;
        }
    }
    for (int c = 0; c < COL_COUNT; c++) {
        if (s_col_index[c] < 0) ESP_LOGW(TAG, "coluna '%s' não está no cabeçalho", COL_NAMES[c]);
    }
}

/* Linha de cabeçalho: começa com letra e contém a coluna de rotação */
static bool is_header(const char *line)
{
    return isalpha((unsigned char)line[0]) && strstr(line, "Revs") != NULL;
}

/* Lê um número aceitando '.' ou ',' como separador decimal. Campo vazio -> false */
static bool parse_number(const char *s, float *out)
{
    char tmp[24];
    size_t n = strlcpy(tmp, s, sizeof(tmp));
    if (n == 0 || n >= sizeof(tmp)) return false;
    for (char *p = tmp; *p; p++) if (*p == ',') *p = '.';
    char *end;
    float v = strtof(tmp, &end);
    if (end == tmp) return false;
    *out = v;
    return true;
}

static void parse_data(char *line)
{
    char *fields[MAX_COLUMNS];
    int n = split_fields(line, fields, MAX_COLUMNS);

    float v;
    bool any = false;
    telemetry_t d;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    d = s_data;
    xSemaphoreGive(s_lock);

    /* Campos vazios mantêm o valor anterior (o log deixa colunas em branco às vezes).
     * div converte a unidade do log para a do painel */
#define READ_NUM(col, dst, div) \
    if (s_col_index[col] >= 0 && s_col_index[col] < n && parse_number(trim(fields[s_col_index[col]]), &v)) { dst = v / (div); any = true; }

    READ_NUM(COL_SPEED,     d.speed_kmh,    1);
    READ_NUM(COL_REVS,      d.rpm,          1);
    READ_NUM(COL_COOLANT,   d.coolant_c,    1);
    READ_NUM(COL_OIL,       d.oil_c,        1);
    READ_NUM(COL_BATTERY,   d.battery_v,    1);
    READ_NUM(COL_INTAKE,    d.intake_c,     1);
    READ_NUM(COL_THROTTLE,  d.throttle_pct, 1);
    READ_NUM(COL_PEDAL,     d.pedal_pct,    1);
    READ_NUM(COL_AMBIENT,   d.ambient_c,    1);
    READ_NUM(COL_O2,        d.o2_mv,        1);
    READ_NUM(COL_OIL_PRESS, d.oil_bar,      1);
    READ_NUM(COL_ADVANCE,   d.advance_deg,  1);
    READ_NUM(COL_MAP,       d.map_kpa,      10.0f);   /* mbar -> kPa */
    READ_NUM(COL_BARO,      d.baro_kpa,     10.0f);
    READ_NUM(COL_TURBO,     d.turbo_kpa,    10.0f);
    READ_NUM(COL_MAF,       d.maf_gs,       3.6f);    /* kg/h -> g/s */
#undef READ_NUM

    if (s_col_index[COL_ERRORS] >= 0 && s_col_index[COL_ERRORS] < n) {
        char *e = trim(fields[s_col_index[COL_ERRORS]]);
        if (isdigit((unsigned char)*e)) d.dtc_count = atoi(e);
    }

    if (s_col_index[COL_GEAR] >= 0 && s_col_index[COL_GEAR] < n) {
        char *g = trim(fields[s_col_index[COL_GEAR]]);
        if (*g == 'N' || *g == 'n')            { d.gear = 0;       any = true; }
        else if (isdigit((unsigned char)*g))   { d.gear = atoi(g); any = true; }
    }

    if (any) {
        d.updated_ms = telemetry_now_ms();
        d.lines_ok++;
    } else {
        d.lines_bad++;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* last_line já foi gravado em handle_line; preserva */
    strlcpy(d.last_line, s_data.last_line, sizeof(d.last_line));
    s_data = d;
    xSemaphoreGive(s_lock);
}

static void handle_line(char *line)
{
    line = trim(line);
    if (*line == '\0') return;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_data.last_line, line, sizeof(s_data.last_line));
    xSemaphoreGive(s_lock);

    if (is_header(line)) {
        ESP_LOGI(TAG, "cabeçalho recebido");
        parse_header(line);
    } else {
        parse_data(line);
    }
}

static void set_status(const char *msg)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_data.status, msg, sizeof(s_data.status));
    xSemaphoreGive(s_lock);
}

/* Descarta o que estiver no buffer de recepção (só a task de telemetria lê dele) */
static void drain_rx(void)
{
    uint8_t junk[64];
    while (xStreamBufferReceive(s_rx, junk, sizeof(junk), 0) > 0) { }
}

/* ======================= Modo CSV (outra placa) ======================= */

static char   s_line[LINE_MAX_LEN];
static size_t s_line_len;
static bool   s_line_overflow;

static void csv_reset(void)
{
    s_line_len = 0;
    s_line_overflow = false;
}

static void csv_step(void)
{
    uint8_t chunk[128];
    size_t n = xStreamBufferReceive(s_rx, chunk, sizeof(chunk), pdMS_TO_TICKS(200));
    for (size_t i = 0; i < n; i++) {
        char c = (char)chunk[i];
        if (c == '\n' || c == '\r') {
            if (s_line_len > 0 && !s_line_overflow) {
                s_line[s_line_len] = '\0';
                handle_line(s_line);
            }
            csv_reset();
        } else if (s_line_len < sizeof(s_line) - 1) {
            s_line[s_line_len++] = c;
        } else {
            s_line_overflow = true;   /* linha comprida demais: descarta até o próximo '\n' */
        }
    }
}

/* ======================= Modo DEMO (dados fictícios) ======================= */

static uint32_t s_demo_start_ms;

static void demo_step(void)
{
    /* Relações "rpm por km/h" de cada marcha (índice 0 = neutro, não usado) */
    static const int gear_ratio[] = { 0, 125, 67, 43, 31, 25 };
    const int top_gear = sizeof(gear_ratio) / sizeof(gear_ratio[0]) - 1;

    float t = (telemetry_now_ms() - s_demo_start_ms) / 1000.0f;

    /* Acelera e freia devagar entre 5 e 125 km/h */
    float speed = 65.0f - 60.0f * cosf(t * 0.15f);

    /* Marcha mais alta que ainda mantém pelo menos 1500 rpm */
    int gear = 1;
    for (int g = top_gear; g >= 1; g--) {
        if (speed * gear_ratio[g] >= 1500.0f) { gear = g; break; }
    }
    float rpm = speed * gear_ratio[gear];
    if (rpm < 800.0f) rpm = 800.0f;

    /* Acelerando (velocidade subindo) = pé no acelerador e turbo enchendo */
    float accel = sinf(t * 0.15f);                 /* derivada da velocidade, -1..1 */
    float pedal = accel > 0 ? 15.0f + 60.0f * accel : 3.0f;
    float boost_bar = accel > 0 ? -0.2f + 1.3f * accel * accel : -0.65f;   /* relativo */
    float baro = 101.3f;
    float map = baro + boost_bar * 100.0f;
    float load = 20.0f + 0.7f * pedal;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_data.speed_kmh = speed;
    s_data.rpm       = rpm;
    s_data.gear      = gear;
    s_data.coolant_c = 92.0f - 70.0f * expf(-t / 60.0f);   /* motor esquentando até 92 °C */
    s_data.oil_c     = 95.0f - 75.0f * expf(-t / 90.0f);   /* óleo esquenta mais devagar */
    s_data.battery_v = 14.1f + 0.1f * sinf(t * 0.7f);
    s_data.map_kpa      = map;
    s_data.baro_kpa     = baro;
    s_data.turbo_kpa    = map > baro ? map + 8.0f : baro + 2.0f;
    s_data.intake_c     = 28.0f + 12.0f * (boost_bar > 0 ? boost_bar : 0);
    s_data.maf_gs       = rpm * (map / baro) * 0.012f;
    s_data.throttle_pct = accel > 0 ? 10.0f + 0.9f * pedal : 4.0f;
    s_data.pedal_pct    = pedal;
    s_data.load_pct     = load;
    s_data.ambient_c    = 24.0f;
    s_data.o2_mv        = 450.0f + 350.0f * sinf(t * 6.0f);   /* sonda oscilando em malha fechada */
    s_data.oil_bar      = 1.0f + rpm / 1500.0f;
    s_data.advance_deg  = 30.0f - 0.25f * load;
    s_data.dtc_count    = 0;
    s_data.updated_ms = telemetry_now_ms();
    s_data.lines_ok++;
    strlcpy(s_data.status, "Dados ficticios", sizeof(s_data.status));
    xSemaphoreGive(s_lock);

    vTaskDelay(pdMS_TO_TICKS(100));
}

/* ======================= Modo ELM327 ======================= */

static bool elm_keep_running(void)
{
    bt_spp_status_t st;
    bt_spp_get_status(&st);
    return s_mode == DATA_MODE_ELM327 && st.state == BT_SPP_CONNECTED;
}

static void elm_send(const char *cmd)
{
    static uint8_t buf[32];
    drain_rx();   /* resto de resposta antiga não pode se misturar com a nova */
    size_t n = strlcpy((char *)buf, cmd, sizeof(buf) - 1);
    if (n > sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n++] = '\r';
    bt_spp_write(buf, n);
}

static int elm_read_prompt(char *buf, size_t size, uint32_t timeout_ms)
{
    size_t len = 0;
    uint32_t start = telemetry_now_ms();
    buf[0] = '\0';

    while (telemetry_now_ms() - start < timeout_ms) {
        if (!elm_keep_running()) return -1;
        uint8_t chunk[64];
        size_t n = xStreamBufferReceive(s_rx, chunk, sizeof(chunk), pdMS_TO_TICKS(100));
        for (size_t i = 0; i < n; i++) {
            char c = (char)chunk[i];
            if (c == '>') {        /* prompt: o ELM327 terminou de responder */
                buf[len] = '\0';
                return (int)len;
            }
            if (c != '\0' && len < size - 1) buf[len++] = c;
        }
    }
    buf[len] = '\0';
    return -1;
}

static void elm_publish(const elm327_values_t *v)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool any = false;
    if (!isnan(v->speed_kmh)) { s_data.speed_kmh = v->speed_kmh; any = true; }
    if (!isnan(v->rpm))       { s_data.rpm       = v->rpm;       any = true; }
    if (!isnan(v->coolant_c)) { s_data.coolant_c = v->coolant_c; any = true; }
    if (!isnan(v->oil_c))     { s_data.oil_c     = v->oil_c;     any = true; }
#define TAKE(f) if (!isnan(v->f)) { s_data.f = v->f; any = true; }
    TAKE(map_kpa)
    TAKE(baro_kpa)
    TAKE(intake_c)
    TAKE(maf_gs)
    TAKE(throttle_pct)
    TAKE(pedal_pct)
    TAKE(load_pct)
    TAKE(ambient_c)
    TAKE(o2_mv)
    TAKE(advance_deg)
#undef TAKE
    if (v->dtc_count >= 0) s_data.dtc_count = v->dtc_count;
    /* A tensão é medida pelo próprio ELM327, não pelo carro: sozinha não conta como
     * "dado chegando" (senão o painel mostraria valores velhos com o motor desligado) */
    if (!isnan(v->battery_v)) s_data.battery_v = v->battery_v;
    s_data.gear = -1;   /* OBD-II padrão não informa a marcha */
    if (any) s_data.updated_ms = telemetry_now_ms();
    s_data.lines_ok++;
    xSemaphoreGive(s_lock);
}

static void elm_raw(const char *cmd, const char *resp)
{
    char line[TELEMETRY_RAW_LEN];
    snprintf(line, sizeof(line), "%s > %s", cmd, resp);
    for (char *p = line; *p; p++) if (*p == '\r' || *p == '\n') *p = ' ';
    ESP_LOGD(TAG, "%s", line);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_data.last_line, line, sizeof(s_data.last_line));
    if (strncmp(resp, "(sem", 4) == 0) s_data.lines_bad++;
    xSemaphoreGive(s_lock);
}

static void elm_sleep(uint32_t ms)
{
    /* Dorme em pedaços para sair logo se o modo mudar */
    while (ms > 0 && elm_keep_running()) {
        uint32_t step = ms > 100 ? 100 : ms;
        vTaskDelay(pdMS_TO_TICKS(step));
        ms -= step;
    }
}

static const elm327_io_t s_elm_io = {
    .keep_running = elm_keep_running,
    .send         = elm_send,
    .read_prompt  = elm_read_prompt,
    .publish      = elm_publish,
    .status       = set_status,
    .raw          = elm_raw,
    .sleep_ms     = elm_sleep,
};

static void elm_step(void)
{
    if (elm_keep_running()) {
        elm327_session(&s_elm_io);
    } else {
        set_status("Aguardando conexao com o ELM327");
        drain_rx();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

/* ======================= Task ======================= */

static void telemetry_task(void *arg)
{
    data_mode_t last = DATA_MODE_COUNT;

    for (;;) {
        data_mode_t m = s_mode;
        if (m != last) {
            /* Mudou de modo: começa do zero */
            drain_rx();
            csv_reset();
            s_demo_start_ms = telemetry_now_ms();
            last = m;
        }

        switch (m) {
        case DATA_MODE_DEMO:
            drain_rx();
            demo_step();
            break;
        case DATA_MODE_CSV:
            csv_step();
            break;
        case DATA_MODE_ELM327:
        default:
            elm_step();
            break;
        }
    }
}

void telemetry_reset(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memset(&s_data, 0, sizeof(s_data));
    s_data.speed_kmh = s_data.rpm = s_data.coolant_c = s_data.oil_c = s_data.battery_v = NAN;
    s_data.map_kpa = s_data.baro_kpa = s_data.turbo_kpa = s_data.intake_c = s_data.maf_gs = NAN;
    s_data.throttle_pct = s_data.pedal_pct = s_data.load_pct = s_data.ambient_c = NAN;
    s_data.o2_mv = s_data.oil_bar = s_data.advance_deg = NAN;
    s_data.gear = -1;
    s_data.dtc_count = -1;
    xSemaphoreGive(s_lock);
    /* O buffer de recepção é esvaziado pela própria task (xStreamBufferReset falha
     * se a task estiver esperando nele) */
}

static data_mode_t load_mode(void)
{
    nvs_handle_t h;
    uint8_t v = DATA_MODE_DEMO;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, NVS_KEY_MODE, &v);
        nvs_close(h);
    }
    return v < DATA_MODE_COUNT ? (data_mode_t)v : DATA_MODE_DEMO;
}

static void save_mode(data_mode_t mode)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, NVS_KEY_MODE, (uint8_t)mode);
    nvs_commit(h);
    nvs_close(h);
}

void telemetry_set_mode(data_mode_t mode)
{
    if (mode >= DATA_MODE_COUNT || mode == s_mode) return;
    s_mode = mode;
    telemetry_reset();
    save_mode(mode);
    ESP_LOGI(TAG, "modo de dados: %d", (int)mode);
}

data_mode_t telemetry_get_mode(void)
{
    return s_mode;
}

esp_err_t telemetry_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_rx = xStreamBufferCreate(RX_BUFFER_SIZE, 1);
    if (!s_lock || !s_rx) return ESP_ERR_NO_MEM;

    parse_header(DEFAULT_HEADER);
    telemetry_reset();
    s_mode = load_mode();
    ESP_LOGI(TAG, "modo de dados: %d", (int)s_mode);

    if (xTaskCreate(telemetry_task, "telemetry", 4096, NULL, 3, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    return ESP_OK;
}

void telemetry_feed(const uint8_t *data, size_t len)
{
    if (s_mode == DATA_MODE_DEMO) return;
    size_t sent = xStreamBufferSend(s_rx, data, len, 0);
    if (sent < len) ESP_LOGW(TAG, "buffer cheio, %u bytes descartados", (unsigned)(len - sent));
}

void telemetry_get(telemetry_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_data;
    xSemaphoreGive(s_lock);
}
