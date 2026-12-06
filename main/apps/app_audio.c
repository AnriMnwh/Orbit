/* Audio & dual-mic Metro apps: Voice Memos, Chromatic Tuner & Metronome, Sound Level Meter. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../core/svc.h"
#include "../ui/ui.h"

/* ============================================================ VOICE MEMOS */

static lv_obj_t *mm_scr, *mm_list;

static void memos_rebuild(void);

static void memo_rec_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    svc_memo_record(!S.memo.recording);
}

static void memo_play_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    svc_memo_play(S.memo.playing == idx ? -1 : idx);
}

static void memo_del_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    svc_memo_delete(idx);
}

static void memos_rebuild_async(void *arg)
{
    LV_UNUSED(arg);
    if (mm_scr) memos_rebuild();
}

static void memos_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_MEMOS || e == EVT_SETTINGS) lv_async_call(memos_rebuild_async, NULL);
}

static void memos_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != mm_scr) return;
    if (S.memo.recording) svc_memo_record(false);
    if (S.memo.playing >= 0) svc_memo_play(-1);
    mm_scr = mm_list = NULL;
}

static void memos_rebuild(void)
{
    if (!mm_list) return;
    lv_obj_clean(mm_list);
    ui_page_header(mm_list, "VOICE", "memos");

    char btn_txt[32];
    if (S.memo.recording) snprintf(btn_txt, sizeof(btn_txt), "Stop  0:%02u", (unsigned)S.memo.rec_sec);
    else strlcpy(btn_txt, "Record memo", sizeof(btn_txt));
    lv_obj_t *rec = ui_tile(mm_list, 308, 60, S.memo.recording ? C_BAD : ui_accent(), memo_rec_cb, NULL);
    lv_color_t rfg = S.memo.recording ? lv_color_white() : ui_on_accent();
    lv_obj_t *rl = ui_label(rec, btn_txt, F20, rfg);
    lv_obj_center(rl);

    if (S.memo.count == 0) {
        lv_obj_t *hint = ui_label(mm_list, "Tap Record to save up to 8 short voice memos (15s each).", F16, C_DIM);
        lv_obj_set_width(hint, 300);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
        return;
    }

    for (int i = 0; i < S.memo.count; i++) {
        bool playing = S.memo.playing == i;
        lv_obj_t *row = ui_box(mm_list, 308, 60);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 6, 0);

        lv_obj_t *play = ui_tile(row, 242, 60, playing ? ui_accent() : C_SURF, memo_play_cb, (void *)(intptr_t)i);
        lv_color_t fg = playing ? ui_on_accent() : C_TEXT;
        lv_color_t sub = playing ? ui_on_accent() : C_DIM;
        char title[24], meta[16];
        snprintf(title, sizeof(title), playing ? "Playing %d" : "Memo %d", S.memo.count - i);
        snprintf(meta, sizeof(meta), "%us", (unsigned)S.memo.items[i].seconds);
        lv_obj_align(ui_label(play, title, F20, fg), LV_ALIGN_LEFT_MID, 14, 0);
        lv_obj_align(ui_label(play, meta, F16, sub), LV_ALIGN_RIGHT_MID, -14, 0);

        lv_obj_t *del = ui_tile(row, 60, 60, C_SURF2, memo_del_cb, (void *)(intptr_t)i);
        lv_obj_center(ui_label(del, LV_SYMBOL_CLOSE, F20, C_BAD));
    }
}

static void memos_create(lv_obj_t *scr)
{
    mm_scr = scr;
    mm_list = ui_list(scr);
    lv_obj_add_event_cb(scr, memos_closed, LV_EVENT_DELETE, NULL);
    bus_watch(scr, memos_event, NULL);
    memos_rebuild();
}

const app_t app_memos = {
    .id = "memos", .name = "Memos", .icon = &ic_rec_48, .color = 0xE51400, .create = memos_create, .keep_awake = true,
};

/* ============================================ CHROMATIC TUNER & METRONOME */

static lv_obj_t *tn_scr, *tn_tab_t, *tn_tab_m, *tn_tuner_box, *tn_metro_box;
static lv_obj_t *tn_note, *tn_hz, *tn_cents, *tn_needle;
static lv_obj_t *tn_bpm_lbl, *tn_sig_lbl, *tn_start_btn, *tn_start_lbl, *tn_dots[6];
static bool tn_metro_mode, tn_running;
static int tn_bpm = 120, tn_beats = 4, tn_beat_idx;
static uint32_t tn_next_ms, tn_last_tap_ms;

static void tuner_mode_apply(void)
{
    if (!tn_scr) return;
    if (tn_metro_mode) {
        svc_mic_monitor(false);
        lv_obj_add_flag(tn_tuner_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(tn_metro_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        tn_running = false;
        lv_obj_add_flag(tn_metro_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(tn_tuner_box, LV_OBJ_FLAG_HIDDEN);
        svc_mic_monitor(true);
    }
    lv_obj_set_style_bg_color(tn_tab_t, !tn_metro_mode ? ui_accent() : C_SURF, 0);
    lv_obj_set_style_bg_color(tn_tab_m, tn_metro_mode ? ui_accent() : C_SURF, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(tn_tab_t, 0), !tn_metro_mode ? ui_on_accent() : C_TEXT, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(tn_tab_m, 0), tn_metro_mode ? ui_on_accent() : C_TEXT, 0);
}

static void tn_switch_tuner(lv_event_t *e)
{
    LV_UNUSED(e);
    tn_metro_mode = false;
    tuner_mode_apply();
}

static void tn_switch_metro(lv_event_t *e)
{
    LV_UNUSED(e);
    tn_metro_mode = true;
    tuner_mode_apply();
}

static void metro_paint(void)
{
    if (!tn_bpm_lbl) return;
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", tn_bpm);
    lv_label_set_text(tn_bpm_lbl, buf);
    snprintf(buf, sizeof(buf), "%d/4", tn_beats);
    lv_label_set_text(tn_sig_lbl, buf);
    lv_label_set_text(tn_start_lbl, tn_running ? "Stop" : "Start");
    lv_obj_set_style_bg_color(tn_start_btn, tn_running ? C_BAD : ui_accent(), 0);
    lv_obj_set_style_text_color(tn_start_lbl, tn_running ? lv_color_white() : ui_on_accent(), 0);
    for (int i = 0; i < 6; i++) {
        if (i < tn_beats) {
            lv_obj_remove_flag(tn_dots[i], LV_OBJ_FLAG_HIDDEN);
            bool lit = tn_running && (tn_beat_idx == i);
            lv_obj_set_style_bg_color(tn_dots[i], lit ? (i == 0 ? C_GOOD : ui_accent()) : C_SURF2, 0);
        } else {
            lv_obj_add_flag(tn_dots[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void metro_step_bpm(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    tn_bpm += d;
    if (tn_bpm < 40) tn_bpm = 40;
    if (tn_bpm > 220) tn_bpm = 220;
    metro_paint();
}

static void metro_tap_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    uint32_t now = svc_millis();
    if (tn_last_tap_ms && now > tn_last_tap_ms && now - tn_last_tap_ms < 2000) {
        int bpm = (int)(60000u / (now - tn_last_tap_ms));
        if (bpm >= 40 && bpm <= 220) tn_bpm = (tn_bpm + bpm) / 2;
    }
    tn_last_tap_ms = now;
    svc_sound(SND_TAP);
    metro_paint();
}

static void metro_sig_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    static const int sigs[] = {4, 3, 2, 6};
    int next = 4;
    for (int i = 0; i < 4; i++) {
        if (sigs[i] == tn_beats) {
            next = sigs[(i + 1) % 4];
            break;
        }
    }
    tn_beats = next;
    tn_beat_idx = 0;
    metro_paint();
}

static void metro_toggle_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    tn_running = !tn_running;
    tn_beat_idx = 0;
    tn_next_ms = svc_millis();
    metro_paint();
}

static void tuner_tick(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!tn_scr) return;
    if (tn_metro_mode) {
        if (!tn_running) return;
        uint32_t now = svc_millis();
        if ((int32_t)(now - tn_next_ms) >= 0) {
            svc_sound(tn_beat_idx == 0 ? SND_TICK : SND_TOCK);
            metro_paint();
            tn_beat_idx = (tn_beat_idx + 1) % tn_beats;
            tn_next_ms = now + (uint32_t)(60000 / tn_bpm);
        }
        return;
    }
    float db = 0, hz = 0, lvl = 0;
    svc_mic_stats(&db, &hz, &lvl);
    static const char *const NOTES_12[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (hz < 65.0f || hz > 1050.0f) {
        lv_label_set_text(tn_note, "--");
        lv_obj_set_style_text_color(tn_note, C_DIM, 0);
        lv_label_set_text(tn_hz, "Play a note");
        lv_label_set_text(tn_cents, "");
        lv_obj_set_pos(tn_needle, 126, 0);
        return;
    }
    float midi = 69.0f + 12.0f * log2f(hz / 440.0f);
    int nearest = (int)lroundf(midi);
    int cents = (int)lroundf((midi - (float)nearest) * 100.0f);
    if (cents < -50) cents = -50;
    if (cents > 50) cents = 50;
    int note_i = ((nearest % 12) + 12) % 12;
    int oct = nearest / 12 - 1;
    char buf[24];
    snprintf(buf, sizeof(buf), "%s%d", NOTES_12[note_i], oct);
    bool in_tune = cents >= -5 && cents <= 5;
    lv_label_set_text(tn_note, buf);
    lv_obj_set_style_text_color(tn_note, in_tune ? C_GOOD : C_TEXT, 0);
    snprintf(buf, sizeof(buf), "%.1f Hz", hz);
    lv_label_set_text(tn_hz, buf);
    snprintf(buf, sizeof(buf), in_tune ? "IN TUNE" : "%+d cents", cents);
    lv_label_set_text(tn_cents, buf);
    lv_obj_set_style_text_color(tn_cents, in_tune ? C_GOOD : ui_accent(), 0);
    int x = 126 + (cents * 120) / 50;
    lv_obj_set_pos(tn_needle, x, 0);
    lv_obj_set_style_bg_color(tn_needle, in_tune ? C_GOOD : ui_accent(), 0);
}

static void tuner_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != tn_scr) return;
    svc_mic_monitor(false);
    tn_running = false;
    tn_scr = tn_tab_t = tn_tab_m = tn_tuner_box = tn_metro_box = NULL;
    tn_note = tn_hz = tn_cents = tn_needle = tn_bpm_lbl = tn_sig_lbl = tn_start_btn = tn_start_lbl = NULL;
}

static void tuner_create(lv_obj_t *scr)
{
    tn_scr = scr;
    tn_running = false;
    lv_obj_add_event_cb(scr, tuner_closed, LV_EVENT_DELETE, NULL);

    /* Mode switcher inside top safe band. */
    lv_obj_t *tabs = ui_box(scr, 240, 44);
    lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_set_flex_flow(tabs, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tabs, 6, 0);
    tn_tab_t = ui_tile(tabs, 117, 44, ui_accent(), tn_switch_tuner, NULL);
    lv_obj_center(ui_label(tn_tab_t, "Tuner", F16B, ui_on_accent()));
    tn_tab_m = ui_tile(tabs, 117, 44, C_SURF, tn_switch_metro, NULL);
    lv_obj_center(ui_label(tn_tab_m, "Beat", F16B, C_TEXT));

    /* Tuner panel */
    tn_tuner_box = ui_box(scr, 308, 260);
    lv_obj_align(tn_tuner_box, LV_ALIGN_CENTER, 0, 24);
    tn_note = ui_label(tn_tuner_box, "--", F48, C_DIM);
    lv_obj_align(tn_note, LV_ALIGN_TOP_MID, 0, 24);
    tn_hz = ui_label(tn_tuner_box, "Play a note", F16, C_DIM);
    lv_obj_align(tn_hz, LV_ALIGN_TOP_MID, 0, 92);

    lv_obj_t *track = ui_box(tn_tuner_box, 260, 14);
    lv_obj_set_style_bg_color(track, C_SURF2, 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_align(track, LV_ALIGN_TOP_MID, 0, 134);
    lv_obj_t *mid = ui_box(track, 2, 14);
    lv_obj_set_style_bg_color(mid, C_GOOD, 0);
    lv_obj_set_style_bg_opa(mid, LV_OPA_COVER, 0);
    lv_obj_set_pos(mid, 129, 0);
    tn_needle = ui_box(track, 8, 14);
    lv_obj_set_style_bg_color(tn_needle, ui_accent(), 0);
    lv_obj_set_style_bg_opa(tn_needle, LV_OPA_COVER, 0);
    lv_obj_set_pos(tn_needle, 126, 0);

    tn_cents = ui_label(tn_tuner_box, "", F20, ui_accent());
    lv_obj_align(tn_cents, LV_ALIGN_TOP_MID, 0, 166);

    /* Metronome panel */
    tn_metro_box = ui_box(scr, 308, 280);
    lv_obj_align(tn_metro_box, LV_ALIGN_CENTER, 0, 28);
    lv_obj_t *dots = ui_box(tn_metro_box, 260, 16);
    lv_obj_align(dots, LV_ALIGN_TOP_MID, 0, 4);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dots, 8, 0);
    for (int i = 0; i < 6; i++) {
        tn_dots[i] = ui_box(dots, 24, 12);
        lv_obj_set_style_bg_color(tn_dots[i], C_SURF2, 0);
        lv_obj_set_style_bg_opa(tn_dots[i], LV_OPA_COVER, 0);
    }

    tn_bpm_lbl = ui_label(tn_metro_box, "120", F48, C_TEXT);
    lv_obj_align(tn_bpm_lbl, LV_ALIGN_TOP_MID, 0, 34);
    lv_obj_align(ui_label(tn_metro_box, "BPM", F14, C_DIM), LV_ALIGN_TOP_MID, 0, 96);

    lv_obj_t *minus = ui_tile(tn_metro_box, 56, 56, C_SURF2, metro_step_bpm, (void *)(intptr_t)-4);
    lv_obj_align(minus, LV_ALIGN_TOP_LEFT, 16, 42);
    lv_obj_center(ui_label(minus, "-", F28, C_TEXT));
    lv_obj_t *plus = ui_tile(tn_metro_box, 56, 56, C_SURF2, metro_step_bpm, (void *)(intptr_t)4);
    lv_obj_align(plus, LV_ALIGN_TOP_RIGHT, -16, 42);
    lv_obj_center(ui_label(plus, "+", F28, C_TEXT));

    lv_obj_t *row2 = ui_box(tn_metro_box, 276, 48);
    lv_obj_align(row2, LV_ALIGN_TOP_MID, 0, 128);
    lv_obj_set_flex_flow(row2, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row2, 8, 0);
    lv_obj_t *tap = ui_tile(row2, 134, 48, C_SURF, metro_tap_cb, NULL);
    lv_obj_center(ui_label(tap, "Tap tempo", F16B, C_TEXT));
    lv_obj_t *sig = ui_tile(row2, 134, 48, C_SURF, metro_sig_cb, NULL);
    tn_sig_lbl = ui_label(sig, "4/4", F16B, ui_accent());
    lv_obj_center(tn_sig_lbl);

    tn_start_btn = ui_tile(tn_metro_box, 200, 52, ui_accent(), metro_toggle_cb, NULL);
    lv_obj_align(tn_start_btn, LV_ALIGN_TOP_MID, 0, 190);
    tn_start_lbl = ui_label(tn_start_btn, "Start", F20, ui_on_accent());
    lv_obj_center(tn_start_lbl);

    metro_paint();
    tuner_mode_apply();
    ui_timer(scr, tuner_tick, 20, NULL);
}

const app_t app_tuner = {
    .id = "tuner", .name = "Tuner", .icon = &ic_music_48, .color = 0x00ABA9, .create = tuner_create, .keep_awake = true,
};

/* ===================================================== SOUND LEVEL METER */

static lv_obj_t *sm_scr, *sm_db, *sm_desc, *sm_bar, *sm_peak_lbl;
static float sm_peak, sm_avg;

static void sound_reset_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    sm_peak = 0.0f;
}

static void sound_tick(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!sm_scr) return;
    float db = 32.0f, hz = 0, lvl = 0;
    svc_mic_stats(&db, &hz, &lvl);
    if (db > sm_peak) sm_peak = db;
    sm_avg = sm_avg < 1.0f ? db : sm_avg * 0.9f + db * 0.1f;

    char buf[32];
    snprintf(buf, sizeof(buf), "%d dB", (int)lroundf(db));
    lv_label_set_text(sm_db, buf);

    lv_color_t col = db >= 85.0f ? C_BAD : (db >= 65.0f ? C_WARN : C_GOOD);
    lv_obj_set_style_text_color(sm_db, col, 0);
    lv_obj_set_style_bg_color(sm_bar, col, LV_PART_INDICATOR);
    int pct = (int)((db - 28.0f) * 100.0f / 82.0f);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    ui_bar_set(sm_bar, pct);

    const char *desc = db < 42.0f ? "Quiet room" : (db < 60.0f ? "Normal" : (db < 75.0f ? "Conversation" : (db < 88.0f ? "Busy / Loud" : "Very loud!")));
    lv_label_set_text(sm_desc, desc);

    snprintf(buf, sizeof(buf), "AVG %d  " LV_SYMBOL_BULLET "  PEAK %d dB", (int)lroundf(sm_avg), (int)lroundf(sm_peak));
    lv_label_set_text(sm_peak_lbl, buf);
}

static void sound_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != sm_scr) return;
    svc_mic_monitor(false);
    sm_scr = sm_db = sm_desc = sm_bar = sm_peak_lbl = NULL;
}

static void sound_create(lv_obj_t *scr)
{
    sm_scr = scr;
    sm_peak = sm_avg = 0.0f;
    lv_obj_add_event_cb(scr, sound_closed, LV_EVENT_DELETE, NULL);

    lv_obj_t *kicker = ui_label(scr, "SOUND LEVEL", F14, ui_accent());
    lv_obj_set_style_text_letter_space(kicker, 2, 0);
    lv_obj_align(kicker, LV_ALIGN_TOP_MID, 0, 74);

    sm_db = ui_label(scr, "-- dB", F48, C_GOOD);
    lv_obj_align(sm_db, LV_ALIGN_CENTER, 0, -48);

    sm_desc = ui_label(scr, "Listening...", F20, C_DIM);
    lv_obj_align(sm_desc, LV_ALIGN_CENTER, 0, 12);

    sm_bar = ui_bar(scr, 280, 14, C_SURF2, C_GOOD);
    lv_obj_align(sm_bar, LV_ALIGN_CENTER, 0, 56);

    sm_peak_lbl = ui_label(scr, "AVG --  " LV_SYMBOL_BULLET "  PEAK --", F16, C_DIM);
    lv_obj_align(sm_peak_lbl, LV_ALIGN_CENTER, 0, 96);

    lv_obj_t *rst = ui_flat_btn(scr, "Reset peak", false, sound_reset_cb, NULL);
    lv_obj_align(rst, LV_ALIGN_BOTTOM_MID, 0, -56);

    svc_mic_monitor(true);
    ui_timer(scr, sound_tick, 80, NULL);
}

const app_t app_sound = {
    .id = "sound", .name = "Sound", .icon = &ic_vol_up_48, .color = 0xA4C400, .create = sound_create, .keep_awake = true,
};
