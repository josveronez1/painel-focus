#include <stdio.h>
#include <math.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <esp_system.h>
#include <esp_log.h>
#include <esp_err.h>
#include <esp_check.h>

#include <lvgl.h>
#include <esp_lvgl_port.h>

#include "lcd.h"
#include "touch.h"
#include "bt_spp.h"
#include "telemetry.h"
#include "ui_settings.h"
#include <nvs_flash.h>

static const char *TAG = "painel";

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

#define SPEED_MAX       200
#define RPM_MAX         7000
#define RPM_REDLINE     6000

/* ---------- Widgets atualizados no loop ---------- */
static lv_obj_t *arc_speed;
static lv_obj_t *lbl_speed;
static lv_obj_t *lbl_gear;
static lv_obj_t *bar_rpm;
static lv_obj_t *lbl_rpm;
static lv_obj_t *bar_temp;
static lv_obj_t *lbl_temp;
static lv_obj_t *bar_oil;
static lv_obj_t *lbl_oil;
static lv_obj_t *lbl_settings_icon;
static lv_obj_t *lbl_title;
static lv_obj_t *lbl_batt;
static lv_obj_t *lbl_trip;

/* ---------- Imagem do carro ----------
 * img_focus.c: bitmap A8 (só transparência) de 120 x 52 px, gerado a partir do SVG
 * "Ford Focus RS" de Stuart O'Neil (Noun Project). Como é A8, a cor vem do recolor. */
LV_IMAGE_DECLARE(img_focus);

static void draw_car(lv_obj_t *parent, int32_t x, int32_t y)
{
    lv_obj_t *car = lv_image_create(parent);
    lv_image_set_src(car, &img_focus);
    lv_obj_set_pos(car, x, y);
    lv_obj_set_style_image_recolor(car, COLOR_TEXT, 0);
    lv_obj_set_style_image_recolor_opa(car, LV_OPA_COVER, 0);
}

/* ---------- Helpers de layout ---------- */
static lv_obj_t *make_panel(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, x, y);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_bg_color(p, COLOR_PANEL, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 8, 0);
    lv_obj_set_scrollable(p, false);
    lv_obj_set_clickable(p, false);
    return p;
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, txt);
    return l;
}

static lv_obj_t *make_bar(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                          int32_t min, int32_t max, lv_color_t color)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_bar_set_range(b, min, max);
    lv_obj_set_style_bg_color(b, COLOR_TRACK, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(b, h / 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, color, LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, h / 2, LV_PART_INDICATOR);
    return b;
}

/* Linha "NOME ........ valor" + barra embaixo, no painel da esquerda */
static void make_gauge_row(lv_obj_t *parent, int32_t y, const char *name,
                           lv_obj_t **value_lbl, lv_obj_t **bar,
                           int32_t min, int32_t max, lv_color_t color)
{
    lv_obj_t *n = make_label(parent, FONT_SMALL, COLOR_MUTED, name);
    lv_obj_set_pos(n, 8, y);

    *value_lbl = make_label(parent, FONT_SMALL, COLOR_TEXT, "--");
    lv_obj_align(*value_lbl, LV_ALIGN_TOP_RIGHT, -8, y);

    *bar = make_bar(parent, 8, y + 17, 110, 6, min, max, color);
}

static void on_settings_button(lv_event_t *e)
{
    ui_settings_open();
}

/* ---------- Montagem da tela (320 x 240, paisagem) ---------- */
static esp_err_t app_lvgl_main(void)
{
    lvgl_port_lock(0);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, COLOR_BG, 0);
    lv_obj_set_scrollable(scr, false);

    /* ===== Painel esquerdo: carro + indicadores secundários ===== */
    lv_obj_t *left = make_panel(scr, 4, 4, 126, 232);

    /* "FORD FOCUS", ou "DEMO" quando os dados são fictícios */
    lbl_title = make_label(left, FONT_SMALL, COLOR_MUTED, "FORD FOCUS");
    lv_obj_set_pos(lbl_title, 8, 7);

    draw_car(left, 3, 26);

    make_gauge_row(left, 86,  "TEMP",  &lbl_temp, &bar_temp, 40, 130, COLOR_GOOD);
    make_gauge_row(left, 124, "OLEO",  &lbl_oil,  &bar_oil,  40, 150, COLOR_ACCENT);

    lv_obj_t *n_batt = make_label(left, FONT_SMALL, COLOR_MUTED, LV_SYMBOL_BATTERY_FULL "  BAT");
    lv_obj_set_pos(n_batt, 8, 166);
    lbl_batt = make_label(left, FONT_SMALL, COLOR_TEXT, "--");
    lv_obj_align(lbl_batt, LV_ALIGN_TOP_RIGHT, -8, 166);

    lv_obj_t *n_trip = make_label(left, FONT_SMALL, COLOR_MUTED, LV_SYMBOL_GPS "  TRIP");
    lv_obj_set_pos(n_trip, 8, 192);
    lbl_trip = make_label(left, FONT_SMALL, COLOR_TEXT, "--");
    lv_obj_align(lbl_trip, LV_ALIGN_TOP_RIGHT, -8, 192);

    /* ===== Painel direito: velocímetro + conta-giros ===== */
    lv_obj_t *right = make_panel(scr, 134, 4, 182, 232);

    arc_speed = lv_arc_create(right);
    lv_obj_set_size(arc_speed, 150, 150);
    lv_obj_align(arc_speed, LV_ALIGN_TOP_MID, 0, 6);
    lv_arc_set_rotation(arc_speed, 135);
    lv_arc_set_bg_angles(arc_speed, 0, 270);
    lv_arc_set_range(arc_speed, 0, SPEED_MAX);
    lv_arc_set_value(arc_speed, 0);
    lv_obj_remove_style(arc_speed, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc_speed, false);
    lv_obj_set_style_arc_width(arc_speed, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_speed, COLOR_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_speed, 12, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc_speed, COLOR_ACCENT, LV_PART_INDICATOR);

    lbl_speed = make_label(arc_speed, FONT_BIG, COLOR_TEXT, "0");
    lv_obj_align(lbl_speed, LV_ALIGN_CENTER, 0, -8);

    lv_obj_t *unit = make_label(arc_speed, FONT_SMALL, COLOR_MUTED, "km/h");
    lv_obj_align(unit, LV_ALIGN_CENTER, 0, 24);

    /* Engrenagem no canto superior direito: abre as configurações (modo + Bluetooth).
     * A cor do ícone mostra o estado da conexão. */
    lv_obj_t *btn_cfg = lv_button_create(right);
    lv_obj_set_size(btn_cfg, 30, 26);
    lv_obj_align(btn_cfg, LV_ALIGN_TOP_RIGHT, -3, 3);
    lv_obj_set_style_bg_color(btn_cfg, COLOR_TRACK, 0);
    lv_obj_set_style_shadow_width(btn_cfg, 0, 0);
    lv_obj_set_ext_click_area(btn_cfg, 10);
    lv_obj_add_event_cb(btn_cfg, on_settings_button, LV_EVENT_CLICKED, NULL);
    lbl_settings_icon = make_label(btn_cfg, &lv_font_montserrat_14, COLOR_MUTED, LV_SYMBOL_SETTINGS);
    lv_obj_center(lbl_settings_icon);

    /* Marcha, na abertura inferior do arco */
    lbl_gear = make_label(right, FONT_MED, COLOR_WARN, "N");
    lv_obj_align(lbl_gear, LV_ALIGN_TOP_MID, 0, 128);

    /* Conta-giros */
    lv_obj_t *n_rpm = make_label(right, FONT_SMALL, COLOR_MUTED, "RPM");
    lv_obj_set_pos(n_rpm, 8, 164);
    lbl_rpm = make_label(right, FONT_MED, COLOR_TEXT, "0");
    lv_obj_align(lbl_rpm, LV_ALIGN_TOP_RIGHT, -8, 158);

    const int32_t bar_x = 8, bar_w = 166;
    bar_rpm = make_bar(right, bar_x, 184, bar_w, 14, 0, RPM_MAX, COLOR_GOOD);

    /* Faixa vermelha abaixo da barra, a partir da redline */
    int32_t red_x = bar_x + (bar_w * RPM_REDLINE) / RPM_MAX;
    lv_obj_t *redzone = lv_obj_create(right);
    lv_obj_remove_style_all(redzone);
    lv_obj_set_pos(redzone, red_x, 201);
    lv_obj_set_size(redzone, bar_x + bar_w - red_x, 3);
    lv_obj_set_style_bg_color(redzone, COLOR_DANGER, 0);
    lv_obj_set_style_bg_opa(redzone, LV_OPA_COVER, 0);

    /* Escala 0..7 (x1000) */
    for (int i = 0; i <= RPM_MAX / 1000; i++)
    {
        lv_obj_t *t = make_label(right, FONT_SMALL, i * 1000 >= RPM_REDLINE ? COLOR_DANGER : COLOR_MUTED, "");
        lv_label_set_text_fmt(t, "%d", i);
        lv_obj_update_layout(t);
        int32_t tx = bar_x + (bar_w * i * 1000) / RPM_MAX - lv_obj_get_width(t) / 2;
        lv_obj_set_pos(t, tx, 208);
    }

    ui_settings_create(scr);

    lvgl_port_unlock();

    return ESP_OK;
}

/* ---------- Atualização dos valores ---------- */

/* Sem dados novos por mais que isso, o painel mostra "--" */
#define DATA_TIMEOUT_MS   3000

static void set_bar_and_label(lv_obj_t *bar, lv_obj_t *lbl, float v, const char *fmt)
{
    if (isnan(v)) {
        lv_bar_set_value(bar, lv_bar_get_min_value(bar), LV_ANIM_OFF);
        lv_label_set_text(lbl, "--");
    } else {
        lv_bar_set_value(bar, (int32_t)lroundf(v), LV_ANIM_OFF);
        lv_label_set_text_fmt(lbl, fmt, (int)lroundf(v));
    }
}

static void dashboard_update(const telemetry_t *d, bool live, float trip_km)
{
    static lv_color_t last_rpm_color;
    static bool first = true;

    float speed = live ? d->speed_kmh : NAN;
    float rpm   = live ? d->rpm       : NAN;

    if (isnan(speed)) {
        lv_arc_set_value(arc_speed, 0);
        lv_label_set_text(lbl_speed, "--");
    } else {
        lv_arc_set_value(arc_speed, (int32_t)lroundf(speed));
        lv_label_set_text_fmt(lbl_speed, "%d", (int)lroundf(speed));
    }

    if (!live || d->gear < 0) lv_label_set_text(lbl_gear, "-");
    else if (d->gear == 0)    lv_label_set_text(lbl_gear, "N");
    else                      lv_label_set_text_fmt(lbl_gear, "%d", d->gear);

    if (isnan(rpm)) {
        lv_bar_set_value(bar_rpm, 0, LV_ANIM_OFF);
        lv_label_set_text(lbl_rpm, "--");
    } else {
        lv_bar_set_value(bar_rpm, (int32_t)lroundf(rpm), LV_ANIM_OFF);
        lv_label_set_text_fmt(lbl_rpm, "%d", (int)lroundf(rpm));
    }

    int32_t r = isnan(rpm) ? 0 : (int32_t)rpm;
    lv_color_t c = r >= RPM_REDLINE ? COLOR_DANGER : (r >= 4500 ? COLOR_WARN : COLOR_GOOD);
    if (first || !lv_color_eq(c, last_rpm_color))
    {
        lv_obj_set_style_bg_color(bar_rpm, c, LV_PART_INDICATOR);
        last_rpm_color = c;
        first = false;
    }

    set_bar_and_label(bar_temp, lbl_temp, live ? d->coolant_c : NAN, "%d" "\xC2\xB0" "C");   /* °C */
    set_bar_and_label(bar_oil,  lbl_oil,  live ? d->oil_c     : NAN, "%d" "\xC2\xB0" "C");

    if (!live || isnan(d->battery_v)) {
        lv_label_set_text(lbl_batt, "--");
    } else {
        int dv = (int)lroundf(d->battery_v * 10.0f);
        lv_label_set_text_fmt(lbl_batt, "%d.%d V", dv / 10, dv % 10);
    }

    int hm = (int)(trip_km * 10.0f);
    lv_label_set_text_fmt(lbl_trip, "%d.%d km", hm / 10, hm % 10);
}

/* Cor da engrenagem: cinza = desconectado (ou demo), azul = procurando/conectando,
 * laranja = conectado sem dados, verde = recebendo dados */
static void update_status(data_mode_t mode, bt_spp_state_t state, bool live)
{
    static data_mode_t shown = DATA_MODE_COUNT;
    if (mode != shown) {
        shown = mode;
        bool demo = mode == DATA_MODE_DEMO;
        lv_label_set_text(lbl_title, demo ? "DEMO" : "FORD FOCUS");
        lv_obj_set_style_text_color(lbl_title, demo ? COLOR_WARN : COLOR_MUTED, 0);
    }

    lv_color_t c = COLOR_MUTED;
    if (mode != DATA_MODE_DEMO) {
        if (state == BT_SPP_SCANNING || state == BT_SPP_CONNECTING) c = COLOR_ACCENT;
        else if (state == BT_SPP_CONNECTED) c = live ? COLOR_GOOD : COLOR_WARN;
    }
    lv_obj_set_style_text_color(lbl_settings_icon, c, 0);
}

void app_main(void)
{
    esp_lcd_panel_io_handle_t lcd_io;
    esp_lcd_panel_handle_t lcd_panel;
    esp_lcd_touch_handle_t tp;
    lvgl_port_touch_cfg_t touch_cfg = {0};
    lv_display_t *lvgl_display = NULL;

    ESP_ERROR_CHECK(lcd_display_brightness_init());

    ESP_ERROR_CHECK(app_lcd_init(&lcd_io, &lcd_panel));
    lvgl_display = app_lvgl_init(lcd_io, lcd_panel);
    if (lvgl_display == NULL)
    {
        ESP_LOGI(TAG, "fatal error in app_lvgl_init");
        esp_restart();
    }

    ESP_ERROR_CHECK(touch_init(&tp));
    touch_cfg.disp = lvgl_display;
    touch_cfg.handle = tp;
    lvgl_port_add_touch(&touch_cfg);

    ESP_ERROR_CHECK(lcd_display_brightness_set(75));
    ESP_ERROR_CHECK(lcd_display_rotate(lvgl_display, LV_DISPLAY_ROTATION_90));

    /* NVS: guarda o modo escolhido e os dados de pareamento do Bluetooth */
    esp_err_t nvs_ret = nvs_flash_init();
    if (nvs_ret == ESP_ERR_NVS_NO_FREE_PAGES || nvs_ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_ret);

    ESP_ERROR_CHECK(telemetry_init());
    ESP_ERROR_CHECK(bt_spp_init(telemetry_feed));
    ESP_LOGI(TAG, "heap livre depois do Bluetooth: %u bytes", (unsigned)esp_get_free_heap_size());

    ESP_ERROR_CHECK(app_lvgl_main());

    float trip_km = 0;
    uint32_t last_ms = telemetry_now_ms();
    data_mode_t last_mode = telemetry_get_mode();

    while (1)
    {
        telemetry_t d;
        bt_spp_status_t st;
        telemetry_get(&d);
        bt_spp_get_status(&st);

        data_mode_t mode = telemetry_get_mode();
        if (mode != last_mode) {   /* trocou a fonte dos dados: zera o hodômetro parcial */
            trip_km = 0;
            last_mode = mode;
        }

        uint32_t now = telemetry_now_ms();
        bool live = d.updated_ms != 0 && (now - d.updated_ms) < DATA_TIMEOUT_MS;

        /* Hodômetro parcial: integra a velocidade recebida */
        if (live && !isnan(d.speed_kmh)) trip_km += d.speed_kmh * (now - last_ms) / 3600000.0f;
        last_ms = now;

        if (lvgl_port_lock(0))
        {
            dashboard_update(&d, live, trip_km);
            update_status(mode, st.state, live);
            lvgl_port_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
