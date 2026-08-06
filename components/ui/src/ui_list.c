#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "app_settings.h"
#include "aircraft.h"
#include "aircraft_store.h"
#include "util_geo.h"
#include "util_misc.h"
#include "lvgl.h"
#include <stdlib.h>
#include <string.h>

static lv_obj_t *s_list = NULL;

static int cmp_dst(const void *a, const void *b)
{
    double da = ((const aircraft_t *)a)->dst_nm;
    double db = ((const aircraft_t *)b)->dst_nm;
    if (da < 0 && db < 0) return 0;
    if (da < 0) return 1;
    if (db < 0) return -1;
    return (da < db) ? -1 : (da > db);
}

static void on_row(lv_event_t *e)
{
    const char *hex = (const char *)lv_event_get_user_data(e);
    if (hex) ui_show_detail(hex);
}

void ui_list_create(lv_obj_t *content)
{
    const ui_palette_t *pal = ui_get_palette();
    s_list = lv_obj_create(content);
    lv_obj_set_size(s_list, UI_WIDTH, UI_CONTENT_H);
    lv_obj_set_style_bg_color(s_list, pal->bg, 0);
    lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(s_list, 3, 0);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_AUTO);
}

void ui_list_refresh(void)
{
    if (!s_list) return;
    int32_t scroll_y = lv_obj_get_scroll_y(s_list);
    lv_obj_clean(s_list);
    const ui_palette_t *pal = ui_get_palette();
    settings_t s; settings_get(&s);

    lv_obj_t *hdr = ui_label(s_list, UI_FONT_BODY, pal->accent);
    lv_label_set_text(hdr, "Nearby traffic (tap a row)");

    aircraft_t *list;
    size_t n = ui_snapshot_aircraft(&list);
    if (n == 0) {
        lv_obj_t *e = ui_label(s_list, UI_FONT_BODY, pal->text_dim);
        lv_label_set_text(e, "No aircraft. Connect Wi-Fi to fetch live ADS-B.");
        return;
    }
    qsort(list, n, sizeof(aircraft_t), cmp_dst);

    char row[96], alt[16], spd[16];
    for (size_t i = 0; i < n && i < 60; i++) {
        aircraft_t *a = &list[i];
        if (a->on_ground && !s.show_ground) continue;
        util_fmt_altitude(a->alt_baro_ft, s.units_imperial, alt, sizeof(alt));
        util_fmt_speed(a->gs_knots, s.units_imperial, spd, sizeof(spd));
        double dkm = (a->dst_nm >= 0) ? util_nm_to_km(a->dst_nm) : -1;
        char dist[20];
        if (dkm < 0) snprintf(dist, sizeof(dist), "-");
        else util_fmt_distance_km(dkm, s.units_imperial, dist, sizeof(dist));
        const char *em = (a->emergency != AC_EMER_NONE) ? "#F44 " : "";
        snprintf(row, sizeof(row), "%s%s  %s  %s  %s",
                 em,
                 a->callsign[0] ? a->callsign : a->hex,
                 a->ac_type[0] ? a->ac_type : "---",
                 alt, dist);

        lv_obj_t *btn = lv_button_create(s_list);
        lv_obj_set_width(btn, lv_pct(100));
        lv_obj_set_style_bg_color(btn, pal->panel, 0);
        lv_obj_set_style_border_width(btn, 0, 0);
        static char hexstore[AIRCRAFT_STORE_CAP][AC_HEX_MAX];
        snprintf(hexstore[i], AC_HEX_MAX, "%s", a->hex);
        lv_obj_add_event_cb(btn, on_row, LV_EVENT_CLICKED, hexstore[i]);

        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_recolor(lbl, true);
        lv_label_set_text(lbl, row);
        lv_obj_set_style_text_font(lbl, UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(lbl, pal->text, 0);
    }

    /* The rebuild resets scroll to the top every fetch cycle; put the user back
     * where they were once the new content height is known. */
    if (scroll_y > 0) {
        lv_obj_update_layout(s_list);
        lv_obj_scroll_to_y(s_list, scroll_y, LV_ANIM_OFF);
    }
}
