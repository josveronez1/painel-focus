#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "ui_common.h"

lv_obj_t *make_panel(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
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

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, txt);
    return l;
}

lv_obj_t *make_bar(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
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

void label_set(lv_obj_t *lbl, const char *fmt, ...)
{
    char buf[32];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (strcmp(lv_label_get_text(lbl), buf) != 0) lv_label_set_text(lbl, buf);
}

void fmt_fixed(char *buf, size_t size, float v, int decimals)
{
    if (isnan(v)) {
        snprintf(buf, size, "--");
        return;
    }
    if (decimals <= 0) {
        snprintf(buf, size, "%ld", lroundf(v));
        return;
    }
    int scale = decimals == 1 ? 10 : 100;
    long n = lroundf(v * scale);
    const char *sign = n < 0 ? "-" : "";
    if (n < 0) n = -n;
    int frac = (int)(n % scale);
    int whole = (int)((n / scale) % 100000);
    if (decimals == 1) snprintf(buf, size, "%s%d.%d", sign, whole, frac);
    else               snprintf(buf, size, "%s%d.%02d", sign, whole, frac);
}

void set_text_color_if(lv_obj_t *obj, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_text_color(obj, LV_PART_MAIN), c)) {
        lv_obj_set_style_text_color(obj, c, 0);
    }
}

void set_bar_color_if(lv_obj_t *bar, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR), c)) {
        lv_obj_set_style_bg_color(bar, c, LV_PART_INDICATOR);
    }
}

void set_arc_color_if(lv_obj_t *arc, lv_color_t c)
{
    if (!lv_color_eq(lv_obj_get_style_arc_color(arc, LV_PART_INDICATOR), c)) {
        lv_obj_set_style_arc_color(arc, c, LV_PART_INDICATOR);
    }
}
