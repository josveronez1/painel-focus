#pragma once

/*
 * Páginas do painel, trocadas arrastando o dedo para os lados (lv_tileview):
 *
 *   0  Painel principal (montado em main.c)
 *   1  Turbo e admissão: pressão no coletor, carga, acelerador, borboleta, fluxo de ar
 *   2  Motor: água, óleo, pressão do óleo, carga, avanço, sonda lambda
 *   3  Viagem: distância, tempo, médias, máximas, temperatura externa, falhas
 *
 * Bolinhas no rodapé mostram a página atual.
 */

#include <stdbool.h>
#include <stdint.h>
#include <lvgl.h>

#include "telemetry.h"

/* Estatísticas da viagem, calculadas no loop principal */
typedef struct {
    float    km;
    uint32_t drive_ms;      /* tempo recebendo dados do carro */
    float    max_speed;     /* NAN = ainda sem valor */
    float    max_rpm;
    float    max_boost_bar; /* maior pressão relativa no coletor */
} trip_t;

void trip_clear(trip_t *t);

/* Cria o tileview na tela e as páginas 1..3; devolve a página 0, onde o painel
 * principal é montado. Chamar com o lock do LVGL tomado. */
lv_obj_t *ui_pages_create(lv_obj_t *screen);

/* Atualiza as páginas 1..3 (lock do LVGL tomado) */
void ui_pages_update(const telemetry_t *d, bool live, const trip_t *trip);

/* true uma única vez depois que o botão "ZERAR" da página de viagem foi tocado */
bool ui_pages_trip_reset_requested(void);

/* Pressão relativa no coletor (turbo) em bar; NAN sem dado. Sem a atmosférica, usa 1013 mbar */
float boost_bar(const telemetry_t *d);
