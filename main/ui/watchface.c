/* Zune x Windows Phone 8/10 Mobile watch faces (Lock Screen, Analog, Modular,
 * Photo, Minimal, Custom) and pure-black AMOLED always-on versions. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "watchface_priv.h"

static const char *const DAYS_LC[] = {"sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"};
static const char *const MONTHS_LC[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                        "jul", "aug", "sep", "oct", "nov", "dec"};

static face_t live;
static uint8_t built_accent, built_24h, built_comp[2], built_style, built_custom, built_theme;
static uint32_t built_custom_gen;
bool wf_previewing;

static lv_color_t wf_fg(bool ambient)  { return ambient ? lv_color_hex(0xCCCCCC) : C_TEXT; }
static lv_color_t wf_dim(bool ambient) { return ambient ? lv_color_hex(0x777777) : C_DIM; }
static lv_color_t wf_fnt(bool ambient) { return ambient ? lv_color_hex(0x444444) : C_FAINT; }

static void fmt_date(char *buf, size_t len, const struct tm *t)
{
    snprintf(buf, len, "%s, %s %d", DAYS_LC[t->tm_wday % 7], MONTHS_LC[t->tm_mon % 12], t->tm_mday);
}

int wf_visible_face_count(void)
{
    int n = 0;
    while (n < FACE_COUNT && CFG.face_order[n] < FACE_COUNT) n++;
    return n > 0 ? n : 1;
}

/* ------------------------------------------------- status row and ongoing */

static void status_item(lv_obj_t *row, const lv_image_dsc_t *icon, lv_color_t color, const char *text)
{
    lv_obj_t *item = ui_box(row, LV_SIZE_CONTENT, 30);
    lv_obj_remove_flag(item, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(item, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(item, 5, 0);
    if (icon) ui_icon(item, icon, color);
    if (text) ui_label(item, text, F16B, color);
}

static void ongoing_open(lv_event_t *e)
{
    LV_UNUSED(e);
    ongoing_t o;
    if (shell_ongoing(&o)) shell_open(o.app);
}

static void status_refresh(face_t *f)
{
    if (!f->status) return;
    ongoing_t o;
    bool has = shell_ongoing(&o);
    if (has && f->has_ongoing && f->last_ongoing_app == o.app && f->status_lbl) {
        ui_label_set(f->status_lbl, o.text);
        return;
    }

    lv_obj_clean(f->status);
    f->status_icon = NULL;
    f->status_lbl = NULL;
    f->has_ongoing = has;
    f->last_ongoing_app = has ? o.app : NULL;
    lv_obj_set_style_bg_opa(f->status, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(f->status, 0, 0);
    lv_obj_remove_flag(f->status, LV_OBJ_FLAG_CLICKABLE);

    if (has) {
        lv_color_t acc = ui_accent();
        lv_obj_set_style_bg_color(f->status, C_SURF, 0);
        lv_obj_set_style_bg_opa(f->status, LV_OPA_COVER, 0);
        lv_obj_set_style_border_side(f->status, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(f->status, 3, 0);
        lv_obj_set_style_border_color(f->status, acc, 0);
        lv_obj_set_style_border_opa(f->status, LV_OPA_COVER, 0);
        lv_obj_add_flag(f->status, LV_OBJ_FLAG_CLICKABLE);
        f->status_icon = ui_icon(f->status, o.icon, acc);
        f->status_lbl = ui_label(f->status, o.text, F16, C_TEXT);
        lv_label_set_long_mode(f->status_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_max_width(f->status_lbl, 160, 0);
        return;
    }
    char buf[16];
    if (S.notif_count > 0) {
        snprintf(buf, sizeof(buf), "%d", S.notif_count);
        status_item(f->status, &ic_bell_28, ui_accent(), buf);
    }
    if (S.link.keys_mode) status_item(f->status, &ic_keys_28, C_DIM, NULL);
    else if (S.link.status != LINK_CONNECTED) status_item(f->status, &ic_bluetooth_28, C_FAINT, NULL);
    if (CFG.dnd) status_item(f->status, &ic_moon_28, C_DIM, NULL);
}

static lv_obj_t *status_row(lv_obj_t *parent)
{
    lv_obj_t *row = ui_box(parent, LV_SIZE_CONTENT, 34);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_style_pad_hor(row, 10, 0);
    lv_obj_add_event_cb(row, ongoing_open, LV_EVENT_SHORT_CLICKED, NULL);
    return row;
}

/* ------------------------------------------- flat Metro stat complications */

static const lv_image_dsc_t *comp_icon_for(int kind)
{
    switch (kind) {
    case COMP_BATTERY: return &ic_bolt_28;
    case COMP_STEPS: return &ic_steps_28;
    case COMP_WEATHER: return &ic_cloud_28;
    case COMP_PET: return &ic_paw_28;
    case COMP_AGENDA: return &ic_calendar_28;
    default: return &ic_clock_28;
    }
}

static const char *comp_app_id(int kind)
{
    switch (kind) {
    case COMP_BATTERY: return "settings";
    case COMP_STEPS: return "fitness";
    case COMP_WEATHER: return "weather";
    case COMP_DAY: return "calendar";
    case COMP_PET: return "pet";
    case COMP_AGENDA: return "agenda";
    default: return NULL;
    }
}

static void comp_tapped(lv_event_t *e)
{
    int kind = (int)(intptr_t)lv_event_get_user_data(e);
    const char *id = comp_app_id(kind);
    if (id) shell_open(app_find(id));
}

/* Crisp 0px Metro stat block: glyph + value + razor-thin 3px horizontal bar. */
static void comp_build_styled(face_t *f, int side, int kind, lv_align_t align, int x, int y,
                              lv_color_t color, lv_color_t text_col, lv_color_t track_col)
{
    if (kind == COMP_NONE && !f->edit_comps) return;
    lv_obj_t *box = ui_box(f->root, 124, 52);
    f->comp_box[side] = box;
    lv_obj_align(box, align, x, y);

    if (f->edit_comps) {
        lv_obj_set_style_border_width(box, 2, 0);
        lv_obj_set_style_border_color(box, ui_accent(), 0);
        lv_obj_set_style_border_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(box, 4, 0);
    }

    if (kind == COMP_NONE) {
        f->comp_text[side] = ui_label(box, "+", F24, ui_accent());
        lv_obj_center(f->comp_text[side]);
        return;
    }

    if (!f->ambient && !wf_previewing && !f->edit_comps) {
        lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(box, 8);
        lv_obj_add_event_cb(box, comp_tapped, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)kind);
    } else {
        lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t *top = ui_box(box, 116, 32);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, 6, 0);
    lv_obj_align(top, LV_ALIGN_TOP_LEFT, 0, 2);

    f->comp_icon[side] = ui_icon(top, comp_icon_for(kind), color);
    lv_image_set_scale(f->comp_icon[side], 180);
    f->comp_text[side] = ui_label(top, "", F24, text_col);

    f->comp_bar[side] = ui_bar(box, 116, 3, track_col, color);
    lv_obj_align(f->comp_bar[side], LV_ALIGN_BOTTOM_LEFT, 0, -4);
}

static void comp_build_color(face_t *f, int side, int kind, lv_align_t align, int x, int y, lv_color_t color)
{
    comp_build_styled(f, side, kind, align, x, y, color, C_TEXT, C_SURF2);
}

static void comp_build_at(face_t *f, int side, int kind, lv_align_t align, int x, int y)
{
    comp_build_color(f, side, kind, align, x, y, side == 0 ? ui_accent() : C_TEXT);
}

static void comp_refresh(face_t *f, int side, int kind)
{
    if (!f->comp_bar[side]) return;
    char buf[16] = "";
    int percent = 0;
    struct tm t;
    switch (kind) {
    case COMP_BATTERY: {
        percent = S.batt.percent < 0 ? 0 : S.batt.percent;
        if (S.batt.percent < 0) snprintf(buf, sizeof(buf), "--");
        else snprintf(buf, sizeof(buf), "%d%%", S.batt.percent);
        lv_color_t c = S.batt.charging ? C_GOOD : (S.batt.percent >= 0 && S.batt.percent <= 15 ? C_BAD : ui_accent());
        lv_obj_t *ind = lv_obj_get_child(f->comp_bar[side], 0);
        if (ind) lv_obj_set_style_bg_color(ind, c, 0);
        break;
    }
    case COMP_STEPS:
        percent = CFG.step_goal ? (int)(S.steps * 100 / CFG.step_goal) : 0;
        if (S.steps >= 10000) snprintf(buf, sizeof(buf), "%uk", (unsigned)(S.steps / 1000));
        else if (S.steps >= 1000) snprintf(buf, sizeof(buf), "%u.%uk", (unsigned)(S.steps / 1000), (unsigned)(S.steps % 1000 / 100));
        else snprintf(buf, sizeof(buf), "%u", (unsigned)S.steps);
        break;
    case COMP_WEATHER:
        percent = S.weather.valid ? 100 : 0;
        if (S.weather.valid) snprintf(buf, sizeof(buf), "%d\xC2\xB0", S.weather.temp_c);
        else snprintf(buf, sizeof(buf), "--");
        break;
    case COMP_PET: {
        int mood = 0;
        pet_summary(&percent, &mood);
        snprintf(buf, sizeof(buf), "%d%%", percent);
        break;
    }
    case COMP_AGENDA: {
        time_t now = svc_time();
        int upcoming = 0;
        time_t next_s = 0;
        for (int i = 0; i < S.agenda_count; i++) {
            if (S.agenda[i].end > now) {
                if (!upcoming) next_s = S.agenda[i].start;
                upcoming++;
            }
        }
        percent = upcoming > 0 ? LV_MIN(upcoming * 25, 100) : 0;
        if (upcoming > 0 && next_s > 0) {
            time_t local = next_s + (time_t)CFG.tz_minutes * 60;
            struct tm lt;
            gmtime_r(&local, &lt);
            snprintf(buf, sizeof(buf), "%d:%02d", CFG.clock_24h ? lt.tm_hour : (lt.tm_hour % 12 ? lt.tm_hour % 12 : 12), lt.tm_min);
        } else {
            snprintf(buf, sizeof(buf), "%d", upcoming);
        }
        break;
    }
    default:
        svc_localtime(&t);
        percent = (t.tm_hour * 60 + t.tm_min) * 100 / 1440;
        snprintf(buf, sizeof(buf), "%d", t.tm_mday);
        break;
    }
    ui_bar_set(f->comp_bar[side], percent);
    ui_label_set(f->comp_text[side], buf);
}

/* ------------------------------------------------ Metro geometric analog */

static struct {
    bool ready;
    lv_point_precise_t p1[60], p2[60];
} tick_lut;

static void init_tick_lut(void)
{
    if (tick_lut.ready) return;
    tick_lut.ready = true;
    for (int i = 0; i < 60; i++) {
        float a = (i * 6.0f - 90.0f) * 3.14159265f / 180.0f;
        float ca = cosf(a), sa = sinf(a);
        float r0 = (i % 15 == 0) ? 188.0f : ((i % 5 == 0) ? 198.0f : 210.0f);
        float r1 = 220.0f;
        tick_lut.p1[i].x = (lv_value_precise_t)(SCR_C + r0 * ca);
        tick_lut.p1[i].y = (lv_value_precise_t)(SCR_C + r0 * sa);
        tick_lut.p2[i].x = (lv_value_precise_t)(SCR_C + r1 * ca);
        tick_lut.p2[i].y = (lv_value_precise_t)(SCR_C + r1 * sa);
    }
}

static void polar(float deg, float r, lv_point_precise_t *p)
{
    float a = (deg - 90.0f) * 3.14159265f / 180.0f;
    p->x = (lv_value_precise_t)(SCR_C + r * cosf(a));
    p->y = (lv_value_precise_t)(SCR_C + r * sinf(a));
}

static bool touches_strip(const lv_layer_t *layer, const lv_area_t *a)
{
    const lv_area_t *s = &layer->_clip_area;
    return a->x1 <= s->x2 && a->x2 >= s->x1 && a->y1 <= s->y2 && a->y2 >= s->y1;
}

static void line_in_strip(lv_layer_t *layer, const lv_draw_line_dsc_t *d)
{
    lv_area_t a = {(int32_t)LV_MIN(d->p1.x, d->p2.x) - d->width, (int32_t)LV_MIN(d->p1.y, d->p2.y) - d->width,
                   (int32_t)LV_MAX(d->p1.x, d->p2.x) + d->width, (int32_t)LV_MAX(d->p1.y, d->p2.y) + d->width};
    if (touches_strip(layer, &a)) lv_draw_line(layer, d);
}

static void rect_in_strip(lv_layer_t *layer, const lv_draw_rect_dsc_t *d, const lv_area_t *a)
{
    if (touches_strip(layer, a)) lv_draw_rect(layer, d, a);
}

/* Razor-sharp flat-ended Metro baton stroke (zero rounded caps). */
static void stroke(lv_layer_t *layer, const lv_area_t *origin, float deg, float r0, float r1, int width, lv_color_t c)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = width;
    d.round_start = 0;
    d.round_end = 0;
    polar(deg, r0, &d.p1);
    polar(deg, r1, &d.p2);
    d.p1.x += origin->x1, d.p1.y += origin->y1;
    d.p2.x += origin->x1, d.p2.y += origin->y1;
    line_in_strip(layer, &d);
}

#define DIAL_CACHED 0x100u
#define DIAL_CUSTOM_CF (1u << 5)
#define DIAL_CUSTOM_LIGHT (1u << 6)
#define DRAW_HANDS (1u << 30)

static lv_color_t cf_accent_color(const custom_face_t *cf);
static const custom_face_t *cf_active(void);

static struct {
    lv_draw_buf_t *buf;
    uint32_t key;
} dial_cache[2];
static uint8_t dial_next;

static uint32_t dial_key(bool ambient, uint8_t style, lv_color_t acc)
{
    uint32_t th = (!ambient && CFG.theme_light) ? 1u : 0u;
    return 1u | (ambient ? 2u : 0u) | ((uint32_t)(style & 3) << 2) | (th << 4) | ((uint32_t)lv_color_to_u16(acc) << 8);
}

static void draw_ticks_col(lv_layer_t *layer, int32_t x0, int32_t y0, bool ambient, uint8_t style,
                           lv_color_t acc, lv_color_t fg, lv_color_t fnt)
{
    init_tick_lut();
    int step = (ambient || style == 1) ? 5 : 1;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.round_start = 0;
    d.round_end = 0;
    for (int i = 0; i < 60; i += step) {
        bool major = i % 5 == 0;
        bool card = i % 15 == 0;
        d.color = major ? (ambient ? fnt : ((card && style == 2) || i == 0 ? acc : fg)) : fnt;
        d.width = card ? (ambient ? 3 : 5) : (major ? (ambient ? 2 : 3) : 1);
        d.p1.x = tick_lut.p1[i].x + x0;
        d.p1.y = tick_lut.p1[i].y + y0;
        d.p2.x = tick_lut.p2[i].x + x0;
        d.p2.y = tick_lut.p2[i].y + y0;
        line_in_strip(layer, &d);
    }
}

static void draw_ticks(lv_layer_t *layer, int32_t x0, int32_t y0, bool ambient, uint8_t style, lv_color_t acc)
{
    draw_ticks_col(layer, x0, y0, ambient, style, acc, wf_fg(ambient), wf_fnt(ambient));
}

static const lv_draw_buf_t *dial_cached(bool ambient, uint8_t style, lv_color_t acc)
{
    uint32_t key = dial_key(ambient, style, acc);
    for (int i = 0; i < 2; i++) {
        if (dial_cache[i].buf && dial_cache[i].key == key) return dial_cache[i].buf;
    }
    return NULL;
}

static void dial_prepare(bool ambient, uint8_t style)
{
    lv_color_t acc = ui_accent();
    if (dial_cached(ambient, style, acc)) return;
    int slot = dial_next;
    dial_next ^= 1;
    if (!dial_cache[slot].buf) {
        dial_cache[slot].buf = lv_draw_buf_create(SCR, SCR, lv_display_get_color_format(NULL), 0);
    }
    if (!dial_cache[slot].buf) return;
    dial_cache[slot].key = 0;
    static lv_obj_t *canvas;
    if (!canvas) {
        canvas = lv_canvas_create(lv_layer_sys());
        lv_obj_add_flag(canvas, LV_OBJ_FLAG_HIDDEN);
    }
    lv_canvas_set_draw_buf(canvas, dial_cache[slot].buf);
    lv_draw_buf_clear(dial_cache[slot].buf, NULL);
    lv_layer_t layer;
    lv_canvas_init_layer(canvas, &layer);
    if (!ambient && CFG.theme_light) {
        lv_draw_rect_dsc_t bg;
        lv_draw_rect_dsc_init(&bg);
        bg.bg_color = lv_color_white();
        bg.bg_opa = LV_OPA_COVER;
        lv_area_t full = {0, 0, SCR - 1, SCR - 1};
        lv_draw_rect(&layer, &bg, &full);
    }
    draw_ticks(&layer, 0, 0, ambient, style, acc);
    lv_canvas_finish_layer(canvas, &layer);
    dial_cache[slot].key = dial_key(ambient, style, acc);
}

static void analog_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    uintptr_t flags = (uintptr_t)lv_event_get_user_data(e);
    bool ambient = (flags & 1) != 0;
    uint8_t style = (uint8_t)((flags >> 1) & 3);
    bool dark_bg = (flags & (1u << 4)) != 0;
    bool custom_cf = (flags & DIAL_CUSTOM_CF) != 0;
    bool light_bg = (flags & DIAL_CUSTOM_LIGHT) != 0;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);

    lv_color_t acc = custom_cf ? cf_accent_color(cf_active()) : ui_accent();
    lv_color_t fg = ambient ? wf_fg(true) : (light_bg ? lv_color_black() : (dark_bg ? lv_color_white() : wf_fg(false)));
    lv_color_t fnt = ambient ? wf_fnt(true) : (light_bg ? lv_color_hex(0x8A8A8A) : (dark_bg ? lv_color_hex(0x666666) : wf_fnt(false)));
    lv_color_t bgc = ambient ? lv_color_black() : (light_bg ? lv_color_white() : (dark_bg ? lv_color_black() : C_BG));

    if (!(flags & DRAW_HANDS)) {
        const lv_draw_buf_t *ticks = (flags & DIAL_CACHED) ? dial_cached(ambient, style, acc) : NULL;
        if (ticks) {
            lv_draw_image_dsc_t img;
            lv_draw_image_dsc_init(&img);
            img.src = ticks;
            lv_draw_image(layer, &img, &a);
        } else {
            draw_ticks_col(layer, a.x1, a.y1, ambient, style, acc, fg, fnt);
        }
        return;
    }

    struct tm t;
    svc_localtime(&t);
    float m = t.tm_min + (ambient ? 0 : t.tm_sec / 60.0f);
    float h = (t.tm_hour % 12) + m / 60.0f;
    stroke(layer, &a, h * 30.0f, -14, 106, ambient ? 5 : 10, fg);
    stroke(layer, &a, m * 6.0f, -18, 166, ambient ? 3 : 6, (style == 2 && !ambient) ? acc : fg);
    if (ambient) return;
    stroke(layer, &a, t.tm_sec * 6.0f, -32, 188, 2, acc);

    /* Sharp square Metro center pin. */
    lv_draw_rect_dsc_t cap;
    lv_draw_rect_dsc_init(&cap);
    cap.radius = 0;
    cap.bg_color = acc;
    lv_area_t c = {a.x1 + SCR_C - 7, a.y1 + SCR_C - 7, a.x1 + SCR_C + 7, a.y1 + SCR_C + 7};
    rect_in_strip(layer, &cap, &c);
    cap.bg_color = bgc;
    lv_area_t c2 = {a.x1 + SCR_C - 2, a.y1 + SCR_C - 2, a.x1 + SCR_C + 2, a.y1 + SCR_C + 2};
    rect_in_strip(layer, &cap, &c2);
}

/* ---------------------------------------------------------------- building */

static void modular_refresh(face_t *f)
{
    if (!f->mod_title || !f->mod_sub) return;
    if (f->style == 1) {
        if (S.weather.valid) {
            char buf[36];
            snprintf(buf, sizeof(buf), "%d\xC2\xB0  %s", S.weather.temp_c, S.weather.text);
            ui_label_set(f->mod_title, buf);
            snprintf(buf, sizeof(buf), "High %d\xC2\xB0  Low %d\xC2\xB0", S.weather.hi_c, S.weather.lo_c);
            ui_label_set(f->mod_sub, buf);
        } else {
            ui_label_set(f->mod_title, "weather");
            ui_label_set(f->mod_sub, "Connect phone for forecast");
        }
    } else if (f->style == 2) {
        static const char *const moods[] = {"Sleeping", "Happy", "Content", "Hungry", "Bored", "Sleepy", "Needs wash", "Sick!"};
        int pct = 0, mood = 0;
        pet_summary(&pct, &mood);
        char buf[36];
        snprintf(buf, sizeof(buf), "pet: %s", moods[mood >= 0 && mood < 8 ? mood : 1]);
        ui_label_set(f->mod_title, buf);
        snprintf(buf, sizeof(buf), "Health %d%%", pct);
        ui_label_set(f->mod_sub, buf);
    } else {
        time_t now = svc_time();
        const agenda_item_t *next = NULL;
        for (int i = 0; i < S.agenda_count; i++) {
            if (S.agenda[i].end > now) {
                next = &S.agenda[i];
                break;
            }
        }
        if (next) {
            ui_label_set(f->mod_title, next->title);
            if (next->all_day) {
                ui_label_set(f->mod_sub, next->place[0] ? next->place : "All day");
            } else {
                time_t local = next->start + (time_t)CFG.tz_minutes * 60;
                struct tm lt;
                gmtime_r(&local, &lt);
                char clk[16], buf[sizeof(clk) + 2 + sizeof(next->place)];
                fmt_clock(clk, sizeof(clk), &lt, false);
                snprintf(buf, sizeof(buf), "%s%s%s", clk, next->place[0] ? "  " : "", next->place);
                ui_label_set(f->mod_sub, buf);
            }
        } else {
            ui_label_set(f->mod_title, "schedule clear");
            ui_label_set(f->mod_sub, S.agenda_known ? "No upcoming events" : "Connect phone for agenda");
        }
    }
}

static void face_time(face_t *f)
{
    struct tm t;
    svc_localtime(&t);
    char buf[32];

    if (f->hours) {
        int h = t.tm_hour;
        if (!CFG.clock_24h) h = h % 12 ? h % 12 : 12;
        snprintf(buf, sizeof(buf), CFG.clock_24h ? "%02d" : "%d", h);
        ui_label_set(f->hours, buf);
        snprintf(buf, sizeof(buf), "%02d", t.tm_min);
        ui_label_set(f->minutes, buf);
    }
    if (f->time) {
        fmt_clock(buf, sizeof(buf), &t, false);
        ui_label_set(f->time, buf);
    }
    if (f->date) {
        fmt_date(buf, sizeof(buf), &t);
        ui_label_set(f->date, buf);
    }
    if (f->analog) lv_obj_invalidate(f->analog);
    if (f->custom_clock) lv_obj_invalidate(f->custom_clock);
    if (f->custom_fx) lv_obj_invalidate(f->custom_fx);
    if (f->charge_arc) {
        ui_arc_set(f->charge_arc, S.batt.percent < 0 ? 0 : S.batt.percent);
        snprintf(buf, sizeof(buf), LV_SYMBOL_CHARGE " %d%%", S.batt.percent < 0 ? 0 : S.batt.percent);
        ui_label_set(f->charge_text, buf);
    }
}

static void rim_refresh(face_t *f);

static void face_refresh(face_t *f)
{
    face_time(f);
    comp_refresh(f, 0, CFG.comp_left);
    comp_refresh(f, 1, CFG.comp_right);
    modular_refresh(f);
    status_refresh(f);
    rim_refresh(f);
}

/* FACE_DIGITAL — Zune / Windows Phone 8-10 Lock Screen
 *   style 0 (Lock):    Classic left-aligned WP10 Lock Screen + flat Metro stat blocks
 *   style 1 (Stacked): Giant stacked accent hours / thin minutes
 *   style 2 (Pure):    Clean centered thin clock + accent hairline + lowercase date */
static void build_digital(face_t *f)
{
    lv_color_t acc = ui_accent();
    lv_color_t fg = wf_fg(f->ambient), dim = wf_dim(f->ambient);

    if (f->style == 1) {
        f->date = ui_label(f->root, "", F16, dim);
        lv_obj_align(f->date, LV_ALIGN_TOP_MID, 0, 44);
        f->hours = ui_label(f->root, "", f->ambient ? &font_num_hero_light : &font_num_hero_bold,
                            f->ambient ? lv_color_mix(acc, lv_color_black(), 170) : acc);
        lv_obj_align(f->hours, LV_ALIGN_CENTER, 0, -64);
        f->minutes = ui_label(f->root, "", &font_num_hero_light, fg);
        lv_obj_align(f->minutes, LV_ALIGN_CENTER, 0, 54);
    } else if (f->style == 2) {
        f->time = ui_label(f->root, "", &font_num_hero_light, fg);
        lv_obj_align(f->time, LV_ALIGN_CENTER, 0, -34);
        lv_obj_t *rule = ui_box(f->root, 200, 3);
        lv_obj_set_style_bg_color(rule, f->ambient ? dim : acc, 0);
        lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
        lv_obj_align(rule, LV_ALIGN_CENTER, 0, 50);
        f->date = ui_label(f->root, "", F24, dim);
        lv_obj_align(f->date, LV_ALIGN_CENTER, 0, 82);
    } else {
        /* Iconic Windows Phone 8/10 left-aligned Lock Screen */
        f->time = ui_label(f->root, "", &font_num_hero_light, fg);
        lv_obj_align(f->time, LV_ALIGN_TOP_LEFT, 80, 74);

        f->date = ui_label(f->root, "", F28, f->ambient ? dim : acc);
        lv_obj_align(f->date, LV_ALIGN_TOP_LEFT, 82, 212);

        lv_obj_t *rule = ui_box(f->root, 302, 2);
        lv_obj_set_style_bg_color(rule, f->ambient ? wf_fnt(true) : C_LINE, 0);
        lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
        lv_obj_align(rule, LV_ALIGN_TOP_LEFT, 82, 254);

        if (!f->ambient) {
            comp_build_at(f, 0, CFG.comp_left, LV_ALIGN_TOP_LEFT, 82, 268);
            comp_build_at(f, 1, CFG.comp_right, LV_ALIGN_TOP_LEFT, 232, 268);
        }
    }
    if (f->ambient || wf_previewing) return;
    f->status = status_row(f->root);
    lv_obj_align(f->status, LV_ALIGN_BOTTOM_MID, 0, -40);
}

/* FACE_ANALOG — Metro Geometric Dial */
static void build_analog(face_t *f)
{
    f->analog = ui_box(f->root, SCR, SCR);
    lv_obj_remove_flag(f->analog, LV_OBJ_FLAG_CLICKABLE);
    uintptr_t flags = (f->ambient ? 1u : 0u) | ((uintptr_t)(f->style & 3) << 1) | DIAL_CACHED;
    lv_obj_add_event_cb(f->analog, analog_draw, LV_EVENT_DRAW_MAIN, (void *)flags);
    dial_prepare(f->ambient, f->style & 3);

    f->date = ui_label(f->root, "", F16, wf_dim(f->ambient));
    lv_obj_align(f->date, LV_ALIGN_CENTER, 0, 108);
    if (f->ambient) return;
    if (f->style == 0) {
        comp_build_at(f, 0, CFG.comp_left, LV_ALIGN_CENTER, -112, 0);
        comp_build_at(f, 1, CFG.comp_right, LV_ALIGN_CENTER, 112, 0);
    }
    if (wf_previewing) return;
    f->status = status_row(f->root);
    lv_obj_align(f->status, LV_ALIGN_CENTER, 0, -104);
}

static void mod_card_tap(lv_event_t *e)
{
    uint8_t style = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    shell_open(app_find(style == 1 ? "weather" : (style == 2 ? "pet" : "agenda")));
}

/* FACE_MODULAR — W10M Live Glance */
static void build_modular(face_t *f)
{
    lv_color_t acc = ui_accent(), on_acc = ui_on_accent();
    lv_color_t fg = wf_fg(f->ambient), dim = wf_dim(f->ambient);

    f->date = ui_label(f->root, "", F16, dim);
    lv_obj_align(f->date, LV_ALIGN_TOP_LEFT, 80, 62);

    f->time = ui_label(f->root, "", &font_num_big, f->ambient ? dim : fg);
    lv_obj_align(f->time, LV_ALIGN_TOP_LEFT, 78, 82);

    /* Sharp 0px Live Tile strip across the middle */
    lv_obj_t *card = ui_box(f->root, 308, 86);
    lv_obj_set_style_radius(card, 0, 0);
    if (f->ambient) {
        lv_obj_set_style_bg_opa(card, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_side(card, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(card, 3, 0);
        lv_obj_set_style_border_color(card, dim, 0);
        lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_color(card, acc, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    }
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 12);
    if (!f->ambient && !wf_previewing && !f->edit_comps) {
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(card, mod_card_tap, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)f->style);
    }

    f->mod_title = ui_label_fit(card, "", F24, f->ambient ? dim : on_acc, 280);
    lv_obj_align(f->mod_title, LV_ALIGN_TOP_LEFT, 14, 14);
    f->mod_sub = ui_label_fit(card, "", F16, f->ambient ? wf_fnt(true) : on_acc, 280);
    if (!f->ambient) lv_obj_set_style_text_opa(f->mod_sub, LV_OPA_80, 0);
    lv_obj_align(f->mod_sub, LV_ALIGN_BOTTOM_LEFT, 14, -14);

    if (f->ambient) return;
    comp_build_at(f, 0, CFG.comp_left, LV_ALIGN_TOP_LEFT, 80, 294);
    comp_build_at(f, 1, CFG.comp_right, LV_ALIGN_TOP_LEFT, 232, 294);
    if (wf_previewing) return;
    f->status = status_row(f->root);
    lv_obj_align(f->status, LV_ALIGN_BOTTOM_MID, 0, -34);
}

/* FACE_PHOTO — WP8/10 Photo Lock Screen */
static void build_photo(face_t *f)
{
    int count = svc_photo_count();
    const lv_image_dsc_t *img = count > 0 ? svc_photo(f->photo_index % count) : NULL;
    if (img) {
        lv_obj_t *photo = lv_image_create(f->root);
        lv_image_set_src(photo, img);
        lv_obj_center(photo);
        lv_obj_t *shade = ui_box(f->root, SCR, 250);
        lv_obj_remove_flag(shade, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(shade, f->style == 1 ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_set_style_bg_color(shade, lv_color_black(), 0);
        lv_obj_set_style_bg_grad_color(shade, lv_color_black(), 0);
        lv_obj_set_style_bg_grad_dir(shade, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(shade, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_main_opa(shade, f->style == 1 ? 220 : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_grad_opa(shade, f->style == 1 ? LV_OPA_TRANSP : 220, 0);
    } else {
        lv_obj_t *hint = ui_label(f->root, "Add photos from phone\nor http://orbit.local", F20, wf_dim(f->ambient));
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(hint, LV_ALIGN_CENTER, 0, -48);
    }
    lv_color_t ink = img ? lv_color_white() : wf_fg(f->ambient);
    f->time = ui_label(f->root, "", (f->ambient || f->style == 2) ? &font_num_mid : &font_num_big, ink);
    f->date = ui_label(f->root, "", F20, img ? lv_color_hex(0xE0E0E0) : wf_dim(f->ambient));
    if (f->style == 1) {
        lv_obj_align(f->time, LV_ALIGN_TOP_LEFT, 82, 58);
        lv_obj_align(f->date, LV_ALIGN_TOP_LEFT, 86, 146);
    } else if (f->style == 2) {
        lv_obj_align(f->time, LV_ALIGN_BOTTOM_MID, 0, -72);
        lv_obj_align(f->date, LV_ALIGN_BOTTOM_MID, 0, -42);
    } else {
        lv_obj_align(f->time, LV_ALIGN_BOTTOM_LEFT, 82, -88);
        lv_obj_align(f->date, LV_ALIGN_BOTTOM_LEFT, 86, -56);
    }
}

/* FACE_MINIMAL — Zune HD Typographic */
static void minimal_dial_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    uintptr_t flags = (uintptr_t)lv_event_get_user_data(e);
    bool ambient = (flags & 1) != 0;
    bool dark_bg = (flags & (1u << 4)) != 0;
    bool custom_cf = (flags & DIAL_CUSTOM_CF) != 0;
    bool light_bg = (flags & DIAL_CUSTOM_LIGHT) != 0;
    uintptr_t accent = (flags >> 8) & 0xFF;
    lv_color_t acc = custom_cf ? cf_accent_color(cf_active()) : (accent ? ui_accent_at((int)accent - 1) : ui_accent());
    lv_color_t fg = ambient ? wf_fg(true) : (light_bg ? lv_color_black() : (dark_bg ? lv_color_white() : wf_fg(false)));
    lv_color_t fnt = ambient ? wf_fnt(true) : (light_bg ? lv_color_hex(0x8A8A8A) : (dark_bg ? lv_color_hex(0x666666) : wf_fnt(false)));
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);

    if (!(flags & DRAW_HANDS)) {
        for (int i = 0; i < 12; i++) {
            bool card = i % 3 == 0;
            if (ambient && !card) continue;
            stroke(layer, &a, i * 30.0f, card ? 190 : 206, 220, card ? (ambient ? 3 : 5) : 2,
                   card ? (ambient ? wf_dim(true) : acc) : fnt);
        }
        return;
    }

    struct tm t;
    svc_localtime(&t);
    float m = t.tm_min + (ambient ? 0 : t.tm_sec / 60.0f);
    float h = (t.tm_hour % 12) + m / 60.0f;
    stroke(layer, &a, h * 30.0f, 0, 110, ambient ? 5 : 9, fg);
    stroke(layer, &a, m * 6.0f, 0, 174, ambient ? 3 : 5, fg);
    if (ambient) return;
    stroke(layer, &a, t.tm_sec * 6.0f, -26, 192, 2, acc);
    lv_draw_rect_dsc_t cap;
    lv_draw_rect_dsc_init(&cap);
    cap.radius = 0;
    cap.bg_color = acc;
    lv_area_t c = {a.x1 + SCR_C - 6, a.y1 + SCR_C - 6, a.x1 + SCR_C + 6, a.y1 + SCR_C + 6};
    rect_in_strip(layer, &cap, &c);
}

static void build_minimal(face_t *f)
{
    lv_color_t acc = ui_accent(), fg = wf_fg(f->ambient), dim = wf_dim(f->ambient);
    lv_obj_t *k = ui_label(f->root, "ORBIT", F14, f->ambient ? dim : acc);
    lv_obj_set_style_text_letter_space(k, 4, 0);
    lv_obj_align(k, LV_ALIGN_TOP_MID, 0, 74);

    f->time = ui_label(f->root, "", &font_num_hero_light, fg);
    lv_obj_align(f->time, LV_ALIGN_CENTER, 0, -20);

    lv_obj_t *rule = ui_box(f->root, 260, 2);
    lv_obj_set_style_bg_color(rule, f->ambient ? wf_fnt(true) : acc, 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
    lv_obj_align(rule, LV_ALIGN_CENTER, 0, 62);

    f->date = ui_label(f->root, "", F24, dim);
    lv_obj_align(f->date, LV_ALIGN_CENTER, 0, 92);

    if (f->ambient || wf_previewing) return;
    f->status = status_row(f->root);
    lv_obj_align(f->status, LV_ALIGN_BOTTOM_MID, 0, -40);
}

static void custom_apply(void *arg)
{
    LV_UNUSED(arg);
    settings_changed();
    shell_toast(CUSTOM_FACES[CFG.custom_face].name);
}

static void custom_cycle(lv_event_t *e)
{
    LV_UNUSED(e);
    if (CUSTOM_FACE_COUNT <= 1) return;
    CFG.custom_face = (uint8_t)((CFG.custom_face + 1) % CUSTOM_FACE_COUNT);
    lv_async_call(custom_apply, NULL);
}

static lv_color_t cf_accent_color(const custom_face_t *cf)
{
    if (cf->accent_hex & 0x01000000u) return lv_color_hex(cf->accent_hex & 0xFFFFFFu);
    return ui_accent_at(cf->accent);
}

static const custom_face_t *cf_active(void)
{
    return custom_face_active();
}

static bool cf_is_dark_bg(const custom_face_t *cf)
{
    if (cf->photo_idx > 0 && svc_photo_count() > 0) return true;
    lv_color_t bgc = lv_color_hex(cf->bg_hex);
    lv_color_t on = ui_on_color(bgc);
    return on.red == 255 && on.green == 255 && on.blue == 255;
}

/* ---- Curved bezel rim text (rotated per-glyph around top arc r=204px) ---- */

static void rim_format(char *buf, size_t len, const custom_face_t *cf)
{
    buf[0] = 0;
    switch (cf->rim_bind) {
    case CF_RIM_DATE: {
        static const char *const WD[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
        static const char *const MO[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
        struct tm t;
        svc_localtime(&t);
        snprintf(buf, len, "%s  %s %d", WD[t.tm_wday % 7], MO[t.tm_mon % 12], t.tm_mday);
        break;
    }
    case CF_RIM_BATTERY:
        if (S.batt.percent < 0) strlcpy(buf, "BATTERY --%", len);
        else snprintf(buf, len, "%s %d%%", S.batt.charging ? "CHARGING" : "BATTERY", S.batt.percent);
        break;
    case CF_RIM_STEPS:
        snprintf(buf, len, "%u STEPS", (unsigned)S.steps);
        break;
    case CF_RIM_WEATHER:
        if (S.weather.valid) snprintf(buf, len, "%d\xC2\xB0 %s", S.weather.temp_c, S.weather.text[0] ? S.weather.text : "CLEAR");
        else strlcpy(buf, "NO FORECAST", len);
        break;
    case CF_RIM_TEXT:
        strlcpy(buf, cf->rim_text, len);
        break;
    default:
        break;
    }
}

static void rim_refresh(face_t *f)
{
    if (!f->rim_box || f->face != FACE_CUSTOM) return;
    const custom_face_t *cf = cf_active();
    char txt[32];
    rim_format(txt, sizeof(txt), cf);
    if (strcmp(txt, f->rim_last) == 0) return;
    strlcpy(f->rim_last, txt, sizeof(f->rim_last));
    lv_obj_clean(f->rim_box);
    if (!txt[0]) return;

    /* Split into up to 24 UTF-8 glyph slices. */
    char glyphs[24][5];
    int n = 0;
    const unsigned char *p = (const unsigned char *)txt;
    while (*p && n < 24) {
        int gl = 1;
        if ((*p & 0xE0) == 0xC0 && p[1]) gl = 2;
        else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) gl = 3;
        else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) gl = 4;
        memcpy(glyphs[n], p, (size_t)gl);
        glyphs[n][gl] = 0;
        p += gl;
        n++;
    }
    if (n == 0) return;

    lv_color_t col = f->ambient ? wf_dim(true) : cf_accent_color(cf);
    float step = n > 16 ? 4.4f : 5.4f;
    float start_deg = -90.0f - step * (float)(n - 1) * 0.5f;
    const float R = 204.0f;
    for (int i = 0; i < n; i++) {
        if (glyphs[i][0] == ' ') continue;
        float deg = start_deg + step * (float)i;
        float rad = deg * 3.14159265f / 180.0f;
        int x = (int)lroundf((float)SCR_C + R * cosf(rad)) - 9;
        int y = (int)lroundf((float)SCR_C + R * sinf(rad)) - 9;
        lv_obj_t *l = ui_label(f->rim_box, glyphs[i], F14, col);
        lv_obj_set_size(l, 18, 18);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(l, x, y);
        lv_obj_set_style_transform_pivot_x(l, 9, 0);
        lv_obj_set_style_transform_pivot_y(l, 9, 0);
        lv_obj_set_style_transform_rotation(l, (int32_t)lroundf((deg + 90.0f) * 10.0f), 0);
    }
}

/* ---- Procedural Backdrop FX (Starfield, Meteors, Grid, Halo) ---- */

static void custom_fx_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    uintptr_t packed = (uintptr_t)lv_event_get_user_data(e);
    uint8_t fx = (uint8_t)(packed & 0xFu);
    bool ambient = (packed & 0x10u) != 0;
    if (ambient || fx == CF_FX_NONE) return;

    const custom_face_t *cf = cf_active();
    lv_color_t acc = cf_accent_color(cf);
    bool dark_bg = cf_is_dark_bg(cf);
    lv_color_t star_ink = dark_bg ? lv_color_white() : lv_color_hex(0x333333);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);

    if (fx == CF_FX_GRID) {
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.color = acc;
        d.width = 1;
        d.opa = LV_OPA_20;
        for (int g = -192; g <= 192; g += 32) {
            d.p1.x = a.x1 + SCR_C + g; d.p1.y = a.y1 + 20;
            d.p2.x = a.x1 + SCR_C + g; d.p2.y = a.y1 + SCR - 20;
            line_in_strip(layer, &d);
            d.p1.x = a.x1 + 20;        d.p1.y = a.y1 + SCR_C + g;
            d.p2.x = a.x1 + SCR - 20;  d.p2.y = a.y1 + SCR_C + g;
            line_in_strip(layer, &d);
        }
        return;
    }

    if (fx == CF_FX_HALO) {
        lv_draw_arc_dsc_t arc;
        lv_draw_arc_dsc_init(&arc);
        arc.color = acc;
        arc.width = 2;
        arc.opa = LV_OPA_50;
        arc.center.x = a.x1 + SCR_C;
        arc.center.y = a.y1 + SCR_C;
        arc.radius = 222;
        arc.start_angle = 0;
        arc.end_angle = 360;
        lv_draw_arc(layer, &arc);
        for (int i = 0; i < 12; i++) {
            stroke(layer, &a, i * 30.0f, 206, 218, i % 3 == 0 ? 3 : 1, i % 3 == 0 ? acc : C_FAINT);
        }
        return;
    }

    /* CF_FX_STARS / CF_FX_METEORS */
    struct tm t;
    svc_localtime(&t);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.radius = 0;
    uint32_t seed = 0x13579BDFu;
    for (int i = 0; i < 44; i++) {
        seed = seed * 1664525u + 1013904223u;
        float ang = (float)(seed & 0x3FFu) * (6.2831853f / 1024.0f);
        seed = seed * 1664525u + 1013904223u;
        float rad = 28.0f + sqrtf((float)(seed & 0x3FFu) / 1024.0f) * 194.0f;
        int sx = a.x1 + SCR_C + (int)lroundf(rad * cosf(ang));
        int sy = a.y1 + SCR_C + (int)lroundf(rad * sinf(ang));
        int sz = (i % 7 == 0) ? 3 : ((i % 3 == 0) ? 2 : 1);
        int phase = (t.tm_sec + i * 3) % 7;
        rd.bg_color = (i % 5 == 0) ? acc : star_ink;
        rd.bg_opa = (lv_opa_t)(phase == 0 ? 230 : (phase <= 2 ? 150 : 75));
        lv_area_t sa = {sx, sy, sx + sz - 1, sy + sz - 1};
        rect_in_strip(layer, &rd, &sa);
    }

    if (fx == CF_FX_METEORS) {
        int slot = t.tm_sec % 4;
        if (slot < 2) {
            int idx = (t.tm_sec / 4) % 5;
            int mx = a.x1 + 110 + idx * 48 + slot * 34;
            int my = a.y1 + 92 + (idx % 3) * 32 + slot * 16;
            lv_draw_line_dsc_t md;
            lv_draw_line_dsc_init(&md);
            md.color = acc;
            md.width = 2;
            md.opa = slot == 0 ? LV_OPA_90 : LV_OPA_40;
            md.round_start = 1;
            md.round_end = 1;
            md.p1.x = mx;      md.p1.y = my;
            md.p2.x = mx - 46; md.p2.y = my - 22;
            line_in_strip(layer, &md);
            rd.bg_color = star_ink;
            rd.bg_opa = slot == 0 ? LV_OPA_COVER : LV_OPA_60;
            lv_area_t head = {mx - 1, my - 1, mx + 2, my + 2};
            rect_in_strip(layer, &rd, &head);
        }
    }
}

/* ---- Vector Clock Renderers (LCD, Neon, Dot Matrix, Comet) ---- */

/* Standard 7-segment bitmask: bit0=A(top),1=B(TR),2=C(BR),3=D(bot),4=E(BL),5=F(TL),6=G(mid) */
static const uint8_t SEG7[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

/* Crisp 5x7 dot-matrix font (7 rows, MSB = left bit4..bit0) */
static const uint8_t DOT5X7[10][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, /* 0 */
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 1 */
    {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}, /* 2 */
    {0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E}, /* 3 */
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, /* 4 */
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, /* 5 */
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, /* 6 */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, /* 7 */
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, /* 8 */
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, /* 9 */
};

static void draw_lcd_digit(lv_layer_t *layer, int x, int y, int w, int h, int th, int digit,
                           lv_color_t on_col, lv_color_t off_col, lv_opa_t off_opa)
{
    uint8_t m = (digit >= 0 && digit <= 9) ? SEG7[digit] : 0;
    int g = th / 2;
    if (g < 2) g = 2;
    int mid = y + h / 2 - th / 2;
    lv_area_t segs[7] = {
        {x + g,          y,                x + w - g,     y + th - 1},         /* A top */
        {x + w - th + 1, y + g,            x + w,         mid + th / 2 - g},   /* B TR */
        {x + w - th + 1, mid + th / 2 + g, x + w,         y + h - g},          /* C BR */
        {x + g,          y + h - th + 1,   x + w - g,     y + h},              /* D bot */
        {x,              mid + th / 2 + g, x + th - 1,    y + h - g},          /* E BL */
        {x,              y + g,            x + th - 1,    mid + th / 2 - g},   /* F TL */
        {x + g,          mid,              x + w - g,     mid + th - 1},       /* G mid */
    };
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = 1;
    for (int s = 0; s < 7; s++) {
        bool lit = (m & (1u << s)) != 0;
        if (!lit && off_opa == 0) continue;
        d.bg_color = lit ? on_col : off_col;
        d.bg_opa = lit ? LV_OPA_COVER : off_opa;
        rect_in_strip(layer, &d, &segs[s]);
    }
}

static void draw_neon_digit(lv_layer_t *layer, int x, int y, int w, int h, int digit,
                            lv_color_t acc, bool ambient)
{
    uint8_t m = (digit >= 0 && digit <= 9) ? SEG7[digit] : 0;
    int mid = y + h / 2;
    int pad = 4;
    struct { int x1, y1, x2, y2; } segs[7] = {
        {x + pad, y,           x + w - pad, y},           /* A */
        {x + w,   y + pad,     x + w,       mid - pad},   /* B */
        {x + w,   mid + pad,   x + w,       y + h - pad}, /* C */
        {x + pad, y + h,       x + w - pad, y + h},       /* D */
        {x,       mid + pad,   x,           y + h - pad}, /* E */
        {x,       y + pad,     x,           mid - pad},   /* F */
        {x + pad, mid,         x + w - pad, mid},         /* G */
    };
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.round_start = 1;
    d.round_end = 1;

    lv_color_t core = lv_color_mix(lv_color_white(), acc, 195);
    int passes = ambient ? 1 : 3;
    for (int p = 0; p < passes; p++) {
        if (ambient) {
            d.color = wf_dim(true);
            d.width = 4;
            d.opa = LV_OPA_COVER;
        } else if (p == 0) {
            d.color = acc;
            d.width = 16;
            d.opa = 42;
        } else if (p == 1) {
            d.color = acc;
            d.width = 9;
            d.opa = 115;
        } else {
            d.color = core;
            d.width = 3;
            d.opa = LV_OPA_COVER;
        }
        for (int s = 0; s < 7; s++) {
            if (!(m & (1u << s))) continue;
            d.p1.x = segs[s].x1; d.p1.y = segs[s].y1;
            d.p2.x = segs[s].x2; d.p2.y = segs[s].y2;
            line_in_strip(layer, &d);
        }
    }
}

static void draw_dot_digit(lv_layer_t *layer, int x, int y, int pitch, int dot_sz, int digit,
                           lv_color_t on_col, lv_color_t off_col, lv_opa_t off_opa)
{
    if (digit < 0 || digit > 9) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = dot_sz / 2;
    for (int r = 0; r < 7; r++) {
        uint8_t row = DOT5X7[digit][r];
        for (int c = 0; c < 5; c++) {
            bool lit = (row & (1u << (4 - c))) != 0;
            if (!lit && off_opa == 0) continue;
            d.bg_color = lit ? on_col : off_col;
            d.bg_opa = lit ? LV_OPA_COVER : off_opa;
            int px = x + c * pitch;
            int py = y + r * pitch;
            lv_area_t da = {px, py, px + dot_sz - 1, py + dot_sz - 1};
            rect_in_strip(layer, &d, &da);
        }
    }
}

static void custom_clock_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    uintptr_t flags = (uintptr_t)lv_event_get_user_data(e);
    bool ambient = (flags & 1u) != 0;
    const custom_face_t *cf = cf_active();
    lv_color_t acc = cf_accent_color(cf);
    bool dark_bg = ambient || cf_is_dark_bg(cf);
    lv_color_t fg = ambient ? wf_fg(true) : (dark_bg ? lv_color_white() : lv_color_black());
    lv_color_t dot_off = dark_bg ? lv_color_hex(0x444444) : lv_color_hex(0xBBBBBB);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);

    struct tm t;
    svc_localtime(&t);
    int h = t.tm_hour;
    if (!CFG.clock_24h) h = h % 12 ? h % 12 : 12;
    int d0 = (CFG.clock_24h || h >= 10) ? (h / 10) : -1;
    int d1 = h % 10;
    int d2 = t.tm_min / 10;
    int d3 = t.tm_min % 10;

    float sc = (cf->clock_scale >= 70 && cf->clock_scale <= 120) ? (float)cf->clock_scale / 100.0f : 1.0f;
    int cx = a.x1 + SCR_C + cf->clock_x;
    int cy = a.y1 + SCR_C + cf->clock_y;

    if (cf->style == CF_STYLE_COMET) {
        if (!ambient) {
            /* Fading comet arc around bezel perimeter tracking seconds. */
            float head_deg = (float)t.tm_sec * 6.0f;
            const int segs = 26;
            const float step_deg = 3.6f;
            for (int i = segs; i >= 1; i--) {
                float a0 = head_deg - (float)i * step_deg;
                float a1 = a0 + step_deg + 0.5f;
                lv_draw_line_dsc_t ld;
                lv_draw_line_dsc_init(&ld);
                ld.color = acc;
                ld.width = 2 + (segs - i) * 5 / segs;
                ld.opa = (lv_opa_t)(16 + (segs - i) * 220 / segs);
                ld.round_start = 1;
                ld.round_end = 1;
                polar(a0, 214.0f, &ld.p1);
                polar(a1, 214.0f, &ld.p2);
                ld.p1.x += a.x1; ld.p1.y += a.y1;
                ld.p2.x += a.x1; ld.p2.y += a.y1;
                line_in_strip(layer, &ld);
            }
            lv_point_precise_t hp;
            polar(head_deg, 214.0f, &hp);
            lv_draw_rect_dsc_t hd;
            lv_draw_rect_dsc_init(&hd);
            hd.radius = LV_RADIUS_CIRCLE;
            hd.bg_color = dark_bg ? lv_color_white() : acc;
            hd.bg_opa = LV_OPA_COVER;
            lv_area_t ha = {a.x1 + (int32_t)hp.x - 5, a.y1 + (int32_t)hp.y - 5,
                            a.x1 + (int32_t)hp.x + 5, a.y1 + (int32_t)hp.y + 5};
            rect_in_strip(layer, &hd, &ha);
        }
        return;
    }

    if (cf->style == CF_STYLE_LCD) {
        int dw = (int)lroundf(52.0f * sc);
        int dh = (int)lroundf(94.0f * sc);
        int th = (int)lroundf(9.0f * sc);
        if (th < 5) th = 5;
        int gap = (int)lroundf(12.0f * sc);
        int col_w = (int)lroundf(20.0f * sc);
        int total_w = 4 * dw + 2 * gap + col_w;
        int x0 = cx - total_w / 2;
        int y0 = cy - dh / 2;
        lv_color_t on = ambient ? wf_dim(true) : acc;
        lv_opa_t ghost = ambient ? 0 : 28;
        draw_lcd_digit(layer, x0, y0, dw, dh, th, d0, on, on, ghost);
        draw_lcd_digit(layer, x0 + dw + gap, y0, dw, dh, th, d1, on, on, ghost);
        /* Colon */
        int col_x = x0 + 2 * dw + gap + (col_w - th) / 2;
        if (ambient || (t.tm_sec & 1) == 0 || !cf->show_sec) {
            lv_draw_rect_dsc_t cd;
            lv_draw_rect_dsc_init(&cd);
            cd.bg_color = on;
            cd.bg_opa = LV_OPA_COVER;
            lv_area_t c1 = {col_x, y0 + dh / 3 - th / 2, col_x + th - 1, y0 + dh / 3 + th / 2};
            lv_area_t c2 = {col_x, y0 + 2 * dh / 3 - th / 2, col_x + th - 1, y0 + 2 * dh / 3 + th / 2};
            rect_in_strip(layer, &cd, &c1);
            rect_in_strip(layer, &cd, &c2);
        }
        int rx = x0 + 2 * dw + gap + col_w;
        draw_lcd_digit(layer, rx, y0, dw, dh, th, d2, on, on, ghost);
        draw_lcd_digit(layer, rx + dw + gap, y0, dw, dh, th, d3, on, on, ghost);

        if (cf->show_sec && !ambient) {
            int sw = (int)lroundf(18.0f * sc), sh = (int)lroundf(30.0f * sc), sth = 4;
            int sx = cx - (2 * sw + 8) / 2;
            int sy = y0 + dh + 16;
            draw_lcd_digit(layer, sx, sy, sw, sh, sth, t.tm_sec / 10, fg, fg, 22);
            draw_lcd_digit(layer, sx + sw + 8, sy, sw, sh, sth, t.tm_sec % 10, fg, fg, 22);
        }
        return;
    }

    if (cf->style == CF_STYLE_NEON) {
        int dw = (int)lroundf(50.0f * sc);
        int dh = (int)lroundf(94.0f * sc);
        int gap = (int)lroundf(16.0f * sc);
        int col_w = (int)lroundf(22.0f * sc);
        int total_w = 4 * dw + 2 * gap + col_w;
        int x0 = cx - total_w / 2;
        int y0 = cy - dh / 2;
        draw_neon_digit(layer, x0, y0, dw, dh, d0, acc, ambient);
        draw_neon_digit(layer, x0 + dw + gap, y0, dw, dh, d1, acc, ambient);
        int col_x = x0 + 2 * dw + gap + col_w / 2;
        lv_draw_rect_dsc_t cd;
        lv_draw_rect_dsc_init(&cd);
        cd.radius = LV_RADIUS_CIRCLE;
        cd.bg_color = ambient ? wf_dim(true) : lv_color_mix(lv_color_white(), acc, 195);
        cd.bg_opa = (ambient || (t.tm_sec & 1) == 0 || !cf->show_sec) ? LV_OPA_COVER : LV_OPA_30;
        lv_area_t c1 = {col_x - 3, y0 + dh / 3 - 3, col_x + 3, y0 + dh / 3 + 3};
        lv_area_t c2 = {col_x - 3, y0 + 2 * dh / 3 - 3, col_x + 3, y0 + 2 * dh / 3 + 3};
        rect_in_strip(layer, &cd, &c1);
        rect_in_strip(layer, &cd, &c2);
        int rx = x0 + 2 * dw + gap + col_w;
        draw_neon_digit(layer, rx, y0, dw, dh, d2, acc, ambient);
        draw_neon_digit(layer, rx + dw + gap, y0, dw, dh, d3, acc, ambient);
        if (cf->show_sec && !ambient) {
            int bw = total_w;
            int fill = bw * t.tm_sec / 59;
            lv_draw_line_dsc_t sd;
            lv_draw_line_dsc_init(&sd);
            sd.round_start = 1; sd.round_end = 1;
            sd.color = acc; sd.width = 8; sd.opa = 50;
            sd.p1.x = x0; sd.p1.y = y0 + dh + 22;
            sd.p2.x = x0 + fill; sd.p2.y = y0 + dh + 22;
            if (fill > 2) line_in_strip(layer, &sd);
            sd.color = lv_color_mix(lv_color_white(), acc, 180); sd.width = 3; sd.opa = LV_OPA_COVER;
            if (fill > 2) line_in_strip(layer, &sd);
        }
        return;
    }

    if (cf->style == CF_STYLE_DOT) {
        int pitch = (int)lroundf(10.0f * sc);
        if (pitch < 6) pitch = 6;
        int dsz = pitch - 2;
        int dw = 5 * pitch;
        int dh = 7 * pitch;
        int gap = pitch;
        int col_w = 2 * pitch;
        int total_w = 4 * dw + 2 * gap + col_w;
        int x0 = cx - total_w / 2;
        int y0 = cy - dh / 2;
        lv_color_t h_col = ambient ? wf_dim(true) : acc;
        lv_color_t m_col = ambient ? wf_dim(true) : fg;
        lv_opa_t off_opa = ambient ? 0 : 42;
        draw_dot_digit(layer, x0, y0, pitch, dsz, d0, h_col, dot_off, off_opa);
        draw_dot_digit(layer, x0 + dw + gap, y0, pitch, dsz, d1, h_col, dot_off, off_opa);
        int col_x = x0 + 2 * dw + gap + (col_w - dsz) / 2;
        lv_draw_rect_dsc_t cd;
        lv_draw_rect_dsc_init(&cd);
        cd.radius = dsz / 2;
        cd.bg_color = h_col;
        cd.bg_opa = (ambient || (t.tm_sec & 1) == 0 || !cf->show_sec) ? LV_OPA_COVER : LV_OPA_30;
        lv_area_t c1 = {col_x, y0 + 2 * pitch, col_x + dsz - 1, y0 + 2 * pitch + dsz - 1};
        lv_area_t c2 = {col_x, y0 + 4 * pitch, col_x + dsz - 1, y0 + 4 * pitch + dsz - 1};
        rect_in_strip(layer, &cd, &c1);
        rect_in_strip(layer, &cd, &c2);
        int rx = x0 + 2 * dw + gap + col_w;
        draw_dot_digit(layer, rx, y0, pitch, dsz, d2, m_col, dot_off, off_opa);
        draw_dot_digit(layer, rx + dw + gap, y0, pitch, dsz, d3, m_col, dot_off, off_opa);
        if (cf->show_sec && !ambient) {
            /* 15-dot horizontal second pulse strip */
            int lit_dots = (t.tm_sec + 3) / 4;
            int sp = 12, sx0 = cx - (15 * sp) / 2, sy0 = y0 + dh + 18;
            for (int k = 0; k < 15; k++) {
                cd.bg_color = k < lit_dots ? acc : dot_off;
                cd.bg_opa = k < lit_dots ? LV_OPA_COVER : 50;
                lv_area_t ka = {sx0 + k * sp, sy0, sx0 + k * sp + 6, sy0 + 6};
                rect_in_strip(layer, &cd, &ka);
            }
        }
    }
}

/* FACE_CUSTOM — Orbit Face Studio (9 styles, backdrop FX, curved rim, free drag offsets) */
static void build_custom(face_t *f)
{
    const custom_face_t *cf = cf_active();
    lv_color_t acc = cf_accent_color(cf);
    bool custom_dark = true;
    lv_color_t bgc = lv_color_black();
    lv_color_t fg = wf_fg(f->ambient), dim = wf_dim(f->ambient);
    lv_color_t surf = lv_color_hex(0x1A1A1A), track = lv_color_hex(0x2B2B2B), line_col = lv_color_hex(0x3D3D3D);

    if (!f->ambient) {
        if (cf->photo_idx > 0 && svc_photo_count() > 0) {
            const lv_image_dsc_t *img = svc_photo((cf->photo_idx - 1) % svc_photo_count());
            if (img) {
                lv_obj_t *photo = lv_image_create(f->root);
                lv_image_set_src(photo, img);
                lv_obj_center(photo);
                lv_obj_t *veil = ui_box(f->root, SCR, SCR);
                lv_obj_remove_flag(veil, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(veil, lv_color_black(), 0);
                lv_obj_set_style_bg_opa(veil, LV_OPA_40, 0);
                fg = lv_color_white(), dim = lv_color_hex(0xD0D0D0);
                custom_dark = true;
            }
        } else {
            lv_obj_t *bg = ui_box(f->root, SCR, SCR);
            lv_obj_remove_flag(bg, LV_OBJ_FLAG_CLICKABLE);
            bgc = lv_color_hex(cf->bg_hex);
            lv_obj_set_style_bg_color(bg, bgc, 0);
            lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);
            fg = ui_on_color(bgc);
            dim = lv_color_mix(fg, bgc, 160);
            custom_dark = (fg.red == 255 && fg.green == 255 && fg.blue == 255);
            if (!custom_dark) {
                surf = lv_color_hex(0xE8E8E8);
                track = lv_color_hex(0xD0D0D0);
                line_col = lv_color_hex(0xBDBDBD);
            }
        }
    }

    if (cf->fx != CF_FX_NONE && !f->ambient) {
        f->custom_fx = ui_box(f->root, SCR, SCR);
        lv_obj_remove_flag(f->custom_fx, LV_OBJ_FLAG_CLICKABLE);
        uintptr_t p = (uintptr_t)(cf->fx & 0xFu) | (f->ambient ? 0x10u : 0u);
        lv_obj_add_event_cb(f->custom_fx, custom_fx_draw, LV_EVENT_DRAW_MAIN, (void *)p);
        if (cf->fx == CF_FX_STARS || cf->fx == CF_FX_METEORS) f->custom_sec_tick = true;
    }

    if (cf->rim_bind != CF_RIM_NONE) {
        f->rim_box = ui_box(f->root, SCR, SCR);
        lv_obj_remove_flag(f->rim_box, LV_OBJ_FLAG_CLICKABLE);
        f->rim_last[0] = 0;
    }

    /* Tap-to-cycle hitbox placed UNDER complications/status and bubbles long-press to face picker. */
    if (!f->ambient && !wf_previewing && !custom_face_is_previewing() && CUSTOM_FACE_COUNT > 1) {
        lv_obj_t *tap = ui_box(f->root, 200, 120);
        lv_obj_center(tap);
        lv_obj_add_flag(tap, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_event_cb(tap, custom_cycle, LV_EVENT_SHORT_CLICKED, NULL);
    }

    int cx = cf->clock_x, cy = cf->clock_y;
    int dx = cf->date_x, dy = cf->date_y;
    int ky = cf->comp_y;
    uintptr_t dial_pol = (uintptr_t)(f->ambient ? 1u : 0u) | DIAL_CUSTOM_CF |
                         (custom_dark ? (1u << 4) : DIAL_CUSTOM_LIGHT);

    if (cf->style == CF_STYLE_ANALOG) {
        f->analog = ui_box(f->root, SCR, SCR);
        lv_obj_remove_flag(f->analog, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(f->analog, analog_draw, LV_EVENT_DRAW_MAIN, (void *)dial_pol);
        if (cf->show_date) {
            f->date = ui_label(f->root, "", F16, dim);
            lv_obj_align(f->date, LV_ALIGN_CENTER, dx, 108 + dy);
        }
    } else if (cf->style == CF_STYLE_MINIMAL) {
        f->analog = ui_box(f->root, SCR, SCR);
        lv_obj_remove_flag(f->analog, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(f->analog, minimal_dial_draw, LV_EVENT_DRAW_MAIN, (void *)dial_pol);
        if (cf->show_date && !f->ambient) {
            f->date = ui_label(f->root, "", F16, fg);
            lv_obj_set_style_bg_color(f->date, surf, 0);
            lv_obj_set_style_bg_opa(f->date, LV_OPA_COVER, 0);
            lv_obj_set_style_pad_hor(f->date, 10, 0);
            lv_obj_set_style_pad_ver(f->date, 4, 0);
            lv_obj_align(f->date, LV_ALIGN_CENTER, dx, 92 + dy);
        }
    } else if (cf->style == CF_STYLE_LCD || cf->style == CF_STYLE_NEON || cf->style == CF_STYLE_DOT) {
        f->custom_clock = ui_box(f->root, SCR, SCR);
        lv_obj_remove_flag(f->custom_clock, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(f->custom_clock, custom_clock_draw, LV_EVENT_DRAW_MAIN, (void *)(uintptr_t)(f->ambient ? 1 : 0));
        if (cf->show_sec && !f->ambient) f->custom_sec_tick = true;
        if (cf->show_date) {
            f->date = ui_label(f->root, "", F20, f->ambient ? dim : acc);
            lv_obj_align(f->date, LV_ALIGN_CENTER, dx, -92 + dy);
        }
        if (cf->show_comps && !f->ambient) {
            comp_build_styled(f, 0, CFG.comp_left, LV_ALIGN_CENTER, -78, 104 + ky, acc, fg, track);
            comp_build_styled(f, 1, CFG.comp_right, LV_ALIGN_CENTER, 78, 104 + ky, fg, fg, track);
        }
    } else if (cf->style == CF_STYLE_COMET) {
        f->custom_clock = ui_box(f->root, SCR, SCR);
        lv_obj_remove_flag(f->custom_clock, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(f->custom_clock, custom_clock_draw, LV_EVENT_DRAW_MAIN, (void *)(uintptr_t)(f->ambient ? 1 : 0));
        if (!f->ambient) f->custom_sec_tick = true;
        if (cf->show_date) {
            f->date = ui_label(f->root, "", F20, f->ambient ? dim : acc);
            lv_obj_align(f->date, LV_ALIGN_CENTER, dx, -88 + dy);
        }
        f->time = ui_label(f->root, "", f->ambient ? &font_num_mid : &font_num_big, fg);
        lv_obj_align(f->time, LV_ALIGN_CENTER, cx, cy - 8);
        if (cf->show_comps && !f->ambient) {
            comp_build_styled(f, 0, CFG.comp_left, LV_ALIGN_CENTER, -78, 92 + ky, acc, fg, track);
            comp_build_styled(f, 1, CFG.comp_right, LV_ALIGN_CENTER, 78, 92 + ky, fg, fg, track);
        }
    } else if (cf->style == CF_STYLE_FLIP) {
        if (cf->show_date) {
            f->date = ui_label(f->root, "", F20, f->ambient ? dim : acc);
            lv_obj_align(f->date, LV_ALIGN_CENTER, dx, -104 + dy);
        }
        lv_obj_t *row = ui_box(f->root, 260, 126);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(row, LV_ALIGN_CENTER, cx, cy);
        lv_color_t card_bg = f->ambient ? lv_color_black() : surf;
        lv_color_t card_bd = f->ambient ? wf_fnt(true) : line_col;
        for (int s = 0; s < 2; s++) {
            lv_obj_t *flap = ui_box(row, 124, 126);
            lv_obj_remove_flag(flap, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_pos(flap, s * 136, 0);
            lv_obj_set_style_bg_color(flap, card_bg, 0);
            lv_obj_set_style_bg_opa(flap, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(flap, 2, 0);
            lv_obj_set_style_border_color(flap, card_bd, 0);
            lv_obj_set_style_border_opa(flap, LV_OPA_COVER, 0);
            if (!f->ambient) {
                lv_obj_t *top_bar = ui_box(flap, 120, 3);
                lv_obj_set_style_bg_color(top_bar, acc, 0);
                lv_obj_set_style_bg_opa(top_bar, LV_OPA_COVER, 0);
                lv_obj_align(top_bar, LV_ALIGN_TOP_MID, 0, 0);
            }
            lv_obj_t *lbl = ui_label(flap, "00", &font_num_big, s == 0 ? (f->ambient ? dim : fg) : (f->ambient ? dim : acc));
            lv_obj_center(lbl);
            if (s == 0) f->hours = lbl;
            else f->minutes = lbl;
            lv_obj_t *hinge = ui_box(flap, 124, 3);
            lv_obj_remove_flag(hinge, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(hinge, f->ambient ? lv_color_black() : bgc, 0);
            lv_obj_set_style_bg_opa(hinge, LV_OPA_COVER, 0);
            lv_obj_center(hinge);
        }
        if (cf->show_comps && !f->ambient) {
            comp_build_styled(f, 0, CFG.comp_left, LV_ALIGN_CENTER, -78, 102 + ky, acc, fg, track);
            comp_build_styled(f, 1, CFG.comp_right, LV_ALIGN_CENTER, 78, 102 + ky, fg, fg, track);
        }
    } else if (cf->style == CF_STYLE_COMPACT) {
        if (cf->show_date) {
            f->date = ui_label(f->root, "", F20, f->ambient ? dim : acc);
            lv_obj_align(f->date, LV_ALIGN_TOP_MID, dx, 62 + dy);
        }
        f->time = ui_label(f->root, "", f->ambient ? &font_num_mid : &font_num_big, fg);
        lv_obj_align(f->time, LV_ALIGN_CENTER, cx, (cf->show_comps && !f->ambient ? -34 : 0) + cy);
        if (cf->show_comps && !f->ambient) {
            comp_build_styled(f, 0, CFG.comp_left, LV_ALIGN_CENTER, -76, 78 + ky, acc, fg, track);
            comp_build_styled(f, 1, CFG.comp_right, LV_ALIGN_CENTER, 76, 78 + ky, fg, fg, track);
        }
    } else {
        if (cf->show_date) {
            f->date = ui_label(f->root, "", F16, dim);
            lv_obj_align(f->date, LV_ALIGN_TOP_MID, dx, 44 + dy);
        }
        f->hours = ui_label(f->root, "", f->ambient ? &font_num_hero_light : &font_num_hero_bold,
                            f->ambient ? lv_color_mix(acc, lv_color_black(), 170) : acc);
        lv_obj_align(f->hours, LV_ALIGN_CENTER, cx, -64 + cy);
        f->minutes = ui_label(f->root, "", &font_num_hero_light, fg);
        lv_obj_align(f->minutes, LV_ALIGN_CENTER, cx, 54 + cy);
        if (cf->show_comps && !f->ambient) {
            comp_build_styled(f, 0, CFG.comp_left, LV_ALIGN_CENTER, -84, 118 + ky, acc, fg, track);
            comp_build_styled(f, 1, CFG.comp_right, LV_ALIGN_CENTER, 84, 118 + ky, fg, fg, track);
        }
    }

    if (f->ambient || wf_previewing) return;
    f->status = status_row(f->root);
    lv_obj_align(f->status, LV_ALIGN_BOTTOM_MID, 0, -34);
}

void wf_build_opts(face_t *f, lv_obj_t *root, uint8_t face, uint8_t style, bool ambient, bool edit_comps)
{
    int photo = f->photo_index;
    memset(f, 0, sizeof(*f));
    f->root = root, f->face = face, f->style = style, f->ambient = ambient, f->edit_comps = edit_comps, f->photo_index = photo;
    lv_obj_clean(root);
    lv_obj_set_style_bg_color(root, ambient ? lv_color_black() : C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    if (face == FACE_ANALOG) build_analog(f);
    else if (face == FACE_MODULAR) build_modular(f);
    else if (face == FACE_PHOTO) build_photo(f);
    else if (face == FACE_MINIMAL) build_minimal(f);
    else if (face == FACE_CUSTOM) build_custom(f);
    else build_digital(f);

    if (ambient && S.batt.plugged) {
        f->charge_arc = ui_arc(root, 436, 4, lv_color_hex(0x222222), C_GOOD, 270, 360);
        lv_obj_center(f->charge_arc);
        f->charge_text = ui_label(root, "", F16B, C_GOOD);
        lv_obj_align(f->charge_text, LV_ALIGN_BOTTOM_MID, 0, -24);
    }
    if (f->analog) {
        lv_event_dsc_t *dial = lv_obj_get_event_dsc(f->analog, 0);
        lv_obj_t *hands = ui_box(root, SCR, SCR);
        lv_obj_remove_flag(hands, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(hands, lv_event_dsc_get_cb(dial), LV_EVENT_DRAW_MAIN,
                            (void *)((uintptr_t)lv_event_dsc_get_user_data(dial) | DRAW_HANDS));
    }
    face_refresh(f);
}

void wf_build(face_t *f, lv_obj_t *root, uint8_t face, bool ambient)
{
    uint8_t style = face < FACE_COUNT ? CFG.face_style[face] : 0;
    wf_build_opts(f, root, face, style, ambient, false);
}

/* ------------------------------------------------------------- live face */

static void live_build(void)
{
    uint8_t active_face = custom_face_is_previewing() ? FACE_CUSTOM : CFG.face;
    built_accent = CFG.accent, built_24h = CFG.clock_24h, built_custom = CFG.custom_face;
    built_theme = CFG.theme_light;
    built_custom_gen = CUSTOM_FACES_GEN;
    built_comp[0] = CFG.comp_left, built_comp[1] = CFG.comp_right;
    built_style = active_face < FACE_COUNT ? CFG.face_style[active_face] : 0;
    wf_build(&live, live.root, active_face, false);
}

static void pick_face(lv_event_t *e)
{
    LV_UNUSED(e);
    shell_open(&app_faces);
}

static void on_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    switch (e) {
    case EVT_SETTINGS: {
        uint8_t active_face = custom_face_is_previewing() ? FACE_CUSTOM : CFG.face;
        uint8_t cur_style = active_face < FACE_COUNT ? CFG.face_style[active_face] : 0;
        if (active_face != live.face || CFG.accent != built_accent || CFG.clock_24h != built_24h ||
            CFG.theme_light != built_theme || CFG.comp_left != built_comp[0] || CFG.comp_right != built_comp[1] ||
            cur_style != built_style || CFG.custom_face != built_custom ||
            (active_face == FACE_CUSTOM && built_custom_gen != CUSTOM_FACES_GEN)) {
            live_build();
        } else {
            status_refresh(&live);
        }
        break;
    }
    case EVT_PHOTOS:
        if (live.face == FACE_PHOTO || live.face == FACE_CUSTOM) live_build();
        break;
    case EVT_SECOND: {
        if (live.analog) {
            lv_area_t hands;
            lv_obj_get_coords(live.analog, &hands);
            int margin = SCR_C - 195;
            hands.x1 += margin, hands.y1 += margin, hands.x2 -= margin, hands.y2 -= margin;
            lv_obj_invalidate_area(live.analog, &hands);
        }
        if (live.custom_sec_tick) {
            if (live.custom_clock) lv_obj_invalidate(live.custom_clock);
            if (live.custom_fx) lv_obj_invalidate(live.custom_fx);
        }
        ongoing_t o;
        bool has = shell_ongoing(&o);
        if (has || live.has_ongoing) status_refresh(&live);
        break;
    }
    case EVT_MINUTE:
        if (live.face == FACE_PHOTO && svc_photo_count() > 1) {
            live.photo_index++;
            live_build();
        } else {
            face_refresh(&live);
        }
        break;
    case EVT_DISPLAY:
        if (S.display == DISPLAY_ACTIVE) face_refresh(&live);
        break;
    case EVT_BATTERY:
    case EVT_WEATHER:
    case EVT_AGENDA:
        face_refresh(&live);
        break;
    case EVT_NOTIF:
    case EVT_LINK:
    case EVT_MEDIA:
    case EVT_CAMERA:
        status_refresh(&live);
        break;
    default: break;
    }
}

void watchface_create(lv_obj_t *tile)
{
    lv_obj_t *root = ui_box(tile, SCR, SCR);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(root, pick_face, LV_EVENT_LONG_PRESSED, NULL);
    bus_watch(root, on_event, NULL);
    memset(&live, 0, sizeof(live));
    live.root = root;
    live_build();
}

/* -------------------------------------------------------------- always-on */

typedef struct {
    face_t face;
    int minutes;
    bool nightstand;
    lv_obj_t *ns_time, *ns_date, *ns_batt, *ns_arc;
} aod_t;

static void aod_freed(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

static void aod_shift(aod_t *a)
{
    static const int8_t dx[] = {0, 8, -5, 10, -10, 4, -8, 6};
    static const int8_t dy[] = {0, -6, 8, 5, -8, 10, 4, -10};
    lv_obj_set_style_translate_x(a->face.root, dx[a->minutes % 8], 0);
    lv_obj_set_style_translate_y(a->face.root, dy[a->minutes % 8], 0);
}

static void nightstand_refresh(aod_t *a)
{
    struct tm t;
    svc_localtime(&t);
    char buf[32];
    fmt_clock(buf, sizeof(buf), &t, false);
    lv_label_set_text(a->ns_time, buf);
    static const char *const wd[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char *const mo[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    snprintf(buf, sizeof(buf), "%s %d %s", wd[t.tm_wday % 7], t.tm_mday, mo[t.tm_mon % 12]);
    lv_label_set_text(a->ns_date, buf);
    int pct = S.batt.percent < 0 ? 0 : S.batt.percent;
    ui_arc_set(a->ns_arc, pct);
    if (S.batt.percent >= 0) {
        snprintf(buf, sizeof(buf), "%s  %d%%", S.batt.charging ? "CHARGING" : "CHARGED", S.batt.percent);
    } else {
        strlcpy(buf, "NIGHTSTAND", sizeof(buf));
    }
    lv_label_set_text(a->ns_batt, buf);
}

lv_obj_t *aod_create(void)
{
    lv_obj_t *scr = ui_screen();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    aod_t *a = lv_malloc_zeroed(sizeof(aod_t));
    lv_obj_set_user_data(scr, a);
    lv_obj_add_event_cb(scr, aod_freed, LV_EVENT_DELETE, a);
    lv_obj_t *root = ui_box(scr, SCR, SCR);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_CLICKABLE);
    a->face.root = root;

    if (CFG.nightstand && S.batt.plugged) {
        a->nightstand = true;
        lv_color_t glow = lv_color_hex(0x38B848);
        a->ns_arc = ui_arc(root, 436, 4, lv_color_hex(0x142416), glow, 270, 360);
        lv_obj_center(a->ns_arc);

        lv_obj_t *kicker = ui_label(root, "NIGHTSTAND", F14, lv_color_hex(0x2D7A38));
        lv_obj_set_style_text_letter_space(kicker, 3, 0);
        lv_obj_align(kicker, LV_ALIGN_TOP_MID, 0, 96);

        a->ns_time = ui_label(root, "", &font_num_big, glow);
        lv_obj_align(a->ns_time, LV_ALIGN_CENTER, 0, -14);

        a->ns_date = ui_label(root, "", F16, lv_color_hex(0x6E9A74));
        lv_obj_set_style_text_letter_space(a->ns_date, 2, 0);
        lv_obj_align(a->ns_date, LV_ALIGN_CENTER, 0, 62);

        a->ns_batt = ui_label(root, "", F14, lv_color_hex(0x38B848));
        lv_obj_set_style_text_letter_space(a->ns_batt, 2, 0);
        lv_obj_align(a->ns_batt, LV_ALIGN_BOTTOM_MID, 0, -96);

        nightstand_refresh(a);
        return scr;
    }

    bool photos = CFG.aod_mode == AOD_PHOTOS && svc_photo_count() > 0;
    a->face.photo_index = live.photo_index;
    wf_build(&a->face, root, photos ? FACE_PHOTO : CFG.face, true);
    return scr;
}

void aod_tick(lv_obj_t *aod)
{
    aod_t *a = lv_obj_get_user_data(aod);
    if (!a) return;
    a->minutes++;
    if (a->nightstand) {
        nightstand_refresh(a);
        aod_shift(a);
        return;
    }
    int every = CFG.photo_minutes ? CFG.photo_minutes : 1;
    if (a->face.face == FACE_PHOTO && a->minutes % every == 0 && svc_photo_count() > 1) {
        a->face.photo_index++;
        wf_build(&a->face, a->face.root, FACE_PHOTO, true);
    } else {
        face_time(&a->face);
        rim_refresh(&a->face);
    }
    aod_shift(a);
}

int wf_photo_index(void)
{
    return live.photo_index;
}
