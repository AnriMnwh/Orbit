/* Alarm, Weather, Fitness, Relax and Calculator. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ui/ui.h"

/* ------------------------------------------------------------------ alarm */

#define ALARM_COLOR 0xFDD663

static struct {
    uint8_t hour, minute, on;
    uint8_t fired; /* guards against ringing twice within the same minute */
} A = {.hour = 7, .minute = 0};

static lv_obj_t *al_scr, *al_time, *al_toggle, *al_toggle_label;

static void alarm_paint(void)
{
    if (!al_scr) return;
    char buf[16];
    struct tm t = {.tm_hour = A.hour, .tm_min = A.minute};
    fmt_clock(buf, sizeof(buf), &t, false);
    lv_color_t acc = ui_accent();
    ui_label_set(al_time, buf);
    lv_obj_set_style_text_color(al_time, A.on ? C_TEXT : C_FAINT, 0);
    lv_obj_set_style_bg_color(al_toggle, A.on ? acc : C_BG, 0);
    lv_obj_set_style_bg_opa(al_toggle, A.on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(al_toggle, A.on ? acc : C_TEXT, 0);
    lv_obj_set_style_text_color(al_toggle_label, A.on ? ui_on_accent() : C_TEXT, 0);
    snprintf(buf, sizeof(buf), A.on ? "On  %s" : "Off", CFG.clock_24h ? "" : fmt_ampm(&t));
    ui_label_set(al_toggle_label, buf);
}

static void alarm_step(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e); /* +-1 hour, +-100 = +-5 minutes */
    if (d == 1 || d == -1) A.hour = (uint8_t)((A.hour + 24 + d) % 24);
    else A.minute = (uint8_t)((A.minute + 60 + (d > 0 ? 5 : -5)) % 60);
    svc_kv_save("alarm", &A, sizeof(A));
    alarm_paint();
}

static void alarm_toggle(lv_event_t *e)
{
    LV_UNUSED(e);
    A.on = !A.on;
    svc_kv_save("alarm", &A, sizeof(A));
    alarm_paint();
}

/* For the alarm tile. */
void alarm_get(char *text, size_t len, bool *on)
{
    struct tm t = {.tm_hour = A.hour, .tm_min = A.minute};
    fmt_clock(text, len, &t, false);
    *on = A.on;
}

void alarm_set_on(bool on)
{
    A.on = on;
    svc_kv_save("alarm", &A, sizeof(A));
    alarm_paint();
}

static void alarm_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != al_scr) return;
    al_scr = NULL;
}

static void alarm_create(lv_obj_t *scr)
{
    al_scr = scr;
    lv_obj_add_event_cb(scr, alarm_closed, LV_EVENT_DELETE, NULL);
    lv_obj_align(ui_label(scr, "ALARM", F16, C_DIM), LV_ALIGN_TOP_MID, 0, 56);
    al_time = ui_label(scr, "", &font_num_big, C_TEXT);
    lv_obj_align(al_time, LV_ALIGN_CENTER, 0, -62);

    static const struct {
        const char *label;
        int step, x;
    } keys[] = {{"-", -1, -132}, {"+", 1, -62}, {"-", -100, 62}, {"+", 100, 132}};
    for (size_t i = 0; i < 4; i++) {
        lv_obj_t *b = ui_round_btn(scr, 60, C_SURF2, keys[i].step > 0 ? &ic_plus_28 : &ic_minus_28, C_TEXT, alarm_step,
                                   (void *)(intptr_t)keys[i].step);
        lv_obj_align(b, LV_ALIGN_CENTER, keys[i].x, 30);
    }
    lv_obj_align(ui_label(scr, "hour", F14, C_FAINT), LV_ALIGN_CENTER, -97, 76);
    lv_obj_align(ui_label(scr, "minute", F14, C_FAINT), LV_ALIGN_CENTER, 97, 76);

    al_toggle = ui_pill_btn(scr, "Off", C_SURF2, C_TEXT, alarm_toggle, NULL);
    al_toggle_label = lv_obj_get_child(al_toggle, 0);
    lv_obj_align(al_toggle, LV_ALIGN_CENTER, 0, 138);
    alarm_paint();
}

const app_t app_alarm = {
    .id = "alarm", .name = "Alarm", .icon = &ic_alarm_48, .color = ALARM_COLOR, .create = alarm_create,
};

/* --------------------------------------------------------------- fitness */

#define FIT_COLOR 0xA8DAB5

/* Steps for the last seven days; today is index 6. `day` is the day of the
 * year the last slot belongs to, so a new day can shift everything along. */
static struct {
    int16_t day;
    uint16_t steps[7];
} F = {.day = -1};
static uint8_t fit_saved[sizeof(F)]; /* what flash holds, to skip identical writes */

static lv_obj_t *fit_scr, *fit_bar, *fit_steps, *fit_stats, *fit_bars[7];

static void fitness_paint(void)
{
    if (!fit_scr) return;
    char buf[48];
    lv_color_t acc = ui_accent();
    snprintf(buf, sizeof(buf), "%u", (unsigned)S.steps);
    ui_label_set(fit_steps, buf);
    ui_bar_set(fit_bar, CFG.step_goal ? (int)(S.steps * 100 / CFG.step_goal) : 0);
    unsigned metres = (unsigned)(S.steps * 3 / 4), kcal = (unsigned)(S.steps / 25);
    snprintf(buf, sizeof(buf), "%u.%u km   " LV_SYMBOL_BULLET "   %u kcal", metres / 1000, metres % 1000 / 100, kcal);
    ui_label_set(fit_stats, buf);
    for (int i = 0; i < 7; i++) {
        unsigned v = i == 6 ? S.steps : F.steps[i];
        int h = 6 + (int)(v > CFG.step_goal || !CFG.step_goal ? 54 : v * 54 / CFG.step_goal);
        lv_obj_set_height(fit_bars[i], h);
        lv_obj_set_style_bg_color(fit_bars[i], i == 6 ? acc : C_SURF2, 0);
    }
}

static void fitness_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != fit_scr) return;
    fit_scr = NULL;
}

static void fitness_create(lv_obj_t *scr)
{
    fit_scr = scr;
    lv_obj_add_event_cb(scr, fitness_closed, LV_EVENT_DELETE, NULL);
    lv_color_t acc = ui_accent();

    lv_obj_t *k = ui_label(scr, "STEPS TODAY", F14, acc);
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_TOP_MID, 0, 56);

    fit_steps = ui_label(scr, "", &font_num_big, C_TEXT);
    lv_obj_align(fit_steps, LV_ALIGN_CENTER, 0, -90);

    fit_bar = ui_bar(scr, 280, 5, C_SURF2, acc);
    lv_obj_align(fit_bar, LV_ALIGN_CENTER, 0, -28);

    fit_stats = ui_label(scr, "", F16, C_DIM);
    lv_obj_align(fit_stats, LV_ALIGN_CENTER, 0, -4);

    lv_obj_t *chart = ui_box(scr, 7 * 28, 64);
    lv_obj_align(chart, LV_ALIGN_CENTER, 0, 72);
    for (int i = 0; i < 7; i++) {
        fit_bars[i] = ui_box(chart, 18, 6);
        lv_obj_set_style_radius(fit_bars[i], 0, 0);
        lv_obj_set_style_bg_opa(fit_bars[i], LV_OPA_COVER, 0);
        lv_obj_align(fit_bars[i], LV_ALIGN_BOTTOM_LEFT, 5 + i * 28, 0);
    }
    lv_obj_align(ui_label(scr, "LAST 7 DAYS", F14, C_FAINT), LV_ALIGN_CENTER, 0, 122);
    fitness_paint();
}

const app_t app_fitness = {
    .id = "fitness", .name = "Fitness", .icon = &ic_steps_48, .color = FIT_COLOR, .create = fitness_create,
};

/* ---------------------------------------------------------------- weather */

#define WEATHER_COLOR 0xA8C7FA

static int wx_city_idx;

static const weather_t *wx_current(void)
{
    if (S.weather_city_count > 0) {
        if (wx_city_idx < 0 || wx_city_idx >= S.weather_city_count || !S.weather_cities[wx_city_idx].valid) {
            wx_city_idx = 0;
        }
        if (S.weather_cities[wx_city_idx].valid) return &S.weather_cities[wx_city_idx];
    } else {
        wx_city_idx = 0;
    }
    return &S.weather;
}

static const lv_image_dsc_t *weather_icon_for(const weather_t *w)
{
    const char *t = w->text;
    bool clear = strstr(t, "lear") || strstr(t, "unny") || strstr(t, "Sun");
    return clear ? &ic_sun_48 : &ic_cloud_48;
}

static const char *weather_clothing_tip(const weather_t *w)
{
    bool snowy = strstr(w->text, "now") != NULL;
    if (snowy || w->feels_c <= 4) return "Heavy winter coat";
    int max_pop = 0;
    int n = w->hour_count > WEATHER_HOURS ? WEATHER_HOURS : w->hour_count;
    for (int i = 0; i < n && i < 6; i++) {
        if (w->hour_pop[i] > max_pop) max_pop = w->hour_pop[i];
    }
    if (max_pop >= 55 || strstr(w->text, "ain") || strstr(w->text, "hower") || strstr(w->text, "hunder")) {
        return "Bring an umbrella";
    }
    if (w->feels_c <= 12) return w->wind_kmh >= 22 ? "Windproof jacket" : "Warm jacket";
    if (w->feels_c <= 19) return "Light layer or sweater";
    if (w->feels_c <= 26) return "T-shirt weather";
    return "Light, breathable clothing";
}

static void wx_curve_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    const weather_t *w = wx_current();
    int n = w->hour_count > WEATHER_HOURS ? WEATHER_HOURS : w->hour_count;
    if (!w->valid || n < 2) return;

    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    int pad_x = 12, pad_top = 14, pad_bot = 22;
    int gw = lv_area_get_width(&a) - 2 * pad_x;
    int gh = lv_area_get_height(&a) - pad_top - pad_bot;
    if (gw < 20 || gh < 16) return;

    int lo = w->hour_temp[0], hi = w->hour_temp[0];
    for (int i = 1; i < n; i++) {
        if (w->hour_temp[i] < lo) lo = w->hour_temp[i];
        if (w->hour_temp[i] > hi) hi = w->hour_temp[i];
    }
    int span = hi - lo;
    if (span < 4) { lo -= 2; hi += 2; span = hi - lo; }

    lv_color_t acc = ui_accent();
    /* Precipitation probability bars along the bottom */
    lv_draw_rect_dsc_t bar;
    lv_draw_rect_dsc_init(&bar);
    bar.bg_color = acc;
    bar.bg_opa = LV_OPA_30;
    int bw = gw / n - 4;
    if (bw < 6) bw = 6;
    if (bw > 18) bw = 18;
    for (int i = 0; i < n; i++) {
        int pop = w->hour_pop[i];
        if (pop < 5) continue;
        int bh = (gh * pop) / 140;
        if (bh < 3) bh = 3;
        int bx = a.x1 + pad_x + (gw * i) / (n - 1) - bw / 2;
        int by = a.y1 + pad_top + gh - bh;
        lv_area_t ba = {bx, by, bx + bw, a.y1 + pad_top + gh};
        lv_draw_rect(layer, &bar, &ba);
    }

    /* Temperature curve polyline */
    lv_draw_line_dsc_t ln;
    lv_draw_line_dsc_init(&ln);
    ln.color = acc;
    ln.width = 3;
    ln.round_start = 1;
    ln.round_end = 1;
    for (int i = 0; i < n - 1; i++) {
        int x1 = a.x1 + pad_x + (gw * i) / (n - 1);
        int y1 = a.y1 + pad_top + gh - ((w->hour_temp[i] - lo) * gh) / span;
        int x2 = a.x1 + pad_x + (gw * (i + 1)) / (n - 1);
        int y2 = a.y1 + pad_top + gh - ((w->hour_temp[i + 1] - lo) * gh) / span;
        ln.p1.x = x1; ln.p1.y = y1;
        ln.p2.x = x2; ln.p2.y = y2;
        lv_draw_line(layer, &ln);
    }

    /* Start and periodic points */
    lv_draw_rect_dsc_t pt;
    lv_draw_rect_dsc_init(&pt);
    pt.bg_color = C_TEXT;
    pt.bg_opa = LV_OPA_COVER;
    pt.radius = LV_RADIUS_CIRCLE;
    for (int i = 0; i < n; i += 3) {
        int px = a.x1 + pad_x + (gw * i) / (n - 1);
        int py = a.y1 + pad_top + gh - ((w->hour_temp[i] - lo) * gh) / span;
        lv_area_t pa = {px - 3, py - 3, px + 3, py + 3};
        lv_draw_rect(layer, &pt, &pa);
    }
}

static void weather_fill(lv_obj_t *list);

static void wx_next_city(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_user_data(e);
    if (!list || S.weather_city_count <= 1) return;
    wx_city_idx = (wx_city_idx + 1) % S.weather_city_count;
    weather_fill(list);
}

static void weather_fill(lv_obj_t *list)
{
    lv_obj_clean(list);
    const weather_t *w = wx_current();
    if (!w->valid) {
        lv_obj_t *empty = ui_box(list, 308, 220);
        lv_obj_align(ui_icon(empty, &ic_cloud_48, C_FAINT), LV_ALIGN_CENTER, 0, -48);
        lv_obj_align(ui_label(empty, "No weather yet", F24, C_TEXT), LV_ALIGN_CENTER, 0, 8);
        lv_obj_t *h = ui_label(empty, "Turn on Weather in the Orbit phone app.", F16, C_DIM);
        lv_obj_set_width(h, 280);
        lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(h, LV_ALIGN_CENTER, 0, 56);
        ui_list_refresh(list);
        return;
    }

    char buf[48];
    lv_color_t acc = ui_accent();

    /* Header row: city name (tappable to cycle cities when multiple exist) + weather icon */
    lv_obj_t *hdr = ui_box(list, 308, 48);
    if (S.weather_city_count > 1) {
        lv_obj_add_flag(hdr, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(hdr, wx_next_city, LV_EVENT_SHORT_CLICKED, list);
    }
    char city_u[56];
    if (w->city[0]) {
        int tot = S.weather_city_count > WEATHER_CITIES_MAX ? WEATHER_CITIES_MAX : S.weather_city_count;
        if (tot > 1) snprintf(city_u, sizeof(city_u), "%s  %d/%d", w->city, wx_city_idx + 1, tot);
        else snprintf(city_u, sizeof(city_u), "%s", w->city);
    } else {
        strlcpy(city_u, "WEATHER", sizeof(city_u));
    }
    for (char *p = city_u; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    }
    lv_obj_t *k = ui_label_fit(hdr, city_u, F14, acc, 240);
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_align(ui_icon(hdr, weather_icon_for(w), acc), LV_ALIGN_RIGHT_MID, 0, 0);

    /* Current temperature + condition + H/L + feels-like */
    snprintf(buf, sizeof(buf), "%d\xC2\xB0", w->temp_c);
    ui_label(list, buf, &font_num_big, C_TEXT);
    ui_label_fit(list, w->text[0] ? w->text : "Clear", F28, C_TEXT, 308);

    if (w->feels_c != w->temp_c || w->pressure_hpa > 0) {
        snprintf(buf, sizeof(buf), "Feels %d\xC2\xB0  " LV_SYMBOL_BULLET "  H %d\xC2\xB0  L %d\xC2\xB0", w->feels_c, w->hi_c, w->lo_c);
    } else {
        snprintf(buf, sizeof(buf), "High %d\xC2\xB0   Low %d\xC2\xB0", w->hi_c, w->lo_c);
    }
    ui_label(list, buf, F16, C_DIM);

    /* Clothing tip banner */
    lv_obj_t *tip = ui_box(list, 308, 38);
    lv_obj_set_style_bg_color(tip, C_SURF, 0);
    lv_obj_set_style_bg_opa(tip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(tip, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(tip, 4, 0);
    lv_obj_set_style_border_color(tip, acc, 0);
    lv_obj_set_style_border_opa(tip, LV_OPA_COVER, 0);
    lv_obj_align(ui_label_fit(tip, weather_clothing_tip(w), F16, C_TEXT, 284), LV_ALIGN_LEFT_MID, 12, 0);

    /* 12-hour forecast curve */
    int hc = w->hour_count > WEATHER_HOURS ? WEATHER_HOURS : w->hour_count;
    if (hc >= 2) {
        lv_obj_t *ck = ui_label(list, "NEXT 12 HOURS", F14, C_DIM);
        lv_obj_set_style_text_letter_space(ck, 2, 0);
        lv_obj_set_style_margin_top(ck, 6, 0);

        lv_obj_t *graph = ui_box(list, 308, 106);
        lv_obj_set_style_bg_color(graph, C_SURF, 0);
        lv_obj_set_style_bg_opa(graph, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(graph, wx_curve_draw, LV_EVENT_DRAW_MAIN, NULL);

        int h0 = w->hour_start % 24;
        int hm = (h0 + (hc - 1) / 2) % 24;
        int h11 = (h0 + hc - 1) % 24;
        snprintf(buf, sizeof(buf), "%02d:00", h0);
        lv_obj_align(ui_label(graph, buf, F14, C_DIM), LV_ALIGN_BOTTOM_LEFT, 10, -4);
        if (hc >= 5) {
            snprintf(buf, sizeof(buf), "%02d:00", hm);
            lv_obj_align(ui_label(graph, buf, F14, C_DIM), LV_ALIGN_BOTTOM_MID, 0, -4);
        }
        snprintf(buf, sizeof(buf), "%02d:00", h11);
        lv_obj_align(ui_label(graph, buf, F14, C_DIM), LV_ALIGN_BOTTOM_RIGHT, -10, -4);
    }

    /* Barometer, humidity & wind metrics */
    if (w->pressure_hpa > 0 || w->humidity >= 0 || w->wind_kmh >= 0) {
        lv_obj_t *row = ui_box(list, 308, 72);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, 6, 0);
        lv_obj_set_style_margin_top(row, 4, 0);

        struct { const char *k; char v[20]; char sub[12]; } cols[3] = {0};
        cols[0].k = "BAROMETER";
        if (w->pressure_hpa > 0) {
            snprintf(cols[0].v, sizeof(cols[0].v), "%d", w->pressure_hpa);
            snprintf(cols[0].sub, sizeof(cols[0].sub), "%s",
                     w->pressure_trend > 0 ? "Rising" : (w->pressure_trend < 0 ? "Falling" : "Steady"));
        } else {
            strlcpy(cols[0].v, "--", sizeof(cols[0].v));
            strlcpy(cols[0].sub, "hPa", sizeof(cols[0].sub));
        }
        cols[1].k = "HUMIDITY";
        if (w->humidity >= 0) snprintf(cols[1].v, sizeof(cols[1].v), "%d%%", w->humidity);
        else strlcpy(cols[1].v, "--", sizeof(cols[1].v));
        strlcpy(cols[1].sub, "RH", sizeof(cols[1].sub));
        cols[2].k = "WIND";
        if (w->wind_kmh >= 0) snprintf(cols[2].v, sizeof(cols[2].v), "%d", w->wind_kmh);
        else strlcpy(cols[2].v, "--", sizeof(cols[2].v));
        strlcpy(cols[2].sub, "km/h", sizeof(cols[2].sub));

        for (int i = 0; i < 3; i++) {
            lv_obj_t *box = ui_box(row, 98, 72);
            lv_obj_set_style_bg_color(box, C_SURF, 0);
            lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
            lv_obj_align(ui_label(box, cols[i].k, F14, C_DIM), LV_ALIGN_TOP_LEFT, 8, 6);
            lv_obj_align(ui_label(box, cols[i].v, F24, i == 0 ? acc : C_TEXT), LV_ALIGN_LEFT_MID, 8, 2);
            lv_obj_align(ui_label(box, cols[i].sub, F14, C_DIM), LV_ALIGN_BOTTOM_LEFT, 8, -4);
        }
    }

    ui_list_refresh(list);
}

static void weather_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    if (e == EVT_WEATHER || e == EVT_SETTINGS) weather_fill(user);
}

static void weather_create(lv_obj_t *scr)
{
    lv_obj_t *list = ui_list(scr);
    bus_watch(scr, weather_event, list);
    weather_fill(list);
}

const app_t app_weather = {
    .id = "weather", .name = "Weather", .icon = &ic_cloud_48, .color = WEATHER_COLOR, .create = weather_create,
};

static void weather_tile_open(lv_event_t *e)
{
    LV_UNUSED(e);
    shell_open(&app_weather);
}

static void weather_tile_fill(lv_obj_t *box)
{
    lv_obj_clean(box);
    const weather_t *w = &S.weather;
    if (!w->valid) {
        lv_obj_align(ui_icon(box, &ic_cloud_48, C_FAINT), LV_ALIGN_CENTER, 0, -40);
        lv_obj_align(ui_label(box, "No weather", F24, C_DIM), LV_ALIGN_CENTER, 0, 20);
        return;
    }
    char buf[32];
    lv_color_t acc = ui_accent();
    lv_obj_t *k = ui_label(box, "WEATHER", F14, acc);
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_TOP_LEFT, 74, 72);
    lv_obj_align(ui_icon(box, weather_icon_for(w), acc), LV_ALIGN_TOP_RIGHT, -74, 68);
    snprintf(buf, sizeof(buf), "%d\xC2\xB0", w->temp_c);
    lv_obj_align(ui_label(box, buf, &font_num_hero_light, C_TEXT), LV_ALIGN_TOP_LEFT, 70, 96);
    lv_obj_align(ui_label_fit(box, w->text, F28, C_TEXT, 320), LV_ALIGN_TOP_LEFT, 74, 248);
    snprintf(buf, sizeof(buf), "H %d\xC2\xB0  L %d\xC2\xB0", w->hi_c, w->lo_c);
    lv_obj_align(ui_label(box, buf, F20, C_DIM), LV_ALIGN_TOP_LEFT, 74, 290);
}

static void weather_tile_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    if (e == EVT_WEATHER || e == EVT_SETTINGS) weather_tile_fill(user);
}

void weather_tile_create(lv_obj_t *tile)
{
    lv_obj_t *box = ui_box(tile, SCR, SCR);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, weather_tile_open, LV_EVENT_SHORT_CLICKED, NULL);
    bus_watch(tile, weather_tile_event, box);
    weather_tile_fill(box);
}

/* ------------------------------------------------------------- calculator */

#define CALC_COLOR 0xD0BCFF

static lv_obj_t *ca_display;
static char ca_entry[20];
static double ca_acc;
static char ca_op;
static bool ca_fresh; /* the next digit starts a new number */

static void calc_show(double v)
{
    char buf[20];
    snprintf(buf, sizeof(buf), "%.9g", v);
    lv_label_set_text(ca_display, buf);
}

static void calc_apply(void)
{
    double v = strtod(ca_entry[0] ? ca_entry : "0", NULL);
    switch (ca_op) {
    case '+': ca_acc += v; break;
    case '-': ca_acc -= v; break;
    case 'x': ca_acc *= v; break;
    case '/': ca_acc = v != 0 ? ca_acc / v : 0; break;
    default: ca_acc = v; break;
    }
}

static void calc_key(lv_event_t *e)
{
    char k = (char)(intptr_t)lv_event_get_user_data(e);
    size_t n = strlen(ca_entry);
    if ((k >= '0' && k <= '9') || k == '.') {
        if (ca_fresh) ca_entry[0] = 0, n = 0, ca_fresh = false;
        if (k == '.' && strchr(ca_entry, '.')) return;
        if (n < 11) ca_entry[n] = k, ca_entry[n + 1] = 0; /* as many digits as the display fits */
        lv_label_set_text(ca_display, ca_entry);
    } else if (k == 'C') {
        ca_entry[0] = 0, ca_acc = 0, ca_op = 0, ca_fresh = false;
        lv_label_set_text(ca_display, "0");
    } else {
        /* An operator or equals: fold the number just typed into the total. */
        if (!ca_fresh || k == '=') calc_apply();
        calc_show(ca_acc);
        snprintf(ca_entry, sizeof(ca_entry), "%.9g", ca_acc);
        ca_op = k == '=' ? 0 : k;
        ca_fresh = true;
    }
}

static void calc_create(lv_obj_t *scr)
{
    ca_entry[0] = 0, ca_acc = 0, ca_op = 0, ca_fresh = false;
    ca_display = ui_label(scr, "0", F36, C_TEXT);
    lv_label_set_long_mode(ca_display, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_width(ca_display, 190);
    lv_obj_set_style_text_align(ca_display, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(ca_display, LV_ALIGN_CENTER, 22, -146);
    lv_obj_t *clear = ui_tile(scr, 50, 44, C_SURF2, NULL, NULL);
    lv_obj_add_flag(clear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(clear, calc_key, LV_EVENT_PRESSED, (void *)(intptr_t)'C');
    lv_obj_center(ui_label(clear, "C", F20, C_TEXT));
    lv_obj_align(clear, LV_ALIGN_CENTER, -110, -146);

    static const char keys[16] = {'7', '8', '9', '/', '4', '5', '6', 'x', '1', '2', '3', '-', '0', '.', '=', '+'};
    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    for (int i = 0; i < 16; i++) {
        char k = keys[i];
        bool op = i % 4 == 3, eq = k == '=';
        lv_obj_t *b = ui_tile(scr, 60, 58, eq ? acc : (op ? C_SURF2 : C_SURF), NULL, NULL);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, calc_key, LV_EVENT_PRESSED, (void *)(intptr_t)k);
        lv_obj_set_ext_click_area(b, 2);
        lv_obj_align(b, LV_ALIGN_CENTER, -99 + (i % 4) * 66, -72 + (i / 4) * 64);
        char s[2] = {k, 0};
        lv_obj_center(ui_label(b, s, F24, eq ? on_acc : (op ? acc : C_TEXT)));
    }
}

const app_t app_calc = {
    .id = "calc", .name = "Calculator", .icon = &ic_calc_48, .color = CALC_COLOR, .create = calc_create, .no_clock = true,
};

/* ------------------------------------------------------ background duties */

static void duties(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e != EVT_MINUTE) return;
    struct tm now;
    svc_localtime(&now);

    /* Alarm (only once real time has synced). */
    bool due = svc_time_valid() && A.on && now.tm_hour == A.hour && now.tm_min == A.minute;
    if (due && !A.fired) {
        char buf[16];
        fmt_clock(buf, sizeof(buf), &now, false);
        svc_sound(SND_ALARM);
        shell_alert("Alarm", buf);
    }
    A.fired = due;

    /* Step history: at midnight today's count moves into the week. */
    if (!svc_time_valid()) return;
    if (F.day < 0) F.day = (int16_t)now.tm_yday;
    if (F.day != now.tm_yday) {
        int shift = (now.tm_yday - F.day + 365) % 365;
        if (shift < 1) shift = 1;
        F.steps[6] = (uint16_t)(S.steps > 65535 ? 65535 : S.steps);
        if (shift >= 7) {
            memset(F.steps, 0, sizeof(F.steps));
        } else {
            memmove(&F.steps[0], &F.steps[shift], sizeof(uint16_t) * (size_t)(7 - shift));
            memset(&F.steps[7 - shift], 0, sizeof(uint16_t) * (size_t)shift);
        }
        F.day = (int16_t)now.tm_yday;
        S.steps = 0;
    }
    F.steps[6] = (uint16_t)(S.steps > 65535 ? 65535 : S.steps);
    if (now.tm_min % 10 == 0 && memcmp(&F, fit_saved, sizeof(F)) != 0) {
        svc_kv_save("fit", &F, sizeof(F)); /* a flash commit, so only when something moved */
        memcpy(fit_saved, &F, sizeof(F));
    }
    fitness_paint();
}

/* Called once at boot: restores saved state and keeps the alarm and step
 * history running whether or not their apps are open. */
void duties_init(void)
{
    svc_kv_load("alarm", &A, sizeof(A));
    A.fired = 0;
    if (A.hour > 23 || A.minute > 59) A.hour = 7, A.minute = 0, A.on = 0;
    if (svc_kv_load("fit", &F, sizeof(F))) {
        memcpy(fit_saved, &F, sizeof(F));
        struct tm now;
        svc_localtime(&now);
        /* Carry today's steps across a restart, but not across midnight. */
        if (svc_time_valid() && F.day == now.tm_yday) S.steps = F.steps[6];
    } else {
        F.day = -1;
    }
    bus_watch(lv_layer_top(), duties, NULL);
}

#ifdef ORBIT_SIM
void more_sim_preset(void)
{
    static const uint16_t week[7] = {5210, 8420, 3980, 7120, 9050, 6240, 0};
    memcpy(F.steps, week, sizeof(week));
    A.hour = 7, A.minute = 30, A.on = 1;
}
#endif
