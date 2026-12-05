/* Zune Now Playing (Music), Metro Keys (macro pad), and Phone. */
#include <stdio.h>
#include <string.h>

#include "../ui/ui.h"

/* ----------------------------------------------------- Zune Now Playing */

static lv_obj_t *m_bar, *m_title, *m_artist, *m_play, *m_time, *m_src;
static lv_obj_t *m_art, *m_veil, *m_shuffle, *m_repeat, *m_like;
static lv_obj_t *m_prev, *m_next, *m_down, *m_up;

static void show_if(lv_obj_t *o, bool on)
{
    if (!o) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void toggle_ring(lv_obj_t *btn, bool on)
{
    if (!btn) return;
    lv_color_t acc = ui_accent();
    lv_obj_set_style_bg_color(btn, acc, 0);
    lv_obj_set_style_bg_opa(btn, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(btn, on ? acc : C_DIM, 0);
    ui_icon_set(ui_btn_icon(btn), NULL, on ? ui_on_accent() : C_TEXT);
}

static int music_position(void)
{
    int p = S.media.position_s;
    if (S.media.playing) p += (int)((svc_millis() - S.media.stamp_ms) / 1000);
    if (S.media.duration_s && p > S.media.duration_s) p = S.media.duration_s;
    return p;
}

static void music_tick(void)
{
    bool have = S.media.valid && S.media.title[0];
    char buf[40];
    if (have && S.media.duration_s > 0) {
        int p = music_position();
        ui_bar_set(m_bar, p * 100 / S.media.duration_s);
        snprintf(buf, sizeof(buf), "%d:%02d / %d:%02d", p / 60, p % 60, S.media.duration_s / 60, S.media.duration_s % 60);
    } else {
        ui_bar_set(m_bar, 0);
        buf[0] = 0;
    }
    ui_label_set(m_time, buf);
}

static void music_paint(void)
{
    bool have = S.media.valid && S.media.title[0];
    const lv_image_dsc_t *art = S.media.has_art ? svc_album_art() : NULL;
    if (art) lv_image_set_src(m_art, art);
    show_if(m_art, art != NULL);
    show_if(m_veil, art != NULL);

    lv_color_t fg = art ? lv_color_white() : C_TEXT;
    lv_color_t dim = art ? lv_color_hex(0xCCCCCC) : C_DIM;
    lv_color_t acc = ui_accent();

    ui_label_set(m_title, have ? S.media.title : "nothing playing");
    lv_obj_set_style_text_color(m_title, fg, 0);
    ui_label_set(m_artist, have ? S.media.artist : "Play music on your phone");
    lv_obj_set_style_text_color(m_artist, dim, 0);
    lv_obj_set_style_text_color(m_src, acc, 0);
    lv_obj_set_style_text_color(m_time, dim, 0);
    lv_obj_set_style_bg_color(m_bar, art ? lv_color_hex(0x444444) : C_SURF2, 0);
    lv_obj_t *bar_ind = lv_obj_get_child(m_bar, 0);
    if (bar_ind) lv_obj_set_style_bg_color(bar_ind, acc, 0);
    lv_obj_t *rings[4] = {m_prev, m_next, m_down, m_up};
    for (int i = 0; i < 4; i++) {
        if (!rings[i]) continue;
        lv_obj_set_style_border_color(rings[i], fg, 0);
        ui_icon_set(ui_btn_icon(rings[i]), NULL, fg);
    }

    ui_icon_set(ui_btn_icon(m_play), S.media.playing ? &ic_pause_48 : &ic_play_48, ui_on_accent());
    lv_obj_set_style_bg_color(m_play, acc, 0);
    lv_obj_set_style_border_color(m_play, acc, 0);
    music_tick();

    char buf[48];
    if (S.link.keys_mode) snprintf(buf, sizeof(buf), "COMPUTER MEDIA");
    else if (S.link.status != LINK_CONNECTED) snprintf(buf, sizeof(buf), "NOW PLAYING");
    else if (S.media.volume >= 0 && S.media.app[0]) snprintf(buf, sizeof(buf), "%.16s  " LV_SYMBOL_BULLET "  %d%%", S.media.app, S.media.volume);
    else if (S.media.volume >= 0) snprintf(buf, sizeof(buf), "NOW PLAYING  " LV_SYMBOL_BULLET "  %d%%", S.media.volume);
    else snprintf(buf, sizeof(buf), "NOW PLAYING");
    for (char *p = buf; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    }
    ui_label_set(m_src, buf);

    show_if(m_shuffle, S.media.can_shuffle);
    show_if(m_repeat, S.media.can_repeat);
    show_if(m_like, S.media.can_like);
    toggle_ring(m_shuffle, S.media.shuffle);
    toggle_ring(m_repeat, S.media.repeat);
}

static void music_scrub(lv_event_t *e)
{
    if (!S.media.can_seek) return;
    svc_media_seek(music_position() + (int)(intptr_t)lv_event_get_user_data(e));
    shell_toast((intptr_t)lv_event_get_user_data(e) > 0 ? "+30 s" : "-10 s");
}

static void music_cmd(lv_event_t *e)
{
    svc_media((media_cmd_t)(uintptr_t)lv_event_get_user_data(e));
}

static void music_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_SECOND) music_tick();
    else if (e == EVT_MEDIA || e == EVT_LINK || e == EVT_SETTINGS) music_paint();
}

static void music_create(lv_obj_t *scr)
{
    lv_color_t acc = ui_accent();

    /* Full-bleed darkened album art behind Zune typography. */
    m_art = lv_image_create(scr);
    lv_obj_center(m_art);
    m_veil = ui_box(scr, SCR, SCR);
    lv_obj_remove_flag(m_veil, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(m_veil, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(m_veil, LV_OPA_50, 0);

    /* Left-aligned Zune Now Playing block inside the safe zone */
    m_src = ui_label_fit(scr, "NOW PLAYING", F14, acc, 306);
    lv_obj_set_style_text_letter_space(m_src, 2, 0);
    lv_obj_align(m_src, LV_ALIGN_TOP_LEFT, 80, 76);

    m_title = ui_label_fit(scr, "", F36, C_TEXT, 306);
    lv_obj_align(m_title, LV_ALIGN_TOP_LEFT, 80, 94);

    m_artist = ui_label_fit(scr, "", F20, C_DIM, 306);
    lv_obj_align(m_artist, LV_ALIGN_TOP_LEFT, 80, 138);

    /* Razor-thin 4px horizontal accent scrubber bar */
    m_bar = ui_bar(scr, 306, 4, C_SURF2, acc);
    lv_obj_align(m_bar, LV_ALIGN_TOP_LEFT, 80, 172);

    m_time = ui_label(scr, "", F14, C_DIM);
    lv_obj_align(m_time, LV_ALIGN_TOP_LEFT, 80, 182);

    /* Classic WP8 / Zune 2px ringed transport icons */
    m_prev = ui_ring_btn(scr, 72, &ic_prev_48, C_TEXT, music_cmd, (void *)MEDIA_PREV);
    lv_obj_align(m_prev, LV_ALIGN_CENTER, -110, 32);
    m_play = ui_round_btn(scr, 98, acc, &ic_play_48, ui_on_accent(), music_cmd, (void *)MEDIA_TOGGLE);
    lv_obj_align(m_play, LV_ALIGN_CENTER, 0, 32);
    m_next = ui_ring_btn(scr, 72, &ic_next_48, C_TEXT, music_cmd, (void *)MEDIA_NEXT);
    lv_obj_align(m_next, LV_ALIGN_CENTER, 110, 32);

    lv_obj_add_event_cb(m_prev, music_scrub, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)-10);
    lv_obj_add_event_cb(m_next, music_scrub, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)30);

    /* Bottom compact WP8 ringed action strip: shuffle / vol- / like / vol+ / repeat */
    m_shuffle = ui_ring_btn(scr, 44, &ic_shuffle_28, C_DIM, music_cmd, (void *)MEDIA_SHUFFLE);
    lv_obj_align(m_shuffle, LV_ALIGN_CENTER, -118, 126);
    m_down = ui_ring_btn(scr, 50, &ic_vol_down_28, C_TEXT, music_cmd, (void *)MEDIA_VOL_DOWN);
    lv_obj_align(m_down, LV_ALIGN_CENTER, -60, 134);
    m_like = ui_ring_btn(scr, 44, &ic_heart_28, C_DIM, music_cmd, (void *)MEDIA_LIKE);
    lv_obj_align(m_like, LV_ALIGN_CENTER, 0, 138);
    m_up = ui_ring_btn(scr, 50, &ic_vol_up_28, C_TEXT, music_cmd, (void *)MEDIA_VOL_UP);
    lv_obj_align(m_up, LV_ALIGN_CENTER, 60, 134);
    m_repeat = ui_ring_btn(scr, 44, &ic_repeat_28, C_DIM, music_cmd, (void *)MEDIA_REPEAT);
    lv_obj_align(m_repeat, LV_ALIGN_CENTER, 118, 126);

    bus_watch(scr, music_event, NULL);
    music_paint();
}

const app_t app_music = {
    .id = "music", .name = "Music", .icon = &ic_music_48, .color = 0xE6007E, .create = music_create,
};

/* ------------------------------------------------------------ Metro Keys */

#define KEYS_PER_PAGE 7

static lv_obj_t *k_scr, *k_status;
static bool k_enabled_here;

static const lv_image_dsc_t *macro_icon(const macro_t *m)
{
    if (m->type != MACRO_MEDIA) return NULL;
    switch (m->usage) {
    case 0x00CD: return &ic_play_48;
    case 0x00B5: return &ic_next_48;
    case 0x00B6: return &ic_prev_48;
    case 0x00E9: return &ic_vol_up_48;
    case 0x00EA: return &ic_vol_down_48;
    default: return NULL;
    }
}

static void key_pressed(lv_event_t *e)
{
    macro_fire((int)(intptr_t)lv_event_get_user_data(e));
    if (CFG.sound) svc_sound(SND_TAP);
}

static void keys_paint_status(void)
{
    if (!k_status) return;
    if (S.link.keys_mode && S.link.status == LINK_CONNECTED) {
        ui_label_set(k_status, S.link.name[0] ? S.link.name : "Connected");
        lv_obj_set_style_text_color(k_status, ui_accent(), 0);
    } else {
        ui_label_set(k_status, "Pair \"Orbit Keys\"");
        lv_obj_set_style_text_color(k_status, C_DIM, 0);
    }
}

/* Sharp 0px Metro macro tile grid (7 tiles per page: hero wide key + 2x3 grid). */
static void keys_page(lv_obj_t *parent, int first)
{
    lv_obj_t *pg = ui_box(parent, SCR, SCR);
    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();

    lv_obj_t *wrap = ui_box(pg, 324, 304);
    lv_obj_align(wrap, LV_ALIGN_CENTER, 0, 14);
    lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(wrap, 6, 0);
    lv_obj_set_style_pad_column(wrap, 6, 0);

    for (int i = 0; i < KEYS_PER_PAGE; i++) {
        int idx = first + i;
        if (idx >= MACRO_MAX || !MACROS[idx].label[0]) continue;
        const macro_t *m = &MACROS[idx];
        bool hero = (i == 0);
        int w = hero ? 324 : 104;
        int h = hero ? 84 : 100;
        lv_color_t bg = hero ? acc : C_SURF;
        lv_color_t fg = hero ? on_acc : C_TEXT;

        lv_obj_t *b = ui_tile(wrap, w, h, bg, NULL, NULL);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, key_pressed, LV_EVENT_PRESSED, (void *)(intptr_t)idx);

        const lv_image_dsc_t *icon = macro_icon(m);
        if (icon) {
            lv_obj_t *ic = ui_icon(b, icon, fg);
            lv_image_set_scale(ic, hero ? 220 : 180);
            lv_obj_align(ic, hero ? LV_ALIGN_LEFT_MID : LV_ALIGN_CENTER, hero ? 20 : 0, hero ? 0 : -12);
            lv_obj_t *lb = ui_label_fit(b, m->label, hero ? F24 : F14, fg, hero ? 220 : 92);
            if (hero) lv_obj_align(lb, LV_ALIGN_LEFT_MID, 80, 0);
            else lv_obj_align(lb, LV_ALIGN_BOTTOM_LEFT, 8, -6);
        } else {
            lv_obj_t *lb = ui_label_fit(b, m->label, hero ? F28 : F20, fg, w - 16);
            lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_center(lb);
        }
    }
}

static void keys_build(lv_obj_t *pager)
{
    lv_obj_clean(pager);
    for (int first = 0; first < MACRO_MAX; first += KEYS_PER_PAGE) keys_page(pager, first);
}

static void keys_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    if (e == EVT_LINK) keys_paint_status();
    if (e == EVT_MACROS) keys_build(user);
}

static void keys_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != k_scr) return;
    k_scr = k_status = NULL;
    if (k_enabled_here) svc_link_keys_mode(false);
    k_enabled_here = false;
}

static void keys_create(lv_obj_t *scr)
{
    k_scr = scr;
    lv_obj_t *pager = ui_box(scr, SCR, SCR);
    lv_obj_add_flag(pager, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ONE);
    lv_obj_set_scroll_dir(pager, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(pager, LV_SCROLL_SNAP_CENTER);
    lv_obj_set_scrollbar_mode(pager, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(pager, LV_FLEX_FLOW_COLUMN);
    keys_build(pager);

    k_status = ui_label_fit(scr, "", F14, C_DIM, 200);
    lv_obj_set_style_text_align(k_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(k_status, LV_ALIGN_TOP_MID, 0, 26);

    lv_obj_add_event_cb(scr, keys_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, keys_event, pager);

    k_enabled_here = !S.link.keys_mode;
    if (k_enabled_here) svc_link_keys_mode(true);
    keys_paint_status();
}

const app_t app_keys = {
    .id = "keys", .name = "Keys", .icon = &ic_keys_48, .color = 0x1BA1E2, .create = keys_create,
    .keep_awake = true, .no_clock = true,
};

/* ----------------------------------------------------------- Metro Phone */

static lv_obj_t *p_scr, *p_state, *p_hint, *p_find, *p_find_label;
static bool p_ringing;

static void phone_paint(void)
{
    static const char *const kinds[] = {"", "iPhone", "Android", "Keyboard"};
    bool up = S.link.status == LINK_CONNECTED && !S.link.keys_mode;
    char buf[80];
    if (up) snprintf(buf, sizeof(buf), "%s", S.link.name[0] ? S.link.name : kinds[S.link.peer]);
    else snprintf(buf, sizeof(buf), "%s", S.link.keys_mode ? "Keyboard mode" : "Not connected");
    ui_label_set(p_state, buf);
    lv_obj_set_style_text_color(p_state, up ? C_TEXT : C_DIM, 0);

    if (up && S.phone.known) {
        snprintf(buf, sizeof(buf), "Phone battery %d%%%s\n%d notification%s", S.phone.percent,
                 S.phone.charging ? ", charging" : "", S.notif_count, S.notif_count == 1 ? "" : "s");
    } else if (up) snprintf(buf, sizeof(buf), "%d notification%s", S.notif_count, S.notif_count == 1 ? "" : "s");
    else if (S.link.keys_mode) snprintf(buf, sizeof(buf), "Turn off Keys to reconnect your phone");
    else snprintf(buf, sizeof(buf), "iPhone: Bluetooth > Orbit\nAndroid: Orbit companion app");
    ui_label_set(p_hint, buf);

    bool can_find = up && S.link.peer == PEER_ANDROID;
    lv_color_t acc = ui_accent();
    lv_obj_set_style_bg_color(p_find, acc, 0);
    lv_obj_set_style_bg_opa(p_find, p_ringing ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(p_find, p_ringing ? acc : (can_find ? C_TEXT : C_FAINT), 0);
    ui_icon_set(ui_btn_icon(p_find), NULL, p_ringing ? ui_on_accent() : (can_find ? C_TEXT : C_FAINT));
    ui_label_set(p_find_label, p_ringing ? "Ringing" : "Find phone");
}

static void phone_find(lv_event_t *e)
{
    LV_UNUSED(e);
    if (S.link.status != LINK_CONNECTED || S.link.peer != PEER_ANDROID) {
        shell_toast(S.link.peer == PEER_IPHONE ? "Not available on iPhone" : "Phone not connected");
        return;
    }
    p_ringing = !p_ringing;
    svc_find_phone(p_ringing);
    phone_paint();
}

static void phone_notifs(lv_event_t *e)
{
    LV_UNUSED(e);
    shell_home();
    shell_show_tile(HOME_ACTION_COL, HOME_ACTION_ROW);
}

static void phone_dnd(lv_event_t *e)
{
    LV_UNUSED(e);
    CFG.dnd = !CFG.dnd;
    settings_changed();
    shell_toast(CFG.dnd ? "Quiet hours on" : "Quiet hours off");
}

static void phone_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_LINK || e == EVT_NOTIF) phone_paint();
}

static void phone_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != p_scr) return;
    p_scr = NULL;
    if (p_ringing) svc_find_phone(false);
    p_ringing = false;
}

static lv_obj_t *phone_action(lv_obj_t *scr, const lv_image_dsc_t *icon, const char *text, int x, lv_event_cb_t cb,
                              lv_obj_t **label)
{
    lv_obj_t *b = ui_ring_btn(scr, 76, icon, C_TEXT, cb, NULL);
    lv_obj_align(b, LV_ALIGN_CENTER, x, 64);
    lv_obj_t *l = ui_label(scr, text, F14, C_DIM);
    lv_obj_align(l, LV_ALIGN_CENTER, x, 118);
    if (label) *label = l;
    return b;
}

static void phone_create(lv_obj_t *scr)
{
    p_scr = scr;
    lv_obj_t *k = ui_label(scr, "PHONE", F14, ui_accent());
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_TOP_LEFT, 80, 78);

    p_state = ui_label_fit(scr, "", F36, C_TEXT, 306);
    lv_obj_align(p_state, LV_ALIGN_TOP_LEFT, 80, 98);

    p_hint = ui_label(scr, "", F16, C_DIM);
    lv_obj_set_width(p_hint, 306);
    lv_obj_align(p_hint, LV_ALIGN_TOP_LEFT, 80, 148);

    p_find = phone_action(scr, &ic_target_48, "Find phone", -104, phone_find, &p_find_label);
    phone_action(scr, &ic_bell_48, "Alerts", 0, phone_notifs, NULL);
    phone_action(scr, &ic_moon_48, "Quiet", 104, phone_dnd, NULL);

    lv_obj_add_event_cb(scr, phone_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, phone_event, NULL);
    phone_paint();
}

const app_t app_phone = {
    .id = "phone", .name = "Phone", .icon = &ic_phone_48, .color = 0x00A300, .create = phone_create,
};
