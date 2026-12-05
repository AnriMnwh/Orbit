/* Zune x Windows Phone 8/10 Mobile UI primitives & live Dark/Light Metro theme. */
#include <string.h>

#include "ui.h"

/* 8 classic Zune / Windows Phone Metro accent swatches. */
static const uint32_t ACCENTS[ACCENT_COUNT] = {
    0xE6007E, /* 0: Magenta (Zune flagship default) */
    0xFA6800, /* 1: Orange  (Zune Orange) */
    0x1BA1E2, /* 2: Cyan    (WP8 Cyan) */
    0xA4C400, /* 3: Lime    (Metro Lime) */
    0x0050EF, /* 4: Cobalt  (WP8 Cobalt) */
    0xE51400, /* 5: Crimson (WP8 Crimson) */
    0x00ABA9, /* 6: Teal    (Metro Teal) */
    0xF0A30A, /* 7: Amber   (WP8 Amber) */
};

static const char *const ACCENT_LABEL[ACCENT_COUNT] = {
    "Magenta", "Orange", "Cyan", "Lime", "Cobalt", "Crimson", "Teal", "Amber",
};

lv_color_t ui_bg(void)    { return CFG.theme_light ? lv_color_hex(0xFFFFFF) : lv_color_hex(0x000000); }
lv_color_t ui_surf(void)  { return CFG.theme_light ? lv_color_hex(0xEDEDED) : lv_color_hex(0x1A1A1A); }
lv_color_t ui_surf2(void) { return CFG.theme_light ? lv_color_hex(0xD8D8D8) : lv_color_hex(0x2B2B2B); }
lv_color_t ui_line(void)  { return CFG.theme_light ? lv_color_hex(0xBDBDBD) : lv_color_hex(0x3D3D3D); }
lv_color_t ui_text(void)  { return CFG.theme_light ? lv_color_hex(0x000000) : lv_color_hex(0xFFFFFF); }
lv_color_t ui_dim(void)   { return CFG.theme_light ? lv_color_hex(0x555555) : lv_color_hex(0xA6A6A6); }
lv_color_t ui_faint(void) { return CFG.theme_light ? lv_color_hex(0x8A8A8A) : lv_color_hex(0x666666); }

lv_color_t ui_accent_at(int index)
{
    if (index < 0 || index >= ACCENT_COUNT) index = 0;
    return lv_color_hex(ACCENTS[index]);
}

lv_color_t ui_accent(void)
{
    return ui_accent_at(CFG.accent);
}

const char *ui_accent_name(int index)
{
    if (index < 0 || index >= ACCENT_COUNT) index = 0;
    return ACCENT_LABEL[index];
}

lv_color_t ui_on_color(lv_color_t bg)
{
    /* Perceived luminance threshold for crisp black vs white ink on solid Metro tiles. */
    uint32_t lum = (uint32_t)bg.red * 299u + (uint32_t)bg.green * 587u + (uint32_t)bg.blue * 114u;
    return lum > 158000u ? lv_color_black() : lv_color_white();
}

lv_color_t ui_on_accent(void)
{
    return ui_on_color(ui_accent());
}

lv_color_t ui_tint(lv_color_t c, int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    return lv_color_mix(c, ui_bg(), (uint8_t)(percent * 255 / 100));
}

static void strip(lv_obj_t *o)
{
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t *ui_screen(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    strip(s);
    lv_obj_set_style_bg_color(s, C_BG, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(s, C_TEXT, 0);
    lv_obj_set_style_text_font(s, F20, 0);
    return s;
}

lv_obj_t *ui_box(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    strip(o);
    lv_obj_set_size(o, w, h);
    return o;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t *ui_label_fit(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color, int width)
{
    lv_obj_t *l = ui_label(parent, text, font, color);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, width);
    lv_obj_set_height(l, lv_font_get_line_height(font));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    return l;
}

void ui_icon_set(lv_obj_t *icon, const lv_image_dsc_t *src, lv_color_t color)
{
    if (src) lv_image_set_src(icon, src);
    lv_obj_set_style_image_recolor(icon, color, 0);
    lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
}

lv_obj_t *ui_icon(lv_obj_t *parent, const lv_image_dsc_t *src, lv_color_t color)
{
    lv_obj_t *i = lv_image_create(parent);
    ui_icon_set(i, src, color);
    return i;
}

lv_obj_t *ui_title(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = ui_label(parent, text, F14, C_DIM);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 34);
    return l;
}

lv_obj_t *ui_page_header(lv_obj_t *parent, const char *kicker, const char *title)
{
    lv_obj_t *box = ui_box(parent, 308, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(box, 2, 0);
    lv_obj_set_style_margin_bottom(box, 10, 0);
    if (kicker && kicker[0]) {
        lv_obj_t *k = ui_label(box, kicker, F14, ui_accent());
        lv_obj_set_style_text_letter_space(k, 2, 0);
    }
    if (title && title[0]) {
        lv_obj_t *t = ui_label(box, title, F36, C_TEXT);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(t, 308);
    }
    return box;
}

lv_obj_t *ui_ring_btn(lv_obj_t *parent, int size, const lv_image_dsc_t *icon, lv_color_t color,
                      lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = ui_box(parent, size, size);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, color, 0);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, ui_accent(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, ui_accent(), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 10);
    if (icon) {
        lv_obj_t *i = ui_icon(b, icon, color);
        lv_obj_center(i);
    }
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    return b;
}

/* Classic WP8 ringed action button: when `bg` is neutral (`C_SURF` / `C_SURF2`)
 * it renders as an open 2px ringed App Bar button; when `bg` is a strong semantic
 * or accent colour (e.g. Play, Answer, Decline) it fills solidly inside the ring. */
lv_obj_t *ui_round_btn(lv_obj_t *parent, int size, lv_color_t bg, const lv_image_dsc_t *icon, lv_color_t fg,
                       lv_event_cb_t cb, void *user)
{
    bool neutral = lv_color_eq(bg, C_SURF) || lv_color_eq(bg, C_SURF2) || lv_color_eq(bg, C_BG);
    lv_obj_t *b = ui_box(parent, size, size);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    if (neutral) {
        lv_obj_set_style_bg_color(b, C_BG, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, fg, 0);
        lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, ui_accent(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_color(b, ui_accent(), LV_STATE_PRESSED);
    } else {
        lv_obj_set_style_bg_color(b, bg, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, bg, 0);
        lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_mix(lv_color_white(), bg, 72), LV_STATE_PRESSED);
    }
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 10);
    if (icon) {
        lv_obj_t *i = ui_icon(b, icon, neutral ? fg : ui_on_color(bg));
        lv_obj_center(i);
    }
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    return b;
}

lv_obj_t *ui_btn_icon(lv_obj_t *btn)
{
    return lv_obj_get_child(btn, 0);
}

/* Sharp 0px Metro rectangular button: solid accent/semantic fill or crisp 2px outline. */
lv_obj_t *ui_pill_btn(lv_obj_t *parent, const char *text, lv_color_t bg, lv_color_t fg, lv_event_cb_t cb, void *user)
{
    bool outline = lv_color_eq(bg, C_SURF) || lv_color_eq(bg, C_SURF2) || lv_color_eq(bg, C_BG);
    lv_obj_t *b = ui_box(parent, LV_SIZE_CONTENT, 50);
    lv_obj_set_style_radius(b, 0, 0);
    if (outline) {
        lv_obj_set_style_bg_color(b, C_BG, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, C_TEXT, 0);
        lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, ui_accent(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_color(b, ui_accent(), LV_STATE_PRESSED);
    } else {
        lv_obj_set_style_bg_color(b, bg, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_mix(lv_color_white(), bg, 72), LV_STATE_PRESSED);
    }
    lv_obj_set_style_pad_hor(b, 22, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_t *l = ui_label(b, text, F20, outline ? C_TEXT : ui_on_color(bg));
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
    return b;
}

lv_obj_t *ui_flat_btn(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *user)
{
    return ui_pill_btn(parent, text, primary ? ui_accent() : C_SURF, primary ? ui_on_accent() : C_TEXT, cb, user);
}

lv_obj_t *ui_tile(lv_obj_t *parent, int w, int h, lv_color_t bg, lv_event_cb_t cb, void *user)
{
    lv_obj_t *t = ui_box(parent, w, h);
    lv_obj_set_style_radius(t, 0, 0);
    lv_obj_set_style_bg_color(t, bg, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    /* Metro tilt/punch feedback on press: slight inset border + brightness kick. */
    lv_obj_set_style_bg_color(t, lv_color_mix(C_TEXT, bg, 48), LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(t, 2, LV_STATE_PRESSED);
    lv_obj_set_style_outline_color(t, C_BG, LV_STATE_PRESSED);
    lv_obj_set_style_outline_pad(t, -2, LV_STATE_PRESSED);
    if (cb) {
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, cb, LV_EVENT_SHORT_CLICKED, user);
    }
    return t;
}

/* Authentic Windows Phone 8 / 10 rectangular toggle switch:
 * 54x24px 2px-bordered frame, solid accent interior when ON, sharp 14px white/ink bar. */
lv_obj_t *ui_toggle(lv_obj_t *parent, bool on)
{
    lv_obj_t *sw = ui_box(parent, 54, 24);
    lv_obj_set_style_radius(sw, 0, 0);
    lv_obj_set_style_border_width(sw, 2, 0);
    lv_obj_set_style_border_color(sw, C_TEXT, 0);
    lv_obj_set_style_border_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(sw, 2, 0);

    lv_obj_t *fill = ui_box(sw, 46, 16);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_align(fill, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *thumb = ui_box(sw, 12, 24);
    lv_obj_set_style_bg_color(thumb, C_TEXT, 0);
    lv_obj_set_style_bg_opa(thumb, LV_OPA_COVER, 0);

    ui_toggle_set(sw, on);
    return sw;
}

void ui_toggle_set(lv_obj_t *sw, bool on)
{
    if (!sw) return;
    lv_obj_t *fill = lv_obj_get_child(sw, 0);
    lv_obj_t *thumb = lv_obj_get_child(sw, 1);
    lv_obj_set_style_bg_color(sw, C_BG, 0);
    lv_obj_set_style_border_color(sw, on ? ui_accent() : C_DIM, 0);
    if (fill) lv_obj_set_style_bg_color(fill, on ? ui_accent() : C_BG, 0);
    if (thumb) {
        lv_obj_set_style_bg_color(thumb, C_TEXT, 0);
        lv_obj_align(thumb, on ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, on ? 2 : -2, 0);
    }
}

lv_obj_t *ui_bar(lv_obj_t *parent, int w, int h, lv_color_t track, lv_color_t fill)
{
    lv_obj_t *b = ui_box(parent, w, h);
    lv_obj_set_style_bg_color(b, track, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_t *ind = ui_box(b, 0, h);
    lv_obj_set_style_bg_color(ind, fill, 0);
    lv_obj_set_style_bg_opa(ind, LV_OPA_COVER, 0);
    lv_obj_align(ind, LV_ALIGN_LEFT_MID, 0, 0);
    return b;
}

void ui_bar_set(lv_obj_t *bar, int percent)
{
    if (!bar) return;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    lv_obj_t *ind = lv_obj_get_child(bar, 0);
    if (!ind) return;
    int32_t w = lv_obj_get_width(bar);
    int32_t target = w * percent / 100;
    if (lv_obj_get_width(ind) != target) lv_obj_set_width(ind, target);
}

/* Iconic Windows Phone 5-dot horizontal loader: 5 tiny 6x6 accent squares
 * sweeping from left to right with classic fast-slow-fast cubic easing. */
typedef struct {
    lv_obj_t *box;
    lv_obj_t *dots[5];
    int tick;
} loader_t;

static void loader_step(lv_timer_t *t)
{
    loader_t *ld = lv_timer_get_user_data(t);
    if (!ld || !ld->box || lv_obj_has_flag(ld->box, LV_OBJ_FLAG_HIDDEN)) return;
    int32_t w = lv_obj_get_width(ld->box);
    if (w <= 0) w = 220;
    ld->tick = (ld->tick + 1) % 60;
    lv_color_t acc = ui_accent();
    for (int i = 0; i < 5; i++) {
        int p = ld->tick - i * 4;
        if (p < 0 || p > 40) {
            lv_obj_add_flag(ld->dots[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(ld->dots[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(ld->dots[i], acc, 0);
        /* Fast entry, lingering center cruise, fast exit (quintic S-curve). */
        float u = (float)p / 40.0f;
        float s = u - 0.5f;
        float ease = 0.5f + 4.0f * s * s * s;
        int32_t x = (int32_t)(ease * (float)(w - 6));
        lv_obj_set_pos(ld->dots[i], x, 0);
    }
}

static void loader_free(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

lv_obj_t *ui_metro_loader(lv_obj_t *parent)
{
    lv_obj_t *box = ui_box(parent, 220, 6);
    loader_t *ld = lv_malloc(sizeof(*ld));
    if (!ld) return box;
    ld->box = box;
    ld->tick = 0;
    for (int i = 0; i < 5; i++) {
        ld->dots[i] = ui_box(box, 6, 6);
        lv_obj_set_style_bg_color(ld->dots[i], ui_accent(), 0);
        lv_obj_set_style_bg_opa(ld->dots[i], LV_OPA_COVER, 0);
        lv_obj_add_flag(ld->dots[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_event_cb(box, loader_free, LV_EVENT_DELETE, ld);
    ui_timer_visual(box, loader_step, 35, ld);
    return box;
}

lv_obj_t *ui_arc(lv_obj_t *parent, int diameter, int width, lv_color_t track, lv_color_t color, int start, int sweep)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_remove_style_all(a);
    lv_obj_set_size(a, diameter, diameter);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(a, (int32_t)start);
    lv_arc_set_bg_angles(a, 0, (lv_value_precise_t)sweep);
    lv_arc_set_range(a, 0, 100);
    lv_arc_set_value(a, 0);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, track, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, color, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(a, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    return a;
}

void ui_arc_set(lv_obj_t *arc, int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (lv_arc_get_value(arc) != percent) lv_arc_set_value(arc, percent);
    lv_opa_t target = percent == 0 ? LV_OPA_TRANSP : LV_OPA_COVER;
    if (lv_obj_get_style_arc_opa(arc, LV_PART_INDICATOR) != target) {
        lv_obj_set_style_arc_opa(arc, target, LV_PART_INDICATOR);
    }
}

void ui_label_set(lv_obj_t *label, const char *text)
{
    if (label && text && strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

/* -------------------------------------------------------------- time text */

static void time_text_tick(lv_timer_t *t)
{
    struct tm now;
    char buf[16];
    svc_localtime(&now);
    fmt_clock(buf, sizeof(buf), &now, false);
    ui_label_set(lv_timer_get_user_data(t), buf);
}

static void time_text_theme(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    if (e != EVT_SETTINGS) return;
    lv_obj_t *l = user;
    lv_obj_set_style_bg_color(l, C_BG, 0);
    lv_obj_set_style_text_color(l, C_DIM, 0);
}

lv_obj_t *ui_time_text(lv_obj_t *screen)
{
    lv_obj_t *l = ui_label(screen, "", F14, C_DIM);
    lv_obj_set_style_bg_color(l, C_BG, 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(l, 8, 0);
    lv_obj_set_style_pad_ver(l, 2, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 8);
    bus_watch(l, time_text_theme, l);
    lv_timer_t *t = ui_timer_visual(l, time_text_tick, 5000, l);
    time_text_tick(t);
    return l;
}

/* ------------------------------------------------------------------- list */

#define SBAR_H 120
#define SBAR_THUMB 30

static void list_bar_hide(lv_timer_t *t)
{
    lv_obj_add_flag(lv_timer_get_user_data(t), LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(t);
}

static void list_layout(lv_obj_t *list, bool show_bar)
{
    lv_obj_t *bar = lv_obj_get_user_data(list);
    if (!bar) return;
    int above = lv_obj_get_scroll_top(list), below = lv_obj_get_scroll_bottom(list);
    if (above + below <= 4) {
        lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int y = above < 0 ? 0 : above * (SBAR_H - SBAR_THUMB) / (above + below);
    if (y > SBAR_H - SBAR_THUMB) y = SBAR_H - SBAR_THUMB;
    lv_obj_t *thumb = lv_obj_get_child(bar, 0);
    if (thumb && lv_obj_get_y(thumb) != y) lv_obj_set_y(thumb, y);
    if (show_bar) lv_obj_remove_flag(bar, LV_OBJ_FLAG_HIDDEN);
}

static void list_scrolled(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_target_obj(e);
    lv_obj_t *bar = lv_obj_get_user_data(list);
    if (lv_event_get_code(e) == LV_EVENT_SCROLL) {
        list_layout(list, true);
    } else if (bar) {
        lv_timer_t *t = lv_obj_get_user_data(bar);
        lv_timer_reset(t);
        lv_timer_resume(t);
    }
}

/* Left-aligned Metro list inside the 308px circular safe column, with a crisp
 * 3px straight vertical scroll indicator on the right rim. */
lv_obj_t *ui_list(lv_obj_t *parent)
{
    lv_obj_t *list = ui_box(parent, SCR, SCR);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_left(list, 79, 0);
    lv_obj_set_style_pad_right(list, 79, 0);
    lv_obj_set_style_pad_top(list, 86, 0);
    lv_obj_set_style_pad_bottom(list, 128, 0);
    lv_obj_set_style_pad_row(list, 8, 0);

    lv_obj_t *bar = ui_box(parent, 3, SBAR_H);
    lv_obj_set_style_bg_color(bar, C_SURF2, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_align(bar, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *thumb = ui_box(bar, 3, SBAR_THUMB);
    lv_obj_set_style_bg_color(thumb, ui_accent(), 0);
    lv_obj_set_style_bg_opa(thumb, LV_OPA_COVER, 0);

    lv_timer_t *hide = ui_timer(bar, list_bar_hide, 800, bar);
    lv_timer_pause(hide);
    lv_obj_set_user_data(bar, hide);
    lv_obj_set_user_data(list, bar);
    lv_obj_add_event_cb(list, list_scrolled, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(list, list_scrolled, LV_EVENT_SCROLL_END, NULL);
    return list;
}

void ui_list_refresh(lv_obj_t *list)
{
    lv_obj_update_layout(list);
    list_layout(list, false);
}

/* ----------------------------------------------------------------- timers */

static void timer_owner_deleted(lv_event_t *e)
{
    lv_timer_delete(lv_event_get_user_data(e));
}

lv_timer_t *ui_timer(lv_obj_t *owner, lv_timer_cb_t cb, uint32_t period_ms, void *user)
{
    lv_timer_t *t = lv_timer_create(cb, period_ms, user);
    lv_obj_add_event_cb(owner, timer_owner_deleted, LV_EVENT_DELETE, t);
    return t;
}

#define VISUAL_MAX 32
static lv_timer_t *visual[VISUAL_MAX];
static bool visual_parked;

static void visual_gone(lv_event_t *e)
{
    lv_timer_t *t = lv_event_get_user_data(e);
    for (int i = 0; i < VISUAL_MAX; i++) {
        if (visual[i] == t) visual[i] = NULL;
    }
}

lv_timer_t *ui_timer_visual(lv_obj_t *owner, lv_timer_cb_t cb, uint32_t period_ms, void *user)
{
    lv_timer_t *t = ui_timer(owner, cb, period_ms, user);
    for (int i = 0; i < VISUAL_MAX; i++) {
        if (visual[i]) continue;
        visual[i] = t;
        lv_obj_add_event_cb(owner, visual_gone, LV_EVENT_DELETE, t);
        if (visual_parked) lv_timer_pause(t);
        return t;
    }
    LV_LOG_WARN("visual timer table full");
    return t;
}

void ui_timers_rest(bool resting)
{
    visual_parked = resting;
    for (int i = 0; i < VISUAL_MAX; i++) {
        if (!visual[i]) continue;
        if (resting) {
            lv_timer_pause(visual[i]);
        } else {
            lv_timer_resume(visual[i]);
            lv_timer_ready(visual[i]);
        }
    }
}
