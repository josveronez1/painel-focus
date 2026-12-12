#pragma once

/*
 * Cliente Bluetooth Classic SPP (porta serial via Bluetooth).
 *
 * É o perfil usado pelos scanners OBD-II ELM327 e pelo BluetoothSerial do Arduino/ESP32.
 * Os callbacks do Bluetooth rodam na task do Bluedroid e NÃO chamam o LVGL:
 * a interface consulta o estado com bt_spp_get_status() / bt_spp_get_devices().
 */

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <esp_err.h>

#define BT_SPP_MAX_DEVICES   16
#define BT_SPP_NAME_LEN      32

typedef enum {
    BT_SPP_IDLE = 0,        /* parado, desconectado */
    BT_SPP_SCANNING,        /* procurando dispositivos */
    BT_SPP_CONNECTING,      /* conectando no dispositivo escolhido */
    BT_SPP_CONNECTED,       /* conectado, recebendo dados */
} bt_spp_state_t;

typedef struct {
    uint8_t addr[6];
    char    name[BT_SPP_NAME_LEN];  /* vazio se o nome ainda não foi descoberto */
    int8_t  rssi;                   /* intensidade do sinal (dBm), 0 se desconhecida */
} bt_spp_device_t;

typedef struct {
    bt_spp_state_t state;
    char     message[64];           /* texto curto para mostrar na tela */
    char     peer_name[BT_SPP_NAME_LEN];
    uint32_t devices_version;       /* muda sempre que a lista de dispositivos muda */
    uint32_t rx_bytes;              /* bytes recebidos desde a conexão */
} bt_spp_status_t;

/* Recebe os bytes que chegam pela conexão (chamado na task do Bluetooth: seja rápido). */
typedef void (*bt_spp_data_cb_t)(const uint8_t *data, size_t len);

esp_err_t bt_spp_init(bt_spp_data_cb_t on_data);

esp_err_t bt_spp_start_scan(void);
esp_err_t bt_spp_connect(int device_index);
esp_err_t bt_spp_disconnect(void);
esp_err_t bt_spp_write(const uint8_t *data, size_t len);

void   bt_spp_get_status(bt_spp_status_t *out);
size_t bt_spp_get_devices(bt_spp_device_t *out, size_t max);

void bt_spp_addr_to_str(const uint8_t addr[6], char *out, size_t size);
