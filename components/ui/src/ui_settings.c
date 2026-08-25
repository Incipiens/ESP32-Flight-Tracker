#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "app_settings.h"
#include "aircraft_store.h"
#include "net_wifi.h"
#include "lvgl.h"

static lv_obj_t *s_box = NULL;
static lv_obj_t *s_units = NULL, *s_theme = NULL, *s_range = NULL, *s_refresh = NULL, *s_sleep = NULL;

static void refresh_labels(void);

static lv_obj_t *row(lv_obj_t *p, const char *name)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(r, 0, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_all(r, 2, 0);
    lv_obj_t *l = ui_label(r, UI_FONT_SMALL, pal->text);
    lv_label_set_text(l, name);
    return r;
}
static lv_obj_t *tbtn(lv_obj_t *r, lv_event_cb_t cb)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *b = lv_button_create(r);
    lv_obj_set_style_bg_color(b, pal->panel, 0);
    lv_obj_set_style_border_color(b, pal->accent, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_width(b, 100);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(l, pal->text, 0);
    return l;
}

static lv_obj_t *tsw(lv_obj_t *r, bool on, lv_event_cb_t cb)
{
    const ui_palette_t *pal = ui_get_palette();
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 46, 24);
    lv_obj_set_style_bg_color(sw, pal->panel, 0);
    lv_obj_set_style_border_color(sw, pal->accent, 0);
    lv_obj_set_style_border_width(sw, 1, 0);
    lv_obj_set_style_bg_color(sw, pal->accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, pal->text, LV_PART_KNOB);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return sw;
}

static bool switch_on(lv_event_t *e)
{
    return lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
}

static void on_units(lv_event_t *e)
{
    (void)e;
    settings_t s; settings_get(&s);
    settings_set_units(!s.units_imperial);
    refresh_labels();
}
static void on_theme(lv_event_t *e)
{
    (void)e;
    settings_t s; settings_get(&s);
    settings_set_theme(!s.theme);
    ui_reload_theme();
}
static void on_range(lv_event_t *e)
{
    (void)e;
    settings_t s; settings_get(&s);
    settings_set_range((s.range_preset + 1) % SETTINGS_RANGE_COUNT);
    refresh_labels();
}
static void on_runways(lv_event_t *e)
{
    settings_set_toggle_runways(switch_on(e));
}
static void on_ground(lv_event_t *e)
{
    settings_set_toggle_ground(switch_on(e));
}
static void on_trails(lv_event_t *e)
{
    settings_set_toggle_trails(switch_on(e));
}
static void on_refresh(lv_event_t *e)
{
    (void)e;
    settings_t s; settings_get(&s);
    uint32_t v = s.refresh_ms;
    if (v < 10000) v = 10000;
    else if (v < 15000) v = 15000;
    else if (v < 30000) v = 30000;
    else v = 5000;
    settings_set_refresh(v);
    refresh_labels();
}
static void on_sleep(lv_event_t *e)
{
    (void)e;
    settings_t s; settings_get(&s);
    uint32_t v = s.sleep_timeout_s;
    if (v == 0) v = 30;
    else if (v < 120) v = 120;
    else if (v < 300) v = 300;
    else if (v < 600) v = 600;
    else v = 0;
    settings_set_sleep_timeout(v);
    refresh_labels();
}
static void on_reconfig(lv_event_t *e)
{
    (void)e;
    (void)net_wifi_start_ap("FlightTracker-Setup");
    ui_show_screen(UI_SCREEN_SETUP);
}
static void on_screenshot(lv_event_t *e)
{
    (void)e;
    ui_notify(ui_radar_screenshot() ? "Screenshot saved to SD" : "No SD card / save failed");
}

static void refresh_labels(void)
{
    settings_t s; settings_get(&s);
    if (s_units) lv_label_set_text(s_units, s.units_imperial ? "mi / ft" : "km / m");
    if (s_theme) lv_label_set_text(s_theme, s.theme ? "light" : "ATC dark");
    if (s_range) lv_label_set_text(s_range, ui_range_label(s.range_preset, s.units_imperial));
    char b[16];
    snprintf(b, sizeof(b), "%us", (unsigned)(s.refresh_ms / 1000));
    if (s_refresh) lv_label_set_text(s_refresh, b);
    if (s_sleep) {
        char sb[16];
        if (s.sleep_timeout_s == 0) snprintf(sb, sizeof(sb), "Never");
        else if (s.sleep_timeout_s < 60) snprintf(sb, sizeof(sb), "%us", (unsigned)s.sleep_timeout_s);
        else snprintf(sb, sizeof(sb), "%um", (unsigned)(s.sleep_timeout_s / 60));
        lv_label_set_text(s_sleep, sb);
    }
}

void ui_settings_create(lv_obj_t *content)
{
    const ui_palette_t *pal = ui_get_palette();
    settings_t s; settings_get(&s);
    s_box = lv_obj_create(content);
    lv_obj_set_size(s_box, UI_WIDTH, UI_CONTENT_H);
    lv_obj_set_style_bg_color(s_box, pal->bg, 0);
    lv_obj_set_style_border_width(s_box, 0, 0);
    lv_obj_set_flex_flow(s_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_box, 4, 0);

    lv_obj_t *h = ui_label(s_box, UI_FONT_BODY, pal->accent);
    lv_label_set_text(h, "Settings");

    s_units = tbtn(row(s_box,"Distance units"), on_units);
    s_theme = tbtn(row(s_box,"Theme"), on_theme);
    s_range = tbtn(row(s_box,"Radar range"), on_range);
    s_refresh = tbtn(row(s_box,"Refresh interval"), on_refresh);
    s_sleep = tbtn(row(s_box,"Screen sleep"), on_sleep);
    tsw(row(s_box,"Airport runways"), s.show_runways, on_runways);
    tsw(row(s_box,"Ground aircraft"), s.show_ground, on_ground);
    tsw(row(s_box,"Aircraft trails"), s.show_trails, on_trails);

    lv_obj_t *r = row(s_box, "Browser configuration");
    const ui_palette_t *p2 = ui_get_palette();
    lv_obj_t *b = lv_button_create(r);
    lv_obj_set_style_bg_color(b, p2->accent, 0);
    lv_obj_add_event_cb(b, on_reconfig, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(b); lv_label_set_text(bl, "Open"); lv_obj_set_style_text_font(bl, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(bl, p2->bg, 0);

    lv_obj_t *r2 = row(s_box, "Radar screenshot (SD)");
    lv_obj_t *sb = lv_button_create(r2);
    lv_obj_set_style_bg_color(sb, p2->accent, 0);
    lv_obj_add_event_cb(sb, on_screenshot, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sbl = lv_label_create(sb); lv_label_set_text(sbl, "Save"); lv_obj_set_style_text_font(sbl, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(sbl, p2->bg, 0);

    refresh_labels();
}
