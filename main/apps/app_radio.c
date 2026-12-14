/* Internet Radio: Wi-Fi streaming MP3/AAC player with circular bezel reactive
 * equalizer and ICY Now Playing metadata. Stations sync from Orbit phone app. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../ui/ui.h"

static lv_obj_t *r_scr, *r_list_wrap, *r_list, *r_play_wrap, *r_eq;
static lv_obj_t *r_status, *r_station, *r_track, *r_play, *r_prev, *r_next, *r_vdown, *r_vup, *r_stations;
static lv_timer_t *r_vol_timer;
static bool r_in_player, r_vol_dirty;
static uint8_t r_bands[RADIO_BANDS];
static uint32_t r_pulse_step;

static void radio_list_rebuild(void);
static void radio_player_paint(void);

static void vol_flush(void)
{
    if (r_vol_timer) {
        lv_timer_delete(r_vol_timer);
        r_vol_timer = NULL;
    }
    if (r_vol_dirty) {
        r_vol_dirty = false;
        settings_changed();
    }
}

static void vol_save_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    r_vol_timer = NULL;
    if (r_vol_dirty) {
        r_vol_dirty = false;
        settings_changed();
    }
}

static void show_view(bool player)
{
    r_in_player = player;
    if (!r_list_wrap || !r_play_wrap) return;
    if (player) {
        lv_obj_add_flag(r_list_wrap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(r_play_wrap, LV_OBJ_FLAG_HIDDEN);
        radio_player_paint();
        if (r_eq) lv_obj_invalidate(r_eq);
    } else {
        lv_obj_add_flag(r_play_wrap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(r_list_wrap, LV_OBJ_FLAG_HIDDEN);
        radio_list_rebuild();
    }
}

static void eq_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    float cx = (float)(a.x1 + SCR_C);
    float cy = (float)(a.y1 + SCR_C);

    lv_color_t acc = ui_accent();
    bool playing = S.radio.status == RADIO_PLAYING;
    bool connecting = S.radio.status == RADIO_CONNECTING;

    const int rays = 32;
    const float r_out = 228.0f;
    const float two_pi = 6.28318530718f;

    for (int i = 0; i < rays; i++) {
        float ang = -1.5707963f + two_pi * (float)i / (float)rays;
        float ca = cosf(ang), sa = sinf(ang);
        float len = 4.0f;
        lv_opa_t opa = LV_OPA_30;

        if (playing) {
            int bi = i < RADIO_BANDS ? i : (rays - 1 - i);
            float v = (float)r_bands[bi] / 100.0f;
            len = 5.0f + v * 23.0f;
            opa = (lv_opa_t)(95 + (int)(v * 160.0f));
        } else if (connecting) {
            int dist = (i - (int)(r_pulse_step % (uint32_t)rays) + rays) % rays;
            if (dist > rays / 2) dist = rays - dist;
            float w = dist < 6 ? (float)(6 - dist) / 6.0f : 0.0f;
            len = 4.0f + w * 14.0f;
            opa = (lv_opa_t)(50 + (int)(w * 160.0f));
        }

        float r_in = r_out - len;
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.color = (playing || connecting) ? acc : C_LINE;
        d.width = (playing && len > 16.0f) ? 5 : 4;
        d.opa = opa;
        d.round_start = 1;
        d.round_end = 1;
        d.p1.x = (int32_t)lroundf(cx + r_in * ca);
        d.p1.y = (int32_t)lroundf(cy + r_in * sa);
        d.p2.x = (int32_t)lroundf(cx + r_out * ca);
        d.p2.y = (int32_t)lroundf(cy + r_out * sa);
        lv_draw_line(layer, &d);
    }
}

static void radio_vis_tick(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!r_scr || !r_in_player || !r_eq) return;
    if (S.radio.status == RADIO_PLAYING) {
        svc_radio_bands(r_bands);
        lv_obj_invalidate(r_eq);
    } else if (S.radio.status == RADIO_CONNECTING) {
        r_pulse_step++;
        lv_obj_invalidate(r_eq);
    }
}

static void radio_player_paint(void)
{
    if (!r_play_wrap) return;
    lv_color_t acc = ui_accent();

    char st[40];
    switch (S.radio.status) {
    case RADIO_PLAYING:
        snprintf(st, sizeof(st), "ON AIR  " LV_SYMBOL_BULLET "  %d%%", CFG.volume);
        break;
    case RADIO_CONNECTING:
        snprintf(st, sizeof(st), "BUFFERING  " LV_SYMBOL_BULLET "  %d%%", CFG.volume);
        break;
    case RADIO_ERROR:
        snprintf(st, sizeof(st), "STREAM ERROR");
        break;
    default:
        snprintf(st, sizeof(st), "STOPPED  " LV_SYMBOL_BULLET "  %d%%", CFG.volume);
        break;
    }
    ui_label_set(r_status, st);
    lv_obj_set_style_text_color(r_status, S.radio.status == RADIO_ERROR ? C_BAD : acc, 0);

    const char *sname = S.radio.station[0] ? S.radio.station : "Radio";
    if (!S.radio.station[0] && S.radio.station_idx >= 0 && S.radio.station_idx < RADIO_COUNT) {
        sname = RADIO_STATIONS[S.radio.station_idx].name;
    }
    ui_label_set(r_station, sname);
    lv_obj_set_style_text_color(r_station, C_TEXT, 0);

    const char *sub = "";
    lv_color_t sub_col = C_DIM;
    if (S.radio.status == RADIO_ERROR && S.radio.error[0]) {
        sub = S.radio.error;
        sub_col = C_BAD;
    } else if (S.radio.track[0]) {
        sub = S.radio.track;
    } else if (S.radio.status == RADIO_CONNECTING) {
        sub = "Connecting over Wi-Fi...";
    } else if (S.radio.station_idx >= 0 && S.radio.station_idx < RADIO_COUNT && RADIO_STATIONS[S.radio.station_idx].genre[0]) {
        sub = RADIO_STATIONS[S.radio.station_idx].genre;
    } else {
        sub = "Tap play to tune in";
    }
    ui_label_set(r_track, sub);
    lv_obj_set_style_text_color(r_track, sub_col, 0);

    bool active = S.radio.status == RADIO_PLAYING || S.radio.status == RADIO_CONNECTING;
    ui_icon_set(ui_btn_icon(r_play), active ? &ic_stop_48 : &ic_play_48, ui_on_accent());
    lv_obj_set_style_bg_color(r_play, acc, 0);
    lv_obj_set_style_border_color(r_play, acc, 0);

    lv_obj_t *rings[4] = {r_prev, r_next, r_vdown, r_vup};
    for (int i = 0; i < 4; i++) {
        if (!rings[i]) continue;
        lv_obj_set_style_border_color(rings[i], C_TEXT, 0);
        ui_icon_set(ui_btn_icon(rings[i]), NULL, C_TEXT);
    }

    if (r_stations) {
        lv_obj_set_style_bg_color(r_stations, C_SURF, 0);
        lv_obj_set_style_border_color(r_stations, C_TEXT, 0);
        lv_obj_t *lbl = lv_obj_get_child(r_stations, 0);
        if (lbl) lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    }
}

static void station_pick_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= RADIO_COUNT) return;
    svc_radio_play(idx);
    show_view(true);
}

static void now_playing_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    show_view(true);
}

static void to_stations_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    show_view(false);
}

static void play_toggle_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (S.radio.status == RADIO_PLAYING || S.radio.status == RADIO_CONNECTING) {
        svc_radio_stop();
        memset(r_bands, 0, sizeof(r_bands));
        if (r_eq) lv_obj_invalidate(r_eq);
    } else if (RADIO_COUNT > 0) {
        int idx = (S.radio.station_idx >= 0 && S.radio.station_idx < RADIO_COUNT) ? S.radio.station_idx : 0;
        svc_radio_play(idx);
    }
}

static void step_station_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    if (RADIO_COUNT <= 0) return;
    int cur = (S.radio.station_idx >= 0 && S.radio.station_idx < RADIO_COUNT) ? S.radio.station_idx : 0;
    int next = (cur + delta + RADIO_COUNT) % RADIO_COUNT;
    svc_radio_play(next);
}

static void vol_step_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int v = (int)CFG.volume + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v != (int)CFG.volume) {
        CFG.volume = (uint8_t)v;
        svc_radio_volume(v);
        r_vol_dirty = true;
        if (r_vol_timer) lv_timer_reset(r_vol_timer);
        else {
            r_vol_timer = lv_timer_create(vol_save_cb, 1000, NULL);
            if (r_vol_timer) lv_timer_set_repeat_count(r_vol_timer, 1);
        }
    }
    radio_player_paint();
}

static void radio_list_rebuild(void)
{
    if (!r_list) return;
    int32_t saved_scroll = lv_obj_get_scroll_y(r_list);
    lv_obj_clean(r_list);
    ui_page_header(r_list, "WI-FI", "radio");

    lv_color_t acc = ui_accent();

    if (S.radio.status == RADIO_PLAYING || S.radio.status == RADIO_CONNECTING) {
        lv_obj_t *np = ui_tile(r_list, LV_PCT(100), 64, acc, now_playing_cb, NULL);
        lv_obj_set_style_pad_hor(np, 14, 0);
        lv_obj_t *k = ui_label(np, S.radio.status == RADIO_PLAYING ? "ON AIR" : "BUFFERING", F14, ui_on_accent());
        lv_obj_set_style_text_letter_space(k, 2, 0);
        lv_obj_align(k, LV_ALIGN_TOP_LEFT, 0, 8);
        lv_obj_t *t = ui_label_fit(np, S.radio.station[0] ? S.radio.station : "Now playing", F24, ui_on_accent(), 252);
        lv_obj_align(t, LV_ALIGN_BOTTOM_LEFT, 0, -8);
    } else if (S.radio.status == RADIO_ERROR && S.radio.error[0]) {
        lv_obj_t *er = ui_tile(r_list, LV_PCT(100), 60, C_SURF, now_playing_cb, NULL);
        lv_obj_set_style_border_side(er, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(er, 4, 0);
        lv_obj_set_style_border_color(er, C_BAD, 0);
        lv_obj_set_style_border_opa(er, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(er, 14, 0);
        lv_obj_t *k = ui_label(er, "STREAM ERROR", F14, C_BAD);
        lv_obj_set_style_text_letter_space(k, 2, 0);
        lv_obj_align(k, LV_ALIGN_TOP_LEFT, 0, 6);
        lv_obj_t *t = ui_label_fit(er, S.radio.error, F16, C_TEXT, 252);
        lv_obj_align(t, LV_ALIGN_BOTTOM_LEFT, 0, -8);
    }

    if (RADIO_COUNT <= 0) {
        lv_obj_t *empty = ui_label(r_list, "No stations saved.\nAdd stations in the\nOrbit phone app.", F20, C_DIM);
        lv_obj_set_style_pad_top(empty, 16, 0);
        ui_list_refresh(r_list);
        return;
    }

    for (int i = 0; i < RADIO_COUNT; i++) {
        bool cur = (S.radio.station_idx == i) &&
                   (S.radio.status == RADIO_PLAYING || S.radio.status == RADIO_CONNECTING);
        lv_obj_t *row = ui_tile(r_list, LV_PCT(100), 68, C_SURF, station_pick_cb, (void *)(intptr_t)i);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(row, 4, 0);
        lv_obj_set_style_border_color(row, cur ? acc : C_LINE, 0);
        lv_obj_set_style_border_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_left(row, 14, 0);
        lv_obj_set_style_pad_right(row, 10, 0);

        lv_obj_t *name = ui_label_fit(row, RADIO_STATIONS[i].name, F24, cur ? acc : C_TEXT, 260);
        lv_obj_align(name, LV_ALIGN_TOP_LEFT, 0, 8);

        const char *g = RADIO_STATIONS[i].genre[0] ? RADIO_STATIONS[i].genre : "Internet radio";
        lv_obj_t *genre = ui_label_fit(row, g, F16, C_DIM, 260);
        lv_obj_align(genre, LV_ALIGN_BOTTOM_LEFT, 0, -8);
    }
    ui_list_refresh(r_list);
    if (saved_scroll > 0) lv_obj_scroll_to_y(r_list, saved_scroll, LV_ANIM_OFF);
}

static void radio_refresh_async(void *arg)
{
    LV_UNUSED(arg);
    if (!r_scr) return;
    if (r_in_player) {
        radio_player_paint();
        if (r_eq) lv_obj_invalidate(r_eq);
    } else {
        radio_list_rebuild();
    }
}

static void radio_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_RADIO || e == EVT_SETTINGS) lv_async_call(radio_refresh_async, NULL);
}

static void radio_leave(void)
{
    vol_flush();
    if (S.radio.status != RADIO_OFF) svc_radio_stop();
}

static void radio_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != r_scr) return;
    vol_flush();
    if (S.radio.status != RADIO_OFF) svc_radio_stop();
    r_scr = r_list_wrap = r_list = r_play_wrap = r_eq = NULL;
    r_status = r_station = r_track = r_play = r_prev = r_next = r_vdown = r_vup = r_stations = NULL;
    r_in_player = false;
    memset(r_bands, 0, sizeof(r_bands));
}

static bool radio_back(void)
{
    if (r_in_player) {
        show_view(false);
        return true;
    }
    return false;
}

static void radio_create(lv_obj_t *scr)
{
    r_scr = scr;
    r_in_player = false;
    r_vol_dirty = false;
    memset(r_bands, 0, sizeof(r_bands));
    lv_obj_add_event_cb(scr, radio_closed, LV_EVENT_DELETE, NULL);

    /* View 1: Station list */
    r_list_wrap = ui_box(scr, SCR, SCR);
    r_list = ui_list(r_list_wrap);

    /* View 2: Now Playing + circular bezel reactive equalizer */
    r_play_wrap = ui_box(scr, SCR, SCR);
    lv_obj_add_flag(r_play_wrap, LV_OBJ_FLAG_HIDDEN);

    r_eq = ui_box(r_play_wrap, SCR, SCR);
    lv_obj_remove_flag(r_eq, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r_eq, eq_draw, LV_EVENT_DRAW_MAIN, NULL);

    lv_color_t acc = ui_accent();

    r_status = ui_label_fit(r_play_wrap, "STOPPED", F14, acc, 240);
    lv_obj_set_style_text_letter_space(r_status, 2, 0);
    lv_obj_set_style_text_align(r_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(r_status, LV_ALIGN_TOP_MID, 0, 74);

    r_station = ui_label_fit(r_play_wrap, "", F28, C_TEXT, 268);
    lv_obj_set_style_text_align(r_station, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(r_station, LV_ALIGN_TOP_MID, 0, 102);

    r_track = ui_label(r_play_wrap, "", F20, C_DIM);
    lv_obj_set_width(r_track, 272);
    lv_label_set_long_mode(r_track, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(r_track, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(r_track, LV_ALIGN_TOP_MID, 0, 144);

    r_prev = ui_ring_btn(r_play_wrap, 64, &ic_prev_28, C_TEXT, step_station_cb, (void *)(intptr_t)-1);
    lv_obj_align(r_prev, LV_ALIGN_CENTER, -96, 16);

    r_play = ui_round_btn(r_play_wrap, 88, acc, &ic_play_48, ui_on_accent(), play_toggle_cb, NULL);
    lv_obj_align(r_play, LV_ALIGN_CENTER, 0, 16);

    r_next = ui_ring_btn(r_play_wrap, 64, &ic_next_28, C_TEXT, step_station_cb, (void *)(intptr_t)1);
    lv_obj_align(r_next, LV_ALIGN_CENTER, 96, 16);

    r_vdown = ui_ring_btn(r_play_wrap, 52, &ic_vol_down_28, C_TEXT, vol_step_cb, (void *)(intptr_t)-10);
    lv_obj_set_ext_click_area(r_vdown, 6);
    lv_obj_align(r_vdown, LV_ALIGN_CENTER, -106, 118);

    r_stations = ui_pill_btn(r_play_wrap, "Stations", C_SURF, C_TEXT, to_stations_cb, NULL);
    lv_obj_set_style_pad_hor(r_stations, 16, 0);
    lv_obj_set_ext_click_area(r_stations, 4);
    lv_obj_align(r_stations, LV_ALIGN_CENTER, 0, 118);

    r_vup = ui_ring_btn(r_play_wrap, 52, &ic_vol_up_28, C_TEXT, vol_step_cb, (void *)(intptr_t)10);
    lv_obj_set_ext_click_area(r_vup, 6);
    lv_obj_align(r_vup, LV_ALIGN_CENTER, 106, 118);

    bus_watch(scr, radio_event, NULL);
    ui_timer_visual(scr, radio_vis_tick, 50, NULL);

    if (S.radio.status == RADIO_PLAYING || S.radio.status == RADIO_CONNECTING) {
        show_view(true);
    } else {
        show_view(false);
    }
}

const app_t app_radio = {
    .id = "radio",
    .name = "Radio",
    .icon = &ic_music_48,
    .color = 0x1BA1E2,
    .create = radio_create,
    .leave = radio_leave,
    .back = radio_back,
    .keep_awake = true,
    .no_clock = true,
};
