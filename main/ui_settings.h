#pragma once

#include <lvgl.h>

/* Cria a tela de configurações (modo de dados + conexão Bluetooth).
 * Chamar com o lock do LVGL tomado. */
void ui_settings_create(lv_obj_t *dashboard_screen);

/* Abre a tela de configurações (callback de botão: o lock já está tomado). */
void ui_settings_open(void);
