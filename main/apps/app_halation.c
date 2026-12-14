/* Halation — Box-End Viewfinder, Film/Camera Picker, Lab & Remote Gallery for XIAO ESP32S3 Sense.
 *
 * Orbit acts strictly as the UI:
 *   - All 17x17x17 LUTs, spatial halation, grain, borders & UXGA development run on XIAO.
 *   - Zero automatic storage on Orbit (only saves a single XIAO-pre-resized 466x466 JPEG
 *     when the user explicitly taps Save in the Gallery viewer).
 *   - Physical Side (BOOT) button fires the shutter while the viewfinder is active.
 */
#include <stdio.h>
#include <string.h>

#include "../ui/ui.h"

/* Halation Box-End Design Tokens (DESIGN.md) */
#define BOX_BG      lv_color_hex(0x000000)
#define BOX_CARD    lv_color_hex(0x0C0C0B)
#define BOX_RAISED  lv_color_hex(0x1A1A19)
#define BOX_PAPER   lv_color_hex(0xF3F1EC)
#define BOX_INK_DRK lv_color_hex(0x111111)
#define BOX_DIM     lv_color_hex(0x9B9994)
#define BOX_RED     lv_color_hex(0xF0442A)
#define BOX_AMBER   lv_color_hex(0xF29A2E)
#define BOX_AMBER_I lv_color_hex(0x201000)

typedef enum {
    V_CONNECT = 0,
    V_VF,
    V_HUB,
    V_LOAD,
    V_DEVELOP,
    V_CONTROLS,
    V_PHOTO,
} hal_view_t;

typedef enum {
    TAB_FILMS = 0,
    TAB_CAMS,
    TAB_LAB,
    TAB_PHOTOS,
} hal_tab_t;

static lv_obj_t *h_scr, *h_root;
static hal_view_t h_view;
static hal_tab_t h_tab;
static uint32_t h_last_vf_seq, h_last_prev_seq;

/* Viewfinder widgets (updated in place without tearing down LVGL objects at 15 fps) */
static lv_obj_t *vf_img, *vf_flash, *vf_top_btn, *vf_top_dot, *vf_top_lbl, *vf_top_cnt;
static lv_obj_t *vf_shutter, *vf_disc, *vf_cnt_lbl, *vf_fit_lbl, *vf_warn, *vf_cta;
static lv_obj_t *vf_corners[8];

/* Self-timer */
static int h_timer_s;     /* 0, 2, 10 */
static int h_countdown;

/* Load Roll sheet state */
static int h_pick_idx;
static int h_pick_len;

/* Develop Sheet state */
static char h_dev_roll[16];
static int  h_dev_look;
static int  h_dev_lab, h_dev_push, h_dev_border, h_dev_date, h_dev_leaks, h_dev_grain, h_dev_hal, h_dev_tone, h_dev_grade;

/* Remote Gallery Viewer state */
static int h_gal_idx;
static lv_obj_t *gal_img, *gal_cnt, *gal_spin;

static void render_view(void);
static void vf_update(void);

/* ---------------------------------------------------------- Box-End helpers */

static lv_color_t hex_col(uint32_t rgb, lv_color_t fallback)
{
    return rgb ? lv_color_hex(rgb) : fallback;
}

static lv_color_t ink_on(uint32_t rgb)
{
    int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return (r * 299 + g * 587 + b * 114) > 138000 ? BOX_INK_DRK : BOX_PAPER;
}

static lv_obj_t *box_btn(lv_obj_t *parent, int w, int h, const char *txt, lv_color_t bg, lv_color_t fg,
                         lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = ui_box(parent, w, h);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_white(), 0);
    lv_obj_set_style_border_opa(b, 48, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    lv_obj_t *l = ui_label(b, txt, F16B, fg);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *box_row_btn(lv_obj_t *list, const char *k, const char *v, lv_event_cb_t cb, void *user)
{
    lv_obj_t *row = ui_box(list, 316, 52);
    lv_obj_set_style_bg_color(row, BOX_CARD, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, lv_color_white(), 0);
    lv_obj_set_style_border_opa(row, 34, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, user);
    lv_obj_align(ui_label(row, k, F14, BOX_DIM), LV_ALIGN_LEFT_MID, 14, 0);
    lv_obj_align(ui_label(row, v, F16B, BOX_PAPER), LV_ALIGN_RIGHT_MID, -14, 0);
    return row;
}

static void switch_view(hal_view_t v)
{
    h_view = v;
    /* Pause MJPEG stream whenever user leaves viewfinder so HTTP API & browsing stay instant */
    svc_halation_stream(S.hal.status == HAL_READY && v == V_VF);
    render_view();
}

/* ----------------------------------------------------------- Shutter logic */

static void flash_hide_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (vf_flash) lv_obj_add_flag(vf_flash, LV_OBJ_FLAG_HIDDEN);
}

static void fire_shutter_now(void)
{
    if (S.hal.status != HAL_READY || S.hal.shutter_busy || !S.hal.sd_ok) return;
    if (!S.hal.is_digital && (!S.hal.has_roll || S.hal.roll_shots >= S.hal.roll_length)) {
        h_tab = S.hal.has_roll ? TAB_LAB : TAB_FILMS;
        switch_view(V_HUB);
        return;
    }
    if (CFG.sound && !CFG.dnd) {
        svc_sound(S.hal.is_digital ? SND_SHUTTER : SND_SHUTTER_FILM);
    }
    if (vf_flash) {
        lv_obj_remove_flag(vf_flash, LV_OBJ_FLAG_HIDDEN);
        lv_timer_t *t = lv_timer_create(flash_hide_cb, 110, NULL);
        lv_timer_set_repeat_count(t, 1);
    }
    svc_halation_shutter();
}

static void on_shutter_tap(lv_event_t *e)
{
    LV_UNUSED(e);
    if (h_countdown > 0) {
        h_countdown = 0;
        vf_update();
        return;
    }
    if (h_timer_s > 0) {
        h_countdown = h_timer_s;
        vf_update();
        return;
    }
    fire_shutter_now();
}

static void on_timer_tick(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (h_countdown > 0) {
        h_countdown--;
        if (CFG.sound && !CFG.dnd && h_countdown > 0) svc_sound(SND_TICK);
        if (h_countdown == 0) fire_shutter_now();
        vf_update();
    }
}

/* --------------------------------------------------------- Viewfinder view */

static void on_open_hub(lv_event_t *e)
{
    LV_UNUSED(e);
    svc_halation_refresh_rolls();
    switch_view(V_HUB);
}

static void on_open_controls(lv_event_t *e)
{
    LV_UNUSED(e);
    switch_view(V_CONTROLS);
}

static void on_toggle_fit(lv_event_t *e)
{
    LV_UNUSED(e);
    svc_halation_set("fit", S.hal.fit ? 0 : 1);
}

static void on_cta_tap(lv_event_t *e)
{
    LV_UNUSED(e);
    if (S.hal.has_roll && S.hal.roll_shots >= S.hal.roll_length) {
        h_tab = TAB_LAB;
        svc_halation_refresh_rolls();
    } else {
        h_tab = TAB_FILMS;
    }
    switch_view(V_HUB);
}

static void layout_framelines(void)
{
    /* Subtle Box-End corner brackets in Fill mode matching active aspect ratio */
    bool show = (S.hal.fit == 0);
    int fw = 300, fh = 200; /* 3:2 */
    if (S.hal.aspect == 1) { fw = 296; fh = 222; }      /* 4:3 */
    else if (S.hal.aspect == 2) { fw = 256; fh = 256; } /* 1:1 */
    else if (S.hal.aspect == 3) { fw = 336; fh = 124; } /* 65:24 XPan */

    int x0 = (SCR - fw) / 2, y0 = (SCR - fh) / 2;
    int x1 = x0 + fw, y1 = y0 + fh;
    const int L = 20, T = 2;
    const int pos[8][4] = {
        {x0, y0, L, T}, {x0, y0, T, L},
        {x1 - L, y0, L, T}, {x1 - T, y0, T, L},
        {x0, y1 - T, L, T}, {x0, y1 - L, T, L},
        {x1 - L, y1 - T, L, T}, {x1 - T, y1 - L, T, L},
    };
    for (int i = 0; i < 8; i++) {
        if (!vf_corners[i]) continue;
        if (show) {
            lv_obj_remove_flag(vf_corners[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(vf_corners[i], pos[i][0], pos[i][1]);
            lv_obj_set_size(vf_corners[i], pos[i][2], pos[i][3]);
        } else {
            lv_obj_add_flag(vf_corners[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void vf_update(void)
{
    if (h_view != V_VF || !vf_img) return;

    uint32_t seq = 0;
    const lv_image_dsc_t *fr = svc_halation_frame(&seq);
    if (fr && seq != h_last_vf_seq) {
        lv_image_set_src(vf_img, fr);
        lv_obj_invalidate(vf_img);
        h_last_vf_seq = seq;
    }

    lv_color_t liv = hex_col(S.hal.color, BOX_RED);
    lv_obj_set_style_bg_color(vf_top_dot, liv, 0);
    ui_label_set(vf_top_lbl, S.hal.look_name[0] ? S.hal.look_name : "HALATION");

    char cnt[24];
    if (S.hal.is_digital) {
        snprintf(cnt, sizeof(cnt), "INSTANT");
    } else if (S.hal.has_roll) {
        snprintf(cnt, sizeof(cnt), "%d/%d", S.hal.roll_shots, S.hal.roll_length);
    } else {
        snprintf(cnt, sizeof(cnt), "EMPTY");
    }
    ui_label_set(vf_top_cnt, cnt);
    ui_label_set(vf_fit_lbl, S.hal.fit ? "FIT" : "FILL");
    layout_framelines();

    if (!S.hal.sd_ok) {
        ui_label_set(vf_warn, "INSERT MICROSD ON XIAO");
        lv_obj_remove_flag(vf_warn, LV_OBJ_FLAG_HIDDEN);
    } else if (S.hal.dev_active) {
        char dmsg[32];
        snprintf(dmsg, sizeof(dmsg), "LAB %d / %d", S.hal.dev_done, S.hal.dev_total);
        ui_label_set(vf_warn, dmsg);
        lv_obj_remove_flag(vf_warn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(vf_warn, LV_OBJ_FLAG_HIDDEN);
    }

    bool need_cta = !S.hal.is_digital && (!S.hal.has_roll || S.hal.roll_shots >= S.hal.roll_length);
    if (need_cta) {
        ui_label_set(lv_obj_get_child(vf_cta, 0), S.hal.has_roll ? "ROLL FULL  -  REWIND" : "LOAD FILM ROLL");
        lv_obj_remove_flag(vf_cta, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(vf_cta, LV_OBJ_FLAG_HIDDEN);
    }

    /* Shutter disc reflects developing / countdown state */
    if (S.hal.shutter_busy) {
        lv_obj_set_style_bg_color(vf_disc, BOX_AMBER, 0);
        ui_label_set(vf_cnt_lbl, "...");
    } else {
        lv_obj_set_style_bg_color(vf_disc, BOX_PAPER, 0);
        if (h_countdown > 0) {
            char cb[16];
            snprintf(cb, sizeof(cb), "%d", h_countdown);
            ui_label_set(vf_cnt_lbl, cb);
        } else {
            ui_label_set(vf_cnt_lbl, "");
        }
    }
}

static void build_vf(lv_obj_t *p)
{
    vf_img = lv_image_create(p);
    lv_obj_set_size(vf_img, SCR, SCR);
    lv_obj_center(vf_img);
    h_last_vf_seq = 0;

    /* Aspect ratio corner brackets */
    for (int i = 0; i < 8; i++) {
        vf_corners[i] = ui_box(p, 20, 2);
        lv_obj_set_style_bg_color(vf_corners[i], BOX_PAPER, 0);
        lv_obj_set_style_bg_opa(vf_corners[i], 180, 0);
    }

    /* Top floating translucent Box-End pill: tap to open Films/Cameras/Lab/Gallery */
    vf_top_btn = ui_box(p, 256, 46);
    lv_obj_set_style_bg_color(vf_top_btn, lv_color_hex(0x0C0C0C), 0);
    lv_obj_set_style_bg_opa(vf_top_btn, 185, 0);
    lv_obj_set_style_border_width(vf_top_btn, 1, 0);
    lv_obj_set_style_border_color(vf_top_btn, lv_color_white(), 0);
    lv_obj_set_style_border_opa(vf_top_btn, 60, 0);
    lv_obj_align(vf_top_btn, LV_ALIGN_TOP_MID, 0, 44);
    lv_obj_add_flag(vf_top_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(vf_top_btn, on_open_hub, LV_EVENT_CLICKED, NULL);

    vf_top_dot = ui_box(vf_top_btn, 10, 26);
    lv_obj_set_style_bg_opa(vf_top_dot, LV_OPA_COVER, 0);
    lv_obj_align(vf_top_dot, LV_ALIGN_LEFT_MID, 10, 0);

    vf_top_lbl = ui_label_fit(vf_top_btn, "", F16B, BOX_PAPER, 146);
    lv_obj_align(vf_top_lbl, LV_ALIGN_LEFT_MID, 28, 0);

    vf_top_cnt = ui_label(vf_top_btn, "", F14, BOX_DIM);
    lv_obj_align(vf_top_cnt, LV_ALIGN_RIGHT_MID, -10, 0);

    /* Status/warning ribbon */
    vf_warn = ui_label(p, "", F14, BOX_AMBER);
    lv_obj_set_style_bg_color(vf_warn, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(vf_warn, 200, 0);
    lv_obj_set_style_pad_hor(vf_warn, 10, 0);
    lv_obj_set_style_pad_ver(vf_warn, 4, 0);
    lv_obj_align(vf_warn, LV_ALIGN_TOP_MID, 0, 96);

    /* Film roll full / empty CTA */
    vf_cta = box_btn(p, 224, 42, "", BOX_RED, BOX_INK_DRK, on_cta_tap, NULL);
    lv_obj_align(vf_cta, LV_ALIGN_CENTER, 0, 74);

    /* Bottom controls: Fill/Fit | Shutter Disc | Controls */
    lv_obj_t *fit_btn = box_btn(p, 68, 46, "FILL", lv_color_hex(0x0C0C0C), BOX_PAPER, on_toggle_fit, NULL);
    lv_obj_set_style_bg_opa(fit_btn, 185, 0);
    lv_obj_align(fit_btn, LV_ALIGN_BOTTOM_MID, -112, -52);
    vf_fit_lbl = lv_obj_get_child(fit_btn, 0);

    vf_shutter = ui_box(p, 84, 84);
    lv_obj_set_style_radius(vf_shutter, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(vf_shutter, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(vf_shutter, 160, 0);
    lv_obj_set_style_border_width(vf_shutter, 4, 0);
    lv_obj_set_style_border_color(vf_shutter, BOX_PAPER, 0);
    lv_obj_set_style_border_opa(vf_shutter, LV_OPA_COVER, 0);
    lv_obj_align(vf_shutter, LV_ALIGN_BOTTOM_MID, 0, -34);
    lv_obj_add_flag(vf_shutter, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(vf_shutter, on_shutter_tap, LV_EVENT_CLICKED, NULL);

    vf_disc = ui_box(vf_shutter, 62, 62);
    lv_obj_set_style_radius(vf_disc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(vf_disc, BOX_PAPER, 0);
    lv_obj_set_style_bg_opa(vf_disc, LV_OPA_COVER, 0);
    lv_obj_center(vf_disc);
    lv_obj_remove_flag(vf_disc, LV_OBJ_FLAG_CLICKABLE);

    vf_cnt_lbl = ui_label(vf_disc, "", F24, BOX_INK_DRK);
    lv_obj_center(vf_cnt_lbl);

    lv_obj_t *ctl_btn = box_btn(p, 68, 46, "CTRL", lv_color_hex(0x0C0C0C), BOX_PAPER, on_open_controls, NULL);
    lv_obj_set_style_bg_opa(ctl_btn, 185, 0);
    lv_obj_align(ctl_btn, LV_ALIGN_BOTTOM_MID, 112, -52);

    /* Crisp white flash feedback veil */
    vf_flash = ui_box(p, SCR, SCR);
    lv_obj_set_style_bg_color(vf_flash, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(vf_flash, 175, 0);
    lv_obj_add_flag(vf_flash, LV_OBJ_FLAG_HIDDEN);

    vf_update();
}

/* ----------------------------------------------------------- Shoot Hub */

static void on_tab_click(lv_event_t *e)
{
    h_tab = (hal_tab_t)(intptr_t)lv_event_get_user_data(e);
    if (h_tab == TAB_LAB || h_tab == TAB_PHOTOS) svc_halation_refresh_rolls();
    render_view();
}

static void on_film_pick(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!S.hal.cat || idx < 0 || idx >= S.hal.cat_count) return;
    h_pick_idx = idx;
    h_pick_len = S.hal.cat[idx].roll_len ? S.hal.cat[idx].roll_len : 24;
    switch_view(V_LOAD);
}

static void on_cam_pick(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    svc_halation_load(idx, 0);
    switch_view(V_VF);
}

static void on_rewind_now(lv_event_t *e)
{
    LV_UNUSED(e);
    svc_halation_rewind();
}

static void on_open_dev_sheet(lv_event_t *e)
{
    int ridx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!S.hal.rolls || ridx < 0 || ridx >= S.hal.roll_count) return;
    const hal_roll_item_t *r = &S.hal.rolls[ridx];
    strlcpy(h_dev_roll, r->id, sizeof(h_dev_roll));
    h_dev_look = r->look_idx;
    h_dev_lab = r->lab;
    h_dev_push = 0;
    h_dev_border = (S.hal.cat && h_dev_look < S.hal.cat_count && S.hal.cat[h_dev_look].type == 4) ? 4 : 0;
    h_dev_date = 0;
    h_dev_leaks = 0;
    h_dev_grain = 1;
    h_dev_hal = 1;
    h_dev_tone = 0;
    h_dev_grade = 2;
    switch_view(V_DEVELOP);
}

static void on_open_gal_group(lv_event_t *e)
{
    const char *grp = lv_event_get_user_data(e);
    if (!grp) return;
    h_gal_idx = 0;
    h_last_prev_seq = 0;
    svc_halation_open_group(grp);
    switch_view(V_PHOTO);
}

static void on_back_to_vf(lv_event_t *e)
{
    LV_UNUSED(e);
    switch_view(V_VF);
}

static void build_hub(lv_obj_t *p)
{
    /* Flush squared Box-End top tab strip */
    lv_obj_t *bar = ui_box(p, 304, 38);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_white(), 0);
    lv_obj_set_style_border_opa(bar, 48, 0);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 52);

    static const char *TABS[4] = {"FILMS", "CAMS", "LAB", "SHOTS"};
    for (int i = 0; i < 4; i++) {
        bool on = (h_tab == (hal_tab_t)i);
        lv_obj_t *tb = ui_box(bar, 75, 36);
        lv_obj_set_pos(tb, i * 76, 0);
        lv_obj_set_style_bg_color(tb, on ? BOX_PAPER : BOX_CARD, 0);
        lv_obj_set_style_bg_opa(tb, LV_OPA_COVER, 0);
        lv_obj_add_flag(tb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(tb, on_tab_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_center(ui_label(tb, TABS[i], F14, on ? BOX_INK_DRK : BOX_DIM));
    }

    /* Scrollable content column */
    lv_obj_t *list = ui_box(p, 336, 316);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 96);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_style_pad_bottom(list, 56, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    if (h_tab == TAB_FILMS || h_tab == TAB_CAMS) {
        bool want_dig = (h_tab == TAB_CAMS);
        for (int i = 0; i < S.hal.cat_count; i++) {
            const hal_cat_item_t *c = &S.hal.cat[i];
            if ((c->is_digital != 0) != want_dig) continue;
            bool active = (S.hal.look_idx == c->idx);
            lv_color_t bg = hex_col(c->c1, BOX_RED);
            lv_color_t fg = ink_on(c->c1);

            lv_obj_t *card = ui_box(list, 312, 62);
            lv_obj_set_style_bg_color(card, bg, 0);
            lv_obj_set_style_bg_opa(card, active ? LV_OPA_COVER : 190, 0);
            lv_obj_set_style_border_width(card, active ? 2 : 1, 0);
            lv_obj_set_style_border_color(card, active ? BOX_PAPER : lv_color_white(), 0);
            lv_obj_set_style_border_opa(card, active ? LV_OPA_COVER : 40, 0);
            lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(card, want_dig ? on_cam_pick : on_film_pick, LV_EVENT_CLICKED, (void *)(intptr_t)i);

            /* Secondary canister stripe on left edge */
            lv_obj_t *stripe = ui_box(card, 8, 60);
            lv_obj_set_style_bg_color(stripe, hex_col(c->c2, BOX_PAPER), 0);
            lv_obj_set_style_bg_opa(stripe, LV_OPA_COVER, 0);
            lv_obj_align(stripe, LV_ALIGN_LEFT_MID, 0, 0);

            lv_obj_align(ui_label_fit(card, c->name, F20, fg, 210), LV_ALIGN_TOP_LEFT, 18, 8);
            char sub[36];
            if (want_dig) snprintf(sub, sizeof(sub), "%s  -  INSTANT", c->maker);
            else snprintf(sub, sizeof(sub), "%s  -  ISO %u", c->maker, c->iso);
            lv_obj_align(ui_label_fit(card, sub, F14, fg, 220), LV_ALIGN_BOTTOM_LEFT, 18, -8);

            if (active) {
                lv_obj_t *chk = ui_box(card, 26, 26);
                lv_obj_set_style_bg_color(chk, BOX_PAPER, 0);
                lv_obj_set_style_bg_opa(chk, LV_OPA_COVER, 0);
                lv_obj_align(chk, LV_ALIGN_RIGHT_MID, -12, 0);
                lv_obj_center(ui_label(chk, "ON", F14, BOX_INK_DRK));
            }
        }
    } else if (h_tab == TAB_LAB) {
        /* Developing progress banner (Halation amber #F29A2E) */
        if (S.hal.dev_active) {
            lv_obj_t *dc = ui_box(list, 312, 78);
            lv_obj_set_style_bg_color(dc, BOX_AMBER, 0);
            lv_obj_set_style_bg_opa(dc, LV_OPA_COVER, 0);
            char t[40];
            snprintf(t, sizeof(t), "DEVELOPING %s  (%d/%d)", S.hal.dev_roll_id, S.hal.dev_done, S.hal.dev_total);
            lv_obj_align(ui_label(dc, t, F16B, BOX_AMBER_I), LV_ALIGN_TOP_LEFT, 14, 12);
            lv_obj_t *bar_d = ui_bar(dc, 284, 10, lv_color_hex(0x4A2B00), BOX_AMBER_I);
            lv_obj_align(bar_d, LV_ALIGN_BOTTOM_MID, 0, -16);
            int pct = S.hal.dev_total > 0 ? (S.hal.dev_done * 100 / S.hal.dev_total) : 0;
            ui_bar_set(bar_d, pct);
        }

        /* Active shooting roll with early-rewind button */
        if (S.hal.has_roll) {
            lv_obj_t *ac = ui_box(list, 312, 72);
            lv_obj_set_style_bg_color(ac, BOX_CARD, 0);
            lv_obj_set_style_bg_opa(ac, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(ac, 1, 0);
            lv_obj_set_style_border_color(ac, BOX_PAPER, 0);
            lv_obj_set_style_border_opa(ac, 90, 0);
            char t[40];
            snprintf(t, sizeof(t), "%s  %d/%d", S.hal.look_name, S.hal.roll_shots, S.hal.roll_length);
            lv_obj_align(ui_label_fit(ac, t, F16B, BOX_PAPER, 180), LV_ALIGN_TOP_LEFT, 12, 12);
            lv_obj_align(ui_label(ac, "IN CAMERA", F14, BOX_DIM), LV_ALIGN_BOTTOM_LEFT, 12, -12);
            lv_obj_t *rw = box_btn(ac, 102, 42, "REWIND", BOX_RED, BOX_INK_DRK, on_rewind_now, NULL);
            lv_obj_align(rw, LV_ALIGN_RIGHT_MID, -10, 0);
        }

        int pending = 0;
        for (int i = 0; i < S.hal.roll_count; i++) {
            const hal_roll_item_t *r = &S.hal.rolls[i];
            if (!r->rewound || r->developed || r->shots == 0) continue;
            pending++;
            lv_obj_t *rc = ui_box(list, 312, 64);
            lv_obj_set_style_bg_color(rc, BOX_RAISED, 0);
            lv_obj_set_style_bg_opa(rc, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(rc, 1, 0);
            lv_obj_set_style_border_color(rc, BOX_AMBER, 0);
            lv_obj_add_flag(rc, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(rc, on_open_dev_sheet, LV_EVENT_CLICKED, (void *)(intptr_t)i);

            lv_obj_t *sw = ui_box(rc, 8, 62);
            lv_obj_set_style_bg_color(sw, hex_col(r->color, BOX_RED), 0);
            lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
            lv_obj_align(sw, LV_ALIGN_LEFT_MID, 0, 0);

            char t[48];
            snprintf(t, sizeof(t), "%.15s  %.23s", r->id, r->name);
            lv_obj_align(ui_label_fit(rc, t, F16B, BOX_PAPER, 195), LV_ALIGN_TOP_LEFT, 16, 10);
            snprintf(t, sizeof(t), "%u FRAMES  -  TAP TO DEVELOP", (unsigned)r->shots);
            lv_obj_align(ui_label(rc, t, F14, BOX_AMBER), LV_ALIGN_BOTTOM_LEFT, 16, -8);
        }
        if (pending == 0 && !S.hal.dev_active) {
            lv_obj_t *em = ui_label(list, "No rewound rolls waiting in Lab.\nRewind a roll to develop it here.", F16, BOX_DIM);
            lv_obj_set_width(em, 280);
            lv_obj_set_style_text_align(em, LV_TEXT_ALIGN_CENTER, 0);
        }
    } else if (h_tab == TAB_PHOTOS) {
        int shown = 0;
        for (int i = 0; i < S.hal.inst_day_count; i++) {
            shown++;
            char sub[32];
            snprintf(sub, sizeof(sub), "%d INSTANT", S.hal.inst_days[i].count);
            box_row_btn(list, S.hal.inst_days[i].day, sub, on_open_gal_group, (void *)S.hal.inst_days[i].day);
        }
        for (int i = 0; i < S.hal.roll_count; i++) {
            const hal_roll_item_t *r = &S.hal.rolls[i];
            if (!r->developed) continue;
            shown++;
            char k[48], v[24];
            snprintf(k, sizeof(k), "%.15s %.23s", r->id, r->name);
            snprintf(v, sizeof(v), "%u SHOTS", (unsigned)r->shots);
            box_row_btn(list, k, v, on_open_gal_group, (void *)r->id);
        }
        if (shown == 0) {
            lv_obj_t *em = ui_label(list, "No developed photos on XIAO SD yet.", F16, BOX_DIM);
            lv_obj_set_width(em, 280);
            lv_obj_set_style_text_align(em, LV_TEXT_ALIGN_CENTER, 0);
        }
    }

    /* Bottom quick return to viewfinder */
    lv_obj_t *vf_b = box_btn(p, 160, 42, "VIEWFINDER", BOX_RAISED, BOX_PAPER, on_back_to_vf, NULL);
    lv_obj_align(vf_b, LV_ALIGN_BOTTOM_MID, 0, -24);
}

/* ----------------------------------------------------------- Load Roll Sheet */

static void on_len_pick(lv_event_t *e)
{
    h_pick_len = (int)(intptr_t)lv_event_get_user_data(e);
    render_view();
}

static void on_confirm_load(lv_event_t *e)
{
    LV_UNUSED(e);
    svc_halation_load(h_pick_idx, h_pick_len);
    switch_view(V_VF);
}

static void build_load(lv_obj_t *p)
{
    if (!S.hal.cat || h_pick_idx < 0 || h_pick_idx >= S.hal.cat_count) return;
    const hal_cat_item_t *c = &S.hal.cat[h_pick_idx];
    lv_color_t bg = hex_col(c->c1, BOX_RED);
    lv_color_t fg = ink_on(c->c1);

    lv_obj_t *hdr = ui_box(p, 300, 118);
    lv_obj_set_style_bg_color(hdr, bg, 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hdr, 1, 0);
    lv_obj_set_style_border_color(hdr, lv_color_white(), 0);
    lv_obj_set_style_border_opa(hdr, 48, 0);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 74);

    lv_obj_align(ui_label(hdr, c->maker, F14, fg), LV_ALIGN_TOP_LEFT, 16, 14);
    lv_obj_align(ui_label_fit(hdr, c->name, F28, fg, 268), LV_ALIGN_LEFT_MID, 16, 4);
    char iso_s[36];
    snprintf(iso_s, sizeof(iso_s), "ISO %u  -  %s", (unsigned)c->iso, c->type == 4 ? "INSTANT PACK" : "35MM ROLL");
    lv_obj_align(ui_label(hdr, iso_s, F14, fg), LV_ALIGN_BOTTOM_LEFT, 16, -12);

    /* Length selector: 8 for Instant, 12 / 24 / 36 for Film */
    if (c->type == 4) {
        lv_obj_align(ui_label(p, "8 EXPOSURES PACK", F16B, BOX_DIM), LV_ALIGN_CENTER, 0, 26);
    } else {
        lv_obj_align(ui_label(p, "ROLL LENGTH", F14, BOX_DIM), LV_ALIGN_CENTER, 0, 6);
        static const int LENS[3] = {12, 24, 36};
        for (int i = 0; i < 3; i++) {
            bool on = (h_pick_len == LENS[i]);
            char btxt[12];
            snprintf(btxt, sizeof(btxt), "%d EXP", LENS[i]);
            lv_obj_t *b = box_btn(p, 88, 46, btxt, on ? BOX_PAPER : BOX_CARD, on ? BOX_INK_DRK : BOX_PAPER,
                                  on_len_pick, (void *)(intptr_t)LENS[i]);
            lv_obj_align(b, LV_ALIGN_CENTER, (i - 1) * 98, 46);
        }
    }

    lv_obj_t *go = box_btn(p, 240, 52, "LOAD ROLL", bg, fg, on_confirm_load, NULL);
    lv_obj_align(go, LV_ALIGN_BOTTOM_MID, 0, -54);
}

/* ----------------------------------------------------------- Develop Sheet */

static void on_dev_cycle(lv_event_t *e)
{
    int which = (int)(intptr_t)lv_event_get_user_data(e);
    switch (which) {
    case 0: h_dev_lab = (h_dev_lab + 1) % 7; break;
    case 1: h_dev_push = (h_dev_push >= 2) ? -1 : (h_dev_push + 1); break;
    case 2: h_dev_border = (h_dev_border + 1) % 5; break;
    case 3: h_dev_date = !h_dev_date; break;
    case 4: h_dev_leaks = !h_dev_leaks; break;
    case 5: h_dev_grain = !h_dev_grain; break;
    case 6: h_dev_hal = !h_dev_hal; break;
    case 7: h_dev_grade = (h_dev_grade + 1) % 6; break;
    case 8: h_dev_tone = (h_dev_tone + 1) % 4; break;
    }
    render_view();
}

static void on_dev_start(lv_event_t *e)
{
    LV_UNUSED(e);
    svc_halation_develop(h_dev_roll, h_dev_lab, h_dev_push, h_dev_border,
                         h_dev_date, h_dev_leaks, h_dev_grain, h_dev_hal,
                         h_dev_tone, h_dev_grade);
    h_tab = TAB_LAB;
    switch_view(V_HUB);
}

static void build_develop(lv_obj_t *p)
{
    static const char *LABS[] = {"FRONTIER", "NORITSU", "PRINT", "CINE 2383", "LIGHT TBL", "B&W GRADE", "INSTANT"};
    static const char *BORDS[] = {"OFF", "REBATE", "WHITE WM", "BLACK WM", "INSTANT"};
    static const char *TONES[] = {"NONE", "SEPIA", "SELENIUM", "BLUE"};

    bool is_bw = (S.hal.cat && h_dev_look < S.hal.cat_count && S.hal.cat[h_dev_look].is_mono);

    lv_obj_t *go = box_btn(p, 250, 48, "DEVELOP NOW", BOX_AMBER, BOX_AMBER_I, on_dev_start, NULL);
    lv_obj_align(go, LV_ALIGN_TOP_MID, 0, 52);

    lv_obj_t *list = ui_box(p, 336, 304);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 108);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_style_pad_bottom(list, 48, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    char push_s[12];
    snprintf(push_s, sizeof(push_s), h_dev_push > 0 ? "+%d EV" : "%d EV", h_dev_push);
    box_row_btn(list, "LAB", LABS[h_dev_lab % 7], on_dev_cycle, (void *)0);
    box_row_btn(list, "PUSH / PULL", push_s, on_dev_cycle, (void *)1);
    box_row_btn(list, "BORDER", BORDS[h_dev_border % 5], on_dev_cycle, (void *)2);
    box_row_btn(list, "DATE STAMP", h_dev_date ? "ON" : "OFF", on_dev_cycle, (void *)3);
    box_row_btn(list, "LIGHT LEAKS", h_dev_leaks ? "ON" : "OFF", on_dev_cycle, (void *)4);
    box_row_btn(list, "FILM GRAIN", h_dev_grain ? "ON" : "OFF", on_dev_cycle, (void *)5);
    box_row_btn(list, "HALATION", h_dev_hal ? "ON" : "OFF", on_dev_cycle, (void *)6);
    if (is_bw) {
        char gr[12];
        snprintf(gr, sizeof(gr), "GRADE %d", h_dev_grade);
        box_row_btn(list, "PAPER GRADE", gr, on_dev_cycle, (void *)7);
        box_row_btn(list, "TONING", TONES[h_dev_tone % 4], on_dev_cycle, (void *)8);
    }
}

/* --------------------------------------------------------- Controls Drawer */

static void on_ctl_cycle(lv_event_t *e)
{
    int which = (int)(intptr_t)lv_event_get_user_data(e);
    switch (which) {
    case 0: svc_halation_set("ev", S.hal.ev >= 2 ? -2 : S.hal.ev + 1); break;
    case 1: svc_halation_set("wb", (S.hal.wb + 1) % 5); break;
    case 2: svc_halation_set("aspect", (S.hal.aspect + 1) % 4); break;
    case 3: h_timer_s = (h_timer_s == 0 ? 2 : (h_timer_s == 2 ? 10 : 0)); render_view(); break;
    case 4: svc_halation_set("rotation", (S.hal.rotation + 1) % 4); break;
    case 5: svc_halation_set("dbord", (S.hal.dbord + 1) % 4); break;
    case 6: svc_halation_set("ddate", S.hal.ddate ? 0 : 1); break;
    }
}

static void build_controls(lv_obj_t *p)
{
    static const char *WBS[] = {"AUTO", "DAYLIGHT", "CLOUDY", "OFFICE", "TUNGSTEN"};
    static const char *ASPS[] = {"3:2", "4:3", "1:1", "65:24 XPAN"};
    static const char *ROTS[] = {"0 DEG", "90 DEG", "180 DEG", "270 DEG"};
    static const char *DBORDS[] = {"OFF", "REBATE", "WHITE WM", "BLACK WM"};

    lv_obj_align(ui_label(p, "CAMERA CONTROLS", F16B, BOX_PAPER), LV_ALIGN_TOP_MID, 0, 56);

    lv_obj_t *list = ui_box(p, 336, 300);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 90);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_style_pad_bottom(list, 48, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    char ev_s[12], tm_s[12];
    snprintf(ev_s, sizeof(ev_s), S.hal.ev > 0 ? "+%d EV" : "%d EV", S.hal.ev);
    snprintf(tm_s, sizeof(tm_s), h_timer_s ? "%d SEC" : "OFF", h_timer_s);

    box_row_btn(list, "EXPOSURE", ev_s, on_ctl_cycle, (void *)0);
    box_row_btn(list, "WHITE BAL", WBS[S.hal.wb % 5], on_ctl_cycle, (void *)1);
    box_row_btn(list, "ASPECT", ASPS[S.hal.aspect % 4], on_ctl_cycle, (void *)2);
    box_row_btn(list, "SELF-TIMER", tm_s, on_ctl_cycle, (void *)3);
    box_row_btn(list, "ROTATION", ROTS[S.hal.rotation % 4], on_ctl_cycle, (void *)4);
    if (S.hal.is_digital) {
        box_row_btn(list, "WATERMARK", DBORDS[S.hal.dbord % 4], on_ctl_cycle, (void *)5);
        box_row_btn(list, "DATE STAMP", S.hal.ddate ? "ON" : "OFF", on_ctl_cycle, (void *)6);
    }

    lv_obj_t *done = box_btn(p, 160, 42, "DONE", BOX_PAPER, BOX_INK_DRK, on_back_to_vf, NULL);
    lv_obj_align(done, LV_ALIGN_BOTTOM_MID, 0, -24);
}

/* -------------------------------------------------- Remote Gallery Viewer */

static void photo_request_cur(void)
{
    if (!S.hal.gallery || S.hal.gallery_count <= 0) return;
    h_gal_idx = ((h_gal_idx % S.hal.gallery_count) + S.hal.gallery_count) % S.hal.gallery_count;
    svc_halation_fetch_photo(S.hal.gallery[h_gal_idx].thumb);
}

static void on_photo_tap(lv_event_t *e)
{
    LV_UNUSED(e);
    if (S.hal.gallery_count <= 1) return;
    lv_indev_t *indev = lv_indev_active();
    lv_point_t pt = {SCR_C, SCR_C};
    if (indev) lv_indev_get_point(indev, &pt);
    h_gal_idx += (pt.x < SCR_C) ? -1 : 1;
    photo_request_cur();
}

static void on_photo_save(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!S.hal.gallery || S.hal.gallery_count <= 0) return;
    /* Explicit user-requested Save to Watch Photos (zero automatic watch storage!) */
    svc_halation_save_photo(S.hal.gallery[h_gal_idx].thumb);
}

static void photo_update(void)
{
    if (h_view != V_PHOTO || !gal_img) return;
    if (S.hal.gallery_count > 0 && h_last_prev_seq == 0 && !S.hal.preview_busy) {
        photo_request_cur();
    }
    uint32_t seq = 0;
    const lv_image_dsc_t *img = svc_halation_preview(&seq);
    if (img && seq != h_last_prev_seq) {
        lv_image_set_src(gal_img, img);
        lv_obj_invalidate(gal_img);
        h_last_prev_seq = seq;
    }
    char buf[32];
    if (S.hal.gallery_count > 0) snprintf(buf, sizeof(buf), "%d / %d", h_gal_idx + 1, S.hal.gallery_count);
    else snprintf(buf, sizeof(buf), "LOADING");
    ui_label_set(gal_cnt, buf);
    if (gal_spin) {
        if (S.hal.preview_busy) lv_obj_remove_flag(gal_spin, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(gal_spin, LV_OBJ_FLAG_HIDDEN);
    }
}

static void build_photo(lv_obj_t *p)
{
    gal_img = lv_image_create(p);
    lv_obj_set_size(gal_img, SCR, SCR);
    lv_obj_center(gal_img);
    lv_obj_add_flag(gal_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(gal_img, on_photo_tap, LV_EVENT_CLICKED, NULL);

    gal_spin = ui_label(p, "LOADING FROM SD...", F14, BOX_AMBER);
    lv_obj_set_style_bg_color(gal_spin, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(gal_spin, 200, 0);
    lv_obj_set_style_pad_hor(gal_spin, 10, 0);
    lv_obj_set_style_pad_ver(gal_spin, 4, 0);
    lv_obj_align(gal_spin, LV_ALIGN_TOP_MID, 0, 56);

    lv_obj_t *bar = ui_box(p, 240, 56);
    lv_obj_set_style_bg_color(bar, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bar, 195, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_white(), 0);
    lv_obj_set_style_border_opa(bar, 48, 0);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -40);

    gal_cnt = ui_label(bar, "", F16B, BOX_PAPER);
    lv_obj_align(gal_cnt, LV_ALIGN_LEFT_MID, 16, 0);

    lv_obj_t *sv = box_btn(bar, 112, 38, "SAVE WATCH", BOX_PAPER, BOX_INK_DRK, on_photo_save, NULL);
    lv_obj_align(sv, LV_ALIGN_RIGHT_MID, -10, 0);

    photo_update();
}

/* ------------------------------------------------------- Connecting screen */

static void on_retry(lv_event_t *e)
{
    LV_UNUSED(e);
    svc_halation_link(true);
}

static void build_connect(lv_obj_t *p)
{
    /* Halation mark: viewfinder corners around halated red highlight */
    lv_obj_t *mark = ui_box(p, 74, 74);
    lv_obj_align(mark, LV_ALIGN_CENTER, 0, -82);
    lv_obj_set_style_border_width(mark, 2, 0);
    lv_obj_set_style_border_color(mark, BOX_PAPER, 0);
    lv_obj_set_style_border_opa(mark, 210, 0);
    lv_obj_t *dot = ui_box(mark, 24, 24);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, BOX_RED, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_center(dot);

    lv_obj_t *ttl = ui_label(p, "HALATION 32", F24, BOX_PAPER);
    lv_obj_set_style_text_letter_space(ttl, 3, 0);
    lv_obj_align(ttl, LV_ALIGN_CENTER, 0, -14);

    const char *msg = S.hal.note[0] ? S.hal.note : "Connecting to XIAO Sense...";
    lv_obj_t *sub = ui_label(p, msg, F16, BOX_DIM);
    lv_obj_set_width(sub, 310);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 32);

    if (S.hal.status == HAL_ERROR || S.hal.status == HAL_OFF) {
        lv_obj_t *rb = box_btn(p, 168, 48, "CONNECT", BOX_RED, BOX_INK_DRK, on_retry, NULL);
        lv_obj_align(rb, LV_ALIGN_CENTER, 0, 108);
    } else {
        lv_obj_t *ld = ui_metro_loader(p);
        lv_obj_align(ld, LV_ALIGN_CENTER, 0, 102);
    }
}

/* ----------------------------------------------------------- View Router */

static void render_view(void)
{
    if (!h_root) return;
    lv_obj_clean(h_root);
    vf_img = vf_flash = vf_top_btn = vf_top_dot = vf_top_lbl = vf_top_cnt = NULL;
    vf_shutter = vf_disc = vf_cnt_lbl = vf_fit_lbl = vf_warn = vf_cta = NULL;
    gal_img = gal_cnt = gal_spin = NULL;
    for (int i = 0; i < 8; i++) vf_corners[i] = NULL;

    if (S.hal.status != HAL_READY) {
        build_connect(h_root);
        return;
    }

    switch (h_view) {
    case V_VF:       build_vf(h_root); break;
    case V_HUB:      build_hub(h_root); break;
    case V_LOAD:     build_load(h_root); break;
    case V_DEVELOP:  build_develop(h_root); break;
    case V_CONTROLS: build_controls(h_root); break;
    case V_PHOTO:    build_photo(h_root); break;
    default:         build_connect(h_root); break;
    }
}

static void on_hal_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e != EVT_HALATION || !h_scr) return;

    if (S.hal.toast[0]) {
        shell_toast(S.hal.toast);
        S.hal.toast[0] = 0;
    }

    if (S.hal.status == HAL_READY && h_view == V_CONNECT) {
        /* Jump directly to Viewfinder if digital or roll loaded, else Shoot Hub */
        if (S.hal.is_digital || S.hal.has_roll) {
            switch_view(V_VF);
        } else {
            h_tab = TAB_FILMS;
            switch_view(V_HUB);
        }
        return;
    }
    if (S.hal.status != HAL_READY && h_view != V_CONNECT) {
        switch_view(V_CONNECT);
        return;
    }

    /* Auto-prompt Rewind when final exposure of a film roll is taken */
    if (S.hal.roll_full_prompt && h_view == V_VF) {
        S.hal.roll_full_prompt = false;
        shell_toast("Roll finished! Tap Rewind");
    }

    if (h_view == V_VF) {
        vf_update();
    } else if (h_view == V_PHOTO) {
        photo_update();
    } else {
        render_view();
    }
}

static bool hal_back(void)
{
    if (h_view == V_LOAD || h_view == V_DEVELOP || h_view == V_PHOTO) {
        switch_view(V_HUB);
        return true;
    }
    if (h_view == V_HUB || h_view == V_CONTROLS) {
        switch_view(V_VF);
        return true;
    }
    return false;
}

static bool hal_side_btn(void)
{
    /* Physical Side (BOOT) button acts as hardware shutter release in viewfinder! */
    if (h_view == V_VF && S.hal.status == HAL_READY) {
        on_shutter_tap(NULL);
        return true;
    }
    return false;
}

static void hal_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != h_scr) return;
    h_scr = h_root = NULL;
    h_countdown = 0;
    svc_halation_stream(false);
    svc_halation_link(false);
}

static void hal_create(lv_obj_t *scr)
{
    h_scr = scr;
    h_view = V_CONNECT;
    h_tab = TAB_FILMS;
    h_countdown = 0;
    lv_obj_set_style_bg_color(scr, BOX_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    h_root = ui_box(scr, SCR, SCR);
    lv_obj_center(h_root);

    lv_obj_add_event_cb(scr, hal_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, on_hal_event, NULL);
    ui_timer(scr, on_timer_tick, 1000, NULL);

    render_view();
    svc_halation_link(true);
}

const app_t app_halation = {
    .id = "halation",
    .name = "Halation",
    .icon = &ic_aperture_48,
    .color = 0xF0442A,
    .create = hal_create,
    .back = hal_back,
    .side_btn = hal_side_btn,
    .keep_awake = true,
    .no_clock = true,
};
