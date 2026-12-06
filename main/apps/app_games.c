/* Pure Metro mini-games sized cleanly for the 466x466 round display:
 *   2048   Classic 4x4 sliding tile puzzle in sharp 0px Metro blocks
 *   Snake  14x14 retro arcade snake in active Metro accent
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/svc.h"
#include "../ui/ui.h"

/* =============================================================== METRO 2048 */

static lv_obj_t *g2_scr, *g2_score_lbl, *g2_cells[4][4], *g2_lbls[4][4];
static uint16_t g2_board[4][4];
static uint32_t g2_score, g2_best;
static lv_point_t g2_drag;
static bool g2_dragging;

static uint32_t g2_rng_s = 0x12345678u;
static uint32_t g2_rand(void)
{
    g2_rng_s = g2_rng_s * 1664525u + 1013904223u;
    return g2_rng_s >> 16;
}

static lv_color_t g2_tile_bg(uint16_t v)
{
    switch (v) {
    case 0: return C_SURF;
    case 2: return C_SURF2;
    case 4: return lv_color_hex(0x2D4F6C);
    case 8: return lv_color_hex(0xFA6800);
    case 16: return lv_color_hex(0xE6007E);
    case 32: return lv_color_hex(0xE51400);
    case 64: return lv_color_hex(0xA4C400);
    case 128: return lv_color_hex(0x1BA1E2);
    case 256: return lv_color_hex(0x0050EF);
    case 512: return lv_color_hex(0x00ABA9);
    case 1024: return lv_color_hex(0xF0A30A);
    default: return ui_accent();
    }
}

static void g2_paint(void)
{
    if (!g2_scr) return;
    char buf[40];
    snprintf(buf, sizeof(buf), "%u   " LV_SYMBOL_BULLET "   BEST %u", (unsigned)g2_score, (unsigned)g2_best);
    lv_label_set_text(g2_score_lbl, buf);
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            uint16_t v = g2_board[r][c];
            lv_obj_set_style_bg_color(g2_cells[r][c], g2_tile_bg(v), 0);
            if (v == 0) {
                lv_label_set_text(g2_lbls[r][c], "");
            } else {
                snprintf(buf, sizeof(buf), "%u", (unsigned)v);
                lv_label_set_text(g2_lbls[r][c], buf);
                lv_obj_set_style_text_font(g2_lbls[r][c], v >= 1024 ? F14 : (v >= 128 ? F16B : F20), 0);
                lv_color_t fg = (v == 2) ? C_TEXT : ((v == 64 || v == 1024) ? lv_color_black() : lv_color_white());
                lv_obj_set_style_text_color(g2_lbls[r][c], fg, 0);
            }
        }
    }
}

static void g2_spawn(void)
{
    int empty[16][2], n = 0;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (g2_board[r][c] == 0) empty[n][0] = r, empty[n++][1] = c;
    if (!n) return;
    int pick = (int)(g2_rand() % (uint32_t)n);
    g2_board[empty[pick][0]][empty[pick][1]] = (g2_rand() % 10 == 0) ? 4 : 2;
}

static void g2_move(int dir) /* 0=L, 1=R, 2=U, 3=D */
{
    uint32_t prev_score = g2_score;
    bool moved = false;
    for (int i = 0; i < 4; i++) {
        uint16_t line[4];
        for (int j = 0; j < 4; j++) {
            int r = dir < 2 ? i : (dir == 2 ? j : 3 - j);
            int c = dir < 2 ? (dir == 0 ? j : 3 - j) : i;
            line[j] = g2_board[r][c];
        }
        uint16_t comp[4] = {0}, res[4] = {0};
        int cn = 0, rn = 0;
        for (int j = 0; j < 4; j++) if (line[j]) comp[cn++] = line[j];
        for (int j = 0; j < cn; j++) {
            if (j + 1 < cn && comp[j] == comp[j + 1]) {
                res[rn++] = (uint16_t)(comp[j] * 2);
                g2_score += (uint32_t)(comp[j] * 2);
                j++;
            } else {
                res[rn++] = comp[j];
            }
        }
        for (int j = 0; j < 4; j++) {
            int r = dir < 2 ? i : (dir == 2 ? j : 3 - j);
            int c = dir < 2 ? (dir == 0 ? j : 3 - j) : i;
            if (g2_board[r][c] != res[j]) moved = true;
            g2_board[r][c] = res[j];
        }
    }
    if (!moved) {
        g2_score = prev_score;
        return;
    }
    if (g2_score > g2_best) {
        g2_best = g2_score;
        svc_kv_save("best2048", &g2_best, sizeof(g2_best));
    }
    g2_spawn();
    g2_paint();
}

static void g2_reset_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    memset(g2_board, 0, sizeof(g2_board));
    g2_score = 0;
    g2_rng_s ^= svc_millis() + 0x9E3779B9u;
    g2_spawn();
    g2_spawn();
    g2_paint();
}

static void g2_touch(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        g2_drag = p;
        g2_dragging = true;
    } else if (c == LV_EVENT_RELEASED && g2_dragging) {
        g2_dragging = false;
        int dx = p.x - g2_drag.x, dy = p.y - g2_drag.y;
        if (abs(dx) < 28 && abs(dy) < 28) return;
        if (abs(dx) > abs(dy)) g2_move(dx < 0 ? 0 : 1);
        else g2_move(dy < 0 ? 2 : 3);
    }
}

static void g2_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != g2_scr) return;
    g2_scr = g2_score_lbl = NULL;
}

static void g2_create(lv_obj_t *scr)
{
    g2_scr = scr;
    svc_kv_load("best2048", &g2_best, sizeof(g2_best));
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, g2_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, g2_touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(scr, g2_closed, LV_EVENT_DELETE, NULL);

    g2_score_lbl = ui_label(scr, "0   " LV_SYMBOL_BULLET "   BEST 0", F16B, ui_accent());
    lv_obj_align(g2_score_lbl, LV_ALIGN_TOP_MID, 0, 56);

    /* 244x244 grid: 4 x 58px cells + 3 x 4px gaps -> corners well inside bezel */
    lv_obj_t *board = ui_box(scr, 244, 244);
    lv_obj_align(board, LV_ALIGN_CENTER, 0, -4);
    lv_obj_add_flag(board, LV_OBJ_FLAG_EVENT_BUBBLE);
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            lv_obj_t *cell = ui_box(board, 58, 58);
            lv_obj_set_pos(cell, c * 62, r * 62);
            lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
            lv_obj_add_flag(cell, LV_OBJ_FLAG_EVENT_BUBBLE);
            g2_cells[r][c] = cell;
            g2_lbls[r][c] = ui_label(cell, "", F20, C_TEXT);
            lv_obj_center(g2_lbls[r][c]);
        }
    }

    lv_obj_t *nb = ui_flat_btn(scr, "New", false, g2_reset_cb, NULL);
    lv_obj_align(nb, LV_ALIGN_BOTTOM_MID, 0, -48);

    bool empty = true;
    for (int r = 0; r < 4 && empty; r++)
        for (int c = 0; c < 4 && empty; c++)
            if (g2_board[r][c]) empty = false;
    if (empty) g2_reset_cb(NULL);
    else g2_paint();
}

const app_t app_2048 = {
    .id = "2048", .name = "2048", .icon = &ic_grid_48, .color = 0xFA6800,
    .create = g2_create, .own_gestures = true,
};

/* ============================================================= METRO SNAKE */

#define SN_N 14
#define SN_CELL 17
#define SN_SIDE (SN_N * SN_CELL) /* 238 px */

static lv_obj_t *sn_scr, *sn_canvas, *sn_score_lbl, *sn_btn;
static int8_t sn_x[SN_N * SN_N], sn_y[SN_N * SN_N];
static int sn_len, sn_dx, sn_dy, sn_ndx, sn_ndy, sn_fx, sn_fy;
static uint32_t sn_score, sn_best;
static bool sn_alive, sn_dragging;
static lv_point_t sn_drag;

static void sn_place_food(void)
{
    for (int tries = 0; tries < 200; tries++) {
        int fx = (int)(g2_rand() % SN_N), fy = (int)(g2_rand() % SN_N);
        bool hit = false;
        for (int i = 0; i < sn_len; i++) if (sn_x[i] == fx && sn_y[i] == fy) hit = true;
        if (!hit) { sn_fx = fx, sn_fy = fy; return; }
    }
}

static void sn_paint_hdr(void)
{
    if (!sn_score_lbl) return;
    char buf[40];
    snprintf(buf, sizeof(buf), "%u   " LV_SYMBOL_BULLET "   BEST %u", (unsigned)sn_score, (unsigned)sn_best);
    lv_label_set_text(sn_score_lbl, buf);
    if (sn_btn) lv_label_set_text(lv_obj_get_child(sn_btn, 0), sn_alive ? "Restart" : "Play again");
}

static void sn_start(void)
{
    sn_len = 4;
    for (int i = 0; i < sn_len; i++) sn_x[i] = (int8_t)(7 - i), sn_y[i] = 7;
    sn_dx = sn_ndx = 1;
    sn_dy = sn_ndy = 0;
    sn_score = 0;
    sn_alive = true;
    g2_rng_s ^= svc_millis() + 0x517CC1B7u;
    sn_place_food();
    sn_paint_hdr();
    if (sn_canvas) lv_obj_invalidate(sn_canvas);
}

static void sn_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    sn_start();
}

static void sn_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target_obj(e), &a);

    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = C_SURF;
    d.bg_opa = LV_OPA_COVER;
    d.border_width = 2;
    d.border_color = C_LINE;
    lv_draw_rect(layer, &d, &a);

    /* Food */
    d.border_width = 0;
    d.bg_color = C_BAD;
    lv_area_t fa = {a.x1 + sn_fx * SN_CELL + 2, a.y1 + sn_fy * SN_CELL + 2,
                    a.x1 + (sn_fx + 1) * SN_CELL - 3, a.y1 + (sn_fy + 1) * SN_CELL - 3};
    lv_draw_rect(layer, &d, &fa);

    /* Snake segments */
    lv_color_t acc = ui_accent();
    for (int i = sn_len - 1; i >= 0; i--) {
        d.bg_color = i == 0 ? (sn_alive ? C_TEXT : C_BAD) : acc;
        lv_area_t sa = {a.x1 + sn_x[i] * SN_CELL + 1, a.y1 + sn_y[i] * SN_CELL + 1,
                        a.x1 + (sn_x[i] + 1) * SN_CELL - 2, a.y1 + (sn_y[i] + 1) * SN_CELL - 2};
        lv_draw_rect(layer, &d, &sa);
    }
}

static void sn_tick(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!sn_scr || !sn_alive) return;
    sn_dx = sn_ndx, sn_dy = sn_ndy;
    int nx = sn_x[0] + sn_dx, ny = sn_y[0] + sn_dy;
    if (nx < 0 || nx >= SN_N || ny < 0 || ny >= SN_N) {
        sn_alive = false;
        svc_sound(SND_ERROR);
        sn_paint_hdr();
        lv_obj_invalidate(sn_canvas);
        return;
    }
    for (int i = 0; i < sn_len - 1; i++) {
        if (sn_x[i] == nx && sn_y[i] == ny) {
            sn_alive = false;
            svc_sound(SND_ERROR);
            sn_paint_hdr();
            lv_obj_invalidate(sn_canvas);
            return;
        }
    }
    bool ate = (nx == sn_fx && ny == sn_fy);
    int new_len = ate && sn_len < SN_N * SN_N ? sn_len + 1 : sn_len;
    for (int i = new_len - 1; i > 0; i--) sn_x[i] = sn_x[i - 1], sn_y[i] = sn_y[i - 1];
    sn_x[0] = (int8_t)nx, sn_y[0] = (int8_t)ny;
    sn_len = new_len;
    if (ate) {
        sn_score++;
        if (sn_score > sn_best) {
            sn_best = sn_score;
            svc_kv_save("bestsnake", &sn_best, sizeof(sn_best));
        }
        svc_sound(SND_TAP);
        sn_place_food();
        sn_paint_hdr();
    }
    lv_obj_invalidate(sn_canvas);
}

static void sn_touch(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        sn_drag = p;
        sn_dragging = true;
    } else if (c == LV_EVENT_RELEASED && sn_dragging) {
        sn_dragging = false;
        int dx = p.x - sn_drag.x, dy = p.y - sn_drag.y;
        if (abs(dx) < 22 && abs(dy) < 22) return;
        if (abs(dx) > abs(dy)) {
            int ndx = dx < 0 ? -1 : 1;
            if (ndx != -sn_dx) sn_ndx = ndx, sn_ndy = 0;
        } else {
            int ndy = dy < 0 ? -1 : 1;
            if (ndy != -sn_dy) sn_ndx = 0, sn_ndy = ndy;
        }
    }
}

static void sn_closed(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != sn_scr) return;
    sn_alive = false;
    sn_scr = sn_canvas = sn_score_lbl = sn_btn = NULL;
}

static void sn_create(lv_obj_t *scr)
{
    sn_scr = scr;
    svc_kv_load("bestsnake", &sn_best, sizeof(sn_best));
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, sn_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, sn_touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(scr, sn_closed, LV_EVENT_DELETE, NULL);

    sn_score_lbl = ui_label(scr, "0   " LV_SYMBOL_BULLET "   BEST 0", F16B, ui_accent());
    lv_obj_align(sn_score_lbl, LV_ALIGN_TOP_MID, 0, 56);

    sn_canvas = ui_box(scr, SN_SIDE, SN_SIDE);
    lv_obj_align(sn_canvas, LV_ALIGN_CENTER, 0, -4);
    lv_obj_add_flag(sn_canvas, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(sn_canvas, sn_draw, LV_EVENT_DRAW_MAIN, NULL);

    sn_btn = ui_flat_btn(scr, "Restart", false, sn_start_cb, NULL);
    lv_obj_align(sn_btn, LV_ALIGN_BOTTOM_MID, 0, -48);

    sn_start();
    ui_timer(scr, sn_tick, 220, NULL);
}

const app_t app_snake = {
    .id = "snake", .name = "Snake", .icon = &ic_ball_48, .color = 0xA4C400,
    .create = sn_create, .keep_awake = true, .own_gestures = true,
};
