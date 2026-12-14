/* Zune x Windows Phone 8/10 Mobile UI primitives, live Dark/Light theme tokens,
 * Selawik typography scale, and shell contract. */
#pragma once

#include "../assets/gen/fonts.h"
#include "../assets/gen/icons.h"
#include "../core/orbit.h"
#include "../core/svc.h"

/* Runtime Dark / Light Metro palette tokens.
 * Dark  (default): pure #000000 AMOLED canvas, #FFFFFF text, sharp dark neutral blocks.
 * Light (toggle):  pure #FFFFFF Metro canvas,  #000000 text, crisp light neutral blocks. */
lv_color_t ui_bg(void);
lv_color_t ui_surf(void);
lv_color_t ui_surf2(void);
lv_color_t ui_line(void);
lv_color_t ui_text(void);
lv_color_t ui_dim(void);
lv_color_t ui_faint(void);
lv_color_t ui_on_accent(void);
lv_color_t ui_on_color(lv_color_t bg);

#define C_BG (ui_bg())
#define C_SURF (ui_surf())
#define C_SURF2 (ui_surf2())
#define C_LINE (ui_line())
#define C_TEXT (ui_text())
#define C_DIM (ui_dim())
#define C_FAINT (ui_faint())
#define C_GOOD lv_color_hex(0x00A300)
#define C_WARN lv_color_hex(0xF0A30A)
#define C_BAD lv_color_hex(0xE51400)

/* 8 classic Zune / Windows Phone Metro accent swatches. */
lv_color_t ui_accent(void);
lv_color_t ui_accent_at(int index);
const char *ui_accent_name(int index);

/* Selawik Metro type scale:
 *   F14  Semibold 14  tiny tracked UPPERCASE kickers & tile labels
 *   F16  Regular  16  metadata, timestamps, secondary hints
 *   F16B Semibold 16  section kickers, strong badges
 *   F20  Regular  20  body copy, settings sublabels, flat buttons
 *   F24  Regular  24  list items, alert headings, tile titles
 *   F28  Semilight 28 app list titles, secondary page headers
 *   F36  Light    36  lowercase Zune / WP8 page & pivot headers
 *   F48  Light    48  monumental bleeding lowercase headers */
#define F14 (&font_selawik_sb_14)
#define F16 (&font_selawik_16)
#define F16B (&font_selawik_sb_16)
#define F20 (&font_selawik_20)
#define F24 (&font_selawik_24)
#define F28 (&font_selawik_l_28)
#define F36 (&font_selawik_l_36)
#define F48 (&font_selawik_l_48)

/* Blends `c` towards the current canvas background (0 = canvas, 100 = full `c`). */
lv_color_t ui_tint(lv_color_t c, int percent);

lv_obj_t *ui_screen(void);
/* A bare, non-scrolling, transparent container. */
lv_obj_t *ui_box(lv_obj_t *parent, int w, int h);
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color);
/* Single line, truncated with dots to `width`. */
lv_obj_t *ui_label_fit(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color, int width);
/* lv_label_set_text() that skips redraw/reallocation when text is unchanged. */
void ui_label_set(lv_obj_t *label, const char *text);
lv_obj_t *ui_icon(lv_obj_t *parent, const lv_image_dsc_t *src, lv_color_t color);
void ui_icon_set(lv_obj_t *icon, const lv_image_dsc_t *src, lv_color_t color);
/* Small tracked UPPERCASE kicker at the top of a free-layout app screen. */
lv_obj_t *ui_title(lv_obj_t *parent, const char *text);

/* Left-aligned Zune / WP8 page header added to a list or container:
 * tiny tracked UPPERCASE `kicker` (optional) + giant lowercase Selawik Light `title`. */
lv_obj_t *ui_page_header(lv_obj_t *parent, const char *kicker, const char *title);

/* WP7/8 2px ringed circular App Bar icon button (transparent center, crisp 2px ring). */
lv_obj_t *ui_ring_btn(lv_obj_t *parent, int size, const lv_image_dsc_t *icon, lv_color_t color,
                      lv_event_cb_t cb, void *user);

/* Compact icon action button: rendered as a crisp WP8 ringed button (or filled accent
 * ring when `bg` is a strong semantic/accent color). `ui_btn_icon()` fetches its icon. */
lv_obj_t *ui_round_btn(lv_obj_t *parent, int size, lv_color_t bg, const lv_image_dsc_t *icon, lv_color_t fg,
                       lv_event_cb_t cb, void *user);
lv_obj_t *ui_btn_icon(lv_obj_t *btn);

/* Sharp 0px Metro rectangular button (solid fill or crisp 2px border). */
lv_obj_t *ui_pill_btn(lv_obj_t *parent, const char *text, lv_color_t bg, lv_color_t fg, lv_event_cb_t cb, void *user);
lv_obj_t *ui_flat_btn(lv_obj_t *parent, const char *text, bool primary, lv_event_cb_t cb, void *user);

/* Sharp 0px Metro Live Tile container with press-punch feedback. */
lv_obj_t *ui_tile(lv_obj_t *parent, int w, int h, lv_color_t bg, lv_event_cb_t cb, void *user);

/* Authentic Windows Phone 8/10 rectangular toggle switch (visual widget). */
lv_obj_t *ui_toggle(lv_obj_t *parent, bool on);
void ui_toggle_set(lv_obj_t *sw, bool on);

/* Razor-sharp 0px horizontal Metro progress/stat bar. */
lv_obj_t *ui_bar(lv_obj_t *parent, int w, int h, lv_color_t track, lv_color_t fill);
void ui_bar_set(lv_obj_t *bar, int percent);

/* Iconic WP7/8/10 5-dot horizontal animated loading bar (parks while display rests). */
lv_obj_t *ui_metro_loader(lv_obj_t *parent);

/* Display-only arc (kept for bezel charging ring & radial gauges where physically round). */
lv_obj_t *ui_arc(lv_obj_t *parent, int diameter, int width, lv_color_t track, lv_color_t color, int start, int sweep);
void ui_arc_set(lv_obj_t *arc, int percent);

/* Timer that dies with `owner`, so screens need no teardown code. */
lv_timer_t *ui_timer(lv_obj_t *owner, lv_timer_cb_t cb, uint32_t period_ms, void *user);
/* Same, parked while display rests and woken immediately on return. */
lv_timer_t *ui_timer_visual(lv_obj_t *owner, lv_timer_cb_t cb, uint32_t period_ms, void *user);
void ui_timers_rest(bool resting);

/* Minimal top-edge clock in F14 Semibold (parks while display rests). */
lv_obj_t *ui_time_text(lv_obj_t *screen);

/* Full-screen scrolling column in the 340px circular safe zone with left-aligned
 * Metro layout and a slim straight vertical scroll indicator. */
lv_obj_t *ui_list(lv_obj_t *parent);
void ui_list_refresh(lv_obj_t *list);

/* ------------------------------------------------------------------- shell */

typedef struct app {
    const char *id;
    const char *name;
    const lv_image_dsc_t *icon;
    uint32_t color;
    void (*create)(lv_obj_t *screen);
    void (*leave)(void);    /* optional: runs synchronously when leaving/replacing the app */
    bool (*back)(void);     /* optional: return true if the app handled Back itself */
    bool (*side_btn)(void); /* optional: return true if the app handled Side button short press */
    bool keep_awake;        /* display must not rest while this app is open */
    bool own_gestures;   /* app uses swipes itself, so swipe-right does not go back */
    bool no_clock;       /* app uses the top edge itself, so no top clock there */
} app_t;

extern const app_t *const APPS[];
extern const int APP_COUNT;
const app_t *app_find(const char *id);

enum { BTN_POWER, BTN_SIDE };
enum { PRESS_SHORT, PRESS_LONG, PRESS_DOUBLE };

/* Home tileview coordinates for WP8/10 Mobile navigation:
 *   (0, 0) Action Center (swipe down from Watch Face)
 *   (0, 1) Watch Face / Lock Screen (home center)
 *   (1, 1) All Apps (alphabetical [a][b][c] list — swipe left from Watch Face)
 *   (0, 2) Start Screen (Live Tile mosaic — swipe up or press Side button) */
#define HOME_ACTION_COL 0
#define HOME_ACTION_ROW 0
#define HOME_FACE_COL 0
#define HOME_FACE_ROW 1
#define HOME_START_COL 0
#define HOME_START_ROW 2
#define HOME_APPS_COL 1
#define HOME_APPS_ROW 1

void shell_init(void);
void shell_open(const app_t *app);
void shell_back(void);
void shell_home(void);
const app_t *shell_current(void);
const app_t *shell_recent(int n);
void shell_toast(const char *text);
void shell_wake(void);
void shell_raised(void);
void shell_wrist_flick(void);
void shell_rest(void);
int shell_brightness(void);
void shell_button(int button, int press);
void shell_show_tile(int col, int row);
extern const char *const FACE_NAMES[FACE_COUNT];
void shell_rebuild_tiles(void);
void home_sync(void);
bool home_close_veils(void);
void shell_notification(const notif_t *n);
void settings_open_page(const char *page);

typedef struct {
    const app_t *app;
    const lv_image_dsc_t *icon;
    char text[28];
} ongoing_t;
bool shell_ongoing(ongoing_t *out);
bool timer_ongoing(char *text, size_t len, bool *stopwatch);

void tile_create(lv_obj_t *tile, int kind);
extern const app_t app_faces, app_welcome;
void shell_confirm(const char *question, const char *yes, lv_event_cb_t on_yes);
void shell_alert(const char *title, const char *text);
void shell_pairing(uint32_t number, bool confirm);
void shell_pairing_done(void);

void agent_listen_on_open(void);
void timer_start(int seconds);
const char *pet_command(const char *action);
void pet_summary(int *health_pct, int *mood_out);

/* Home panes (built inside shell.c's WP8/10 tileview). */
void watchface_create(lv_obj_t *tile);
void action_center_create(lv_obj_t *tile);
void start_screen_create(lv_obj_t *tile);
void launcher_create(lv_obj_t *tile);
/* Legacy aliases kept for compatibility with any caller/sim code. */
void quick_create(lv_obj_t *tile);
void notifs_create(lv_obj_t *tile);
void weather_tile_create(lv_obj_t *tile);
void agenda_tile_create(lv_obj_t *tile);

void alarm_get(char *text, size_t len, bool *on);
void alarm_set_on(bool on);
void duties_init(void);
void agenda_card(lv_obj_t *list, const agenda_item_t *it, time_t now, uint32_t color);
extern const app_t app_launcher;
lv_obj_t *aod_create(void);
void aod_tick(lv_obj_t *aod);
