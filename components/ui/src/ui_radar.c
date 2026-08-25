#include "ui.h"
#include "ui_internal.h"
#include "ui_theme.h"
#include "app_settings.h"
#include "aircraft.h"
#include "aircraft_store.h"
#include "adsb_client.h"
#include "net_wifi.h"
#include "net_sntp.h"
#include "runway_db.h"
#include "coastline_db.h"
#include "util_geo.h"
#include "util_misc.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sdlog.h"
#include "lvgl.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

static lv_obj_t *s_canvas = NULL;
static uint8_t *s_cbuf = NULL;

// advanced once per radar_redraw() (driven by ui.c's 250ms tick), full
// sweep every ~60 ticks = ~15s
static float s_sweep_deg = 0.0f;
#define SWEEP_STEP_DEG 6.0f
#define SWEEP_TRAIL_DEG 40.0f
#define SWEEP_TRAIL_STEPS 24

static lv_obj_t *s_clock = NULL, *s_status = NULL, *s_range = NULL,
                *s_count = NULL, *s_nearest = NULL, *s_chip = NULL;

/* Tap-selected target (empty hex = none). Copied every draw so the chip
 * survives the shared snapshot being refilled. */
static char s_selected[AC_HEX_MAX];
static aircraft_t s_selected_ac;
static bool s_selected_live;

// remembered screen positions for tap hit-testing
typedef struct { char hex[AC_HEX_MAX]; int16_t x, y; } drawn_t;
#define DRAWN_MAX 40
static drawn_t s_drawn[DRAWN_MAX];
static int s_drawn_n = 0;

#define R_SIDE (UI_CONTENT_H) // square radar canvas
#define R_CX (R_SIDE / 2)
#define R_CY (R_SIDE / 2)
#define R_RADIUS (R_SIDE / 2 - 12)

static bool project(const settings_t *s, const aircraft_t *a,
                    int *ox, int *oy, bool *beyond)
{
    double bearing = (a->dir_deg >= 0) ? a->dir_deg
                    : geo_bearing_deg(s->lat, s->lon, a->lat, a->lon);
    double dist_km = (a->dst_nm >= 0) ? util_nm_to_km(a->dst_nm)
                    : geo_haversine_km(s->lat, s->lon, a->lat, a->lon);
    int outer_km = settings_range_km(s->range_preset);
    double frac = (outer_km > 0) ? dist_km / outer_km : 0;
    *beyond = (frac > 1.0);
    double rr = (*beyond) ? (R_RADIUS - 6) : (frac * R_RADIUS);
    double th = util_deg_to_rad(bearing);
    *ox = (int)(R_CX + rr * sin(th));
    *oy = (int)(R_CY - rr * cos(th));
    return !*beyond;
}

static void draw_grid(lv_layer_t *layer, const ui_palette_t *pal, const settings_t *s)
{
    lv_draw_arc_dsc_t arc; lv_draw_arc_dsc_init(&arc);
    arc.color = pal->grid; arc.width = 1; arc.opa = LV_OPA_50;
    arc.center.x = R_CX; arc.center.y = R_CY;
    for (int i = 1; i <= 4; i++) {
        arc.radius = R_RADIUS * i / 4;
        arc.start_angle = 0; arc.end_angle = 360;
        lv_draw_arc(layer, &arc);
    }
    lv_draw_line_dsc_t ln; lv_draw_line_dsc_init(&ln);
    ln.color = pal->grid; ln.width = 1; ln.opa = LV_OPA_40;
    ln.p1.x = R_CX; ln.p1.y = 6;
    ln.p2.x = R_CX; ln.p2.y = R_SIDE - 6;
    lv_draw_line(layer, &ln);
    ln.p1.x = 6; ln.p1.y = R_CY;
    ln.p2.x = R_SIDE - 6; ln.p2.y = R_CY;
    lv_draw_line(layer, &ln);

    lv_draw_rect_dsc_t rd; lv_draw_rect_dsc_init(&rd);
    rd.bg_color = pal->text; rd.bg_opa = LV_OPA_80; rd.radius = LV_RADIUS_CIRCLE;
    lv_area_t c = {R_CX - 2, R_CY - 2, R_CX + 2, R_CY + 2};
    lv_draw_rect(layer, &rd, &c);

    lv_draw_label_dsc_t ld; lv_draw_label_dsc_init(&ld);
    ld.color = pal->text; ld.font = UI_FONT_SMALL; ld.align = LV_TEXT_ALIGN_CENTER;
    struct { const char *t; int x, y; } L[] = {
        {"N", R_CX - 5, 0}, {"S", R_CX - 5, R_SIDE - 14},
        {"E", R_SIDE - 14, R_CY - 7}, {"W", 0, R_CY - 7},
    };
    for (int i = 0; i < 4; i++) {
        lv_area_t ar = {L[i].x, L[i].y, L[i].x + 12, L[i].y + 14};
        ld.text = L[i].t;
        lv_draw_label(layer, &ld, &ar);
    }

    // static: outlives the layer flush
    static char ring_text[2][16];
    int outer_km = settings_range_km(s->range_preset);
    ld.color = pal->text_dim;
    ld.align = LV_TEXT_ALIGN_LEFT;
    for (int i = 0; i < 2; i++) {
        int ring = (i == 0) ? 2 : 4;
        int km = outer_km * ring / 4;
        if (s->units_imperial) snprintf(ring_text[i], sizeof(ring_text[i]), "%.0f mi", util_km_to_mi(km));
        else snprintf(ring_text[i], sizeof(ring_text[i]), "%d km", km);
        int y = R_CY - R_RADIUS * ring / 4 + 4;
        lv_area_t ar = {R_CX + 8, y, R_CX + 56, y + 14};
        ld.text = ring_text[i];
        lv_draw_label(layer, &ld, &ar);
    }
}

// split around the S marker
static void draw_legend(lv_layer_t *layer, const ui_palette_t *pal)
{
    static const char *const band_text[4] = {"<10k", "10-20k", "20-30k", ">30k"};
    static const int band_x[4] = {2, 60, R_CX + 11, R_CX + 75};
    const int y = R_SIDE - 14;

    lv_draw_rect_dsc_t swatch; lv_draw_rect_dsc_init(&swatch);
    swatch.bg_opa = LV_OPA_COVER; swatch.radius = 2;

    lv_draw_label_dsc_t ld; lv_draw_label_dsc_init(&ld);
    ld.color = pal->text_dim; ld.font = UI_FONT_SMALL; ld.align = LV_TEXT_ALIGN_LEFT;

    for (int i = 0; i < 4; i++) {
        swatch.bg_color = pal->alt_band[i];
        lv_area_t box = {band_x[i], y + 3, band_x[i] + 7, y + 10};
        lv_draw_rect(layer, &swatch, &box);
        lv_area_t ar = {band_x[i] + 11, y, band_x[i] + 52, y + 14};
        ld.text = band_text[i];
        lv_draw_label(layer, &ld, &ar);
    }
}

static lv_color_t marker_color(const ui_palette_t *pal, const aircraft_t *a)
{
    if (a->emergency != AC_EMER_NONE) return pal->emergency;
    if (a->on_ground || a->alt_baro_ft < 0) return pal->text_dim;
    if (a->alt_baro_ft < 10000) return pal->alt_band[0];
    if (a->alt_baro_ft < 20000) return pal->alt_band[1];
    if (a->alt_baro_ft < 30000) return pal->alt_band[2];
    return pal->alt_band[3];
}

// oriented to track
static void triangle_points(lv_draw_triangle_dsc_t *tri, int x, int y, double track_deg)
{
    static const double offset_deg[3] = {0.0, 120.0, -120.0};
    static const double reach_px[3] = {5.0, 4.0, 4.0};
    for (int i = 0; i < 3; i++) {
        double th = util_deg_to_rad(track_deg + offset_deg[i]);
        tri->p[i].x = x + (int)lround(reach_px[i] * sin(th));
        tri->p[i].y = y - (int)lround(reach_px[i] * cos(th));
    }
}

static bool project_location(const settings_t *s, double lat, double lon, int *x, int *y)
{
    double distance_km = geo_haversine_km(s->lat, s->lon, lat, lon);
    int outer_km = settings_range_km(s->range_preset);
    if (outer_km <= 0 || distance_km > outer_km) return false;
    double bearing = geo_bearing_deg(s->lat, s->lon, lat, lon);
    double radius = distance_km / outer_km * R_RADIUS;
    double angle = util_deg_to_rad(bearing);
    *x = (int)(R_CX + radius * sin(angle));
    *y = (int)(R_CY - radius * cos(angle));
    return true;
}

// equirectangular projection; cheap enough for the dense coast data
static void draw_coastline(lv_layer_t *layer, const ui_palette_t *pal, const settings_t *s)
{
    int outer_km = settings_range_km(s->range_preset);
    if (outer_km <= 0) return;

    double cos_lat = fabs(cos(util_deg_to_rad(s->lat)));
    if (cos_lat < 0.1) cos_lat = 0.1;
    double km_per_deg_lon = 111.3 * cos_lat;
    double px_per_km = (double)R_RADIUS / outer_km;
    double lat_span = outer_km / 110.5 + 0.05;
    double lon_span = outer_km / km_per_deg_lon + 0.05;

    bool fine = (outer_km <= 50);
    const coastline_chunk_t *chunks = fine ? coastline_db_fine_chunks : coastline_db_coarse_chunks;
    size_t chunk_count = fine ? coastline_db_fine_chunk_count : coastline_db_coarse_chunk_count;
    const float *points = fine ? coastline_db_fine_points : coastline_db_coarse_points;

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = pal->coast;
    line.width = 1;
    line.opa = LV_OPA_70;

    for (size_t i = 0; i < chunk_count; i++) {
        const coastline_chunk_t *chunk = &chunks[i];
        if (chunk->min_lat > s->lat + lat_span || chunk->max_lat < s->lat - lat_span) continue;
        if (chunk->min_lon > s->lon + lon_span || chunk->max_lon < s->lon - lon_span) continue;

        const float *point = &points[(size_t)chunk->first_point * 2];
        int previous_x = 0, previous_y = 0;
        for (uint16_t p = 0; p < chunk->point_count; p++) {
            int x = (int)lround(R_CX + (point[p * 2 + 1] - s->lon) * km_per_deg_lon * px_per_km);
            int y = (int)lround(R_CY - (point[p * 2] - s->lat) * 110.5 * px_per_km);
            if (p > 0) {
                // skip off-canvas segments; every queued line costs heap
                int lo_x = previous_x < x ? previous_x : x, hi_x = previous_x < x ? x : previous_x;
                int lo_y = previous_y < y ? previous_y : y, hi_y = previous_y < y ? y : previous_y;
                if (hi_x >= 0 && lo_x < R_SIDE && hi_y >= 0 && lo_y < R_SIDE) {
                    line.p1.x = previous_x; line.p1.y = previous_y;
                    line.p2.x = x; line.p2.y = y;
                    lv_draw_line(layer, &line);
                }
            }
            previous_x = x; previous_y = y;
        }
    }
}

static void draw_sweep(lv_layer_t *layer, const ui_palette_t *pal)
{
    lv_draw_line_dsc_t ln; lv_draw_line_dsc_init(&ln);
    ln.color = pal->accent;
    ln.p1.x = R_CX; ln.p1.y = R_CY;

    // trailing wedge of thin radial lines, fading out behind the leading edge
    for (int i = SWEEP_TRAIL_STEPS; i >= 0; i--) {
        float deg = s_sweep_deg - (SWEEP_TRAIL_DEG * i / SWEEP_TRAIL_STEPS);
        float th = (float)util_deg_to_rad(deg);
        ln.p2.x = R_CX + (int)(R_RADIUS * sinf(th));
        ln.p2.y = R_CY - (int)(R_RADIUS * cosf(th));
        ln.width = (i == 0) ? 2 : 1;
        ln.opa = (i == 0) ? LV_OPA_COVER
                           : (lv_opa_t)(LV_OPA_60 * (SWEEP_TRAIL_STEPS - i) / SWEEP_TRAIL_STEPS);
        lv_draw_line(layer, &ln);
    }
}

static void draw_runways(lv_layer_t *layer, const ui_palette_t *pal, const settings_t *s)
{
    if (!s->show_runways) return;

    int outer_km = settings_range_km(s->range_preset);
    double lat_span = outer_km / 110.5 + 0.05;
    double cos_lat = cos(util_deg_to_rad(s->lat));
    double lon_span = outer_km / (111.3 * (fabs(cos_lat) > 0.1 ? fabs(cos_lat) : 0.1)) + 0.05;

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = pal->runway;
    line.width = 5;
    line.opa = LV_OPA_COVER;
    line.round_start = true;
    line.round_end = true;

    lv_draw_label_dsc_t label;
    lv_draw_label_dsc_init(&label);
    label.color = pal->runway;
    label.font = UI_FONT_SMALL;
    label.align = LV_TEXT_ALIGN_LEFT;

    for (size_t i = 0; i < runway_db_airport_count; i++) {
        const runway_airport_t *airport = &runway_db_airports[i];
        if (fabs(airport->lat - s->lat) > lat_span || fabs(airport->lon - s->lon) > lon_span) continue;

        int airport_x, airport_y;
        if (!project_location(s, airport->lat, airport->lon, &airport_x, &airport_y)) continue;

        bool drew_strip = false;
        for (uint16_t r = 0; r < airport->strip_count; r++) {
            size_t strip_index = (size_t)airport->first_strip + r;
            if (strip_index >= runway_db_strip_count) break;
            const runway_strip_t *strip = &runway_db_strips[strip_index];
            int x1, y1, x2, y2;
            if (!project_location(s, strip->le_lat, strip->le_lon, &x1, &y1) ||
                !project_location(s, strip->he_lat, strip->he_lon, &x2, &y2)) continue;
            line.p1.x = x1; line.p1.y = y1;
            line.p2.x = x2; line.p2.y = y2;
            lv_draw_line(layer, &line);
            drew_strip = true;
        }

        if (drew_strip) {
            lv_draw_rect_dsc_t marker;
            lv_draw_rect_dsc_init(&marker);
            marker.bg_color = pal->runway;
            marker.bg_opa = LV_OPA_COVER;
            marker.radius = LV_RADIUS_CIRCLE;
            lv_area_t marker_area = {airport_x - 3, airport_y - 3, airport_x + 3, airport_y + 3};
            lv_draw_rect(layer, &marker, &marker_area);

            lv_area_t area = {airport_x + 7, airport_y + 4, airport_x + 67, airport_y + 18};
            label.text = airport->ident;
            lv_draw_label(layer, &label, &area);
        }
    }
}

static void draw_aircraft(lv_layer_t *layer, const ui_palette_t *pal,
                          const settings_t *s, uint32_t now_ms)
{
    aircraft_t *list;
    size_t n = ui_snapshot_aircraft(&list);
    if (!list) return;

    lv_draw_rect_dsc_t dot; lv_draw_rect_dsc_init(&dot);
    dot.radius = LV_RADIUS_CIRCLE; dot.bg_opa = LV_OPA_COVER;

    lv_draw_triangle_dsc_t tri; lv_draw_triangle_dsc_init(&tri);
    tri.opa = LV_OPA_COVER;

    lv_draw_arc_dsc_t ring; lv_draw_arc_dsc_init(&ring);
    ring.color = pal->accent; ring.width = 2; ring.opa = LV_OPA_COVER;
    ring.radius = 8; ring.start_angle = 0; ring.end_angle = 360;

    lv_draw_line_dsc_t trail_line; lv_draw_line_dsc_init(&trail_line);
    trail_line.width = 1; trail_line.color = pal->track;

    lv_draw_label_dsc_t tag; lv_draw_label_dsc_init(&tag);
    tag.color = pal->text; tag.font = UI_FONT_SMALL; tag.align = LV_TEXT_ALIGN_LEFT;

    s_drawn_n = 0;
    s_selected_live = false;
    int tagged = 0;
    for (size_t i = 0; i < n; i++) {
        aircraft_t *a = &list[i];
        if (a->on_ground && !s->show_ground) continue;

        // dead-reckon, capped at 20 s
        aircraft_t predicted = *a;
        uint32_t elapsed_ms = now_ms - a->last_seen_ms;
        if (elapsed_ms > 20000) elapsed_ms = 20000;
        if (a->track_deg >= 0 && a->gs_knots > 0 && a->lat != 0 && a->lon != 0) {
            double distance_km = util_knots_to_kmh(a->gs_knots) * elapsed_ms / 3600000.0;
            geo_destination(a->lat, a->lon, a->track_deg, distance_km,
                            &predicted.lat, &predicted.lon);
            predicted.dst_nm = -1;
            predicted.dir_deg = -1;
        }
        bool beyond;
        int xx, yy;
        (void)project(s, &predicted, &xx, &yy, &beyond);

        if (s->show_trails) {
            aircraft_trail_point_t points[AIRCRAFT_TRAIL_CAP];
            size_t point_count = aircraft_store_trail_snapshot(a->hex, points, AIRCRAFT_TRAIL_CAP);
            bool have_previous = false;
            int previous_x = 0, previous_y = 0;
            for (size_t p = 0; p < point_count; p++) {
                aircraft_t historical = *a;
                historical.lat = points[p].lat;
                historical.lon = points[p].lon;
                historical.dst_nm = -1;
                historical.dir_deg = -1;
                int tx, ty; bool trail_beyond;
                (void)project(s, &historical, &tx, &ty, &trail_beyond);
                if (!trail_beyond && have_previous) {
                    // fade older points
                    uint32_t span = (point_count > 1) ? point_count - 1 : 1;
                    trail_line.opa = (lv_opa_t)(LV_OPA_10 +
                        (LV_OPA_50 - LV_OPA_10) * p / span);
                    trail_line.p1.x = previous_x; trail_line.p1.y = previous_y;
                    trail_line.p2.x = tx; trail_line.p2.y = ty;
                    lv_draw_line(layer, &trail_line);
                }
                have_previous = !trail_beyond;
                previous_x = tx; previous_y = ty;
            }
        }

        lv_color_t col = marker_color(pal, a);
        if (!beyond && a->track_deg >= 0) {
            tri.color = col;
            triangle_points(&tri, xx, yy, a->track_deg);
            lv_draw_triangle(layer, &tri);
        } else {
            int r = beyond ? 2 : 3;
            dot.bg_color = col;
            lv_area_t d = {xx - r, yy - r, xx + r, yy + r};
            lv_draw_rect(layer, &dot, &d);
        }

        if (s_selected[0] && strcmp(a->hex, s_selected) == 0) {
            s_selected_live = true;
            s_selected_ac = *a;
            ring.center.x = xx; ring.center.y = yy;
            lv_draw_arc(layer, &ring);
        }

        if (s_drawn_n < DRAWN_MAX) {
            snprintf(s_drawn[s_drawn_n].hex, AC_HEX_MAX, "%s", a->hex);
            s_drawn[s_drawn_n].x = xx; s_drawn[s_drawn_n].y = yy;
            s_drawn_n++;
        }

        if (!beyond && tagged < 8 && a->callsign[0]) {
            lv_area_t ar = {xx + 6, yy - 7, xx + 80, yy + 7};
            tag.text = a->callsign;
            lv_draw_label(layer, &tag, &ar);
            tagged++;
        }
    }

    if (!s_selected_live) s_selected[0] = '\0';
}

static void update_chip(const settings_t *s)
{
    if (!s_chip) return;
    if (!s_selected_live) {
        lv_obj_add_flag(s_chip, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char alt[24], speed[24], text[72];
    util_fmt_altitude(s_selected_ac.alt_baro_ft, s->units_imperial, alt, sizeof(alt));
    util_fmt_speed(s_selected_ac.gs_knots, s->units_imperial, speed, sizeof(speed));
    snprintf(text, sizeof(text), "%s\n%s  %s",
             s_selected_ac.callsign[0] ? s_selected_ac.callsign : s_selected_ac.hex,
             alt, speed);
    lv_label_set_text(s_chip, text);
    lv_obj_remove_flag(s_chip, LV_OBJ_FLAG_HIDDEN);
}

static void radar_redraw(void)
{
    if (!s_canvas) return;
    const ui_palette_t *pal = ui_get_palette();
    lv_canvas_fill_bg(s_canvas, pal->bg, LV_OPA_COVER);
    lv_layer_t layer; lv_canvas_init_layer(s_canvas, &layer);
    settings_t s; settings_get(&s);
    draw_coastline(&layer, pal, &s);
    draw_grid(&layer, pal, &s);
    draw_runways(&layer, pal, &s);
    draw_sweep(&layer, pal);
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    draw_aircraft(&layer, pal, &s, now);
    draw_legend(&layer, pal);
    lv_canvas_finish_layer(s_canvas, &layer);
    update_chip(&s);

    s_sweep_deg += SWEEP_STEP_DEG;
    if (s_sweep_deg >= 360.0f) s_sweep_deg -= 360.0f;
}

static void on_canvas_click(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    lv_area_t bounds;
    lv_obj_get_coords(s_canvas, &bounds);
    lv_point_t local = {p.x - bounds.x1, p.y - bounds.y1};
    int best = -1; int bestd = 16 * 16;
    for (int i = 0; i < s_drawn_n; i++) {
        int dx = local.x - s_drawn[i].x;
        int dy = local.y - s_drawn[i].y;
        int d = dx * dx + dy * dy;
        if (d < bestd) { bestd = d; best = i; }
    }
    if (best < 0) {
        s_selected[0] = '\0';
        ui_radar_refresh();
        return;
    }
    if (strcmp(s_drawn[best].hex, s_selected) == 0) {
        ui_show_detail(s_selected);
        return;
    }
    snprintf(s_selected, sizeof(s_selected), "%s", s_drawn[best].hex);
    ui_radar_refresh();
}

static void on_range_prev(lv_event_t *e)
{
    (void)e;
    settings_t s; settings_get(&s);
    if (s.range_preset > 0) {
        settings_set_range(s.range_preset - 1);
        ui_radar_refresh();
    }
}
static void on_range_next(lv_event_t *e)
{
    (void)e;
    settings_t s; settings_get(&s);
    if (s.range_preset < SETTINGS_RANGE_COUNT - 1) {
        settings_set_range(s.range_preset + 1);
        ui_radar_refresh();
    }
}

void ui_radar_create(lv_obj_t *content)
{
    // fixed-size canvas, so the buffer can be reused
    if (!s_cbuf) {
        s_cbuf = heap_caps_malloc(R_SIDE * R_SIDE * 2, MALLOC_CAP_SPIRAM);
        if (!s_cbuf) s_cbuf = malloc(R_SIDE * R_SIDE * 2);
    }

    s_canvas = lv_canvas_create(content);
    lv_canvas_set_buffer(s_canvas, s_cbuf, R_SIDE, R_SIDE, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, 0, 0);
    lv_obj_add_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_canvas, on_canvas_click, LV_EVENT_CLICKED, NULL);

    const ui_palette_t *pal = ui_get_palette();

    // Created after the canvas so it stacks above it.
    s_chip = lv_label_create(content);
    lv_obj_set_pos(s_chip, 4, 4);
    lv_obj_set_style_bg_color(s_chip, pal->panel, 0);
    lv_obj_set_style_bg_opa(s_chip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_chip, pal->accent, 0);
    lv_obj_set_style_border_width(s_chip, 1, 0);
    lv_obj_set_style_radius(s_chip, 4, 0);
    lv_obj_set_style_pad_all(s_chip, 4, 0);
    lv_obj_set_style_text_font(s_chip, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(s_chip, pal->text, 0);
    lv_obj_add_flag(s_chip, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *side = lv_obj_create(content);
    lv_obj_set_size(side, UI_WIDTH - R_SIDE, R_SIDE);
    lv_obj_set_pos(side, R_SIDE, 0);
    lv_obj_set_style_bg_color(side, pal->panel, 0);
    lv_obj_set_style_border_width(side, 0, 0);
    lv_obj_set_style_pad_all(side, 8, 0);
    lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);

    s_clock = ui_label(side, UI_FONT_TITLE, pal->text);
    s_status = ui_label(side, UI_FONT_SMALL, pal->accent);
    s_range = ui_label(side, UI_FONT_BODY, pal->text);
    lv_obj_t *row = lv_obj_create(side);
    lv_obj_set_size(row, lv_pct(100), 36);
    lv_obj_set_style_bg_opa(row, 0, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *minus = ui_button(row, "-", on_range_prev, NULL);
    lv_obj_t *plus = ui_button(row, "+", on_range_next, NULL);
    lv_obj_set_height(minus, lv_pct(100));
    lv_obj_set_height(plus, lv_pct(100));
    s_count = ui_label(side, UI_FONT_SMALL, pal->text_dim);
    s_nearest = ui_label(side, UI_FONT_SMALL, pal->text);
    lv_label_set_long_mode(s_nearest, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_nearest, lv_pct(100));

    ui_radar_refresh();
}

bool ui_radar_screenshot(void)
{
    if (!s_cbuf || !sdlog_is_mounted()) return false;

    struct stat st;
    if (stat(SDLOG_MOUNT_POINT "/screenshots", &st) != 0) mkdir(SDLOG_MOUNT_POINT "/screenshots", 0777);

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char path[80];
    snprintf(path, sizeof(path), SDLOG_MOUNT_POINT "/screenshots/radar_%04d%02d%02d_%02d%02d%02d.bmp",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec);

    FILE *f = fopen(path, "wb");
    if (!f) {
        ESP_LOGW("ui", "screenshot open failed: %s", path);
        return false;
    }

    // Canvas buffer is native little-endian RGB565 (the QSPI panel's
    // big-endian byte swap happens later, in the display flush path - not
    // in this offscreen buffer) - a BI_BITFIELDS 16bpp BMP with 5-6-5 masks
    // matches it byte-for-byte, no conversion needed.
    const int w = R_SIDE, h = R_SIDE;
    const int row_bytes = w * 2;
    const int pad = (4 - (row_bytes % 4)) % 4;
    const uint32_t pixel_data_size = (uint32_t)(row_bytes + pad) * h;
    const uint32_t header_size = 14 + 40 + 12; // file header + BITMAPINFOHEADER + 3 bitfield masks
    const uint32_t file_size = header_size + pixel_data_size;

    uint8_t bmfh[14] = {
        'B', 'M',
        (uint8_t)file_size, (uint8_t)(file_size >> 8), (uint8_t)(file_size >> 16), (uint8_t)(file_size >> 24),
        0, 0, 0, 0,
        (uint8_t)header_size, (uint8_t)(header_size >> 8), (uint8_t)(header_size >> 16), (uint8_t)(header_size >> 24),
    };
    fwrite(bmfh, 1, sizeof(bmfh), f);

    uint8_t bmih[40] = {0};
    uint32_t u32; int32_t i32; uint16_t u16;
    u32 = 40; memcpy(&bmih[0], &u32, 4);
    i32 = w; memcpy(&bmih[4], &i32, 4);
    i32 = h; memcpy(&bmih[8], &i32, 4); // positive height = bottom-up
    u16 = 1; memcpy(&bmih[12], &u16, 2); // planes
    u16 = 16; memcpy(&bmih[14], &u16, 2); // bpp
    u32 = 3; memcpy(&bmih[16], &u32, 4); // BI_BITFIELDS
    u32 = pixel_data_size; memcpy(&bmih[20], &u32, 4);
    fwrite(bmih, 1, sizeof(bmih), f);

    uint32_t masks[3] = {0xF800, 0x07E0, 0x001F};
    fwrite(masks, 4, 3, f);

    static const uint8_t padbuf[4] = {0};
    for (int y = h - 1; y >= 0; y--) { // BMP rows are bottom-up
        fwrite(s_cbuf + (size_t)y * row_bytes, 1, row_bytes, f);
        if (pad) fwrite(padbuf, 1, pad, f);
    }
    fclose(f);
    ESP_LOGI("ui", "screenshot saved: %s", path);
    return true;
}

void ui_radar_refresh(void)
{
    if (!s_canvas) return;
    radar_redraw();
    settings_t s; settings_get(&s);
    char buf[64];

    const char *clk = "--:--";
    char clkbuf[8];
    if (net_sntp_is_synced()) {
        net_sntp_format_clock(clkbuf, sizeof(clkbuf));
        clk = clkbuf;
    }
    lv_label_set_text(s_clock, clk);

    int rssi = net_wifi_get_rssi();
    uint32_t age_s = (adsb_client_last_fetch_ms())
        ? (uint32_t)(esp_timer_get_time()/1000 - adsb_client_last_fetch_ms())/1000 : 0;
    if (net_wifi_is_connected())
        snprintf(buf, sizeof(buf), "%ddBm  %us", rssi, (unsigned)age_s);
    else
        snprintf(buf, sizeof(buf), "offline");
    lv_label_set_text(s_status, buf);

    snprintf(buf, sizeof(buf), "%s", ui_range_label(s.range_preset, s.units_imperial));
    lv_label_set_text(s_range, buf);

    aircraft_t *list;
    size_t n = ui_snapshot_aircraft(&list);
    snprintf(buf, sizeof(buf), "%u aircraft", (unsigned)n);
    lv_label_set_text(s_count, buf);

    // Scan every entry and keep the three smallest distances.
    aircraft_t top[3]; int tn = 0;
    for (size_t i = 0; i < n; i++) {
        if (list[i].dst_nm < 0) continue;
        int pos;
        if (tn < 3) {
            pos = tn++;
        } else {
            if (list[i].dst_nm >= top[2].dst_nm) continue;
            pos = 2;
        }
        top[pos] = list[i];
        while (pos > 0 && top[pos].dst_nm < top[pos-1].dst_nm) {
            aircraft_t t = top[pos]; top[pos] = top[pos-1]; top[pos-1] = t; pos--;
        }
    }
    char near[160]; near[0] = '\0';
    for (int i = 0; i < tn; i++) {
        char line[48];
        snprintf(line, sizeof(line), "%s %.1f%s\n",
                 top[i].callsign[0] ? top[i].callsign : top[i].hex,
                 s.units_imperial ? util_km_to_mi(util_nm_to_km(top[i].dst_nm)) : util_nm_to_km(top[i].dst_nm),
                 s.units_imperial ? "mi" : "km");
        strncat(near, line, sizeof(near) - strlen(near) - 1);
    }
    lv_label_set_text(s_nearest, tn ? near : "no traffic");
}
