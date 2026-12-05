/* Metro first-boot setup wizard: Zune / WP10 left-aligned lowercase headers,
 * sharp 0px buttons, 2x4 Metro accent swatch grid, Dark/Light toggle, and
 * updated WP8/10 gesture tips. */
#include <stdio.h>
#include <string.h>

#include "settings_priv.h"

#define WIZARD_STEPS 6
static int wizard = -1;
static lv_obj_t *root;
static bool wz_android = true;

void wizard_reset(void)
{
    wizard = -1;
}

bool wizard_back(void)
{
    if (wizard <= 0) return false;
    wizard_go(wizard - 1);
    return true;
}

static void wizard_next(lv_event_t *e)
{
    LV_UNUSED(e);
    wizard_go(wizard + 1);
}

static void wz_frame(const char *kicker, const char *title, const char *text)
{
    lv_color_t acc = ui_accent();
    lv_obj_t *k = ui_label(root, kicker, F14, acc);
    lv_obj_set_style_text_letter_space(k, 2, 0);
    lv_obj_align(k, LV_ALIGN_TOP_LEFT, 80, 78);

    lv_obj_t *t = ui_label_fit(root, title, F36, C_TEXT, 306);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 80, 98);

    if (text) {
        lv_obj_t *b = ui_label(root, text, F16, C_DIM);
        lv_obj_set_width(b, 306);
        lv_obj_align(b, LV_ALIGN_TOP_LEFT, 80, 148);
    }

    /* Sharp square step bar along the bottom */
    lv_obj_t *bars = ui_box(root, WIZARD_STEPS * 22, 4);
    lv_obj_remove_flag(bars, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(bars, LV_ALIGN_BOTTOM_MID, 0, -24);
    for (int i = 0; i < WIZARD_STEPS; i++) {
        lv_obj_t *d = ui_box(bars, 16, 4);
        lv_obj_set_style_bg_color(d, i <= wizard ? acc : C_SURF2, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_pos(d, i * 22, 0);
    }
}

static lv_obj_t *wz_button(const char *text, bool primary, int y, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = ui_flat_btn(root, text, primary, cb, arg);
    lv_obj_set_size(b, 260, 48);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, y);
    return b;
}

static void wz_welcome(void)
{
    wz_frame("ORBIT SETUP", "hi there", "Let's set up your watch. It only takes a minute.");
    wz_button("Start", true, -66, wizard_next, NULL);
}

static void wz_wifi(void)
{
    char buf[96];
    if (S.wifi.connected) {
        snprintf(buf, sizeof(buf), "Connected to %s. Your clock will sync automatically.", S.wifi.ssid);
        wz_frame("WI-FI", "you're online", buf);
        wz_button("Next", true, -66, wizard_next, NULL);
        return;
    }
    if (S.wifi.joining) {
        snprintf(buf, sizeof(buf), "Joining %s...", st_pick_ssid());
        wz_frame("WI-FI", "one moment", buf);
        lv_obj_t *ld = ui_metro_loader(root);
        lv_obj_align(ld, LV_ALIGN_CENTER, 0, 20);
        return;
    }
    wz_frame("WI-FI", "connect",
             S.wifi.failed ? "That didn't work. Check the password and try again."
                           : "Used for time sync, photos, offline maps and assistant.");
    wz_button("Choose network", true, -124, st_choose_network, NULL);
    wz_button("Set up from phone", false, -68, st_open_page, (void *)st_phone_page);
    lv_obj_t *skip = ui_label(root, "skip", F16, C_DIM);
    lv_obj_add_flag(skip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(skip, 14);
    lv_obj_add_event_cb(skip, wizard_next, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_align(skip, LV_ALIGN_BOTTOM_MID, 0, -40);
}

static void wz_time(void)
{
    st_free_title("TIME ZONE", 44);
    st_zone_controls(76);
    st_free_text(svc_time_valid() ? "Step until the time matches your phone."
                                  : "Time sets automatically once connected.",
                 F16, C_DIM, 258);
    lv_obj_t *h = ui_flat_btn(root, CFG.clock_24h ? "24-hour" : "12-hour", false, st_toggle, &CFG.clock_24h);
    lv_obj_set_size(h, 134, 46);
    lv_obj_align(h, LV_ALIGN_BOTTOM_MID, -72, -62);
    lv_obj_t *n = ui_flat_btn(root, "Next", true, wizard_next, NULL);
    lv_obj_set_size(n, 134, 46);
    lv_obj_align(n, LV_ALIGN_BOTTOM_MID, 72, -62);
}

static void wz_phone_kind(lv_event_t *e)
{
    wz_android = lv_event_get_user_data(e) != NULL;
    st_refresh();
}

static void wz_phone(void)
{
    if (S.link.status == LINK_CONNECTED && !S.link.keys_mode) {
        wz_frame("PHONE", "connected", S.link.name[0] ? S.link.name : "Alerts, music and calendar are ready.");
        wz_button("Next", true, -66, wizard_next, NULL);
        return;
    }
    wz_frame("PHONE", "pair phone",
             wz_android ? "Open the Orbit companion app on Android and tap Pair watch."
                        : "Open Settings > Bluetooth on iPhone and tap Orbit.");
    lv_obj_t *a = ui_flat_btn(root, "Android", wz_android, wz_phone_kind, (void *)1);
    lv_obj_set_size(a, 134, 44);
    lv_obj_align(a, LV_ALIGN_BOTTOM_MID, -72, -124);
    lv_obj_t *b = ui_flat_btn(root, "iPhone", !wz_android, wz_phone_kind, NULL);
    lv_obj_set_size(b, 134, 44);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 72, -124);
    wz_button("Later", false, -66, wizard_next, NULL);
}

static void wz_accent(lv_event_t *e)
{
    CFG.accent = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    settings_changed();
}

static void wz_theme(lv_event_t *e)
{
    LV_UNUSED(e);
    CFG.theme_light = !CFG.theme_light;
    settings_changed();
}

static void wz_style(void)
{
    wz_frame("PERSONALIZE", "make it yours", "Pick your Metro accent and theme.");

    /* Crisp 2x4 sharp 0px swatch grid (fits comfortably inside circular safe zone). */
    lv_obj_t *grid = ui_box(root, 204, 100);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 8, 0);
    lv_obj_set_style_pad_column(grid, 8, 0);
    lv_obj_align(grid, LV_ALIGN_TOP_MID, 0, 184);
    for (int i = 0; i < ACCENT_COUNT; i++) {
        lv_obj_t *s = ui_tile(grid, 44, 44, ui_accent_at(i), wz_accent, (void *)(uintptr_t)i);
        if (i == CFG.accent) {
            lv_obj_center(ui_icon(s, &ic_check_28, ui_on_color(ui_accent_at(i))));
        }
    }

    lv_obj_t *th = ui_flat_btn(root, CFG.theme_light ? "Theme: Light" : "Theme: Dark", false, wz_theme, NULL);
    lv_obj_set_size(th, 220, 44);
    lv_obj_align(th, LV_ALIGN_BOTTOM_MID, 0, -120);
    wz_button("Next", true, -62, wizard_next, NULL);
}

static void wizard_finish(lv_event_t *e)
{
    LV_UNUSED(e);
    wizard = -1;
    CFG.setup_done = 1;
    settings_changed();
    shell_home();
}

static void wz_tips(void)
{
    wz_frame("READY", "all set",
             "Swipe down for Action Center\n"
             "Swipe up or press Side for Start\n"
             "Swipe left on Start for All Apps\n"
             "Hold Side button for Assistant");
    wz_button("Done", true, -62, wizard_finish, NULL);
}

void wizard_go(int step)
{
    static const page_fn steps[WIZARD_STEPS] = {wz_welcome, wz_wifi, wz_time, wz_phone, wz_style, wz_tips};
    if (step >= WIZARD_STEPS) step = WIZARD_STEPS - 1;
    wizard = step;
    root = st_root();
    st_run_page(steps[step]);
}

#ifdef ORBIT_SIM
void wizard_sim_step(int step)
{
    wizard_go(step);
}
#endif
