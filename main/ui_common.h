#pragma once

/*
 * Cores, fontes e peças de layout usadas pelas telas do painel.
 *
 * As fontes Montserrat embutidas no LVGL só têm ASCII e o '°': textos na tela vão sem
 * acento ("OLEO", "AGUA").
 */

#include <lvgl.h>

/* ---------- Fontes (cai para a Montserrat 14 se a fonte não estiver habilitada) ---------- */
#if LV_FONT_MONTSERRAT_40
#define FONT_BIG   (&lv_font_montserrat_40)
#else
#define FONT_BIG   (&lv_font_montserrat_14)
#endif
#if LV_FONT_MONTSERRAT_20
#define FONT_MED   (&lv_font_montserrat_20)
#else
#define FONT_MED   (&lv_font_montserrat_14)
#endif
#if LV_FONT_MONTSERRAT_12
#define FONT_SMALL (&lv_font_montserrat_12)
#else
#define FONT_SMALL (&lv_font_montserrat_14)
#endif

/* ---------- Cores ---------- */
#define COLOR_BG        lv_color_hex(0x000000)
#define COLOR_PANEL     lv_color_hex(0x12161c)
#define COLOR_TEXT      lv_color_hex(0xe6e9ef)
#define COLOR_MUTED     lv_color_hex(0x7d8590)
#define COLOR_TRACK     lv_color_hex(0x2a3038)
#define COLOR_ACCENT    lv_color_hex(0x00b4ff)
#define COLOR_GOOD      lv_color_hex(0x2ecc71)
#define COLOR_WARN      lv_color_hex(0xf39c12)
#define COLOR_DANGER    lv_color_hex(0xe74c3c)

#define DEG "\xC2\xB0"   /* ° em UTF-8 */

/* Painel de fundo arredondado, sem rolagem nem clique */
lv_obj_t *make_panel(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h);

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *txt);

lv_obj_t *make_bar(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                   int32_t min, int32_t max, lv_color_t color);

/* Só troca o texto (e redesenha) se mudou: a tela atualiza 25x/s */
void label_set(lv_obj_t *lbl, const char *fmt, ...);

/* Escreve v com 'decimals' casas (0..2) sem printf de float (a newlib nano não tem).
 * NAN vira "--". */
void fmt_fixed(char *buf, size_t size, float v, int decimals);

/* Troca uma cor de estilo só se mudou (evita redesenho a cada quadro) */
void set_text_color_if(lv_obj_t *obj, lv_color_t c);
void set_bar_color_if(lv_obj_t *bar, lv_color_t c);   /* indicador de lv_bar */
void set_arc_color_if(lv_obj_t *arc, lv_color_t c);   /* indicador de lv_arc */
