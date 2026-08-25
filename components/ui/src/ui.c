#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "app_settings.h"
#include "aircraft_store.h"
#include "util_geo.h"
#include "board.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "lvgl.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static lv_obj_t *s_root;
static lv_obj_t *s_content[UI_SCREEN_SETUP + 1];
static lv_obj_t *s_toast;
static lv_obj_t *s_emergency;
#define UI_NAV_COUNT 4
static lv_obj_t *s_nav_btn[UI_NAV_COUNT];
static ui_screen_t s_nav_screen[UI_NAV_COUNT];
static lv_timer_t *s_tick_timer;
static ui_screen_t s_active = UI_SCREEN_RADAR;
// shared, refilled before each read; only touched from the LVGL task
static aircraft_t *s_snapshot;

size_t ui_snapshot_aircraft(aircraft_t **out)
{
    if (out) *out = s_snapshot;
    if (!s_snapshot) return 0;
    return aircraft_store_snapshot(s_snapshot, AIRCRAFT_STORE_CAP);
}

const char *ui_range_label(int preset, bool imperial)
{
    static char label[20];
    int km = settings_range_km(preset);
    if (imperial) snprintf(label, sizeof(label), "%.0f mi", util_km_to_mi(km));
    else snprintf(label, sizeof(label), "%d km", km);
    return label;
}

lv_obj_t *ui_card(lv_obj_t *parent, int32_t w, int32_t h)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, pal->panel, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(o, pal->grid, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_radius(o, 8, 0);
    lv_obj_set_style_pad_all(o, 10, 0);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(o, 6, 0);
    return o;
}

lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t *ui_button(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, void *user_data)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_style_bg_color(b, pal->panel, 0);
    lv_obj_set_style_border_color(b, pal->accent, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_radius(b, 6, 0);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(l, pal->text, 0);
    lv_obj_center(l);
    return b;
}

static void on_nav(lv_event_t *e)
{
    ui_screen_t screen = (ui_screen_t)(intptr_t)lv_event_get_user_data(e);
    ui_show_screen(screen);
}

static void make_nav(void)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *nav = lv_obj_create(s_root);
    lv_obj_set_size(nav, UI_WIDTH, UI_NAV_H);
    lv_obj_set_pos(nav, 0, UI_CONTENT_H);
    lv_obj_set_style_bg_color(nav, pal->panel, 0);
    lv_obj_set_style_border_width(nav, 0, 0);
    lv_obj_set_style_pad_all(nav, 2, 0);
    lv_obj_set_style_pad_column(nav, 3, 0);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_ROW);

    struct { const char *text; ui_screen_t screen; } items[UI_NAV_COUNT] = {
        {"RADAR", UI_SCREEN_RADAR}, {"LIST", UI_SCREEN_LIST},
        {"SETTINGS", UI_SCREEN_SETTINGS}, {"DIAG", UI_SCREEN_DIAGNOSTICS},
    };
    for (size_t i = 0; i < UI_NAV_COUNT; i++) {
        lv_obj_t *b = ui_button(nav, items[i].text, on_nav, (void *)(intptr_t)items[i].screen);
        lv_obj_set_height(b, lv_pct(100));
        lv_obj_set_flex_grow(b, 1);
        s_nav_btn[i] = b;
        s_nav_screen[i] = items[i].screen;
    }
}

// keep LIST lit while DETAIL is open
static void update_nav_highlight(ui_screen_t screen)
{
    const ui_palette_t *pal = ui_get_palette();
    ui_screen_t marked = (screen == UI_SCREEN_DETAIL) ? UI_SCREEN_LIST : screen;
    for (size_t i = 0; i < UI_NAV_COUNT; i++) {
        lv_obj_t *b = s_nav_btn[i];
        if (!b) continue;
        bool on = (s_nav_screen[i] == marked);
        lv_obj_set_style_bg_color(b, on ? pal->accent : pal->panel, 0);
        lv_obj_t *l = lv_obj_get_child(b, 0);
        if (l) lv_obj_set_style_text_color(l, on ? pal->bg : pal->text, 0);
    }
}

static void update_emergency(void)
{
    aircraft_t *list;
    size_t n = ui_snapshot_aircraft(&list);
    if (!list) return;
    bool active = false;
    const aircraft_t *hit = NULL;
    for (size_t i = 0; i < n; i++) {
        if (list[i].emergency != AC_EMER_NONE) {
            active = true;
            hit = &list[i];
            break;
        }
    }
    if (active && hit) {
        char text[64];
        snprintf(text, sizeof(text), "ALERT %s  SQ %04d",
                 hit->callsign[0] ? hit->callsign : hit->hex, (int)hit->squawk);
        lv_label_set_text(s_emergency, text);
        lv_obj_remove_flag(s_emergency, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_emergency, LV_OBJ_FLAG_HIDDEN);
    }
}

static void tick_cb(lv_timer_t *timer)
{
    (void)timer;
    ui_tick();
}

esp_err_t ui_init(void)
{
    settings_t settings; settings_get(&settings);
    if (!s_snapshot) {
        s_snapshot = heap_caps_calloc(
            AIRCRAFT_STORE_CAP, sizeof(*s_snapshot), MALLOC_CAP_SPIRAM);
        if (!s_snapshot) s_snapshot = calloc(AIRCRAFT_STORE_CAP, sizeof(*s_snapshot));
        if (!s_snapshot) return ESP_ERR_NO_MEM;
    }
    s_root = lv_screen_active();
    lv_obj_clean(s_root);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    ui_apply_theme(settings.theme);

    for (int i = 0; i <= UI_SCREEN_SETUP; i++) {
        s_content[i] = lv_obj_create(s_root);
        lv_obj_set_size(s_content[i], UI_WIDTH, UI_CONTENT_H);
        lv_obj_set_pos(s_content[i], 0, 0);
        lv_obj_set_style_bg_color(s_content[i], ui_get_palette()->bg, 0);
        lv_obj_set_style_bg_opa(s_content[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_content[i], 0, 0);
        lv_obj_set_style_pad_all(s_content[i], 0, 0);
        lv_obj_remove_flag(s_content[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_content[i], LV_OBJ_FLAG_HIDDEN);
    }

    ui_radar_create(s_content[UI_SCREEN_RADAR]);
    ui_list_create(s_content[UI_SCREEN_LIST]);
    ui_detail_create(s_content[UI_SCREEN_DETAIL]);
    ui_settings_create(s_content[UI_SCREEN_SETTINGS]);
    ui_diag_create(s_content[UI_SCREEN_DIAGNOSTICS]);
    ui_setup_create(s_content[UI_SCREEN_SETUP]);
    make_nav();

    s_emergency = lv_label_create(s_root);
    lv_obj_set_style_bg_color(s_emergency, ui_get_palette()->emergency, 0);
    lv_obj_set_style_bg_opa(s_emergency, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(s_emergency, lv_color_white(), 0);
    lv_obj_set_style_text_font(s_emergency, UI_FONT_SMALL, 0);
    lv_obj_set_style_pad_all(s_emergency, 4, 0);
    lv_obj_align(s_emergency, LV_ALIGN_TOP_MID, 0, 2);
    lv_obj_add_flag(s_emergency, LV_OBJ_FLAG_HIDDEN);

    s_toast = lv_label_create(s_root);
    lv_obj_set_style_bg_color(s_toast, ui_get_palette()->accent, 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_90, 0);
    lv_obj_set_style_text_color(s_toast, ui_get_palette()->bg, 0);
    lv_obj_set_style_text_font(s_toast, UI_FONT_SMALL, 0);
    lv_obj_set_style_pad_all(s_toast, 6, 0);
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -UI_NAV_H - 5);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);

    if (s_tick_timer) lv_timer_delete(s_tick_timer);
    s_tick_timer = lv_timer_create(tick_cb, 250, NULL);
    ui_show_screen(s_active);
    // full-screen invalidate: GRAM may hold old pixels
    lv_obj_invalidate(s_root);
    return ESP_OK;
}

void ui_show_screen(ui_screen_t screen)
{
    if (screen < UI_SCREEN_RADAR || screen > UI_SCREEN_SETUP) return;
    for (int i = 0; i <= UI_SCREEN_SETUP; i++) lv_obj_add_flag(s_content[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_content[screen], LV_OBJ_FLAG_HIDDEN);
    s_active = screen;
    update_nav_highlight(screen);
    if (screen == UI_SCREEN_RADAR) ui_radar_refresh();
    else if (screen == UI_SCREEN_LIST) ui_list_refresh();
    else if (screen == UI_SCREEN_DIAGNOSTICS) ui_diag_refresh();
}

void ui_show_detail(const char *hex)
{
    ui_detail_show(hex);
    ui_show_screen(UI_SCREEN_DETAIL);
}

void ui_refresh_data(void)
{
    if (s_active == UI_SCREEN_RADAR) ui_radar_refresh();
    if (s_active == UI_SCREEN_LIST) ui_list_refresh();
    if (s_active == UI_SCREEN_DETAIL) ui_detail_refresh();
    if (s_active == UI_SCREEN_DIAGNOSTICS) ui_diag_refresh();
    update_emergency();
}

static bool s_screen_asleep = false;

static void check_screen_sleep(void)
{
    settings_t s; settings_get(&s);
    if (s.sleep_timeout_s == 0) {
        if (s_screen_asleep) { board_backlight_on(); s_screen_asleep = false; }
        return;
    }
    uint32_t idle_ms = lv_display_get_inactive_time(NULL);
    bool should_sleep = idle_ms >= s.sleep_timeout_s * 1000U;
    if (should_sleep && !s_screen_asleep) {
        board_backlight_set(0);
        s_screen_asleep = true;
    } else if (!should_sleep && s_screen_asleep) {
        board_backlight_on();
        s_screen_asleep = false;
    }
}

void ui_tick(void)
{
    static uint32_t tick_count;
    check_screen_sleep();
    if (s_active == UI_SCREEN_RADAR) ui_radar_refresh();
    if ((++tick_count & 3U) == 0U) {
        if (s_active == UI_SCREEN_DIAGNOSTICS) ui_diag_refresh();
        update_emergency();
    }
}

void ui_set_status(const char *msg)
{
    if (msg && msg[0]) ui_notify(msg);
}

static void hide_toast(lv_timer_t *timer)
{
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    lv_timer_delete(timer);
}

void ui_notify(const char *msg)
{
    if (!s_toast || !msg) return;
    lv_label_set_text(s_toast, msg);
    lv_obj_remove_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_toast);
    lv_timer_create(hide_toast, 2500, NULL);
}

static void rebuild_theme_async(void *arg)
{
    (void)arg;
    (void)ui_init();
}

void ui_reload_theme(void)
{
    lv_async_call(rebuild_theme_async, NULL);
}
