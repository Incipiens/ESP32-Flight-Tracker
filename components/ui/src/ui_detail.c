#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "app_settings.h"
#include "aircraft.h"
#include "aircraft_store.h"
#include "util_geo.h"
#include "util_misc.h"
#include "flightdb.h"
#include "route_service.h"
#include "esp_timer.h"
#include "lvgl.h"
#include <string.h>

static lv_obj_t *s_card = NULL;
static lv_obj_t *s_title = NULL, *s_sub = NULL;
static lv_obj_t *s_body = NULL;
static char s_hex[AC_HEX_MAX] = "";

static void on_back(lv_event_t *e)
{
    (void)e;
    ui_show_screen(UI_SCREEN_LIST);
}

void ui_detail_create(lv_obj_t *content)
{
    const ui_palette_t *pal = ui_get_palette();
    s_card = ui_card(content, UI_WIDTH - 24, UI_CONTENT_H - 24);
    lv_obj_align(s_card, LV_ALIGN_TOP_MID, 0, 6);

    lv_obj_t *hdr = lv_obj_create(s_card);
    lv_obj_set_size(hdr, lv_pct(100), 32);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hdr, 0, 0);
    lv_obj_set_style_pad_all(hdr, 0, 0);
    lv_obj_set_style_pad_column(hdr, 10, 0);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *back = ui_button(hdr, "< Back", on_back, NULL);
    lv_obj_set_size(back, 74, 28);

    s_title = ui_label(hdr, UI_FONT_TITLE, pal->accent);
    s_sub = ui_label(s_card, UI_FONT_SMALL, pal->text_dim);
    s_body = ui_label(s_card, UI_FONT_SMALL, pal->text);
    lv_label_set_long_mode(s_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_body, lv_pct(100));
}

void ui_detail_show(const char *hex)
{
    if (!hex) return;
    snprintf(s_hex, sizeof(s_hex), "%s", hex);
    if (!s_card) return;
    const ui_palette_t *pal = ui_get_palette();
    settings_t s; settings_get(&s);

    aircraft_t *list;
    size_t n = ui_snapshot_aircraft(&list);
    const aircraft_t *a = NULL;
    for (size_t i = 0; i < n; i++) if (!strcmp(list[i].hex, hex)) { a = &list[i]; break; }

    if (!a) {
        lv_label_set_text(s_title, hex);
        lv_label_set_text(s_sub, "no longer in range");
        lv_label_set_text(s_body, "");
        return;
    }
    char t[40];
    snprintf(t, sizeof(t), "%s", a->callsign[0] ? a->callsign : a->hex);
    lv_label_set_text(s_title, t);
    const char *model = flightdb_aircraft_name(a->ac_type);
    const char *operator = flightdb_airline_name(a->callsign);
    char sub[112];
    snprintf(sub, sizeof(sub), "%s  %s  hex %s",
             a->registration[0] ? a->registration : "—",
             model ? model : (a->ac_type[0] ? a->ac_type : "unknown type"), a->hex);
    lv_label_set_text(s_sub, sub);

    char alt[16], spd[16], vr[24], dist[20], brg[20];
    util_fmt_altitude(a->alt_baro_ft, s.units_imperial, alt, sizeof(alt));
    util_fmt_speed(a->gs_knots, s.units_imperial, spd, sizeof(spd));
    if (a->baro_rate_fpm != 0) {
        snprintf(vr, sizeof(vr), "%s%d fpm",
                 a->baro_rate_fpm > 0 ? "+" : "", (int)a->baro_rate_fpm);
    } else vr[0] = 0;
    double dkm = (a->dst_nm >= 0) ? util_nm_to_km(a->dst_nm) : -1;
    if (dkm < 0) snprintf(dist, sizeof(dist), "—");
    else util_fmt_distance_km(dkm, s.units_imperial, dist, sizeof(dist));
    if (a->dir_deg >= 0) util_fmt_bearing(a->dir_deg, brg, sizeof(brg));
    else snprintf(brg, sizeof(brg), "—");

    const char *lab = pal->label_hex;
    char route_text[264];
    route_info_t route;
    route_status_t route_status = ROUTE_STATUS_NOT_FOUND;
    if (a->callsign[0]) {
        route_service_request(a->callsign);
        route_status = route_service_get(a->callsign, &route);
    }
    if (route_status == ROUTE_STATUS_READY) {
        snprintf(route_text, sizeof(route_text),
                 "#%s Route:# %s -> %s\n#%s From:# %s\n#%s To:# %s\n",
                 lab, route.origin_code, route.destination_code,
                 lab, route.origin_name[0] ? route.origin_name : route.origin_code,
                 lab, route.destination_name[0] ? route.destination_name : route.destination_code);
    } else if (route_status == ROUTE_STATUS_PENDING || route_status == ROUTE_STATUS_UNKNOWN) {
        snprintf(route_text, sizeof(route_text), "#%s Route:# looking up...\n", lab);
    } else {
        snprintf(route_text, sizeof(route_text), "#%s Route:# unavailable\n", lab);
    }

    const char *em = "none";
    if (a->emergency == AC_EMER_UNLAWFUL) em = "#F00 HIJACK (7500)#";
    else if (a->emergency == AC_EMER_NORDO) em = "#F80 RADIO FAIL (7600)#";
    else if (a->emergency == AC_EMER_GENERIC) em = "#F00 EMERGENCY (7700)#";
    else if (a->emergency) em = "#F44 alert";

    char body[720];
    snprintf(body, sizeof(body),
        "%s"
        "#%s Altitude:# %s   #%s Speed:# %s\n"
        "#%s Track:# %d°   #%s V/S:# %s\n"
        "#%s Distance:# %s   #%s Bearing:# %s\n"
        "#%s Squawk:# %d   #%s Cat:# %d\n"
        "#%s Position:# %.5f, %.5f\n"
        "#%s Operator:# %s\n"
        "#%s Emergency:# %s",
        route_text,
        lab, alt, lab, spd,
        lab, (int)a->track_deg, lab, vr[0] ? vr : "level",
        lab, dist, lab, brg,
        lab, (int)a->squawk, lab, (int)a->category,
        lab, a->lat, a->lon,
        lab, operator ? operator : "unknown",
        lab, em);
    lv_label_set_recolor(s_body, true);
    lv_label_set_text(s_body, body);
    lv_obj_set_style_text_color(s_body, pal->text, 0);
}

void ui_detail_refresh(void)
{
    if (!s_hex[0]) return;
    char hex[AC_HEX_MAX];
    snprintf(hex, sizeof(hex), "%s", s_hex);
    ui_detail_show(hex);
}
