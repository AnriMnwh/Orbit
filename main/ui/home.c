/* Windows Phone 8 / 10 Mobile home panes:
 *   - Action Center (0, 0): status + 4-across expandable quick toggles + flat sliders + live notifications
 *   - Start Screen  (0, 2): multi-size WP8/W10M Live Tile mosaic + pinned small shortcuts
 *   - All Apps      (1, 2): alphabetical [a][b][c] list + 4x4 alphabet jump grid overlay
 */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "ui.h"

/* ---------------------------------------------------- W10M Action Center */

enum {
    Q_SLEEP, Q_AOD, Q_DND, Q_SETTINGS,
    Q_TORCH, Q_SAVER, Q_BEDTIME, Q_THEATRE,
    Q_LOCK, Q_FIND, Q_KEYS, Q_WIFI,
    Q_COUNT,
};

static lv_obj_t *ac_tile, *ac_batt, *ac_link, *ac_bri, *ac_vol;
static lv_obj_t *ac_btn[Q_COUNT], *ac_more_box, *ac_exp_lbl, *ac_notifs;
static bool ac_expanded, ac_ringing, ac_dirty, ac_notif_dirty;

static bool pane_live(lv_obj_t *tile)
{
    return tile && S.display == DISPLAY_ACTIVE && lv_tileview_get_tile_active(lv_obj_get_parent(tile)) == tile;
}

static bool quick_state(int id)
{
    switch (id) {
    case Q_DND: return CFG.dnd;
    case Q_BEDTIME: return CFG.bedtime;
    case Q_FIND: return ac_ringing;
    case Q_SAVER: return CFG.saver;
    case Q_AOD: return CFG.aod_mode != AOD_OFF;
    case Q_KEYS: return S.link.keys_mode;
    case Q_WIFI: return S.wifi.connected || S.wifi.joining;
    default: return false;
    }
}

static void ac_refresh(void)
{
    if (!ac_tile) return;
    ac_dirty = false;
    char buf[48];
    if (S.batt.percent < 0) snprintf(buf, sizeof(buf), "--%%");
    else snprintf(buf, sizeof(buf), "%d%%%s", S.batt.percent, S.batt.charging ? " CHG" : "");
    ui_label_set(ac_batt, buf);

    if (S.link.keys_mode) snprintf(buf, sizeof(buf), "Keys mode");
    else if (S.link.status == LINK_CONNECTED) snprintf(buf, sizeof(buf), "%s", S.link.name[0] ? S.link.name : "Connected");
    else snprintf(buf, sizeof(buf), "No phone");
    ui_label_set(ac_link, buf);

    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    for (int i = 0; i < Q_COUNT; i++) {
        if (!ac_btn[i]) continue;
        bool on = quick_state(i);
        lv_obj_set_style_bg_color(ac_btn[i], on ? acc : C_SURF, 0);
        lv_obj_t *ic = lv_obj_get_child(ac_btn[i], 0);
        lv_obj_t *lb = lv_obj_get_child(ac_btn[i], 1);
        if (ic) ui_icon_set(ic, NULL, on ? on_acc : C_TEXT);
        if (lb) lv_obj_set_style_text_color(lb, on ? on_acc : C_DIM, 0);
    }
    if (ac_bri) {
        lv_slider_set_value(ac_bri, CFG.brightness, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(ac_bri, acc, LV_PART_INDICATOR);
    }
    if (ac_vol) {
        lv_slider_set_value(ac_vol, CFG.volume, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(ac_vol, acc, LV_PART_INDICATOR);
    }
}

static void quick_tap(lv_event_t *e)
{
    static const char *const aod[AOD_COUNT] = {"Always-on off", "Always-on clock", "Always-on photos"};
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    switch (id) {
    case Q_SLEEP:
        shell_home();
        shell_rest();
        return;
    case Q_DND:
        CFG.dnd = !CFG.dnd;
        shell_toast(CFG.dnd ? "Quiet hours on" : "Quiet hours off");
        break;
    case Q_BEDTIME:
        CFG.bedtime = !CFG.bedtime;
        if (!CFG.bedtime) shell_toast("Bedtime off");
        break;
    case Q_THEATRE:
        S.theatre = true;
        break;
    case Q_TORCH: shell_open(app_find("torch")); return;
    case Q_FIND:
        if (S.link.status != LINK_CONNECTED || S.link.peer != PEER_ANDROID) {
            shell_toast(S.link.peer == PEER_IPHONE ? "Not available on iPhone" : "Phone not connected");
            return;
        }
        ac_ringing = !ac_ringing;
        svc_find_phone(ac_ringing);
        ac_refresh();
        return;
    case Q_SAVER:
        CFG.saver = !CFG.saver;
        shell_toast(CFG.saver ? "Battery saver on" : "Battery saver off");
        break;
    case Q_LOCK:
        S.touch_lock = true;
        break;
    case Q_AOD:
        CFG.aod_mode = (uint8_t)((CFG.aod_mode + 1) % AOD_COUNT);
        shell_toast(aod[CFG.aod_mode]);
        break;
    case Q_KEYS: svc_link_keys_mode(!S.link.keys_mode); return;
    case Q_WIFI:
        if (!svc_configured(HAS_WIFI)) {
            settings_open_page("wifi");
            return;
        }
        svc_wifi_enable(!(S.wifi.connected || S.wifi.joining));
        shell_toast(S.wifi.connected || S.wifi.joining ? "Wi-Fi off" : "Wi-Fi on");
        return;
    case Q_SETTINGS: shell_open(app_find("settings")); return;
    }
    settings_changed();
}

static void quick_hold(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    switch (id) {
    case Q_WIFI: settings_open_page("wifi"); break;
    case Q_KEYS: settings_open_page("bt"); break;
    case Q_AOD: settings_open_page("display"); break;
    case Q_DND:
    case Q_BEDTIME: settings_open_page("sound"); break;
    case Q_SAVER: settings_open_page("battery"); break;
    default: break;
    }
}

static void quick_brightness(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target_obj(e);
    CFG.brightness = (uint8_t)lv_slider_get_value(s);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) settings_changed();
    else svc_brightness(CFG.brightness);
}

static void quick_volume(lv_event_t *e)
{
    lv_obj_t *s = lv_event_get_target_obj(e);
    CFG.volume = (uint8_t)lv_slider_get_value(s);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        settings_changed();
        if (CFG.sound && CFG.volume > 0) svc_sound(SND_TAP);
    }
}

/* Sharp 0px Metro slider row (icon + flat track + accent bar + crisp square thumb). */
static lv_obj_t *metro_slider_row(lv_obj_t *parent, const lv_image_dsc_t *icon, int min, lv_event_cb_t cb)
{
    lv_obj_t *row = ui_box(parent, 308, 34);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 14, 0);
    ui_icon(row, icon, C_DIM);

    lv_obj_t *s = lv_slider_create(row);
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, 260, 6);
    lv_slider_set_range(s, min, 100);
    lv_obj_set_style_bg_color(s, C_SURF2, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, ui_accent(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, C_TEXT, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_pad_ver(s, 8, LV_PART_KNOB);
    lv_obj_set_style_pad_hor(s, 4, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 14);
    lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s, cb, LV_EVENT_RELEASED, NULL);
    return s;
}

static void ac_toggle_expand(lv_event_t *e)
{
    LV_UNUSED(e);
    ac_expanded = !ac_expanded;
    if (ac_expanded) lv_obj_remove_flag(ac_more_box, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ac_more_box, LV_OBJ_FLAG_HIDDEN);
    ui_label_set(ac_exp_lbl, ac_expanded ? "Collapse" : "Expand");
}

/* ---- notifications inside Action Center ---- */

static uint32_t card_id(lv_obj_t *card)
{
    return (uint32_t)(uintptr_t)lv_obj_get_user_data(card);
}

static bool card_dragged;

static void card_event(lv_event_t *e)
{
    lv_obj_t *card = lv_event_get_target_obj(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    int tx = lv_obj_get_style_translate_x(card, 0);

    if (code == LV_EVENT_PRESSED) {
        card_dragged = false;
    } else if (code == LV_EVENT_PRESSING && indev && !lv_indev_get_scroll_obj(indev)) {
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        tx += v.x;
        if (LV_ABS(tx) < 6 && LV_ABS(v.x) <= LV_ABS(v.y)) return;
        card_dragged = true;
        lv_obj_set_style_translate_x(card, tx, 0);
        lv_obj_set_style_opa(card, (lv_opa_t)(255 - LV_MIN(LV_ABS(tx), 200)), 0);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (LV_ABS(tx) > 110) {
            uint32_t id = card_id(card);
            svc_notif_dismiss(id);
            notif_remove(id);
        } else if (tx != 0) {
            lv_obj_set_style_translate_x(card, 0, 0);
            lv_obj_set_style_opa(card, LV_OPA_COVER, 0);
        }
    } else if (code == LV_EVENT_SHORT_CLICKED && !card_dragged && LV_ABS(tx) < 6) {
        uint32_t id = card_id(card);
        for (int i = 0; i < S.notif_count; i++) {
            if (S.notifs[i].id != id) continue;
            notif_t copy = S.notifs[i];
            shell_notification(&copy);
            return;
        }
    }
}

static void notif_clear_all(lv_event_t *e)
{
    LV_UNUSED(e);
    for (int i = 0; i < S.notif_count; i++) svc_notif_dismiss(S.notifs[i].id);
    notif_clear();
}

static void ago(char *buf, size_t len, time_t when)
{
    long d = (long)(svc_time() - when);
    if (d < 60) snprintf(buf, len, "now");
    else if (d < 3600) snprintf(buf, len, "%ldm", d / 60);
    else if (d < 86400) snprintf(buf, len, "%ldh", d / 3600);
    else snprintf(buf, len, "%ldd", d / 86400);
}

static void ac_notifs_rebuild(void)
{
    if (!ac_notifs) return;
    ac_notif_dirty = false;
    lv_obj_clean(ac_notifs);

    lv_obj_t *hdr = ui_box(ac_notifs, 308, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_label(hdr, "notifications", F24, C_TEXT);
    if (S.notif_count > 0) {
        lv_obj_t *clr = ui_label(hdr, "clear all", F16, ui_accent());
        lv_obj_add_flag(clr, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(clr, 12);
        lv_obj_add_event_cb(clr, notif_clear_all, LV_EVENT_SHORT_CLICKED, NULL);
    }

    if (S.notif_count == 0) {
        lv_obj_t *empty = ui_label(ac_notifs, "No new notifications", F16, C_DIM);
        lv_obj_set_style_margin_top(empty, 8, 0);
        return;
    }

    lv_color_t acc = ui_accent();
    for (int i = 0; i < S.notif_count; i++) {
        const notif_t *n = &S.notifs[i];
        lv_obj_t *item = ui_box(ac_notifs, 308, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(item, C_SURF, 0);
        lv_obj_set_style_bg_opa(item, LV_OPA_COVER, 0);
        lv_obj_set_style_border_side(item, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(item, 4, 0);
        lv_obj_set_style_border_color(item, acc, 0);
        lv_obj_set_style_border_opa(item, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_ver(item, 10, 0);
        lv_obj_set_style_pad_left(item, 12, 0);
        lv_obj_set_style_pad_right(item, 12, 0);
        lv_obj_set_style_pad_row(item, 2, 0);
        lv_obj_set_flex_flow(item, LV_FLEX_FLOW_COLUMN);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(item, (void *)(uintptr_t)n->id);
        lv_obj_add_event_cb(item, card_event, LV_EVENT_ALL, NULL);

        char when[12], head[48];
        ago(when, sizeof(when), n->when);
        snprintf(head, sizeof(head), "%.20s  " LV_SYMBOL_BULLET "  %s", n->app, when);
        for (char *p = head; *p && *p != ' '; p++) {
            if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
        }
        lv_obj_t *app = ui_label_fit(item, head, F14, acc, 278);
        lv_obj_set_style_text_letter_space(app, 1, 0);

        ui_label_fit(item, n->title, F20, C_TEXT, 278);
        if (n->body[0]) {
            lv_obj_t *body = ui_label(item, n->body, F16, C_DIM);
            lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_width(body, 278);
            lv_obj_set_style_max_height(body, 2 * lv_font_get_line_height(F16), 0);
        }
    }
}

static bool ac_notif_pending;
static void ac_notifs_async(void *arg)
{
    LV_UNUSED(arg);
    ac_notif_pending = false;
    if (ac_notifs) ac_notifs_rebuild();
}

static void ac_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_BATTERY || e == EVT_LINK || e == EVT_SETTINGS || e == EVT_WIFI) {
        if (pane_live(ac_tile)) ac_refresh();
        else ac_dirty = true;
    }
    if (e == EVT_NOTIF || e == EVT_MINUTE) {
        if (pane_live(ac_tile)) {
            if (!ac_notif_pending) {
                ac_notif_pending = true;
                lv_async_call(ac_notifs_async, NULL);
            }
        } else {
            ac_notif_dirty = true;
        }
    }
}

static void ac_deleted(lv_event_t *e)
{
    LV_UNUSED(e);
    ac_tile = ac_notifs = ac_bri = ac_vol = ac_more_box = ac_exp_lbl = NULL;
    memset(ac_btn, 0, sizeof(ac_btn));
    ac_notif_pending = false;
}

static lv_obj_t *quick_tile_row(lv_obj_t *parent, int from, int count)
{
    static const lv_image_dsc_t *const icons[Q_COUNT] = {
        [Q_SLEEP] = &ic_power_28,   [Q_AOD] = &ic_clock_28,     [Q_DND] = &ic_moon_28,
        [Q_SETTINGS] = &ic_gear_28, [Q_TORCH] = &ic_torch_28,   [Q_SAVER] = &ic_bolt_28,
        [Q_BEDTIME] = &ic_zzz_28,   [Q_THEATRE] = &ic_half_28,  [Q_LOCK] = &ic_drop_28,
        [Q_FIND] = &ic_target_28,   [Q_KEYS] = &ic_keys_28,     [Q_WIFI] = &ic_wifi_28,
    };
    static const char *const names[Q_COUNT] = {
        "Sleep", "AoD", "Quiet", "Settings",
        "Torch", "Saver", "Bed", "Theatre",
        "Lock", "Find", "Keys", "Wi-Fi",
    };
    lv_obj_t *row = ui_box(parent, 308, 66);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 6, 0);
    for (int i = from; i < from + count && i < Q_COUNT; i++) {
        lv_obj_t *b = ui_tile(row, 72, 66, C_SURF, quick_tap, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, quick_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
        lv_obj_t *ic = ui_icon(b, icons[i], C_TEXT);
        lv_obj_align(ic, LV_ALIGN_TOP_LEFT, 7, 7);
        lv_obj_t *lb = ui_label_fit(b, names[i], F14, C_DIM, 60);
        lv_obj_align(lb, LV_ALIGN_BOTTOM_LEFT, 7, -6);
        ac_btn[i] = b;
    }
    return row;
}

void action_center_create(lv_obj_t *tile)
{
    ac_tile = tile;
    lv_obj_add_event_cb(tile, ac_deleted, LV_EVENT_DELETE, NULL);

    lv_obj_t *col = ui_box(tile, SCR, SCR);
    lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(col, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_left(col, 79, 0);
    lv_obj_set_style_pad_right(col, 79, 0);
    lv_obj_set_style_pad_top(col, 86, 0);
    lv_obj_set_style_pad_bottom(col, 108, 0);
    lv_obj_set_style_pad_row(col, 8, 0);

    /* Top status strip: battery + link + expand toggle */
    lv_obj_t *top = ui_box(col, 308, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ac_batt = ui_label(top, "", F16B, C_TEXT);
    ac_link = ui_label_fit(top, "", F14, C_DIM, 140);
    lv_obj_set_style_text_align(ac_link, LV_TEXT_ALIGN_CENTER, 0);
    ac_exp_lbl = ui_label(top, ac_expanded ? "Collapse" : "Expand", F14, ui_accent());
    lv_obj_add_flag(ac_exp_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(ac_exp_lbl, 12);
    lv_obj_add_event_cb(ac_exp_lbl, ac_toggle_expand, LV_EVENT_SHORT_CLICKED, NULL);

    /* Row 1: 4 primary quick action squares */
    quick_tile_row(col, 0, 4);

    /* Brightness flat bar always visible */
    ac_bri = metro_slider_row(col, &ic_sun_28, 5, quick_brightness);

    /* Expandable drawer: Rows 2-3 + Volume bar */
    ac_more_box = ui_box(col, 308, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ac_more_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ac_more_box, 6, 0);
    quick_tile_row(ac_more_box, 4, 4);
    quick_tile_row(ac_more_box, 8, 4);
    ac_vol = metro_slider_row(ac_more_box, &ic_vol_up_28, 0, quick_volume);
    if (!ac_expanded) lv_obj_add_flag(ac_more_box, LV_OBJ_FLAG_HIDDEN);

    /* Crisp 1px rule separating Quick Actions and Notifications */
    lv_obj_t *rule = ui_box(col, 308, 1);
    lv_obj_set_style_bg_color(rule, C_LINE, 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
    lv_obj_set_style_margin_ver(rule, 4, 0);

    ac_notifs = ui_box(col, 308, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ac_notifs, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ac_notifs, 8, 0);

    bus_watch(tile, ac_event, NULL);
    ac_refresh();
    ac_notifs_rebuild();
}

void quick_create(lv_obj_t *tile) { action_center_create(tile); }
void notifs_create(lv_obj_t *tile) { action_center_create(tile); }

/* ------------------------------------------- WP8 / W10M Start Live Tiles */

static lv_obj_t *st_tile;
static lv_obj_t *st_music_title, *st_music_artist, *st_music_play;
static lv_obj_t *st_steps_val, *st_steps_sub, *st_steps_bar;
static lv_obj_t *st_wx_temp, *st_wx_desc, *st_wx_hilo;
static lv_obj_t *st_tm_val, *st_tm_sub;
static lv_obj_t *st_al_val, *st_al_tag;
static lv_obj_t *st_pet_mood, *st_pet_bar;
static lv_obj_t *st_ag_when, *st_ag_title, *st_ag_place;
static bool st_dirty;

static void start_open_app(lv_event_t *e)
{
    shell_open(app_find(lv_event_get_user_data(e)));
}

static void start_open_apps(lv_event_t *e)
{
    LV_UNUSED(e);
    shell_show_tile(HOME_APPS_COL, HOME_APPS_ROW);
}

static void start_music_toggle(lv_event_t *e)
{
    lv_event_stop_bubbling(e);
    svc_media(MEDIA_TOGGLE);
}

static void start_refresh(void);

static void start_alarm_toggle(lv_event_t *e)
{
    lv_event_stop_bubbling(e);
    char buf[16];
    bool on = false;
    alarm_get(buf, sizeof(buf), &on);
    alarm_set_on(!on);
    start_refresh();
}

static void start_refresh(void)
{
    if (!st_tile) return;
    st_dirty = false;
    char buf[64];

    if (st_music_title) {
        bool have = S.media.valid && S.media.title[0];
        ui_label_set(st_music_title, have ? S.media.title : "Nothing playing");
        ui_label_set(st_music_artist, have ? S.media.artist : "Tap to open music");
        if (st_music_play) ui_icon_set(ui_btn_icon(st_music_play), S.media.playing ? &ic_pause_28 : &ic_play_28, ui_on_accent());
    }
    if (st_steps_val) {
        snprintf(buf, sizeof(buf), "%u", (unsigned)S.steps);
        ui_label_set(st_steps_val, buf);
        int pct = CFG.step_goal ? (int)(S.steps * 100 / CFG.step_goal) : 0;
        ui_bar_set(st_steps_bar, pct);
        if (S.steps >= CFG.step_goal) snprintf(buf, sizeof(buf), "Goal reached");
        else snprintf(buf, sizeof(buf), "%u left", (unsigned)(CFG.step_goal - S.steps));
        ui_label_set(st_steps_sub, buf);
    }
    if (st_wx_temp) {
        if (S.weather.valid) {
            snprintf(buf, sizeof(buf), "%d\xC2\xB0", S.weather.temp_c);
            ui_label_set(st_wx_temp, buf);
            ui_label_set(st_wx_desc, S.weather.text[0] ? S.weather.text : "Clear");
            snprintf(buf, sizeof(buf), "H %d\xC2\xB0  L %d\xC2\xB0", S.weather.hi_c, S.weather.lo_c);
            ui_label_set(st_wx_hilo, buf);
        } else {
            ui_label_set(st_wx_temp, "--\xC2\xB0");
            ui_label_set(st_wx_desc, "No forecast");
            ui_label_set(st_wx_hilo, "Connect phone");
        }
    }
    if (st_tm_val) {
        bool sw = false;
        bool running = timer_ongoing(buf, sizeof(buf), &sw) && !sw;
        ui_label_set(st_tm_val, running ? buf : "05:00");
        ui_label_set(st_tm_sub, running ? "Running" : "Tap to open");
    }
    if (st_al_val) {
        bool on = false;
        alarm_get(buf, sizeof(buf), &on);
        ui_label_set(st_al_val, buf);
        lv_obj_set_style_text_color(st_al_val, on ? C_TEXT : C_FAINT, 0);
        if (st_al_tag) {
            ui_label_set(st_al_tag, on ? "ON" : "OFF");
            lv_obj_set_style_text_color(st_al_tag, on ? ui_accent() : C_FAINT, 0);
        }
    }
    if (st_pet_mood) {
        int pct = 0, mood = 0;
        pet_summary(&pct, &mood);
        ui_label_set(st_pet_mood, pet_command("status"));
        ui_bar_set(st_pet_bar, pct);
    }
    if (st_ag_title) {
        time_t now = svc_time();
        const agenda_item_t *next = NULL;
        for (int i = 0; i < S.agenda_count; i++) {
            if (S.agenda[i].end > now || (S.agenda[i].end <= S.agenda[i].start && S.agenda[i].start + 900 > now)) {
                next = &S.agenda[i];
                break;
            }
        }
        if (next) {
            if (next->all_day) snprintf(buf, sizeof(buf), "ALL DAY");
            else {
                time_t local = next->start + (time_t)CFG.tz_minutes * 60;
                struct tm lt;
                gmtime_r(&local, &lt);
                fmt_clock(buf, sizeof(buf), &lt, false);
            }
            ui_label_set(st_ag_when, buf);
            ui_label_set(st_ag_title, next->title[0] ? next->title : "Busy");
            ui_label_set(st_ag_place, next->place);
        } else {
            ui_label_set(st_ag_when, "AGENDA");
            ui_label_set(st_ag_title, S.agenda_known ? "Schedule clear" : "No calendar");
            ui_label_set(st_ag_place, S.agenda_known ? "Nothing upcoming" : "Connect phone");
        }
    }
}

/* ---- Long-press tile reorder / unpin sheet ---- */

static lv_obj_t *tile_ed_veil;
static int tile_ed_kind;

static void tile_ed_close(lv_event_t *e)
{
    LV_UNUSED(e);
    if (tile_ed_veil) lv_obj_delete_async(tile_ed_veil);
    tile_ed_veil = NULL;
}

static int tile_find_idx(int kind)
{
    for (int i = 0; i < TILE_SLOTS; i++) {
        if (CFG.tiles[i] == kind) return i;
    }
    return -1;
}

static void tile_ed_move(lv_event_t *e)
{
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    int idx = tile_find_idx(tile_ed_kind);
    int n = 0;
    while (n < TILE_SLOTS && CFG.tiles[n] != TILE_NONE) n++;
    if (idx >= 0 && idx + dir >= 0 && idx + dir < n) {
        uint8_t tmp = CFG.tiles[idx];
        CFG.tiles[idx] = CFG.tiles[idx + dir];
        CFG.tiles[idx + dir] = tmp;
        settings_changed();
        tile_ed_close(NULL);
        shell_rebuild_tiles();
    }
}

static void tile_ed_remove(lv_event_t *e)
{
    LV_UNUSED(e);
    int idx = tile_find_idx(tile_ed_kind);
    if (idx >= 0) {
        for (int i = idx; i < TILE_SLOTS - 1; i++) CFG.tiles[i] = CFG.tiles[i + 1];
        CFG.tiles[TILE_SLOTS - 1] = TILE_NONE;
        settings_changed();
        tile_ed_close(NULL);
        shell_rebuild_tiles();
    }
}

static void tile_long_press(lv_event_t *e)
{
    static const char *const names[TILE_KINDS] = {"", "music", "steps", "weather", "timer", "alarm", "pet", "agenda"};
    tile_ed_kind = (int)(intptr_t)lv_event_get_user_data(e);
    int idx = tile_find_idx(tile_ed_kind);
    if (idx < 0) return;
    int n = 0;
    while (n < TILE_SLOTS && CFG.tiles[n] != TILE_NONE) n++;

    tile_ed_close(NULL);
    tile_ed_veil = ui_box(lv_layer_top(), SCR, SCR);
    lv_obj_set_style_bg_color(tile_ed_veil, C_BG, 0);
    lv_obj_set_style_bg_opa(tile_ed_veil, LV_OPA_COVER, 0);
    lv_obj_add_flag(tile_ed_veil, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *k = ui_label(tile_ed_veil, "LIVE TILE", F14, ui_accent());
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_TOP_MID, 0, 68);
    lv_obj_align(ui_label(tile_ed_veil, names[tile_ed_kind], F36, C_TEXT), LV_ALIGN_TOP_MID, 0, 88);

    lv_obj_t *row = ui_box(tile_ed_veil, 260, 52);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, -4);
    lv_obj_t *up = ui_flat_btn(row, "Up", false, idx > 0 ? tile_ed_move : NULL, (void *)(intptr_t)-1);
    lv_obj_set_flex_grow(up, 1);
    if (idx == 0) lv_obj_set_style_opa(up, LV_OPA_40, 0);
    lv_obj_t *dn = ui_flat_btn(row, "Down", false, idx < n - 1 ? tile_ed_move : NULL, (void *)(intptr_t)1);
    lv_obj_set_flex_grow(dn, 1);
    if (idx >= n - 1) lv_obj_set_style_opa(dn, LV_OPA_40, 0);

    lv_obj_t *rm = ui_pill_btn(tile_ed_veil, "Unpin tile", C_BAD, lv_color_white(), tile_ed_remove, NULL);
    lv_obj_set_width(rm, 260);
    lv_obj_align(rm, LV_ALIGN_CENTER, 0, 62);
    lv_obj_t *cn = ui_flat_btn(tile_ed_veil, "Done", false, tile_ed_close, NULL);
    lv_obj_set_width(cn, 260);
    lv_obj_align(cn, LV_ALIGN_CENTER, 0, 126);
}

static bool is_wide_tile(int kind)
{
    return kind == TILE_MUSIC || kind == TILE_WEATHER || kind == TILE_AGENDA;
}

static void build_wide_tile(lv_obj_t *parent, int kind)
{
    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    if (kind == TILE_MUSIC) {
        lv_obj_t *t = ui_tile(parent, 308, 106, acc, start_open_app, "music");
        lv_obj_add_event_cb(t, tile_long_press, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)kind);
        st_music_title = ui_label_fit(t, "", F24, on_acc, 218);
        lv_obj_align(st_music_title, LV_ALIGN_TOP_LEFT, 14, 12);
        st_music_artist = ui_label_fit(t, "", F16, on_acc, 218);
        lv_obj_set_style_text_opa(st_music_artist, LV_OPA_80, 0);
        lv_obj_align(st_music_artist, LV_ALIGN_TOP_LEFT, 14, 44);
        lv_obj_align(ui_label(t, "music", F14, on_acc), LV_ALIGN_BOTTOM_LEFT, 14, -8);
        st_music_play = ui_ring_btn(t, 50, &ic_play_28, on_acc, start_music_toggle, NULL);
        lv_obj_align(st_music_play, LV_ALIGN_RIGHT_MID, -14, 0);
    } else if (kind == TILE_WEATHER) {
        lv_obj_t *t = ui_tile(parent, 308, 106, acc, start_open_app, "weather");
        lv_obj_add_event_cb(t, tile_long_press, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)kind);
        st_wx_temp = ui_label(t, "--\xC2\xB0", &font_num_mid, on_acc);
        lv_obj_align(st_wx_temp, LV_ALIGN_LEFT_MID, 14, -6);
        st_wx_desc = ui_label_fit(t, "", F20, on_acc, 160);
        lv_obj_align(st_wx_desc, LV_ALIGN_TOP_LEFT, 134, 16);
        st_wx_hilo = ui_label_fit(t, "", F16, on_acc, 160);
        lv_obj_set_style_text_opa(st_wx_hilo, LV_OPA_80, 0);
        lv_obj_align(st_wx_hilo, LV_ALIGN_TOP_LEFT, 134, 46);
        lv_obj_align(ui_label(t, "weather", F14, on_acc), LV_ALIGN_BOTTOM_LEFT, 14, -8);
        lv_obj_align(ui_icon(t, &ic_cloud_28, on_acc), LV_ALIGN_BOTTOM_RIGHT, -12, -8);
    } else if (kind == TILE_AGENDA) {
        lv_obj_t *t = ui_tile(parent, 308, 106, C_SURF, start_open_app, "agenda");
        lv_obj_add_event_cb(t, tile_long_press, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)kind);
        lv_obj_set_style_border_side(t, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(t, 4, 0);
        lv_obj_set_style_border_color(t, acc, 0);
        lv_obj_set_style_border_opa(t, LV_OPA_COVER, 0);
        st_ag_when = ui_label(t, "", F14, acc);
        lv_obj_set_style_text_letter_space(st_ag_when, 1, 0);
        lv_obj_align(st_ag_when, LV_ALIGN_TOP_LEFT, 14, 10);
        st_ag_title = ui_label_fit(t, "", F24, C_TEXT, 276);
        lv_obj_align(st_ag_title, LV_ALIGN_TOP_LEFT, 14, 32);
        st_ag_place = ui_label_fit(t, "", F16, C_DIM, 224);
        lv_obj_align(st_ag_place, LV_ALIGN_BOTTOM_LEFT, 14, -10);
        lv_obj_align(ui_icon(t, &ic_calendar_28, C_DIM), LV_ALIGN_BOTTOM_RIGHT, -12, -10);
    }
}

static void build_med_tile(lv_obj_t *row, int kind, int width)
{
    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    if (kind == TILE_ACTIVITY) {
        lv_obj_t *t = ui_tile(row, width, 118, acc, start_open_app, "fitness");
        lv_obj_add_event_cb(t, tile_long_press, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)kind);
        st_steps_val = ui_label(t, "0", F36, on_acc);
        lv_obj_align(st_steps_val, LV_ALIGN_TOP_LEFT, 12, 10);
        st_steps_sub = ui_label_fit(t, "", F14, on_acc, width - 24);
        lv_obj_set_style_text_opa(st_steps_sub, LV_OPA_80, 0);
        lv_obj_align(st_steps_sub, LV_ALIGN_TOP_LEFT, 12, 54);
        st_steps_bar = ui_bar(t, width - 24, 4, lv_color_mix(on_acc, acc, 80), on_acc);
        lv_obj_align(st_steps_bar, LV_ALIGN_BOTTOM_LEFT, 12, -30);
        lv_obj_align(ui_label(t, "steps", F14, on_acc), LV_ALIGN_BOTTOM_LEFT, 12, -8);
        lv_obj_align(ui_icon(t, &ic_steps_28, on_acc), LV_ALIGN_BOTTOM_RIGHT, -10, -6);
    } else if (kind == TILE_TIMER) {
        lv_obj_t *t = ui_tile(row, width, 118, C_SURF, start_open_app, "timer");
        lv_obj_add_event_cb(t, tile_long_press, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)kind);
        st_tm_val = ui_label(t, "05:00", F28, C_TEXT);
        lv_obj_align(st_tm_val, LV_ALIGN_TOP_LEFT, 12, 16);
        st_tm_sub = ui_label_fit(t, "", F14, C_DIM, width - 24);
        lv_obj_align(st_tm_sub, LV_ALIGN_TOP_LEFT, 12, 56);
        lv_obj_align(ui_label(t, "timer", F14, C_DIM), LV_ALIGN_BOTTOM_LEFT, 12, -8);
        lv_obj_align(ui_icon(t, &ic_hourglass_28, acc), LV_ALIGN_BOTTOM_RIGHT, -10, -6);
    } else if (kind == TILE_ALARM) {
        lv_obj_t *t = ui_tile(row, width, 118, C_SURF, start_open_app, "alarm");
        lv_obj_add_event_cb(t, tile_long_press, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)kind);
        st_al_val = ui_label(t, "07:00", F28, C_TEXT);
        lv_obj_align(st_al_val, LV_ALIGN_TOP_LEFT, 12, 16);
        st_al_tag = ui_label(t, "OFF", F14, C_FAINT);
        lv_obj_add_flag(st_al_tag, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(st_al_tag, 14);
        lv_obj_add_event_cb(st_al_tag, start_alarm_toggle, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_align(st_al_tag, LV_ALIGN_TOP_LEFT, 12, 56);
        lv_obj_align(ui_label(t, "alarm", F14, C_DIM), LV_ALIGN_BOTTOM_LEFT, 12, -8);
        lv_obj_align(ui_icon(t, &ic_alarm_28, acc), LV_ALIGN_BOTTOM_RIGHT, -10, -6);
    } else if (kind == TILE_PET) {
        lv_obj_t *t = ui_tile(row, width, 118, C_SURF, start_open_app, "pet");
        lv_obj_add_event_cb(t, tile_long_press, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)kind);
        lv_obj_align(ui_icon(t, &ic_paw_28, acc), LV_ALIGN_TOP_LEFT, 12, 12);
        st_pet_mood = ui_label_fit(t, "", F16, C_TEXT, width - 24);
        lv_obj_align(st_pet_mood, LV_ALIGN_TOP_LEFT, 12, 48);
        st_pet_bar = ui_bar(t, width - 24, 4, C_SURF2, acc);
        lv_obj_align(st_pet_bar, LV_ALIGN_BOTTOM_LEFT, 12, -30);
        lv_obj_align(ui_label(t, "pet", F14, C_DIM), LV_ALIGN_BOTTOM_LEFT, 12, -8);
    }
}

static void start_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e != EVT_MEDIA && e != EVT_WEATHER && e != EVT_AGENDA && e != EVT_MINUTE &&
        e != EVT_SECOND && e != EVT_SETTINGS && e != EVT_DISPLAY) return;
    if (e == EVT_SECOND && !st_tm_val) return;
    if (pane_live(st_tile)) start_refresh();
    else st_dirty = true;
}

static void start_deleted(lv_event_t *e)
{
    LV_UNUSED(e);
    st_tile = NULL;
    st_music_title = st_music_artist = st_music_play = NULL;
    st_steps_val = st_steps_sub = st_steps_bar = NULL;
    st_wx_temp = st_wx_desc = st_wx_hilo = NULL;
    st_tm_val = st_tm_sub = st_al_val = st_al_tag = NULL;
    st_pet_mood = st_pet_bar = st_ag_when = st_ag_title = st_ag_place = NULL;
}

void start_screen_create(lv_obj_t *tile)
{
    st_tile = tile;
    lv_obj_add_event_cb(tile, start_deleted, LV_EVENT_DELETE, NULL);

    lv_obj_t *col = ui_box(tile, SCR, SCR);
    lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(col, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_left(col, 79, 0);
    lv_obj_set_style_pad_right(col, 79, 0);
    lv_obj_set_style_pad_top(col, 86, 0);
    lv_obj_set_style_pad_bottom(col, 118, 0);
    lv_obj_set_style_pad_row(col, 6, 0);

    /* Zune / WP8 Start header + quick jump to All Apps */
    lv_obj_t *hdr = ui_box(col, 308, 56);
    lv_obj_t *k = ui_label(hdr, "ORBIT", F14, ui_accent());
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_align(ui_label(hdr, "start", F36, C_TEXT), LV_ALIGN_TOP_LEFT, 0, 14);
    lv_obj_t *go_apps = ui_ring_btn(hdr, 38, &ic_chev_right_28, C_DIM, start_open_apps, NULL);
    lv_obj_align(go_apps, LV_ALIGN_RIGHT_MID, 0, 6);

    /* Pack user's configured Live Tiles into a tight WP8/W10M mosaic:
     * Wide tiles span full 308px, consecutive Medium tiles pair 2-across (151+6+151). */
    int i = 0;
    while (i < TILE_SLOTS && CFG.tiles[i] != TILE_NONE) {
        int kind = CFG.tiles[i];
        if (is_wide_tile(kind)) {
            build_wide_tile(col, kind);
            i++;
        } else {
            lv_obj_t *pair = ui_box(col, 308, 118);
            lv_obj_set_flex_flow(pair, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_column(pair, 6, 0);
            bool has_second = (i + 1 < TILE_SLOTS && CFG.tiles[i + 1] != TILE_NONE && !is_wide_tile(CFG.tiles[i + 1]));
            build_med_tile(pair, kind, has_second ? 151 : 308);
            if (has_second) {
                build_med_tile(pair, CFG.tiles[i + 1], 151);
                i += 2;
            } else {
                i++;
            }
        }
    }

    /* Small 1/2 x 1/2 pinned shortcut row (4-across 72x72 accent squares) */
    static const struct {
        const char *id;
        const lv_image_dsc_t *ic;
    } pins[4] = {
        {"phone", &ic_phone_28},
        {"camera", &ic_camera_28},
        {"torch", &ic_torch_28},
        {"settings", &ic_gear_28},
    };
    lv_obj_t *srow = ui_box(col, 308, 72);
    lv_obj_set_flex_flow(srow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(srow, 6, 0);
    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    for (int p = 0; p < 4; p++) {
        lv_obj_t *sq = ui_tile(srow, 72, 72, acc, start_open_app, (void *)pins[p].id);
        lv_obj_center(ui_icon(sq, pins[p].ic, on_acc));
    }

    /* Bottom WP8/10 "all apps ->" link */
    lv_obj_t *all = ui_box(col, 308, 48);
    lv_obj_add_flag(all, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(all, start_open_apps, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_set_flex_flow(all, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(all, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(all, 10, 0);
    lv_obj_set_style_margin_top(all, 6, 0);
    ui_label(all, "all apps", F20, C_DIM);
    ui_ring_btn(all, 32, &ic_chev_right_28, C_DIM, start_open_apps, NULL);

    bus_watch(tile, start_event, NULL);
    start_refresh();
}

void tile_create(lv_obj_t *tile, int kind)
{
    LV_UNUSED(kind);
    start_screen_create(tile);
}

/* ------------------------------------ WP8 / W10M All Apps + [a][b][c] */

static lv_obj_t *launch_scr, *launch_list, *jump_veil;
static lv_obj_t *letter_hdr[26];

static void launcher_open(lv_event_t *e)
{
    shell_open(lv_event_get_user_data(e));
}

static void jump_close(lv_event_t *e)
{
    LV_UNUSED(e);
    if (jump_veil) lv_obj_delete_async(jump_veil);
    jump_veil = NULL;
}

static void jump_pick(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    jump_close(NULL);
    if (idx >= 0 && idx < 26 && letter_hdr[idx] && launch_list) {
        lv_obj_scroll_to_view(letter_hdr[idx], LV_ANIM_ON);
    }
}

/* Iconic Windows Phone 4x4+ alphabet jump overlay: populated letters are solid
 * accent squares, empty letters sit dim in C_SURF. */
static void jump_open(lv_event_t *e)
{
    LV_UNUSED(e);
    jump_close(NULL);
    jump_veil = ui_box(lv_layer_top(), SCR, SCR);
    lv_obj_set_style_bg_color(jump_veil, C_BG, 0);
    lv_obj_set_style_bg_opa(jump_veil, LV_OPA_COVER, 0);
    lv_obj_add_flag(jump_veil, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *grid = ui_box(jump_veil, SCR, SCR);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_hor(grid, 88, 0);
    lv_obj_set_style_pad_top(grid, 84, 0);
    lv_obj_set_style_pad_bottom(grid, 108, 0);
    lv_obj_set_style_pad_row(grid, 8, 0);
    lv_obj_set_style_pad_column(grid, 8, 0);

    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    for (int i = 0; i < 26; i++) {
        bool have = letter_hdr[i] != NULL;
        char ch[2] = {(char)('a' + i), 0};
        lv_obj_t *sq = ui_tile(grid, 60, 60, have ? acc : C_SURF, have ? jump_pick : NULL, (void *)(intptr_t)i);
        lv_obj_t *l = ui_label(sq, ch, F28, have ? on_acc : C_FAINT);
        lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 8, -4);
    }
    lv_obj_t *close_b = ui_flat_btn(grid, "Cancel", false, jump_close, NULL);
    lv_obj_set_width(close_b, 200);
    lv_obj_set_style_margin_top(close_b, 12, 0);
}

static bool launcher_built_grid;

static void launcher_build(void);

static void launcher_rebuild_async(void *arg)
{
    LV_UNUSED(arg);
    launcher_build();
}

static void launcher_toggle_view(lv_event_t *e)
{
    LV_UNUSED(e);
    CFG.grid_launcher = !CFG.grid_launcher;
    shell_toast(CFG.grid_launcher ? "Tile grid" : "App list");
    settings_changed();
}

static void launcher_build(void)
{
    if (!launch_scr) return;
    launcher_built_grid = CFG.grid_launcher;
    lv_obj_clean(launch_scr);
    memset(letter_hdr, 0, sizeof(letter_hdr));
    launch_list = NULL;

    /* Sort apps alphabetically by display name (APPS[] is mostly sorted, ensure exact). */
    const app_t *sorted[64];
    int count = APP_COUNT < 64 ? APP_COUNT : 64;
    for (int i = 0; i < count; i++) sorted[i] = APPS[i];
    for (int i = 1; i < count; i++) {
        const app_t *k = sorted[i];
        int j = i - 1;
        while (j >= 0 && strcasecmp(sorted[j]->name, k->name) > 0) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = k;
    }

    lv_obj_t *col = ui_box(launch_scr, SCR, SCR);
    lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_dir(col, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(col, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_left(col, 79, 0);
    lv_obj_set_style_pad_right(col, 79, 0);
    lv_obj_set_style_pad_top(col, 86, 0);
    lv_obj_set_style_pad_bottom(col, 122, 0);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_add_event_cb(col, launcher_toggle_view, LV_EVENT_LONG_PRESSED, NULL);
    launch_list = col;

    ui_page_header(col, "ORBIT", "apps");

    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    if (CFG.grid_launcher) {
        for (int i = 0; i < count; i += 3) {
            lv_obj_t *row = ui_box(col, 308, 98);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_column(row, 6, 0);
            for (int k = 0; k < 3 && i + k < count; k++) {
                const app_t *a = sorted[i + k];
                lv_obj_t *sq = ui_tile(row, 98, 98, acc, launcher_open, (void *)a);
                lv_obj_add_event_cb(sq, launcher_toggle_view, LV_EVENT_LONG_PRESSED, NULL);
                lv_obj_align(ui_icon(sq, a->icon, on_acc), LV_ALIGN_CENTER, 0, -10);
                lv_obj_t *lb = ui_label_fit(sq, a->name, F14, on_acc, 86);
                lv_obj_align(lb, LV_ALIGN_BOTTOM_LEFT, 6, -6);
            }
        }
        return;
    }

    int last_ch = -1;
    for (int i = 0; i < count; i++) {
        const app_t *a = sorted[i];
        int ch = tolower((unsigned char)a->name[0]) - 'a';
        if (ch >= 0 && ch < 26 && ch != last_ch) {
            last_ch = ch;
            char ls[2] = {(char)('a' + ch), 0};
            lv_obj_t *box = ui_tile(col, 44, 44, acc, jump_open, NULL);
            lv_obj_set_style_margin_top(box, i > 0 ? 10 : 0, 0);
            lv_obj_t *ll = ui_label(box, ls, F24, on_acc);
            lv_obj_align(ll, LV_ALIGN_BOTTOM_LEFT, 6, -2);
            letter_hdr[ch] = box;
        }
        lv_obj_t *row = ui_box(col, 308, 52);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, launcher_open, LV_EVENT_SHORT_CLICKED, (void *)a);
        lv_obj_add_event_cb(row, launcher_toggle_view, LV_EVENT_LONG_PRESSED, NULL);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 14, 0);

        lv_obj_t *sq = ui_box(row, 44, 44);
        lv_obj_set_style_bg_color(sq, acc, 0);
        lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
        lv_obj_t *ic = ui_icon(sq, a->icon, on_acc);
        lv_image_set_scale(ic, 160);
        lv_obj_center(ic);

        lv_obj_t *name = ui_label_fit(row, a->name, F24, C_TEXT, 248);
        LV_UNUSED(name);
    }
}

static void launcher_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_SETTINGS && launch_scr && launcher_built_grid != CFG.grid_launcher) {
        lv_async_call(launcher_rebuild_async, NULL);
    }
}

static void launcher_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != launch_scr) return;
    launch_scr = launch_list = NULL;
    memset(letter_hdr, 0, sizeof(letter_hdr));
}

void launcher_create(lv_obj_t *tile)
{
    launch_scr = tile;
    lv_obj_add_event_cb(tile, launcher_closed, LV_EVENT_DELETE, NULL);
    bus_watch(tile, launcher_event, NULL);
    launcher_build();
}

const app_t app_launcher = {
    .id = "apps", .name = "Apps", .icon = &ic_grid_48, .color = 0xE6007E, .create = launcher_create, .no_clock = true,
};

/* ------------------------------------------------------------------- sync */

bool home_close_veils(void)
{
    bool closed = false;
    if (jump_veil) {
        jump_close(NULL);
        closed = true;
    }
    if (tile_ed_veil) {
        tile_ed_close(NULL);
        closed = true;
    }
    return closed;
}

void home_sync(void)
{
    if (ac_dirty && ac_tile) ac_refresh();
    if (ac_notif_dirty && ac_notifs) ac_notifs_rebuild();
    if (st_dirty && st_tile) start_refresh();
}
