#pragma once

/*
 * Fonte dos dados do painel. Três modos:
 *
 *  - DEMO:   dados fictícios gerados aqui mesmo (sem Bluetooth).
 *  - CSV:    a outra placa manda texto pelo Bluetooth no formato do log de exemplo:
 *            CSV separado por ';', com cabeçalho (Date;Time;...;Coolant;Battery;Speed;
 *            GearB;...;OilTemp;...;Revs;...). As colunas são achadas pelo nome no
 *            cabeçalho; sem cabeçalho, vale a ordem do log de exemplo.
 *  - ELM327: o painel pergunta os PIDs OBD-II a um adaptador ELM327 (ver elm327.c).
 *
 * O modo escolhido fica salvo na NVS (precisa de nvs_flash_init antes do telemetry_init).
 */

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <esp_err.h>

#define TELEMETRY_RAW_LEN    96
#define TELEMETRY_STATUS_LEN 48

typedef enum {
    DATA_MODE_DEMO = 0,
    DATA_MODE_CSV,
    DATA_MODE_ELM327,
    DATA_MODE_COUNT
} data_mode_t;

typedef struct {
    float speed_kmh;    /* NAN = ainda sem valor */
    float rpm;
    float coolant_c;
    float oil_c;
    float battery_v;
    int   gear;         /* -1 = desconhecida, 0 = N, 1..n = marcha */

    /* Telas secundárias (NAN = sem valor; nem todo carro / fonte informa tudo) */
    float map_kpa;      /* pressão absoluta no coletor de admissão */
    float baro_kpa;     /* pressão atmosférica */
    float turbo_kpa;    /* pressão do turbo antes da borboleta, absoluta (só CSV) */
    float intake_c;     /* temperatura do ar na admissão */
    float maf_gs;       /* fluxo de ar (g/s) */
    float throttle_pct; /* abertura da borboleta */
    float pedal_pct;    /* posição do acelerador */
    float load_pct;     /* carga calculada do motor (só ELM327) */
    float ambient_c;    /* temperatura externa */
    float o2_mv;        /* sonda lambda antes do catalisador (mV) */
    float oil_bar;      /* pressão do óleo (só CSV: OBD-II padrão não tem) */
    float advance_deg;  /* avanço de ignição */
    int   dtc_count;    /* códigos de falha guardados, -1 = desconhecido */

    uint32_t updated_ms;    /* instante (ms desde o boot) do último dado válido, 0 = nunca */
    uint32_t lines_ok;      /* CSV: linhas aproveitadas; ELM327: rodadas de leitura */
    uint32_t lines_bad;     /* CSV: linhas ignoradas;    ELM327: comandos sem resposta */
    char     last_line[TELEMETRY_RAW_LEN];     /* última linha / comando, para depuração */
    char     status[TELEMETRY_STATUS_LEN];     /* situação do modo atual (ELM327) */
} telemetry_t;

esp_err_t telemetry_init(void);

/* Troca o modo (zera os dados e salva na NVS) */
void        telemetry_set_mode(data_mode_t mode);
data_mode_t telemetry_get_mode(void);

/* Entrega bytes recebidos pelo Bluetooth (qualquer task; não bloqueia) */
void telemetry_feed(const uint8_t *data, size_t len);

/* Copia o estado atual */
void telemetry_get(telemetry_t *out);

/* Zera os valores (ex.: ao conectar em outro dispositivo) */
void telemetry_reset(void);

/* Tempo atual em ms, na mesma base de updated_ms */
uint32_t telemetry_now_ms(void);
