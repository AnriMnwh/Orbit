/* Metro Agenda: left-aligned chromeless calendar list with sharp 4px accent bars. */
#include <stdio.h>
#include <string.h>

#include "../ui/ui.h"

#define AGENDA_SHOWN 20

static struct tm local_of(time_t utc, bool all_day)
{
    time_t t = utc + (all_day ? 0 : (time_t)CFG.tz_minutes * 60);
    struct tm out = {0};
    gmtime_r(&t, &out);
    return out;
}

static long day_of(time_t utc, bool all_day)
{
    long long s = (long long)utc + (all_day ? 0LL : (long long)CFG.tz_minutes * 60LL);
    return (long)(s >= 0 ? s / 86400LL : (s - 86399LL) / 86400LL);
}

static bool is_over(const agenda_item_t *it, time_t now)
{
    if (it->all_day) return day_of(now, false) >= day_of(it->end > it->start ? it->end : it->start + 86400, true);
    return (it->end > it->start ? it->end : it->start + 900) <= now;
}

static bool is_now(const agenda_item_t *it, time_t now)
{
    if (it->all_day) return day_of(it->start, true) <= day_of(now, false) && !is_over(it, now);
    return it->start <= now && !is_over(it, now);
}

static void day_text(char *buf, size_t len, const agenda_item_t *it)
{
    static const char *const days[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    long today = day_of(svc_time(), false), day = day_of(it->start, it->all_day);
    struct tm t = local_of(it->start, it->all_day);
    if (day <= today) snprintf(buf, len, "Today");
    else if (day == today + 1) snprintf(buf, len, "Tomorrow");
    else snprintf(buf, len, "%s %d %s", days[t.tm_wday % 7], t.tm_mday, months[t.tm_mon % 12]);
}

static void clock_text(char *buf, size_t len, time_t utc)
{
    struct tm t = local_of(utc, false);
    char clock[12];
    fmt_clock(clock, sizeof(clock), &t, false);
    const char *half = fmt_ampm(&t);
    snprintf(buf, len, "%s%s%s", clock, half[0] ? " " : "", half);
}

static void time_text(char *buf, size_t len, const agenda_item_t *it, time_t now)
{
    char from[16], to[16];
    clock_text(from, sizeof(from), it->start);
    clock_text(to, sizeof(to), it->end);
    if (it->all_day) snprintf(buf, len, "ALL DAY");
    else if (it->end <= it->start) snprintf(buf, len, "%s", from);
    else if (is_now(it, now)) snprintf(buf, len, "NOW  " LV_SYMBOL_BULLET "  until %s", to);
    else snprintf(buf, len, "%s - %s", from, to);
}

static int signature(void)
{
    time_t now = svc_time();
    int sig = 0;
    for (int i = 0; i < S.agenda_count; i++) {
        if (!is_over(&S.agenda[i], now)) sig += 16;
        if (is_now(&S.agenda[i], now)) sig += 1;
    }
    return sig;
}

static lv_obj_t *ag_list;
static int ag_sig;

/* Sharp 0px Metro agenda block with 4px left accent bar. */
void agenda_card(lv_obj_t *list, const agenda_item_t *it, time_t now, uint32_t color)
{
    LV_UNUSED(color);
    char buf[48];
    lv_color_t acc = is_now(it, now) ? C_GOOD : ui_accent();
    lv_obj_t *card = ui_box(list, 308, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card, C_SURF, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(card, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(card, 4, 0);
    lv_obj_set_style_border_color(card, acc, 0);
    lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_ver(card, 12, 0);
    lv_obj_set_style_pad_left(card, 14, 0);
    lv_obj_set_style_pad_right(card, 12, 0);
    lv_obj_set_style_pad_row(card, 2, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

    time_text(buf, sizeof(buf), it, now);
    ui_label(card, buf, F14, acc);

    lv_obj_t *title = ui_label(card, it->title[0] ? it->title : "Busy", F24, C_TEXT);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(title, 276);
    lv_obj_set_style_max_height(title, 2 * lv_font_get_line_height(F24), 0);

    if (it->place[0]) {
        lv_obj_t *place = ui_label_fit(card, it->place, F16, C_DIM, 276);
        LV_UNUSED(place);
    }
}

static void agenda_more(lv_event_t *e)
{
    LV_UNUSED(e);
    shell_open(app_find("calendar"));
}

static void agenda_build(void)
{
    time_t now = svc_time();
    char last_day[24] = "", buf[48];
    int shown = 0, more = 0;
    lv_obj_clean(ag_list);
    ag_sig = signature();

    ui_page_header(ag_list, "CALENDAR", "agenda");

    for (int i = 0; i < S.agenda_count; i++) {
        const agenda_item_t *it = &S.agenda[i];
        if (is_over(it, now)) continue;
        if (shown >= AGENDA_SHOWN) {
            more++;
            continue;
        }
        shown++;

        day_text(buf, sizeof(buf), it);
        if (strcmp(buf, last_day) != 0) {
            snprintf(last_day, sizeof(last_day), "%.23s", buf);
            for (char *p = buf; *p; p++) *p = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
            lv_obj_t *head = ui_label(ag_list, buf, F14, C_DIM);
            lv_obj_set_style_text_letter_space(head, 2, 0);
            lv_obj_set_style_margin_top(head, shown > 1 ? 10 : 0, 0);
        }
        agenda_card(ag_list, it, now, 0);
    }
    if (more) {
        snprintf(buf, sizeof(buf), "%d more in Calendar", more);
        lv_obj_t *b = ui_flat_btn(ag_list, buf, false, agenda_more, NULL);
        lv_obj_set_width(b, 308);
        lv_obj_set_style_margin_top(b, 10, 0);
    }

    if (!shown) {
        lv_obj_t *msg = ui_label(ag_list, S.agenda_known ? "Nothing coming up" : "No calendar yet", F24, C_TEXT);
        lv_obj_set_style_margin_top(msg, 12, 0);
        lv_obj_t *why = ui_label(ag_list, S.agenda_known ? "Your schedule is clear." : "Sync your calendar via the Orbit Android app.",
                                 F16, C_DIM);
        lv_obj_set_width(why, 308);
    }
    ui_list_refresh(ag_list);
}

static void agenda_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_AGENDA || e == EVT_SETTINGS || (e == EVT_MINUTE && signature() != ag_sig)) agenda_build();
}

static void agenda_create(lv_obj_t *scr)
{
    ag_list = ui_list(scr);
    bus_watch(scr, agenda_event, NULL);
    agenda_build();
}

const app_t app_agenda = {
    .id = "agenda", .name = "Agenda", .icon = &ic_calendar_48, .color = 0x1BA1E2, .create = agenda_create,
};

void agenda_tile_create(lv_obj_t *tile)
{
    start_screen_create(tile);
}
