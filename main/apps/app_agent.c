/* Cortana-inspired Voice Assistant:
 * Crisp animated concentric Metro accent double-ring (breathing idle,
 * voice-reactive listening/speaking pulse, thinking split-ring orbit) on pure
 * Metro canvas — zero 470 KB framebuffer allocation! */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../ui/ui.h"

static lv_obj_t *a_scr, *a_ring, *a_kicker, *a_heard, *a_text, *a_hint, *a_loader;
static float cur_level, phase;
static bool listen_on_open;

static void ring_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    int cx = (a.x1 + a.x2) / 2;
    int cy = (a.y1 + a.y2) / 2;

    agent_status_t st = S.agent.status <= AGENT_ERROR ? S.agent.status : AGENT_IDLE;
    lv_color_t acc = (st == AGENT_ERROR) ? C_BAD : ui_accent();
    lv_color_t soft = lv_color_mix(acc, C_BG, 115);

    float breathe = sinf(phase * 0.08f);
    float outer_r = 56.0f + breathe * 4.0f;
    float inner_r = 38.0f - breathe * 3.0f;
    int outer_w = 10, inner_w = 12;

    if (st == AGENT_LISTENING || st == AGENT_SPEAKING) {
        float lvl = cur_level;
        outer_r = 56.0f + lvl * 22.0f + sinf(phase * 0.22f) * 3.0f;
        inner_r = 34.0f + lvl * 10.0f - sinf(phase * 0.22f) * 3.0f;
        outer_w = 12;
        inner_w = 14;
    } else if (st == AGENT_THINKING) {
        outer_r = 58.0f + sinf(phase * 0.16f) * 8.0f;
        inner_r = 36.0f - sinf(phase * 0.16f) * 6.0f;
    }

    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.rounded = 0;

    if (st == AGENT_THINKING) {
        /* Split counter-rotating Metro arcs while thinking */
        float spin = fmodf(phase * 6.0f, 360.0f);
        d.radius = (uint16_t)outer_r;
        d.width = outer_w;
        d.color = soft;
        d.start_angle = spin;
        d.end_angle = spin + 220.0f;
        lv_draw_arc(layer, &d);

        d.radius = (uint16_t)inner_r;
        d.width = inner_w;
        d.color = acc;
        d.start_angle = 360.0f - spin;
        d.end_angle = 360.0f - spin + 250.0f;
        lv_draw_arc(layer, &d);
    } else {
        /* Signature Cortana concentric double ring */
        d.radius = (uint16_t)outer_r;
        d.width = outer_w;
        d.color = soft;
        d.start_angle = 0;
        d.end_angle = 360;
        lv_draw_arc(layer, &d);

        d.radius = (uint16_t)inner_r;
        d.width = inner_w;
        d.color = acc;
        d.start_angle = 0;
        d.end_angle = 360;
        lv_draw_arc(layer, &d);
    }
}

static void agent_paint_text(void)
{
    if (!a_scr) return;
    const char *kicker = "ASSISTANT", *hint = "", *text = "";
    bool show_ring = true;
    switch (S.agent.status) {
    case AGENT_IDLE:
        hint = "Tap to talk";
        if (S.agent.reply[0]) {
            text = S.agent.reply;
            show_ring = false;
        } else {
            text = "ask me anything";
        }
        break;
    case AGENT_LISTENING:
        kicker = "LISTENING";
        hint = "Tap when done";
        text = "listening...";
        break;
    case AGENT_THINKING:
        kicker = "THINKING";
        hint = "Tap to cancel";
        text = "thinking...";
        break;
    case AGENT_SPEAKING:
        kicker = "REPLY";
        hint = "Tap to stop";
        text = S.agent.reply;
        show_ring = false;
        break;
    case AGENT_ERROR:
        kicker = "ERROR";
        hint = "Tap to try again";
        text = S.agent.error[0] ? S.agent.error : "Something went wrong";
        break;
    }

    ui_label_set(a_kicker, kicker);
    lv_obj_set_style_text_color(a_kicker, S.agent.status == AGENT_ERROR ? C_BAD : ui_accent(), 0);
    ui_label_set(a_hint, hint);
    ui_label_set(a_text, text);

    if (show_ring) {
        lv_obj_remove_flag(a_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_font(a_text, F28, 0);
        lv_obj_set_style_text_align(a_text, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(lv_obj_get_parent(a_text), 310, 80);
        lv_obj_align(lv_obj_get_parent(a_text), LV_ALIGN_CENTER, 0, 80);
    } else {
        lv_obj_add_flag(a_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_font(a_text, strlen(text) > 100 ? F20 : F24, 0);
        lv_obj_set_style_text_align(a_text, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_size(lv_obj_get_parent(a_text), 320, 210);
        lv_obj_align(lv_obj_get_parent(a_text), LV_ALIGN_CENTER, 0, 12);
    }

    if (S.agent.status == AGENT_THINKING) lv_obj_remove_flag(a_loader, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(a_loader, LV_OBJ_FLAG_HIDDEN);

    bool show_heard = (S.agent.status == AGENT_THINKING || S.agent.status == AGENT_SPEAKING) && S.agent.heard[0];
    ui_label_set(a_heard, show_heard ? S.agent.heard : "");
    lv_obj_scroll_to_y(lv_obj_get_parent(a_text), 0, LV_ANIM_OFF);
    lv_obj_invalidate(a_ring);
}

static void agent_frame(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!a_ring || lv_obj_has_flag(a_ring, LV_OBJ_FLAG_HIDDEN)) return;
    float lvl = S.agent.level < 0 ? 0 : (S.agent.level > 1 ? 1 : S.agent.level);
    cur_level += (lvl - cur_level) * 0.35f;
    phase += 1.0f;
    lv_obj_invalidate(a_ring);
}

static void agent_tap(lv_event_t *e)
{
    LV_UNUSED(e);
    switch (S.agent.status) {
    case AGENT_IDLE:
    case AGENT_ERROR: svc_agent_listen(true); break;
    case AGENT_LISTENING: svc_agent_listen(false); break;
    default: svc_agent_cancel(); break;
    }
}

static void agent_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_AGENT) agent_paint_text();
}

static void agent_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != a_scr) return;
    if (S.agent.status != AGENT_IDLE) svc_agent_cancel();
    a_scr = a_ring = a_kicker = a_heard = a_text = a_hint = a_loader = NULL;
}

void agent_listen_on_open(void)
{
    listen_on_open = true;
}

static void agent_create(lv_obj_t *scr)
{
    a_scr = scr;
    cur_level = 0.0f;
    phase = 0.0f;
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, agent_tap, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(scr, agent_closed, LV_EVENT_DELETE, NULL);

    a_loader = ui_metro_loader(scr);
    lv_obj_align(a_loader, LV_ALIGN_TOP_MID, 0, 42);
    lv_obj_add_flag(a_loader, LV_OBJ_FLAG_HIDDEN);

    a_kicker = ui_label(scr, "ASSISTANT", F14, ui_accent());
    lv_obj_set_style_text_letter_space(a_kicker, 2, 0);
    lv_obj_align(a_kicker, LV_ALIGN_TOP_MID, 0, 56);

    a_heard = ui_label_fit(scr, "", F16, C_DIM, 300);
    lv_obj_set_style_text_align(a_heard, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(a_heard, LV_ALIGN_TOP_MID, 0, 80);

    a_ring = ui_box(scr, 200, 200);
    lv_obj_align(a_ring, LV_ALIGN_CENTER, 0, -26);
    lv_obj_add_flag(a_ring, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(a_ring, ring_draw, LV_EVENT_DRAW_MAIN, NULL);

    lv_obj_t *box = ui_box(scr, 310, 80);
    lv_obj_align(box, LV_ALIGN_CENTER, 0, 80);
    lv_obj_add_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_OFF);
    a_text = ui_label(box, "", F28, C_TEXT);
    lv_obj_set_width(a_text, 310);
    lv_obj_add_flag(a_text, LV_OBJ_FLAG_EVENT_BUBBLE);

    a_hint = ui_label(scr, "", F14, C_DIM);
    lv_obj_align(a_hint, LV_ALIGN_BOTTOM_MID, 0, -40);

    ui_timer_visual(scr, agent_frame, 40, NULL);
    bus_watch(scr, agent_event, NULL);
    agent_paint_text();
    if (listen_on_open && (S.agent.status == AGENT_IDLE || S.agent.status == AGENT_ERROR)) svc_agent_listen(true);
    listen_on_open = false;
}

const app_t app_agent = {
    .id = "agent", .name = "Assistant", .icon = &ic_spark_48, .color = 0x1BA1E2,
    .create = agent_create, .keep_awake = true, .no_clock = true,
};
