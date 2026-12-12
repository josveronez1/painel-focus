#pragma once

/*
 * Conversa com um adaptador ELM327 (OBD-II): inicializa com comandos AT e depois
 * pergunta os PIDs em ciclo (velocidade, rotação, temperaturas, tensão).
 *
 * Não depende do Bluetooth: quem chama fornece as funções de envio e leitura,
 * o que permite testar este código fora da placa.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Valores lidos numa rodada; NAN = não lido nesta rodada */
typedef struct {
    float speed_kmh;
    float rpm;
    float coolant_c;
    float oil_c;
    float battery_v;
} elm327_values_t;

typedef struct {
    bool (*keep_running)(void);                     /* false = encerrar (desconectou / trocou de modo) */
    void (*send)(const char *cmd);                  /* envia o comando; o '\r' é acrescentado aqui dentro */
    int  (*read_prompt)(char *buf, size_t size, uint32_t timeout_ms); /* lê até o '>' ; -1 = timeout */
    void (*publish)(const elm327_values_t *v);
    void (*status)(const char *msg);                /* texto curto para a tela */
    void (*raw)(const char *cmd, const char *resp); /* último comando/resposta, para depuração */
    void (*sleep_ms)(uint32_t ms);
} elm327_io_t;

/* Roda uma sessão completa: inicialização + leitura em ciclo.
 * Retorna quando keep_running() vira false ou o ELM327 para de responder. */
void elm327_session(const elm327_io_t *io);

/* Exposto para testes: extrai os bytes de dados da resposta ao PID (modo 01).
 * Retorna quantos bytes foram lidos (0 se a resposta não contém o PID). */
int elm327_parse_pid(const char *resp, uint8_t pid, uint8_t *out, int max);
