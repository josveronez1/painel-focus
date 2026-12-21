#include <string.h>
#include <stdio.h>
#include <math.h>

#include "ui_pages.h"
#include "ui_common.h"

#define PAGE_COUNT   4

#define BOOST_MIN    (-100)   /* escala do turbo em centésimos de bar: -1,00 .. +1,50 */
#define BOOST_MAX    150

static lv_obj_t *s_tv;
static lv_obj_t *s_dots[PAGE_COUNT];
static volatile bool s_trip_reset;

/* ---------- Página 1: turbo e admissão ---------- */
static lv_obj_t *arc_boost, *lbl_boost, *lbl_boost_peak;
static lv_obj_t *lbl_load, *bar_load, *lbl_map;
static lv_obj_t *lbl_pedal, *bar_pedal;
static lv_obj_t *lbl_throttle, *bar_throttle;
static lv_obj_t *lbl_maf, *bar_maf;
static lv_obj_t *lbl_intake, *bar_intake;
static lv_obj_t *lbl_baro, *lbl_turbo;

/* ---------- Página 2: motor ---------- */
typedef struct {
    lv_obj_t *value;
    lv_obj_t *bar;
} tile_t;
static tile_t t_coolant, t_oil, t_oil_press, t_load, t_advance, t_o2;

/* ---------- Página 3: viagem ---------- */
static lv_obj_t *lbl_trip_km, *lbl_trip_time, *lbl_trip_avg, *lbl_trip_vmax;
static lv_obj_t *lbl_trip_rpm, *lbl_trip_boost, *lbl_ambient, *lbl_dtc;

void trip_clear(trip_t *t)
{
    t->km = 0;
    t->drive_ms = 0;
    t->max_speed = NAN;
    t->max_rpm = NAN;
    t->max_boost_bar = NAN;
}

float boost_bar(const telemetry_t *d)
{
    if (isnan(d->map_kpa)) return NAN;
    float baro = isnan(d->baro_kpa) ? 101.3f : d->baro_kpa;
    return (d->map_kpa - baro) / 100.0f;
}

bool ui_pages_trip_reset_requested(void)
{
    if (!s_trip_reset) return false;
    s_trip_reset = false;
    return true;
}

/* ---------- Helpers ---------- */

/* Nome à esquerda, valor à direita e barra embaixo (como no painel principal) */
static void make_row(lv_obj_t *parent, int32_t y, int32_t w, const char *name,
                     lv_obj_t **value, lv_obj_t **bar, int32_t min, int32_t max, lv_color_t color)
{
    lv_obj_t *n = make_label(parent, FONT_SMALL, COLOR_MUTED, name);
    lv_obj_set_pos(n, 8, y);
    *value = make_label(parent, FONT_SMALL, COLOR_TEXT, "--");
    lv_obj_align(*value, LV_ALIGN_TOP_RIGHT, -8, y);
    if (bar) *bar = make_bar(parent, 8, y + 17, w - 16, 6, min, max, color);
}

/* Quadro da página do motor: nome, valor grande, unidade e barra */
static tile_t make_tile(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                        const char *name, const char *unit, int32_t min, int32_t max)
{
    tile_t t;
    lv_obj_t *p = make_panel(parent, x, y, w, h);

    lv_obj_t *n = make_label(p, FONT_SMALL, COLOR_MUTED, name);
    lv_obj_set_pos(n, 8, 7);

    t.value = make_label(p, FONT_BIG, COLOR_TEXT, "--");
    lv_obj_align(t.value, LV_ALIGN_TOP_MID, 0, 28);

    lv_obj_t *u = make_label(p, FONT_SMALL, COLOR_MUTED, unit);
    lv_obj_align(u, LV_ALIGN_TOP_MID, 0, 72);

    t.bar = make_bar(p, 8, h - 20, w - 16, 6, min, max, COLOR_ACCENT);
    return t;
}

/* Par "NOME / valor" da página de viagem */
static lv_obj_t *make_stat(lv_obj_t *parent, int32_t x, int32_t y, const char *name)
{
    lv_obj_t *n = make_label(parent, FONT_SMALL, COLOR_MUTED, name);
    lv_obj_set_pos(n, x, y);
    lv_obj_t *v = make_label(parent, FONT_MED, COLOR_TEXT, "--");
    lv_obj_set_pos(v, x, y + 15);
    return v;
}

static void show(lv_obj_t *lbl, float v, int decimals, const char *suffix)
{
    char buf[24];
    fmt_fixed(buf, sizeof(buf), v, decimals);
    if (!isnan(v) && suffix) strlcat(buf, suffix, sizeof(buf));
    label_set(lbl, "%s", buf);
}

static void bar_show(lv_obj_t *bar, float v)
{
    int32_t x = isnan(v) ? lv_bar_get_min_value(bar) : (int32_t)lroundf(v);
    if (lv_bar_get_value(bar) != x) lv_bar_set_value(bar, x, LV_ANIM_OFF);
}

static lv_obj_t *new_tile(uint8_t col, lv_dir_t dir)
{
    lv_obj_t *t = lv_tileview_add_tile(s_tv, col, 0, dir);
    lv_obj_set_style_pad_all(t, 0, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(t, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(t, false);   /* o arrasto sobe para o tileview */
    return t;
}

static void on_page_changed(lv_event_t *e)
{
    lv_obj_t *active = lv_tileview_get_tile_active(s_tv);
    int32_t idx = lv_obj_get_index(active);
    for (int i = 0; i < PAGE_COUNT; i++) {
        lv_obj_set_style_bg_color(s_dots[i], i == idx ? COLOR_TEXT : COLOR_TRACK, 0);
    }
}

static void on_trip_reset(lv_event_t *e)
{
    s_trip_reset = true;
}

/* ---------- Montagem ---------- */

static void build_turbo(lv_obj_t *tile)
{
    /* Esquerda: o que entra no motor */
    lv_obj_t *left = make_panel(tile, 4, 4, 126, 232);
    lv_obj_t *title = make_label(left, FONT_SMALL, COLOR_MUTED, "ADMISSAO");
    lv_obj_set_pos(title, 8, 7);

    make_row(left, 30,  126, "PEDAL",     &lbl_pedal,    &bar_pedal,    0, 100, COLOR_ACCENT);
    make_row(left, 66,  126, "BORBOLETA", &lbl_throttle, &bar_throttle, 0, 100, COLOR_ACCENT);
    make_row(left, 102, 126, "FLUXO AR",  &lbl_maf,      &bar_maf,      0, 200, COLOR_ACCENT);
    make_row(left, 138, 126, "TEMP AR",   &lbl_intake,   &bar_intake,   0, 80,  COLOR_GOOD);
    make_row(left, 178, 126, "ATM",       &lbl_baro,     NULL, 0, 0, COLOR_ACCENT);
    make_row(left, 200, 126, "PRE-BORB",  &lbl_turbo,    NULL, 0, 0, COLOR_ACCENT);

    /* Direita: manômetro do turbo (pressão relativa no coletor) */
    lv_obj_t *right = make_panel(tile, 134, 4, 182, 232);
    lv_obj_t *t2 = make_label(right, FONT_SMALL, COLOR_MUTED, "TURBO");
    lv_obj_set_pos(t2, 8, 7);

    arc_boost = lv_arc_create(right);
    lv_obj_set_size(arc_boost, 150, 150);
    lv_obj_align(arc_boost, LV_ALIGN_TOP_MID, 0, 6);
    lv_arc_set_rotation(arc_boost, 135);
    lv_arc_set_bg_angles(arc_boost, 0, 270);
    lv_arc_set_range(arc_boost, BOOST_MIN, BOOST_MAX);
    lv_arc_set_value(arc_boost, BOOST_MIN);
    lv_obj_remove_style(arc_boost, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc_boost, false);
    lv_obj_set_style_arc_width(arc_boost, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_boost, COLOR_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_boost, 12, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc_boost, COLOR_ACCENT, LV_PART_INDICATOR);

    lbl_boost = make_label(arc_boost, FONT_BIG, COLOR_TEXT, "--");
    lv_obj_align(lbl_boost, LV_ALIGN_CENTER, 0, -8);
    lv_obj_t *unit = make_label(arc_boost, FONT_SMALL, COLOR_MUTED, "bar");
    lv_obj_align(unit, LV_ALIGN_CENTER, 0, 24);

    /* Pontas da escala, embaixo de cada extremidade do arco */
    lv_obj_t *lo = make_label(right, FONT_SMALL, COLOR_MUTED, "-1");
    lv_obj_align(lo, LV_ALIGN_TOP_LEFT, 32, 134);
    lv_obj_t *hi = make_label(right, FONT_SMALL, COLOR_MUTED, "1.5");
    lv_obj_align(hi, LV_ALIGN_TOP_RIGHT, -30, 134);

    /* Pico da viagem, na abertura do arco */
    lbl_boost_peak = make_label(right, FONT_SMALL, COLOR_WARN, "PICO --");
    lv_obj_align(lbl_boost_peak, LV_ALIGN_TOP_MID, 0, 132);

    lv_obj_t *n_load = make_label(right, FONT_SMALL, COLOR_MUTED, "CARGA");
    lv_obj_set_pos(n_load, 8, 164);
    lbl_load = make_label(right, FONT_MED, COLOR_TEXT, "--");
    lv_obj_align(lbl_load, LV_ALIGN_TOP_RIGHT, -8, 158);
    bar_load = make_bar(right, 8, 184, 166, 14, 0, 100, COLOR_ACCENT);

    lv_obj_t *n_map = make_label(right, FONT_SMALL, COLOR_MUTED, "COLETOR (ABS)");
    lv_obj_set_pos(n_map, 8, 208);
    lbl_map = make_label(right, FONT_SMALL, COLOR_TEXT, "--");
    lv_obj_align(lbl_map, LV_ALIGN_TOP_RIGHT, -8, 208);
}

static void build_engine(lv_obj_t *tile)
{
    /* 3 x 2 quadros: 4 + 101 + 4 + 102 + 4 + 101 + 4 = 320 */
    const int32_t h = 114;
    const int32_t x0 = 4, x1 = 109, x2 = 215;
    const int32_t w0 = 101, w1 = 102, w2 = 101;
    const int32_t y0 = 4, y1 = y0 + h + 4;

    t_coolant   = make_tile(tile, x0, y0, w0, h, "AGUA",         DEG "C", 40, 130);
    t_oil       = make_tile(tile, x1, y0, w1, h, "OLEO",         DEG "C", 40, 150);
    t_oil_press = make_tile(tile, x2, y0, w2, h, "PRESSAO OLEO", "bar",   0, 70);   /* décimos */
    t_load      = make_tile(tile, x0, y1, w0, h, "CARGA",        "%",     0, 100);
    t_advance   = make_tile(tile, x1, y1, w1, h, "AVANCO",       DEG,     -10, 50);
    t_o2        = make_tile(tile, x2, y1, w2, h, "SONDA O2",     "mV",    0, 1000);
}

static void build_trip(lv_obj_t *tile)
{
    lv_obj_t *p = make_panel(tile, 4, 4, 312, 232);
    lv_obj_t *title = make_label(p, FONT_SMALL, COLOR_MUTED, LV_SYMBOL_GPS "  VIAGEM");
    lv_obj_set_pos(title, 8, 7);

    lv_obj_t *btn = lv_button_create(p);
    lv_obj_set_size(btn, 72, 26);
    lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -4, 4);
    lv_obj_set_style_bg_color(btn, COLOR_TRACK, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, on_trip_reset, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = make_label(btn, FONT_SMALL, COLOR_TEXT, LV_SYMBOL_REFRESH " ZERAR");
    lv_obj_center(bl);

    const int32_t c0 = 12, c1 = 164;
    lbl_trip_km    = make_stat(p, c0, 38,  "DISTANCIA");
    lbl_trip_time  = make_stat(p, c0, 84,  "TEMPO");
    lbl_trip_avg   = make_stat(p, c0, 130, "VEL. MEDIA");
    lbl_trip_vmax  = make_stat(p, c0, 176, "VEL. MAXIMA");
    lbl_trip_rpm   = make_stat(p, c1, 38,  "RPM MAXIMO");
    lbl_trip_boost = make_stat(p, c1, 84,  "TURBO MAXIMO");
    lbl_ambient    = make_stat(p, c1, 130, "TEMP. EXTERNA");
    lbl_dtc        = make_stat(p, c1, 176, "FALHAS (DTC)");
}

lv_obj_t *ui_pages_create(lv_obj_t *screen)
{
    s_tv = lv_tileview_create(screen);
    lv_obj_set_size(s_tv, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_tv, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(s_tv, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(s_tv, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *main_tile = new_tile(0, LV_DIR_RIGHT);
    build_turbo(new_tile(1, LV_DIR_LEFT | LV_DIR_RIGHT));
    build_engine(new_tile(2, LV_DIR_LEFT | LV_DIR_RIGHT));
    build_trip(new_tile(3, LV_DIR_LEFT));

    /* Indicador de página: bolinhas no rodapé, por cima do tileview */
    lv_obj_t *dots = lv_obj_create(screen);
    lv_obj_remove_style_all(dots);
    lv_obj_set_size(dots, PAGE_COUNT * 12, 6);
    lv_obj_align(dots, LV_ALIGN_BOTTOM_MID, 0, -1);
    lv_obj_set_clickable(dots, false);
    lv_obj_set_scrollable(dots, false);
    for (int i = 0; i < PAGE_COUNT; i++) {
        lv_obj_t *d = lv_obj_create(dots);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 6, 6);
        lv_obj_set_pos(d, i * 12 + 3, 0);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, i == 0 ? COLOR_TEXT : COLOR_TRACK, 0);
        lv_obj_set_clickable(d, false);
        s_dots[i] = d;
    }
    lv_obj_add_event_cb(s_tv, on_page_changed, LV_EVENT_VALUE_CHANGED, NULL);

    return main_tile;
}

/* ---------- Atualização ---------- */

static lv_color_t temp_color(float v, float cold, float warn, float danger)
{
    if (isnan(v)) return COLOR_ACCENT;
    if (v < cold) return COLOR_ACCENT;
    if (v < warn) return COLOR_GOOD;
    if (v < danger) return COLOR_WARN;
    return COLOR_DANGER;
}

static void update_turbo(const telemetry_t *d, const trip_t *trip)
{
    float boost = boost_bar(d);
    if (isnan(boost)) {
        lv_arc_set_value(arc_boost, BOOST_MIN);
        label_set(lbl_boost, "--");
    } else {
        lv_arc_set_value(arc_boost, (int32_t)lroundf(boost * 100.0f));
        show(lbl_boost, boost, 2, NULL);
        set_arc_color_if(arc_boost, boost < 0 ? COLOR_ACCENT : (boost < 1.2f ? COLOR_WARN : COLOR_DANGER));
    }

    char peak[24];
    fmt_fixed(peak, sizeof(peak), trip->max_boost_bar, 2);
    label_set(lbl_boost_peak, "PICO %s", peak);

    show(lbl_load, d->load_pct, 0, "%");
    bar_show(bar_load, d->load_pct);
    show(lbl_map, d->map_kpa, 0, " kPa");

    show(lbl_pedal, d->pedal_pct, 0, "%");
    bar_show(bar_pedal, d->pedal_pct);
    show(lbl_throttle, d->throttle_pct, 0, "%");
    bar_show(bar_throttle, d->throttle_pct);
    show(lbl_maf, d->maf_gs, 0, " g/s");
    bar_show(bar_maf, d->maf_gs);
    show(lbl_intake, d->intake_c, 0, DEG "C");
    bar_show(bar_intake, d->intake_c);
    set_bar_color_if(bar_intake, temp_color(d->intake_c, 0, 50, 65));

    show(lbl_baro, isnan(d->baro_kpa) ? NAN : d->baro_kpa / 100.0f, 2, " bar");
    float baro = isnan(d->baro_kpa) ? 101.3f : d->baro_kpa;
    /* Antes da borboleta a pressão não fica abaixo da atmosférica: valor negativo é ruído */
    float pre = isnan(d->turbo_kpa) ? NAN : fmaxf(0.0f, (d->turbo_kpa - baro) / 100.0f);
    show(lbl_turbo, pre, 2, " bar");
}

static void update_engine(const telemetry_t *d)
{
    show(t_coolant.value, d->coolant_c, 0, NULL);
    bar_show(t_coolant.bar, d->coolant_c);
    set_bar_color_if(t_coolant.bar, temp_color(d->coolant_c, 70, 106, 112));

    show(t_oil.value, d->oil_c, 0, NULL);
    bar_show(t_oil.bar, d->oil_c);
    set_bar_color_if(t_oil.bar, temp_color(d->oil_c, 70, 121, 135));

    show(t_oil_press.value, d->oil_bar, 1, NULL);
    bar_show(t_oil_press.bar, isnan(d->oil_bar) ? NAN : d->oil_bar * 10.0f);
    lv_color_t pc = isnan(d->oil_bar) ? COLOR_ACCENT
                  : d->oil_bar < 0.5f ? COLOR_DANGER : (d->oil_bar < 1.0f ? COLOR_WARN : COLOR_GOOD);
    set_bar_color_if(t_oil_press.bar, pc);

    show(t_load.value, d->load_pct, 0, NULL);
    bar_show(t_load.bar, d->load_pct);
    set_bar_color_if(t_load.bar, !isnan(d->load_pct) && d->load_pct > 85 ? COLOR_WARN : COLOR_ACCENT);

    show(t_advance.value, d->advance_deg, 0, NULL);
    bar_show(t_advance.bar, d->advance_deg);

    show(t_o2.value, d->o2_mv, 0, NULL);
    bar_show(t_o2.bar, d->o2_mv);
}

static void update_trip(const telemetry_t *d, const trip_t *trip)
{
    show(lbl_trip_km, trip->km, 1, " km");

    uint32_t min = trip->drive_ms / 60000;
    if (min < 60) label_set(lbl_trip_time, "%u min", (unsigned)min);
    else          label_set(lbl_trip_time, "%uh%02u", (unsigned)(min / 60), (unsigned)(min % 60));

    float hours = trip->drive_ms / 3600000.0f;
    show(lbl_trip_avg, trip->drive_ms >= 60000 ? trip->km / hours : NAN, 0, " km/h");
    show(lbl_trip_vmax, trip->max_speed, 0, " km/h");
    show(lbl_trip_rpm, trip->max_rpm, 0, NULL);
    show(lbl_trip_boost, trip->max_boost_bar, 2, " bar");
    show(lbl_ambient, d->ambient_c, 0, DEG "C");

    if (d->dtc_count < 0) {
        label_set(lbl_dtc, "--");
        set_text_color_if(lbl_dtc, COLOR_TEXT);
    } else {
        label_set(lbl_dtc, "%d", d->dtc_count);
        set_text_color_if(lbl_dtc, d->dtc_count > 0 ? COLOR_DANGER : COLOR_GOOD);
    }
}

void ui_pages_update(const telemetry_t *d, bool live, const trip_t *trip)
{
    telemetry_t none;
    if (!live) {
        /* Sem dados recentes: tudo "--" (as estatísticas da viagem continuam) */
        none = *d;
        none.map_kpa = none.baro_kpa = none.turbo_kpa = none.intake_c = none.maf_gs = NAN;
        none.throttle_pct = none.pedal_pct = none.load_pct = none.ambient_c = NAN;
        none.o2_mv = none.oil_bar = none.advance_deg = NAN;
        none.coolant_c = none.oil_c = NAN;
        none.dtc_count = -1;
        d = &none;
    }
    update_turbo(d, trip);
    update_engine(d);
    update_trip(d, trip);
}
