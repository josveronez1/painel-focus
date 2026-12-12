#include <stdio.h>
#include <string.h>

#include "ui_settings.h"
#include "bt_spp.h"
#include "telemetry.h"

#if LV_FONT_MONTSERRAT_12
#define FONT_SMALL (&lv_font_montserrat_12)
#else
#define FONT_SMALL (&lv_font_montserrat_14)
#endif

#define COLOR_BG      lv_color_hex(0x000000)
#define COLOR_PANEL   lv_color_hex(0x12161c)
#define COLOR_TEXT    lv_color_hex(0xe6e9ef)
#define COLOR_MUTED   lv_color_hex(0x7d8590)
#define COLOR_ACCENT  lv_color_hex(0x00b4ff)
#define COLOR_GOOD    lv_color_hex(0x2ecc71)
#define COLOR_DANGER  lv_color_hex(0xe74c3c)

static lv_obj_t *s_dashboard;
static lv_obj_t *s_screen;
static lv_obj_t *s_lbl_status;
static lv_obj_t *s_btn_scan;
static lv_obj_t *s_btn_disconnect;
static lv_obj_t *s_list;
static lv_obj_t *s_lbl_debug;
static lv_obj_t *s_btn_mode[DATA_MODE_COUNT];
static data_mode_t s_shown_mode = DATA_MODE_COUNT;

static const char *const MODE_NAMES[DATA_MODE_COUNT] = { "Demo", "Placa", "ELM327" };
static uint32_t  s_list_version = UINT32_MAX;

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_color_t color,
                             lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_style_bg_color(b, color, 0);
    lv_obj_set_style_radius(b, 6, 0);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

static void set_enabled(lv_obj_t *obj, bool en)
{
    if (en) lv_obj_remove_state(obj, LV_STATE_DISABLED);
    else    lv_obj_add_state(obj, LV_STATE_DISABLED);
}

/* ---------- eventos ---------- */

static void on_back(lv_event_t *e)
{
    lv_screen_load(s_dashboard);
}

static void on_scan(lv_event_t *e)
{
    bt_spp_start_scan();
}

static void on_disconnect(lv_event_t *e)
{
    bt_spp_disconnect();
}

static void on_mode(lv_event_t *e)
{
    data_mode_t m = (data_mode_t)(intptr_t)lv_event_get_user_data(e);
    if (m == telemetry_get_mode()) return;

    /* Cada modo usa o Bluetooth de um jeito: troca de modo encerra a conexão atual */
    bt_spp_status_t st;
    bt_spp_get_status(&st);
    if (st.state == BT_SPP_CONNECTED || st.state == BT_SPP_CONNECTING) bt_spp_disconnect();

    telemetry_set_mode(m);
}

static void on_device(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    telemetry_reset();
    bt_spp_connect(idx);
}

/* ---------- atualização periódica ---------- */

static void rebuild_list(void)
{
    static bt_spp_device_t devs[BT_SPP_MAX_DEVICES];
    size_t n = bt_spp_get_devices(devs, BT_SPP_MAX_DEVICES);

    lv_obj_clean(s_list);
    if (n == 0) {
        lv_obj_t *l = lv_label_create(s_list);
        lv_label_set_text(l, "Nenhum dispositivo. Toque em Procurar.");
        lv_obj_set_style_text_color(l, COLOR_MUTED, 0);
        lv_obj_set_style_pad_all(l, 8, 0);
        return;
    }

    for (size_t i = 0; i < n; i++) {
        char text[64];
        char addr[18];
        bt_spp_addr_to_str(devs[i].addr, addr, sizeof(addr));
        const char *name = devs[i].name[0] ? devs[i].name : addr;
        if (devs[i].rssi) snprintf(text, sizeof(text), "%s  (%d dBm)", name, devs[i].rssi);
        else              snprintf(text, sizeof(text), "%s", name);

        lv_obj_t *b = lv_button_create(s_list);
        lv_obj_set_size(b, LV_PCT(100), 36);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x1e252e), 0);
        lv_obj_set_style_radius(b, 4, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_add_event_cb(b, on_device, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text_fmt(l, LV_SYMBOL_BLUETOOTH "  %s", text);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(l, LV_PCT(100));
        lv_obj_set_style_text_color(l, COLOR_TEXT, 0);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    }
}

static void show_mode(data_mode_t mode)
{
    for (int i = 0; i < DATA_MODE_COUNT; i++) {
        lv_obj_set_style_bg_color(s_btn_mode[i], i == (int)mode ? COLOR_ACCENT : COLOR_PANEL, 0);
    }
    bool demo = mode == DATA_MODE_DEMO;
    lv_obj_set_hidden(s_btn_scan, demo);
    lv_obj_set_hidden(s_btn_disconnect, demo);
    lv_obj_set_hidden(s_list, demo);
    lv_obj_set_hidden(s_lbl_debug, demo);
}

static void refresh_timer(lv_timer_t *t)
{
    data_mode_t mode = telemetry_get_mode();
    if (mode != s_shown_mode) {
        s_shown_mode = mode;
        show_mode(mode);
    }
    if (mode == DATA_MODE_DEMO) {
        lv_label_set_text(s_lbl_status, "Demonstracao: dados ficticios, sem Bluetooth.");
        lv_obj_set_style_text_color(s_lbl_status, COLOR_MUTED, 0);
        return;
    }

    bt_spp_status_t st;
    bt_spp_get_status(&st);

    char msg[192];
    if (st.state == BT_SPP_CONNECTED) {
        snprintf(msg, sizeof(msg), LV_SYMBOL_OK " Conectado a %s", st.peer_name);
        lv_obj_set_style_text_color(s_lbl_status, COLOR_GOOD, 0);
    } else if (st.state == BT_SPP_CONNECTING) {
        snprintf(msg, sizeof(msg), "%s (%s)", st.message, st.peer_name);
        lv_obj_set_style_text_color(s_lbl_status, COLOR_ACCENT, 0);
    } else {
        snprintf(msg, sizeof(msg), "%s", st.message);
        lv_obj_set_style_text_color(s_lbl_status, COLOR_TEXT, 0);
    }
    lv_label_set_text(s_lbl_status, msg);

    set_enabled(s_btn_scan, st.state == BT_SPP_IDLE);
    set_enabled(s_btn_disconnect, st.state == BT_SPP_CONNECTED);
    set_enabled(s_list, st.state == BT_SPP_IDLE || st.state == BT_SPP_SCANNING);

    if (st.devices_version != s_list_version) {
        s_list_version = st.devices_version;
        rebuild_list();
    }

    telemetry_t tl;
    telemetry_get(&tl);
    if (st.state == BT_SPP_CONNECTED && mode == DATA_MODE_ELM327) {
        snprintf(msg, sizeof(msg), "%s | %lu leituras, %lu sem resposta\n%s",
                 tl.status, (unsigned long)tl.lines_ok, (unsigned long)tl.lines_bad,
                 tl.last_line[0] ? tl.last_line : "(nada ainda)");
    } else if (st.state == BT_SPP_CONNECTED) {
        snprintf(msg, sizeof(msg), "RX %lu B | linhas %lu ok, %lu ignoradas\n%s",
                 (unsigned long)st.rx_bytes, (unsigned long)tl.lines_ok,
                 (unsigned long)tl.lines_bad, tl.last_line[0] ? tl.last_line : "(nada ainda)");
    } else {
        snprintf(msg, sizeof(msg), "Conecte para ver os dados recebidos.");
    }
    lv_label_set_text(s_lbl_debug, msg);
}

/* ---------- montagem ---------- */

void ui_settings_create(lv_obj_t *dashboard_screen)
{
    s_dashboard = dashboard_screen;

    s_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen, COLOR_BG, 0);
    lv_obj_set_scrollable(s_screen, false);

    /* Cabeçalho */
    lv_obj_t *back = make_button(s_screen, LV_SYMBOL_LEFT " Painel", COLOR_PANEL, on_back);
    lv_obj_set_size(back, 96, 32);
    lv_obj_set_pos(back, 4, 4);

    lv_obj_t *title = lv_label_create(s_screen);
    lv_label_set_text(title, LV_SYMBOL_SETTINGS " Configuracoes");
    lv_obj_set_style_text_color(title, COLOR_TEXT, 0);
    lv_obj_align(title, LV_ALIGN_TOP_RIGHT, -8, 12);

    /* Fonte dos dados */
    lv_obj_t *lbl_mode = lv_label_create(s_screen);
    lv_label_set_text(lbl_mode, "Dados:");
    lv_obj_set_style_text_color(lbl_mode, COLOR_MUTED, 0);
    lv_obj_set_pos(lbl_mode, 6, 48);

    for (int i = 0; i < DATA_MODE_COUNT; i++) {
        s_btn_mode[i] = make_button(s_screen, MODE_NAMES[i], COLOR_PANEL, NULL);
        lv_obj_add_event_cb(s_btn_mode[i], on_mode, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_set_size(s_btn_mode[i], 82, 30);
        lv_obj_set_pos(s_btn_mode[i], 62 + i * 86, 40);
        lv_obj_set_style_shadow_width(s_btn_mode[i], 0, 0);
    }

    /* Status da conexão */
    s_lbl_status = lv_label_create(s_screen);
    lv_obj_set_width(s_lbl_status, 312);
    lv_label_set_long_mode(s_lbl_status, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(s_lbl_status, 4, 76);
    lv_label_set_text(s_lbl_status, "");

    /* Botões do Bluetooth */
    s_btn_scan = make_button(s_screen, LV_SYMBOL_REFRESH " Procurar", COLOR_ACCENT, on_scan);
    lv_obj_set_size(s_btn_scan, 154, 32);
    lv_obj_set_pos(s_btn_scan, 4, 96);

    s_btn_disconnect = make_button(s_screen, LV_SYMBOL_CLOSE " Desconectar", COLOR_DANGER, on_disconnect);
    lv_obj_set_size(s_btn_disconnect, 154, 32);
    lv_obj_set_pos(s_btn_disconnect, 162, 96);

    /* Lista de dispositivos */
    s_list = lv_obj_create(s_screen);
    lv_obj_set_size(s_list, 312, 70);
    lv_obj_set_pos(s_list, 4, 132);
    lv_obj_set_style_bg_color(s_list, COLOR_PANEL, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_style_radius(s_list, 6, 0);
    lv_obj_set_style_pad_all(s_list, 4, 0);
    lv_obj_set_style_pad_row(s_list, 4, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);

    /* Depuração: o que está chegando */
    s_lbl_debug = lv_label_create(s_screen);
    lv_obj_set_style_text_font(s_lbl_debug, FONT_SMALL, 0);
    lv_obj_set_style_text_color(s_lbl_debug, COLOR_MUTED, 0);
    lv_obj_set_width(s_lbl_debug, 312);
    lv_label_set_long_mode(s_lbl_debug, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_height(s_lbl_debug, 34);
    lv_obj_set_pos(s_lbl_debug, 4, 204);

    lv_timer_create(refresh_timer, 250, NULL);
    refresh_timer(NULL);
}

void ui_settings_open(void)
{
    lv_screen_load(s_screen);
}
