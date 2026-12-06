/* IMU, Focus, Remote, Checklists & Smart Home Metro apps:
 *   Level     2D bullseye spirit level & tilt angle readout (QMI8658 IMU)
 *   Focus     Guided Breathing (4-4-4-4 / 4-7-8) + Pomodoro 25/5 focus timer
 *   Shutter   Phone camera remote shutter (Now / 3s / 10s countdown)
 *   Checklist Synced to-do / grocery checklist with phone app
 *   Home      LAN / Smart Home webhook Live Tiles
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../core/svc.h"
#include "../ui/ui.h"

/* =========================================================== SPIRIT LEVEL */

static lv_obj_t *lv_scr, *lv_canvas, *lv_deg, *lv_badge;
static float lv_bx, lv_by; /* smoothed bubble offset (-1..+1) */
static bool lv_was_flat;

static void level_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    bool flat = hypotf(lv_bx, lv_by) < 0.032f; /* within ~1.8 deg */

    /* Concentric Metro bullseye rings */
    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.center.x = cx, ring.center.y = cy;
    ring.start_angle = 0, ring.end_angle = 360;
    ring.width = 2;
    ring.color = C_LINE;
    ring.radius = 94;
    lv_draw_arc(layer, &ring);
    ring.radius = 48;
    lv_draw_arc(layer, &ring);
    ring.radius = 18;
    ring.color = flat ? C_GOOD : ui_accent();
    ring.width = 2;
    lv_draw_arc(layer, &ring);

    /* Crosshair ticks */
    lv_draw_rect_dsc_t ch;
    lv_draw_rect_dsc_init(&ch);
    ch.bg_color = C_LINE;
    ch.bg_opa = LV_OPA_COVER;
    lv_area_t h = {cx - 94, cy, cx + 94, cy};
    lv_area_t v = {cx, cy - 94, cx, cy + 94};
    lv_draw_rect(layer, &ch, &h);
    lv_draw_rect(layer, &ch, &v);

    /* Bubble (clamped to inner circle radius 78) */
    float bx = lv_bx, by = lv_by;
    float r = hypotf(bx, by);
    if (r > 1.0f) bx /= r, by /= r;
    int px = cx + (int)(bx * 78.0f);
    int py = cy + (int)(by * 78.0f);

    lv_draw_rect_dsc_t bub;
    lv_draw_rect_dsc_init(&bub);
    bub.bg_color = flat ? C_GOOD : ui_accent();
    bub.bg_opa = LV_OPA_COVER;
    bub.radius = LV_RADIUS_CIRCLE;
    lv_area_t ba = {px - 14, py - 14, px + 14, py + 14};
    lv_draw_rect(layer, &bub, &ba);
}

static void level_tick(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!lv_scr) return;
    float ax = 0, ay = 0, az = 1.0f;
    if (!svc_imu_accel(&ax, &ay, &az)) return;
    float pitch = atan2f(ax, sqrtf(ay * ay + az * az)) * 57.29578f;
    float roll = atan2f(ay, sqrtf(ax * ax + az * az)) * 57.29578f;
    lv_bx = pitch / 45.0f;
    lv_by = roll / 45.0f;
    bool flat = fabsf(pitch) < 1.5f && fabsf(roll) < 1.5f;
    if (flat && !lv_was_flat) svc_sound(SND_TAP);
    lv_was_flat = flat;

    char buf[36];
    snprintf(buf, sizeof(buf), "X %+.1f\xc2\xb0   Y %+.1f\xc2\xb0", pitch, roll);
    lv_label_set_text(lv_deg, buf);
    lv_label_set_text(lv_badge, flat ? "LEVEL" : "TILT");
    lv_obj_set_style_text_color(lv_badge, flat ? C_GOOD : ui_accent(), 0);
    lv_obj_invalidate(lv_canvas);
}

static void level_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != lv_scr) return;
    lv_scr = lv_canvas = lv_deg = lv_badge = NULL;
}

static void level_create(lv_obj_t *scr)
{
    lv_scr = scr;
    lv_bx = lv_by = 0.0f;
    lv_was_flat = false;
    lv_obj_add_event_cb(scr, level_closed, LV_EVENT_DELETE, NULL);

    lv_badge = ui_label(scr, "LEVEL", F14, ui_accent());
    lv_obj_set_style_text_letter_space(lv_badge, 2, 0);
    lv_obj_align(lv_badge, LV_ALIGN_TOP_MID, 0, 62);

    lv_canvas = ui_box(scr, 210, 210);
    lv_obj_align(lv_canvas, LV_ALIGN_CENTER, 0, -6);
    lv_obj_add_event_cb(lv_canvas, level_draw, LV_EVENT_DRAW_MAIN, NULL);

    lv_deg = ui_label(scr, "X +0.0\xc2\xb0   Y +0.0\xc2\xb0", F20, C_TEXT);
    lv_obj_align(lv_deg, LV_ALIGN_BOTTOM_MID, 0, -68);

    ui_timer(scr, level_tick, 40, NULL);
}

const app_t app_level = {
    .id = "level", .name = "Level", .icon = &ic_target_48, .color = 0x00A300, .create = level_create, .keep_awake = true,
};

/* ============================================== BREATHE & POMODORO FOCUS */

static lv_obj_t *fc_scr, *fc_tab_b, *fc_tab_p, *fc_br_box, *fc_pm_box;
static lv_obj_t *fc_ring, *fc_phase, *fc_sub, *fc_br_btn;
static lv_obj_t *fc_pm_time, *fc_pm_state, *fc_pm_bar, *fc_pm_btn;
static bool fc_pomo_mode, fc_br_on, fc_pm_on, fc_pm_break;
static int fc_br_step, fc_br_cycles, fc_pm_left = 25 * 60, fc_pm_round = 1;
static uint32_t fc_br_ms;
static float fc_ring_scale = 0.45f;

static void focus_mode_apply(void)
{
    if (!fc_scr) return;
    if (fc_pomo_mode) {
        lv_obj_add_flag(fc_br_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(fc_pm_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(fc_pm_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(fc_br_box, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_bg_color(fc_tab_b, !fc_pomo_mode ? ui_accent() : C_SURF, 0);
    lv_obj_set_style_bg_color(fc_tab_p, fc_pomo_mode ? ui_accent() : C_SURF, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(fc_tab_b, 0), !fc_pomo_mode ? ui_on_accent() : C_TEXT, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(fc_tab_p, 0), fc_pomo_mode ? ui_on_accent() : C_TEXT, 0);
}

static void fc_sw_br(lv_event_t *e) { LV_UNUSED(e); fc_pomo_mode = false; focus_mode_apply(); }
static void fc_sw_pm(lv_event_t *e) { LV_UNUSED(e); fc_pomo_mode = true; focus_mode_apply(); }

static void fc_ring_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);
    int cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
    lv_color_t acc = ui_accent();

    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx, d.center.y = cy;
    d.start_angle = 0, d.end_angle = 360;
    d.radius = 68, d.width = 4, d.color = C_SURF2;
    lv_draw_arc(layer, &d);

    int r = (int)(26.0f + fc_ring_scale * 42.0f);
    d.radius = (uint16_t)r, d.width = 10, d.color = acc;
    lv_draw_arc(layer, &d);
}

static void fc_br_toggle(lv_event_t *e)
{
    LV_UNUSED(e);
    fc_br_on = !fc_br_on;
    fc_br_step = 0;
    fc_br_ms = svc_millis();
    if (fc_br_on) svc_sound(SND_CHIME);
    lv_label_set_text(lv_obj_get_child(fc_br_btn, 0), fc_br_on ? "Stop" : "Start");
}

static void fc_pm_paint(void)
{
    if (!fc_pm_time) return;
    char buf[32];
    snprintf(buf, sizeof(buf), "%02d:%02d", fc_pm_left / 60, fc_pm_left % 60);
    lv_label_set_text(fc_pm_time, buf);
    snprintf(buf, sizeof(buf), "%s  " LV_SYMBOL_BULLET "  ROUND %d/4", fc_pm_break ? "BREAK" : "FOCUS", fc_pm_round);
    lv_label_set_text(fc_pm_state, buf);
    lv_obj_set_style_text_color(fc_pm_state, fc_pm_break ? C_GOOD : ui_accent(), 0);
    int total = fc_pm_break ? 5 * 60 : 25 * 60;
    int pct = total > 0 ? ((total - fc_pm_left) * 100) / total : 0;
    ui_bar_set(fc_pm_bar, pct);
    lv_label_set_text(lv_obj_get_child(fc_pm_btn, 0), fc_pm_on ? "Pause" : "Start");
}

static void fc_pm_toggle(lv_event_t *e)
{
    LV_UNUSED(e);
    fc_pm_on = !fc_pm_on;
    fc_pm_paint();
}

static void fc_pm_reset(lv_event_t *e)
{
    LV_UNUSED(e);
    fc_pm_on = false;
    fc_pm_break = false;
    fc_pm_round = 1;
    fc_pm_left = 25 * 60;
    fc_pm_paint();
}

static void focus_tick(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!fc_scr) return;
    if (fc_br_on) {
        /* 4-4-4-4 box breathing (4000 ms per phase). */
        uint32_t dt = svc_millis() - fc_br_ms;
        if (dt >= 4000) {
            fc_br_ms = svc_millis();
            fc_br_step = (fc_br_step + 1) % 4;
            if (fc_br_step == 0) fc_br_cycles++;
            svc_sound(fc_br_step == 0 || fc_br_step == 2 ? SND_CHIME : SND_TAP);
            dt = 0;
        }
        float u = (float)dt / 4000.0f;
        static const char *const names[] = {"Inhale", "Hold", "Exhale", "Hold"};
        if (fc_br_step == 0) fc_ring_scale = u;
        else if (fc_br_step == 1) fc_ring_scale = 1.0f;
        else if (fc_br_step == 2) fc_ring_scale = 1.0f - u;
        else fc_ring_scale = 0.0f;
        lv_label_set_text(fc_phase, names[fc_br_step]);
        char buf[32];
        snprintf(buf, sizeof(buf), "4s box  " LV_SYMBOL_BULLET "  %d cycles", fc_br_cycles);
        lv_label_set_text(fc_sub, buf);
        lv_obj_invalidate(fc_ring);
    }
}

static void focus_sec(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e != EVT_SECOND || !fc_pm_on) return;
    if (fc_pm_left > 0) fc_pm_left--;
    if (fc_pm_left == 0) {
        svc_sound(SND_CHIME);
        if (!fc_pm_break) {
            fc_pm_break = true;
            fc_pm_left = 5 * 60;
            shell_toast("Take a 5m break");
        } else {
            fc_pm_break = false;
            fc_pm_round = fc_pm_round < 4 ? fc_pm_round + 1 : 1;
            fc_pm_left = 25 * 60;
            shell_toast("Focus round ready");
        }
    }
    fc_pm_paint();
}

static void focus_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != fc_scr) return;
    fc_br_on = false;
    fc_scr = fc_tab_b = fc_tab_p = fc_br_box = fc_pm_box = NULL;
    fc_ring = fc_phase = fc_sub = fc_br_btn = fc_pm_time = fc_pm_state = fc_pm_bar = fc_pm_btn = NULL;
}

static void focus_create(lv_obj_t *scr)
{
    fc_scr = scr;
    lv_obj_add_event_cb(scr, focus_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, focus_sec, NULL);

    lv_obj_t *tabs = ui_box(scr, 240, 44);
    lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tabs, 6, 0);
    fc_tab_b = ui_tile(tabs, 117, 44, ui_accent(), fc_sw_br, NULL);
    lv_obj_center(ui_label(fc_tab_b, "Breathe", F16B, ui_on_accent()));
    fc_tab_p = ui_tile(tabs, 117, 44, C_SURF, fc_sw_pm, NULL);
    lv_obj_center(ui_label(fc_tab_p, "Focus", F16B, C_TEXT));

    /* Breathe pane */
    fc_br_box = ui_box(scr, 308, 280);
    lv_obj_align(fc_br_box, LV_ALIGN_CENTER, 0, 28);
    fc_ring = ui_box(fc_br_box, 160, 160);
    lv_obj_align(fc_ring, LV_ALIGN_TOP_MID, 0, 4);
    lv_obj_add_event_cb(fc_ring, fc_ring_draw, LV_EVENT_DRAW_MAIN, NULL);
    fc_phase = ui_label(fc_ring, "Ready", F20, C_TEXT);
    lv_obj_center(fc_phase);

    fc_sub = ui_label(fc_br_box, "4-4-4-4 box breathing", F16, C_DIM);
    lv_obj_align(fc_sub, LV_ALIGN_TOP_MID, 0, 174);
    fc_br_btn = ui_flat_btn(fc_br_box, "Start", true, fc_br_toggle, NULL);
    lv_obj_set_width(fc_br_btn, 180);
    lv_obj_align(fc_br_btn, LV_ALIGN_TOP_MID, 0, 212);

    /* Pomodoro pane */
    fc_pm_box = ui_box(scr, 308, 280);
    lv_obj_align(fc_pm_box, LV_ALIGN_CENTER, 0, 28);
    fc_pm_state = ui_label(fc_pm_box, "FOCUS  " LV_SYMBOL_BULLET "  ROUND 1/4", F14, ui_accent());
    lv_obj_set_style_text_letter_space(fc_pm_state, 2, 0);
    lv_obj_align(fc_pm_state, LV_ALIGN_TOP_MID, 0, 16);
    fc_pm_time = ui_label(fc_pm_box, "25:00", F48, C_TEXT);
    lv_obj_align(fc_pm_time, LV_ALIGN_TOP_MID, 0, 52);
    fc_pm_bar = ui_bar(fc_pm_box, 260, 8, C_SURF2, ui_accent());
    lv_obj_align(fc_pm_bar, LV_ALIGN_TOP_MID, 0, 128);

    lv_obj_t *prow = ui_box(fc_pm_box, 260, 52);
    lv_obj_align(prow, LV_ALIGN_TOP_MID, 0, 170);
    lv_obj_set_flex_flow(prow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(prow, 8, 0);
    fc_pm_btn = ui_flat_btn(prow, "Start", true, fc_pm_toggle, NULL);
    lv_obj_set_width(fc_pm_btn, 146);
    lv_obj_t *prst = ui_flat_btn(prow, "Reset", false, fc_pm_reset, NULL);
    lv_obj_set_width(prst, 106);

    fc_pm_paint();
    focus_mode_apply();
    ui_timer(scr, focus_tick, 50, NULL);
}

const app_t app_focus = {
    .id = "focus", .name = "Focus", .icon = &ic_heart_48, .color = 0x1BA1E2, .create = focus_create, .keep_awake = true,
};

/* =================================================== PHONE CAMERA SHUTTER */

static lv_obj_t *sh_scr, *sh_count, *sh_delay_lbl;
static int sh_delay = 0, sh_left = 0;

static void shutter_delay_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    sh_delay = sh_delay == 0 ? 3 : (sh_delay == 3 ? 10 : 0);
    char buf[24];
    snprintf(buf, sizeof(buf), sh_delay ? "Timer: %ds" : "Timer: Now", sh_delay);
    if (sh_delay_lbl) lv_label_set_text(sh_delay_lbl, buf);
}

static void shutter_trigger_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (sh_left > 0) {
        sh_left = 0;
        if (sh_count) lv_label_set_text(sh_count, "Tap to snap");
        return;
    }
    if (sh_delay == 0) {
        svc_shutter_snap();
        svc_sound(SND_TAP);
        shell_toast("Shutter sent");
    } else {
        sh_left = sh_delay;
        char buf[16];
        snprintf(buf, sizeof(buf), "%d...", sh_left);
        if (sh_count) lv_label_set_text(sh_count, buf);
        svc_sound(SND_TAP);
    }
}

static void shutter_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e != EVT_SECOND || sh_left <= 0 || !sh_scr) return;
    sh_left--;
    if (sh_left == 0) {
        svc_shutter_snap();
        svc_sound(SND_OK);
        lv_label_set_text(sh_count, "Snapped!");
    } else {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d...", sh_left);
        lv_label_set_text(sh_count, buf);
        svc_sound(SND_TAP);
    }
}

static void shutter_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != sh_scr) return;
    sh_left = 0;
    sh_scr = sh_count = sh_delay_lbl = NULL;
}

static void shutter_create(lv_obj_t *scr)
{
    sh_scr = scr;
    sh_left = 0;
    lv_obj_add_event_cb(scr, shutter_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, shutter_event, NULL);

    lv_obj_t *k = ui_label(scr, "PHONE CAMERA", F14, ui_accent());
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_TOP_MID, 0, 68);

    lv_obj_t *btn = ui_tile(scr, 156, 156, ui_accent(), shutter_trigger_cb, NULL);
    lv_obj_align(btn, LV_ALIGN_CENTER, 0, -24);
    lv_obj_center(ui_icon(btn, &ic_aperture_48, ui_on_accent()));

    sh_count = ui_label(scr, "Tap to snap", F20, C_TEXT);
    lv_obj_align(sh_count, LV_ALIGN_CENTER, 0, 80);

    lv_obj_t *tbtn = ui_flat_btn(scr, sh_delay ? "Timer: 3s" : "Timer: Now", false, shutter_delay_cb, NULL);
    sh_delay_lbl = lv_obj_get_child(tbtn, 0);
    lv_obj_align(tbtn, LV_ALIGN_BOTTOM_MID, 0, -56);
}

const app_t app_shutter = {
    .id = "shutter", .name = "Shutter", .icon = &ic_aperture_48, .color = 0xFA6800, .create = shutter_create, .keep_awake = true,
};

/* ======================================================== SYNCED CHECKLIST */

static lv_obj_t *ck_scr, *ck_list;

static void checklist_rebuild(void);

static void ck_rebuild_async(void *arg)
{
    LV_UNUSED(arg);
    if (ck_scr) checklist_rebuild();
}

static void ck_toggle_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= NOTE_COUNT) return;
    NOTES[idx].done = !NOTES[idx].done;
    svc_sound(SND_TAP);
    notes_changed();
    svc_notes_sync();
}

static void ck_clear_done_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    int w = 0;
    for (int i = 0; i < NOTE_COUNT; i++) {
        if (!NOTES[i].done) NOTES[w++] = NOTES[i];
    }
    NOTE_COUNT = w;
    notes_changed();
    svc_notes_sync();
}

static void ck_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_NOTES || e == EVT_SETTINGS) lv_async_call(ck_rebuild_async, NULL);
}

static void ck_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != ck_scr) return;
    ck_scr = ck_list = NULL;
}

static void checklist_rebuild(void)
{
    if (!ck_list) return;
    lv_obj_clean(ck_list);
    ui_page_header(ck_list, "PHONE SYNC", "checklist");

    if (NOTE_COUNT == 0) {
        lv_obj_t *h = ui_label(ck_list, "Add checklist items in the Orbit Android app to check them off on your wrist.", F16, C_DIM);
        lv_obj_set_width(h, 300);
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        return;
    }

    bool any_done = false;
    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    for (int i = 0; i < NOTE_COUNT; i++) {
        bool done = NOTES[i].done != 0;
        if (done) any_done = true;
        lv_obj_t *row = ui_tile(ck_list, 308, 56, C_SURF, ck_toggle_cb, (void *)(intptr_t)i);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(row, 12, 0);
        lv_obj_set_style_pad_column(row, 12, 0);

        lv_obj_t *box = ui_box(row, 28, 28);
        lv_obj_set_style_bg_color(box, done ? acc : C_BG, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(box, 2, 0);
        lv_obj_set_style_border_color(box, done ? acc : C_DIM, 0);
        if (done) lv_obj_center(ui_label(box, LV_SYMBOL_OK, F14, on_acc));

        lv_obj_t *t = ui_label_fit(row, NOTES[i].text, F20, done ? C_DIM : C_TEXT, 240);
        if (done) lv_obj_set_style_text_decor(t, LV_TEXT_DECOR_STRIKETHROUGH, 0);
    }
    if (any_done) {
        lv_obj_t *clr = ui_flat_btn(ck_list, "Clear completed", false, ck_clear_done_cb, NULL);
        lv_obj_set_width(clr, 308);
    }
}

static void checklist_create(lv_obj_t *scr)
{
    ck_scr = scr;
    ck_list = ui_list(scr);
    lv_obj_add_event_cb(scr, ck_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, ck_event, NULL);
    checklist_rebuild();
}

const app_t app_notes = {
    .id = "notes", .name = "Checklist", .icon = &ic_check_48, .color = 0x0050EF, .create = checklist_create,
};

/* =================================================== SMART HOME WEBHOOKS */

static lv_obj_t *hm_scr, *hm_list, *hm_status;

static void home_rebuild(void);

static void hm_rebuild_async(void *arg)
{
    LV_UNUSED(arg);
    if (hm_scr) home_rebuild();
}

static void hm_fire_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    svc_sound(SND_TAP);
    svc_webhook_fire(idx);
}

static void hm_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_WEBHOOK) {
        if (S.webhook.msg[0] && !S.webhook.busy) shell_toast(S.webhook.msg);
        lv_async_call(hm_rebuild_async, NULL);
    } else if (e == EVT_SETTINGS) {
        lv_async_call(hm_rebuild_async, NULL);
    }
}

static void hm_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != hm_scr) return;
    hm_scr = hm_list = hm_status = NULL;
}

static void home_rebuild(void)
{
    if (!hm_list) return;
    lv_obj_clean(hm_list);
    hm_status = NULL;
    ui_page_header(hm_list, "SMART HOME", "actions");

    if (S.webhook.msg[0]) {
        hm_status = ui_label(hm_list, S.webhook.msg, F16, S.webhook.busy ? ui_accent() : (S.webhook.ok ? C_GOOD : C_BAD));
    }

    if (WEBHOOK_COUNT == 0) {
        lv_obj_t *h = ui_label(hm_list, "Add Home Assistant or LAN webhooks in the Orbit Android app or at http://orbit.local.", F16, C_DIM);
        lv_obj_set_width(h, 300);
        lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
        return;
    }

    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    for (int i = 0; i < WEBHOOK_COUNT; i += 2) {
        lv_obj_t *row = ui_box(hm_list, 308, 108);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, 8, 0);
        for (int k = 0; k < 2 && i + k < WEBHOOK_COUNT; k++) {
            int idx = i + k;
            lv_obj_t *sq = ui_tile(row, 150, 108, (idx % 2 == 0) ? acc : C_SURF, hm_fire_cb, (void *)(intptr_t)idx);
            lv_color_t fg = (idx % 2 == 0) ? on_acc : C_TEXT;
            lv_color_t sub = (idx % 2 == 0) ? on_acc : C_DIM;
            lv_obj_align(ui_label(sq, WEBHOOKS[idx].method == 0 ? "POST" : "GET", F14, sub), LV_ALIGN_TOP_LEFT, 12, 10);
            lv_obj_t *lb = ui_label_fit(sq, WEBHOOKS[idx].label[0] ? WEBHOOKS[idx].label : "Action", F20, fg, 126);
            lv_obj_align(lb, LV_ALIGN_BOTTOM_LEFT, 12, -12);
        }
    }
}

static void home_app_create(lv_obj_t *scr)
{
    hm_scr = scr;
    hm_list = ui_list(scr);
    lv_obj_add_event_cb(scr, hm_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, hm_event, NULL);
    home_rebuild();
}

const app_t app_home = {
    .id = "home", .name = "Home", .icon = &ic_bolt_48, .color = 0xF0A30A, .create = home_app_create,
};
