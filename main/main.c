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
static lv_obj_t *bar_fuel;
static lv_obj_t *lbl_fuel;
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
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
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

/* ---------- Montagem da tela (320 x 240, paisagem) ---------- */
static esp_err_t app_lvgl_main(void)
{
    lvgl_port_lock(0);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, COLOR_BG, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ===== Painel esquerdo: carro + indicadores secundários ===== */
    lv_obj_t *left = make_panel(scr, 4, 4, 126, 232);

    lv_obj_t *title = make_label(left, FONT_SMALL, COLOR_MUTED, "FORD FOCUS");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 6);

    draw_car(left, 3, 26);

    make_gauge_row(left, 86,  "TEMP",  &lbl_temp, &bar_temp, 40, 130, COLOR_GOOD);
    make_gauge_row(left, 124, "COMB.", &lbl_fuel, &bar_fuel, 0, 100, COLOR_ACCENT);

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
    lv_obj_remove_flag(arc_speed, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc_speed, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc_speed, COLOR_TRACK, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_speed, 12, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc_speed, COLOR_ACCENT, LV_PART_INDICATOR);

    lbl_speed = make_label(arc_speed, FONT_BIG, COLOR_TEXT, "0");
    lv_obj_align(lbl_speed, LV_ALIGN_CENTER, 0, -8);

    lv_obj_t *unit = make_label(arc_speed, FONT_SMALL, COLOR_MUTED, "km/h");
    lv_obj_align(unit, LV_ALIGN_CENTER, 0, 24);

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

    lvgl_port_unlock();

    return ESP_OK;
}

/* ---------- Atualização dos valores ---------- */
static void dashboard_update(int speed, int rpm, int gear, int temp_c, int fuel_pct,
                             int batt_dv, int trip_hm)
{
    static lv_color_t last_rpm_color;
    static bool first = true;

    lv_arc_set_value(arc_speed, speed);
    lv_label_set_text_fmt(lbl_speed, "%d", speed);

    if (gear <= 0) lv_label_set_text(lbl_gear, "N");
    else           lv_label_set_text_fmt(lbl_gear, "%d", gear);

    lv_bar_set_value(bar_rpm, rpm, LV_ANIM_OFF);
    lv_label_set_text_fmt(lbl_rpm, "%d", rpm);

    lv_color_t c = rpm >= RPM_REDLINE ? COLOR_DANGER : (rpm >= 4500 ? COLOR_WARN : COLOR_GOOD);
    if (first || !lv_color_eq(c, last_rpm_color))
    {
        lv_obj_set_style_bg_color(bar_rpm, c, LV_PART_INDICATOR);
        last_rpm_color = c;
        first = false;
    }

    lv_bar_set_value(bar_temp, temp_c, LV_ANIM_OFF);
    lv_label_set_text_fmt(lbl_temp, "%d" "\xC2\xB0" "C", temp_c);   /* °C */

    lv_bar_set_value(bar_fuel, fuel_pct, LV_ANIM_OFF);
    lv_label_set_text_fmt(lbl_fuel, "%d%%", fuel_pct);
    lv_obj_set_style_bg_color(bar_fuel, fuel_pct <= 15 ? COLOR_DANGER : COLOR_ACCENT, LV_PART_INDICATOR);

    lv_label_set_text_fmt(lbl_batt, "%d.%d V", batt_dv / 10, batt_dv % 10);
    lv_label_set_text_fmt(lbl_trip, "%d.%d km", trip_hm / 10, trip_hm % 10);
}

/* Relação aproximada rpm / (km/h) por marcha, só para a simulação */
static const float gear_ratio[] = { 0, 125.0f, 67.0f, 43.0f, 31.0f, 25.0f };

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
    ESP_ERROR_CHECK(app_lvgl_main());

    /* ---- Dados simulados: troque por leituras reais (OBD-II/CAN, sensores) ---- */
    float t = 0;
    float trip_km = 0;
    float fuel = 68.0f;

    while (1)
    {
        t += 0.1f;

        int speed = (int)(65.0f - 60.0f * cosf(t * 0.15f));   /* 5..125 km/h */

        /* Maior marcha que mantém o motor acima de ~1500 rpm */
        int gear = 1;
        for (int g = 5; g >= 1; g--)
        {
            if (speed * gear_ratio[g] >= 1500.0f) { gear = g; break; }
        }
        int rpm = (int)(speed * gear_ratio[gear]);
        if (rpm < 800) rpm = 800;
        if (rpm > RPM_MAX) rpm = RPM_MAX;

        int temp = 70 + (int)(t * 0.5f);
        if (temp > 92) temp = 92;

        trip_km += speed / 3600.0f * 0.1f;   /* 100 ms por iteração */
        fuel -= 0.002f;
        if (fuel < 5) fuel = 68.0f;

        int batt_dv = (rpm > 1000) ? 141 : 126;

        if (lvgl_port_lock(0))
        {
            dashboard_update(speed, rpm, gear, temp, (int)fuel, batt_dv, (int)(trip_km * 10));
            lvgl_port_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
