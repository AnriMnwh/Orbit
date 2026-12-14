/* The Orbit phone app's optional extras ("More the app can already do" in
 * companion/PROTOCOL.md). Each is offered by name in the watch's hello:
 *
 *   place    roughly where the phone is, for Sun Times
 *   agenda   the upcoming calendar entries, a month ahead
 *   busy     which days of a month have something on, for Calendar
 *   day      one day's entries, asked for when it is opened in Calendar
 *   photos   pictures for the library, over the bulk channel
 *   cfg      the watch's settings, read and changed from the phone
 *   act      today's step count, for the phone to keep a history
 *   replies  the quick replies offered under a notification
 *   phone    the phone's own battery
 *
 * Lines arrive on Bluetooth's task. Anything that touches `S`, `CFG` or the
 * saved settings is handed to the LVGL thread; a photo is written to flash by
 * a short-lived task of its own.
 *
 * Written against the protocol document; never run against the app.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "json_util.h"
#include "platform.h"

static const char *TAG = "link+";

/* Copies text without cutting a UTF-8 character in half. */
static void text_copy(char *out, size_t size, const char *in)
{
    size_t n = strlen(in);
    if (n >= size) {
        n = size - 1;
        while (n > 0 && ((uint8_t)in[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, in, n);
    out[n] = 0;
}

/* ------------------------------------------------------------------ place */

static void place_apply(void *arg)
{
    double *now = arg, old[2];
    /* Sent hourly and usually unchanged: only a move is worth a flash write. */
    if (!svc_kv_load("place", old, sizeof(old)) || old[0] != now[0] || old[1] != now[1]) {
        svc_kv_save("place", now, 2 * sizeof(double));
    }
    free(now);
}

static void place_message(cJSON *msg)
{
    double lat = json_num(msg, "lat", NAN), lon = json_num(msg, "lon", NAN);
    if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)) return;
    double *p = malloc(2 * sizeof(double));
    if (!p) return;
    p[0] = lat, p[1] = lon;
    if (!ui_post(place_apply, p)) free(p);
}

/* --------------------------------------------- agenda, busy days, one day */

static void item_read(cJSON *msg, agenda_item_t *it)
{
    it->start = (time_t)json_num(msg, "s", 0), it->end = (time_t)json_num(msg, "e", 0);
    it->all_day = cJSON_IsTrue(cJSON_GetObjectItem(msg, "allday"));
    text_copy(it->title, sizeof(it->title), json_str(msg, "title"));
    text_copy(it->place, sizeof(it->place), json_str(msg, "loc"));
}

typedef struct {
    int i, n;
    agenda_item_t item;
} agenda_msg_t;

static void agenda_apply(void *arg)
{
    agenda_msg_t *m = arg;
    if (S.agenda) {
        if (m->n <= 0) {
            S.agenda_count = 0; /* nothing coming up */
        } else {
            if (m->i == 0) S.agenda_count = 0; /* a new list starts */
            if (m->i == S.agenda_count && m->i < AGENDA_MAX) S.agenda[S.agenda_count++] = m->item;
        }
        S.agenda_known = true;
        /* A long list arrives a line at a time over a few seconds: the
         * screens are told once, when the last line is in. */
        if (m->n <= 0 || m->i >= m->n - 1 || S.agenda_count >= AGENDA_MAX) bus_emit(EVT_AGENDA, NULL);
    }
    free(m);
}

static void agenda_message(cJSON *msg)
{
    int i = (int)json_num(msg, "i", 0), n = (int)json_num(msg, "n", 0);
    /* The count is the phone's to state, but it has to make sense: 0 means an empty agenda, otherwise this
     * line must be one of n and n must fit what the watch holds. */
    if (n < 0 || n > AGENDA_MAX || (n > 0 && (i < 0 || i >= n))) {
        ESP_LOGW(TAG, "agenda line %d of %d ignored", i, n);
        return;
    }
    agenda_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->i = i, m->n = n;
    item_read(msg, &m->item);
    if (!ui_post(agenda_apply, m)) free(m);
}

typedef struct {
    int year, month;
    uint32_t days;
} busy_msg_t;

static void busy_apply(void *arg)
{
    busy_msg_t *m = arg;
    int at = BUSY_MONTHS - 1; /* the oldest goes, unless this month is already held */
    for (int i = 0; i < BUSY_MONTHS; i++) {
        if (S.busy[i].year == m->year && S.busy[i].month == m->month) at = i;
    }
    memmove(&S.busy[1], &S.busy[0], sizeof(S.busy[0]) * (size_t)at);
    S.busy[0].year = (uint16_t)m->year, S.busy[0].month = (uint8_t)m->month, S.busy[0].days = m->days;
    free(m);
    bus_emit(EVT_AGENDA, NULL);
}

static void busy_message(cJSON *msg)
{
    int year = 0, month = 0;
    cJSON *days = cJSON_GetObjectItem(msg, "days"), *v;
    if (!cJSON_IsArray(days) || sscanf(json_str(msg, "month"), "%d-%d", &year, &month) != 2) return;
    if (year < 2000 || year > 2199 || month < 1 || month > 12) return;
    busy_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->year = year, m->month = month;
    cJSON_ArrayForEach(v, days) {
        if (cJSON_IsNumber(v) && v->valueint >= 1 && v->valueint <= 31) m->days |= 1u << v->valueint;
    }
    if (!ui_post(busy_apply, m)) free(m);
}

typedef struct {
    int year, month, day, i, n;
    agenda_item_t item;
} day_msg_t;

static void day_apply(void *arg)
{
    day_msg_t *m = arg;
    /* Only the day that is open is wanted; an answer for one the user has
     * already left is dropped. */
    if (S.day.items && m->year == S.day.year && m->month == S.day.month && m->day == S.day.day) {
        if (m->n <= 0) {
            S.day.count = 0, S.day.known = true;
        } else {
            if (m->i == 0) S.day.count = 0, S.day.known = false;
            if (m->i == S.day.count && m->i < DAY_MAX) S.day.items[S.day.count++] = m->item;
            if (m->i >= m->n - 1 || S.day.count >= DAY_MAX) S.day.known = true;
        }
        if (S.day.known) bus_emit(EVT_AGENDA, NULL);
    }
    free(m);
}

static void day_message(cJSON *msg)
{
    int year = 0, month = 0, day = 0;
    if (sscanf(json_str(msg, "date"), "%d-%d-%d", &year, &month, &day) != 3) return;
    if (year < 2000 || year > 2199 || month < 1 || month > 12 || day < 1 || day > 31) return;
    int i = (int)json_num(msg, "i", 0), n = (int)json_num(msg, "n", 0);
    if (n < 0 || n > DAY_MAX || (n > 0 && (i < 0 || i >= n))) return;
    day_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->year = year, m->month = month, m->day = day, m->i = i, m->n = n;
    item_read(msg, &m->item);
    if (!ui_post(day_apply, m)) free(m);
}

/* Called by the Calendar app, on the LVGL thread. */
bool svc_calendar_month(int year, int month)
{
    if (!link_has(LINK_CAP_BUSY)) return false;
    char line[64];
    snprintf(line, sizeof(line), "{\"t\":\"busy\",\"month\":\"%04d-%02d\"}", year % 10000, month % 100);
    gb_send(line);
    return true;
}

bool svc_calendar_day(int year, int month, int day)
{
    if (!link_has(LINK_CAP_DAY)) return false;
    char line[64];
    snprintf(line, sizeof(line), "{\"t\":\"day\",\"date\":\"%04d-%02d-%02d\"}", year % 10000, month % 100, day % 100);
    gb_send(line);
    return true;
}

/* ---------------------------------------------------------------- replies */

typedef struct {
    int count;
    char list[REPLY_MAX][REPLY_LEN];
} replies_msg_t;

static void replies_apply(void *arg)
{
    replies_msg_t *m = arg;
    memcpy(S.replies, m->list, sizeof(S.replies));
    S.reply_count = m->count; /* none: back to the built-in ones */
    free(m);
}

static void replies_message(cJSON *msg)
{
    replies_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    cJSON *v;
    cJSON_ArrayForEach(v, cJSON_GetObjectItem(msg, "list")) {
        if (m->count >= REPLY_MAX) break;
        if (cJSON_IsString(v) && v->valuestring[0]) text_copy(m->list[m->count++], REPLY_LEN, v->valuestring);
    }
    if (!ui_post(replies_apply, m)) free(m);
}

/* ---------------------------------------------------------- phone battery */

typedef struct {
    int percent;
    bool charging;
} phone_msg_t;

static void phone_apply(void *arg)
{
    phone_msg_t *m = arg;
    S.phone.known = true, S.phone.percent = m->percent, S.phone.charging = m->charging;
    free(m);
    bus_emit(EVT_LINK, NULL);
}

static void phone_message(cJSON *msg)
{
    double bat = json_num(msg, "bat", NAN);
    if (!(bat >= 0 && bat <= 100)) return;
    phone_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->percent = (int)lround(bat), m->charging = cJSON_IsTrue(cJSON_GetObjectItem(msg, "chg"));
    if (!ui_post(phone_apply, m)) free(m);
}

/* ------------------------------------------------- settings and step count
 * Everything in this block runs on the LVGL thread. */

static bool watching, act_due;
static char cfg_sent[512]; /* the last settings line the phone was given */

static void cfg_send(void)
{
    if (!link_has(LINK_CAP_CFG)) return;
    char faces[32] = "[", styles[32] = "[", tiles_s[32] = "[";
    int fn = 0, tn = 0;
    for (int i = 0; i < FACE_COUNT; i++) {
        if (CFG.face_order[i] < FACE_COUNT) {
            char buf[8];
            snprintf(buf, sizeof(buf), "%s%d", fn++ ? "," : "", CFG.face_order[i]);
            strlcat(faces, buf, sizeof(faces));
        }
        char sbuf[8];
        snprintf(sbuf, sizeof(sbuf), "%s%d", i ? "," : "", CFG.face_style[i]);
        strlcat(styles, sbuf, sizeof(styles));
    }
    uint16_t tseen = 0;
    for (int i = 0; i < TILE_SLOTS; i++) {
        uint8_t t = CFG.tiles[i];
        if (t == TILE_NONE) break;
        if (t < TILE_KINDS && !(tseen & (1u << t))) {
            tseen |= (uint16_t)(1u << t);
            char tbuf[8];
            snprintf(tbuf, sizeof(tbuf), "%s%d", tn++ ? "," : "", t);
            strlcat(tiles_s, tbuf, sizeof(tiles_s));
        }
    }
    strlcat(faces, "]", sizeof(faces));
    strlcat(styles, "]", sizeof(styles));
    strlcat(tiles_s, "]", sizeof(tiles_s));

    char line[512];
    snprintf(line, sizeof(line),
             "{\"t\":\"cfg\",\"brightness\":%d,\"dnd\":%s,\"h24\":%s,\"raise\":%s,\"sound\":%s,\"aod\":%d,\"timeout\":%d,"
             "\"goal\":%d,\"face\":%d,\"accent\":%d,\"compL\":%d,\"compR\":%d,\"grid\":%s,\"light\":%s,\"flick\":%s,\"night\":%s,"
             "\"faces\":%s,\"styles\":%s,\"tiles\":%s}",
             CFG.brightness, CFG.dnd ? "true" : "false", CFG.clock_24h ? "true" : "false", CFG.raise_to_wake ? "true" : "false",
             CFG.sound ? "true" : "false", CFG.aod_mode, CFG.timeout_s, CFG.step_goal, CFG.face, CFG.accent, CFG.comp_left,
             CFG.comp_right, CFG.grid_launcher ? "true" : "false", CFG.theme_light ? "true" : "false",
             CFG.wrist_flick ? "true" : "false", CFG.nightstand ? "true" : "false", faces, styles, tiles_s);
    if (strcmp(line, cfg_sent) == 0) return; /* some other setting changed */
    strlcpy(cfg_sent, line, sizeof(cfg_sent));
    gb_send(line);
}

static void act_send(void)
{
    if (!link_has(LINK_CAP_ACT)) {
        act_due = false;
        return;
    }
    if (!svc_time_valid()) return; /* no date yet: stays due and is tried again each minute */
    struct tm now;
    svc_localtime(&now);
    char line[80];
    snprintf(line, sizeof(line), "{\"t\":\"act\",\"steps\":%u,\"day\":\"%04d-%02d-%02d\"}", (unsigned)S.steps, now.tm_year + 1900,
             now.tm_mon + 1, now.tm_mday);
    gb_send(line);
    act_due = false;
}

void more_ota_notify(void)
{
    if (!link_app() || !ble_encrypted() || !web_update_window_open()) return;
    const char *ip = S.wifi.setup_mode ? "192.168.4.1" : (S.wifi.connected ? S.wifi.ip : "");
    char line[96];
    snprintf(line, sizeof(line), "{\"t\":\"ota\",\"ip\":\"%s\",\"pin\":\"%s\",\"window\":300}", ip, web_pin_get());
    gb_send(line);
}

static void on_event(evt_t e, void *data, void *user)
{
    LV_UNUSED(data);
    LV_UNUSED(user);
    if (e == EVT_SETTINGS) {
        cfg_send();
    } else if (e == EVT_WIFI) {
        if (web_update_window_open()) more_ota_notify();
    } else if (e == EVT_MINUTE) {
        /* Steps go out on the hour, and once more just before the count
         * starts again at midnight so the phone has the day's total. */
        struct tm now;
        svc_localtime(&now);
        if (act_due || now.tm_min == 0 || (now.tm_hour == 23 && now.tm_min == 59)) act_send();
        /* The brightness slider in Settings saves without an event, so the
         * phone hears of that here. Nothing is sent when nothing changed. */
        cfg_send();
    }
}

static void hooks_send(void);
static void cfaces_send(void);
static void radio_send(void);

/* The app has just been answered: tell it where things stand. */
static void start(void *arg)
{
    LV_UNUSED(arg);
    if (!watching) {
        bus_watch(lv_layer_top(), on_event, NULL);
        watching = true;
    }
    cfg_sent[0] = 0;
    cfg_send();
    act_due = true;
    act_send();
    svc_notes_sync();
    hooks_send();
    cfaces_send();
    radio_send();
}

#define CFG_ARR_MAX 16
typedef struct {
    char key[12];
    int value;
    uint8_t arr[CFG_ARR_MAX];
    int arr_len;
} cfg_msg_t;

static int within(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void cfg_apply(void *arg)
{
    cfg_msg_t *m = arg;
    const char *k = m->key;
    int v = m->value;
    bool known = true;
    if (strcmp(k, "brightness") == 0) CFG.brightness = (uint8_t)within(v, 5, 100);
    else if (strcmp(k, "dnd") == 0) CFG.dnd = v != 0;
    else if (strcmp(k, "h24") == 0) CFG.clock_24h = v != 0;
    else if (strcmp(k, "raise") == 0) CFG.raise_to_wake = v != 0;
    else if (strcmp(k, "sound") == 0) CFG.sound = v != 0;
    else if (strcmp(k, "aod") == 0) CFG.aod_mode = (uint8_t)within(v, 0, AOD_COUNT - 1);
    else if (strcmp(k, "timeout") == 0) CFG.timeout_s = (uint8_t)within(v, 5, 120);
    else if (strcmp(k, "goal") == 0) CFG.step_goal = (uint16_t)within(v, 1000, 60000);
    else if (strcmp(k, "face") == 0) CFG.face = (uint8_t)within(v, 0, FACE_COUNT - 1);
    else if (strcmp(k, "accent") == 0) CFG.accent = (uint8_t)within(v, 0, ACCENT_COUNT - 1);
    else if (strcmp(k, "compL") == 0) CFG.comp_left = (uint8_t)within(v, 0, COMP_COUNT - 1);
    else if (strcmp(k, "compR") == 0) CFG.comp_right = (uint8_t)within(v, 0, COMP_COUNT - 1);
    else if (strcmp(k, "grid") == 0) CFG.grid_launcher = v != 0;
    else if (strcmp(k, "light") == 0) CFG.theme_light = v != 0;
    else if (strcmp(k, "flick") == 0) CFG.wrist_flick = v != 0;
    else if (strcmp(k, "night") == 0) CFG.nightstand = v != 0;
    else if (strcmp(k, "faces") == 0) {
        uint8_t seen = 0, packed[FACE_COUNT];
        int count = 0;
        for (int i = 0; i < m->arr_len && i < FACE_COUNT; i++) {
            uint8_t f = m->arr[i];
            if (f < FACE_COUNT && !(seen & (1u << f))) {
                seen |= (uint8_t)(1u << f);
                packed[count++] = f;
            }
        }
        if (count > 0) {
            for (int i = 0; i < FACE_COUNT; i++) CFG.face_order[i] = i < count ? packed[i] : 0xFF;
            bool vis = false;
            for (int i = 0; i < count; i++) {
                if (CFG.face_order[i] == CFG.face) vis = true;
            }
            if (!vis) CFG.face = CFG.face_order[0];
        } else {
            known = false;
        }
    } else if (strcmp(k, "styles") == 0) {
        for (int i = 0; i < m->arr_len && i < FACE_COUNT; i++) CFG.face_style[i] = (uint8_t)within(m->arr[i], 0, 2);
    } else if (strcmp(k, "tiles") == 0) {
        uint16_t seen = 0;
        uint8_t packed[TILE_SLOTS] = {0};
        int count = 0;
        for (int i = 0; i < m->arr_len && count < TILE_SLOTS; i++) {
            uint8_t t = m->arr[i];
            if (t > TILE_NONE && t < TILE_KINDS && !(seen & (1u << t))) {
                seen |= (uint16_t)(1u << t);
                packed[count++] = t;
            }
        }
        if (memcmp(CFG.tiles, packed, sizeof(CFG.tiles)) != 0) {
            memcpy(CFG.tiles, packed, sizeof(CFG.tiles));
        } else {
            known = false;
        }
    } else known = false;
    free(m);
    /* The phone already shows what it asked for, so it is always told what
     * the watch ended up with, even when that is no change at all. */
    cfg_sent[0] = 0;
    if (known) settings_changed(); /* saves, repaints, and comes back as EVT_SETTINGS */
    cfg_send();
}

/* On Bluetooth's task. */
static void cfg_message(cJSON *msg)
{
    cJSON *v;
    cJSON_ArrayForEach(v, cJSON_GetObjectItem(msg, "set")) {
        if (!v->string) continue;
        /* A key that cannot be stored is skipped, so one failure does not drop the keys after it. */
        if (cJSON_IsArray(v)) {
            cfg_msg_t *m = calloc(1, sizeof(*m));
            if (!m) {
                ESP_LOGW(TAG, "no memory for setting %.12s", v->string);
                continue;
            }
            strlcpy(m->key, v->string, sizeof(m->key));
            cJSON *item;
            cJSON_ArrayForEach(item, v) {
                if (m->arr_len < CFG_ARR_MAX && cJSON_IsNumber(item) && isfinite(item->valuedouble) &&
                    item->valuedouble >= 0.0 && item->valuedouble <= 255.0) {
                    m->arr[m->arr_len++] = (uint8_t)lround(item->valuedouble);
                }
            }
            if (!ui_post(cfg_apply, m)) free(m);
        } else if (cJSON_IsBool(v) || cJSON_IsNumber(v)) {
            cfg_msg_t *m = calloc(1, sizeof(*m));
            if (!m) {
                ESP_LOGW(TAG, "no memory for setting %.12s", v->string);
                continue;
            }
            strlcpy(m->key, v->string, sizeof(m->key));
            m->value = cJSON_IsBool(v) ? cJSON_IsTrue(v) : (int)lround(v->valuedouble);
            if (!ui_post(cfg_apply, m)) free(m);
        }
    }
}

void more_hello(void)
{
    ui_post(start, NULL);
}

static radio_station_t radio_stage[RADIO_MAX];
static int radio_stage_tot;
static uint16_t radio_stage_mask;

void more_gone(void)
{
    S.phone.known = false;
    cfg_sent[0] = 0;
    act_due = false;
    radio_stage_tot = 0;
    radio_stage_mask = 0;
    custom_faces_preview_end();
    bus_emit(EVT_LINK, NULL);
}

/* ----------------------------------------------------------------- photos */

typedef struct {
    uint8_t *jpg;
    size_t len;
    uint32_t crc;
    char key[16];
} photo_job_t;

static volatile bool storing;

/* Checks one received photo and writes it to the library, then tells the
 * phone the name it was given. Its own task, because writing flash is slow
 * and must not be done on Bluetooth's task or from a stack in external RAM. */
static void photo_task(void *arg)
{
    photo_job_t *job = arg;
    char name[24] = "", extra[64];
    const char *why = link_crc32(job->jpg, job->len) == job->crc ? photo_add(job->jpg, job->len, name) : "lost";
    if (why) {
        ESP_LOGW(TAG, "photo %s refused: %s", job->key, why);
        snprintf(extra, sizeof(extra), ",\"why\":\"%s\"", why);
    } else {
        snprintf(extra, sizeof(extra), ",\"name\":\"%s\"", name);
    }
    link_blob_reply("photo", job->key, why == NULL, extra, true);
    free(job->jpg);
    free(job);
    storing = false;
    vTaskDelete(NULL);
}

void more_photo(uint8_t *jpg, size_t len, uint32_t crc, const char *key)
{
    photo_job_t *job = calloc(1, sizeof(*job));
    if (job) {
        job->jpg = jpg, job->len = len, job->crc = crc;
        strlcpy(job->key, key, sizeof(job->key));
        storing = true;
        if (xTaskCreate(photo_task, "photo", 6144, job, 2, NULL) == pdPASS) return;
        storing = false;
    }
    free(job);
    free(jpg);
    link_blob_reply("photo", key, false, ",\"why\":\"memory\"", false);
}

bool more_photo_busy(void)
{
    return storing;
}

/* Removing a photo is a flash write, which must not stall Bluetooth's task,
 * so it gets a short task of its own like adding one does. */
static void photo_delete_task(void *arg)
{
    char *name = arg;
    if (!photo_remove(name)) ESP_LOGW(TAG, "no photo called %.24s to delete", name);
    free(name);
    vTaskDelete(NULL);
}

static void photos_message(cJSON *msg)
{
    if (strcmp(json_str(msg, "n"), "delete") != 0) return;
    char *name = strdup(json_str(msg, "name"));
    if (!name) return;
    if (xTaskCreate(photo_delete_task, "photo-rm", 4096, name, 2, NULL) != pdPASS) {
        ESP_LOGW(TAG, "no memory to delete photo %.24s", name);
        free(name);
    }
}

/* ---------------------------------------------------------------- ble ota
 * Receives firmware chunks over the encrypted BLE bulk channel (BULK_OTA = 17).
 * Control lines and bulk frames arrive on Bluetooth's task; flash writes run on
 * a dedicated internal-RAM-stack worker task so NimBLE never blocks on flash. */

#define BLE_OTA_CHUNK_MAX 16384
#define BLE_OTA_MIN_SIZE 100000

enum { OTA_ST_IDLE = 0, OTA_ST_WAIT_CHUNK, OTA_ST_RX_CHUNK, OTA_ST_BUSY };
enum { OTA_CMD_BEGIN = 1, OTA_CMD_WRITE, OTA_CMD_END, OTA_CMD_ABORT };

typedef struct {
    uint8_t cmd;
    uint32_t gen;
    size_t len;
    uint32_t crc;
} ota_cmd_t;

static QueueHandle_t ota_q;
static volatile uint8_t ota_state;
static volatile uint32_t ota_gen;
static uint8_t *ota_buf;
static size_t ota_total, ota_offset, ota_chunk_cap, ota_chunk_len, ota_got;
static uint32_t ota_total_crc, ota_chunk_crc, ota_running_crc;
static uint8_t ota_seq;

/* Owned exclusively by ota_task. */
static esp_ota_handle_t ota_handle;
static const esp_partition_t *ota_slot;
static bool ota_open;

static uint32_t crc32_step(uint32_t c, const uint8_t *p, size_t n)
{
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c;
}

static void ota_send(const char *fmt, ...)
{
    char line[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    gb_send_wait(line);
}

static void ota_cleanup_worker(void)
{
    if (ota_open) {
        esp_ota_abort(ota_handle);
        ota_handle = 0;
        ota_open = false;
    }
    ota_slot = NULL;
    web_ota_ui(false, 0, true, false);
}

static void ota_task(void *arg)
{
    LV_UNUSED(arg);
    ota_cmd_t c;
    for (;;) {
        if (xQueueReceive(ota_q, &c, portMAX_DELAY) != pdTRUE) continue;
        if (c.cmd == OTA_CMD_ABORT) {
            ota_cleanup_worker();
            continue;
        }
        if (c.gen != ota_gen) continue;

        if (c.cmd == OTA_CMD_BEGIN) {
            ota_cleanup_worker();
            ota_slot = esp_ota_get_next_update_partition(NULL);
            if (!ota_slot || c.len < BLE_OTA_MIN_SIZE || c.len > ota_slot->size) {
                ota_state = OTA_ST_IDLE;
                ota_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"size\"}");
                continue;
            }
            if (esp_ota_begin(ota_slot, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle) != ESP_OK) {
                ota_slot = NULL;
                ota_state = OTA_ST_IDLE;
                ota_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"begin\"}");
                continue;
            }
            ota_open = true;
            ota_offset = 0;
            ota_running_crc = 0xFFFFFFFFu;
            ota_state = OTA_ST_WAIT_CHUNK;
            web_ota_ui(true, 0, true, false);
            ota_send("{\"t\":\"ota\",\"n\":\"ready\",\"off\":0,\"chunk\":%u}", (unsigned)ota_chunk_cap);
        } else if (c.cmd == OTA_CMD_WRITE) {
            if (!ota_open || !ota_buf || c.len == 0 || c.len > ota_chunk_cap) {
                ota_cleanup_worker();
                ota_state = OTA_ST_IDLE;
                ota_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"state\"}");
                continue;
            }
            if (link_crc32(ota_buf, c.len) != c.crc) {
                ota_state = OTA_ST_WAIT_CHUNK;
                ota_send("{\"t\":\"ota\",\"n\":\"nak\",\"off\":%u,\"why\":\"crc\"}", (unsigned)ota_offset);
                continue;
            }
            if (esp_ota_write(ota_handle, ota_buf, c.len) != ESP_OK) {
                ota_cleanup_worker();
                ota_state = OTA_ST_IDLE;
                ota_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"write\"}");
                continue;
            }
            ota_running_crc = crc32_step(ota_running_crc, ota_buf, c.len);
            ota_offset += c.len;
            web_update_window_touch();
            uint8_t pct = ota_total ? (uint8_t)((ota_offset * 100u) / ota_total) : 0;
            web_ota_ui(true, pct, true, false);
            ota_state = OTA_ST_WAIT_CHUNK;
            ota_send("{\"t\":\"ota\",\"n\":\"ack\",\"off\":%u}", (unsigned)ota_offset);
        } else if (c.cmd == OTA_CMD_END) {
            web_ota_ui(true, 100, true, true);
            bool ok = ota_open && ota_offset == ota_total && (~ota_running_crc) == ota_total_crc;
            if (ok) ok = esp_ota_end(ota_handle) == ESP_OK && esp_ota_set_boot_partition(ota_slot) == ESP_OK;
            else if (ota_open) esp_ota_abort(ota_handle);
            ota_open = false;
            ota_handle = 0;
            ota_slot = NULL;
            ota_state = OTA_ST_IDLE;
            if (!ok) {
                web_ota_ui(false, 0, true, false);
                ota_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"verify\"}");
                continue;
            }
            web_update_window_clear();
            ota_send("{\"t\":\"ota\",\"n\":\"done\",\"ok\":true}");
            ESP_LOGI(TAG, "BLE OTA installed (%u bytes), restarting", (unsigned)ota_total);
            vTaskDelay(pdMS_TO_TICKS(1200));
            esp_restart();
        }
    }
}

static bool ota_worker_ensure(void)
{
    if (!ota_buf) ota_buf = heap_caps_malloc(BLE_OTA_CHUNK_MAX, MALLOC_CAP_SPIRAM);
    if (!ota_buf) return false;
    if (!ota_q) ota_q = xQueueCreate(6, sizeof(ota_cmd_t));
    if (!ota_q) return false;
    static bool started;
    if (!started) {
        /* Internal-RAM stack is mandatory because esp_ota_write disables cache. */
        started = xTaskCreate(ota_task, "ble-ota", 4096, NULL, 3, NULL) == pdPASS;
    }
    return started;
}

static bool parse_hex32(const char *s, uint32_t *out)
{
    if (!s || !s[0]) return false;
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 16);
    if (!end || *end != 0) return false;
    *out = (uint32_t)v;
    return true;
}

void more_ota_reset(void)
{
    ota_gen++;
    ota_state = OTA_ST_IDLE;
    ota_got = 0;
    ota_chunk_len = 0;
    if (ota_q) {
        ota_cmd_t c = {.cmd = OTA_CMD_ABORT, .gen = ota_gen};
        xQueueSend(ota_q, &c, 0);
    }
}

void more_ota_frame(uint8_t seq, const uint8_t *payload, size_t len)
{
    if (ota_state != OTA_ST_RX_CHUNK || !ota_buf) return;
    if (seq != ota_seq || ota_got + len > ota_chunk_len) {
        ota_state = OTA_ST_WAIT_CHUNK;
        char line[72];
        snprintf(line, sizeof(line), "{\"t\":\"ota\",\"n\":\"nak\",\"off\":%u,\"why\":\"lost\"}", (unsigned)ota_offset);
        gb_send(line);
        return;
    }
    memcpy(ota_buf + ota_got, payload, len);
    ota_got += len;
    ota_seq++;
    if (ota_got < ota_chunk_len) return;

    ota_state = OTA_ST_BUSY;
    ota_cmd_t c = {.cmd = OTA_CMD_WRITE, .gen = ota_gen, .len = ota_chunk_len, .crc = ota_chunk_crc};
    if (!ota_q || xQueueSend(ota_q, &c, 0) != pdTRUE) {
        ota_state = OTA_ST_WAIT_CHUNK;
        char line[72];
        snprintf(line, sizeof(line), "{\"t\":\"ota\",\"n\":\"nak\",\"off\":%u,\"why\":\"busy\"}", (unsigned)ota_offset);
        gb_send(line);
    }
}

static void ota_message(cJSON *msg)
{
    const char *n = json_str(msg, "n");
    if (strcmp(n, "begin") == 0) {
        if (!web_update_window_open()) {
            gb_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"allow\"}");
            return;
        }
        if (ota_state == OTA_ST_BUSY) {
            gb_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"busy\"}");
            return;
        }
        double dlen = json_num(msg, "len", 0);
        int chunk = (int)json_num(msg, "chunk", BLE_OTA_CHUNK_MAX);
        uint32_t crc = 0;
        if (!isfinite(dlen) || dlen < BLE_OTA_MIN_SIZE || dlen > 4194304.0 || !parse_hex32(json_str(msg, "crc"), &crc)) {
            gb_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"size\"}");
            return;
        }
        if (!ota_worker_ensure()) {
            gb_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"memory\"}");
            return;
        }
        ota_gen++;
        ota_total = (size_t)dlen;
        ota_total_crc = crc;
        ota_chunk_cap = (size_t)within(chunk, 4096, BLE_OTA_CHUNK_MAX);
        ota_offset = 0;
        ota_got = 0;
        ota_chunk_len = 0;
        ota_state = OTA_ST_BUSY;
        web_update_window_touch();
        ota_cmd_t c = {.cmd = OTA_CMD_BEGIN, .gen = ota_gen, .len = ota_total, .crc = ota_total_crc};
        if (xQueueSend(ota_q, &c, 0) != pdTRUE) {
            ota_state = OTA_ST_IDLE;
            gb_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"busy\"}");
        }
    } else if (strcmp(n, "chunk") == 0) {
        if (ota_state != OTA_ST_WAIT_CHUNK && ota_state != OTA_ST_RX_CHUNK) return;
        double doff = json_num(msg, "off", -1), dlen = json_num(msg, "len", 0);
        uint32_t crc = 0;
        if (!isfinite(doff) || !isfinite(dlen) || (size_t)doff != ota_offset || dlen <= 0 ||
            (size_t)dlen > ota_chunk_cap || ota_offset + (size_t)dlen > ota_total ||
            !parse_hex32(json_str(msg, "crc"), &crc)) {
            char line[72];
            snprintf(line, sizeof(line), "{\"t\":\"ota\",\"n\":\"nak\",\"off\":%u,\"why\":\"param\"}", (unsigned)ota_offset);
            gb_send(line);
            return;
        }
        ota_chunk_len = (size_t)dlen;
        ota_chunk_crc = crc;
        ota_got = 0;
        ota_seq = 0;
        ota_state = OTA_ST_RX_CHUNK;
        web_update_window_touch();
    } else if (strcmp(n, "end") == 0) {
        if (ota_state != OTA_ST_WAIT_CHUNK) return;
        ota_state = OTA_ST_BUSY;
        ota_cmd_t c = {.cmd = OTA_CMD_END, .gen = ota_gen};
        if (!ota_q || xQueueSend(ota_q, &c, 0) != pdTRUE) {
            ota_state = OTA_ST_IDLE;
            gb_send("{\"t\":\"ota\",\"n\":\"err\",\"why\":\"busy\"}");
        }
    } else if (strcmp(n, "abort") == 0) {
        more_ota_reset();
    }
}

/* --------------------------------- shutter, notes, webhooks & custom faces */

void svc_shutter_snap(void)
{
    if (S.link.keys_mode) {
        svc_hid_consumer(0x00E9); /* Volume Up triggers Android & iOS camera shutters */
    }
    if (link_app() && ble_encrypted()) {
        gb_send("{\"t\":\"shutter\"}");
    }
}

void svc_notes_sync(void)
{
    if (!link_app() || !ble_encrypted()) return;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "t", "notes");
    cJSON *arr = cJSON_AddArrayToObject(root, "list");
    for (int i = 0; i < NOTE_COUNT && i < NOTE_MAX; i++) {
        cJSON *it = cJSON_CreateObject();
        cJSON_AddStringToObject(it, "t", NOTES[i].text);
        cJSON_AddBoolToObject(it, "d", NOTES[i].done != 0);
        cJSON_AddItemToArray(arr, it);
    }
    char *line = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (line) {
        gb_send(line);
        free(line);
    }
}

static void hooks_send(void)
{
    if (!link_app() || !ble_encrypted()) return;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "t", "hooks");
    cJSON *arr = cJSON_AddArrayToObject(root, "list");
    for (int i = 0; i < WEBHOOK_COUNT && i < WEBHOOK_MAX; i++) {
        cJSON *it = cJSON_CreateObject();
        cJSON_AddStringToObject(it, "l", WEBHOOKS[i].label);
        cJSON_AddStringToObject(it, "u", WEBHOOKS[i].url);
        cJSON_AddNumberToObject(it, "m", WEBHOOKS[i].method);
        cJSON_AddItemToArray(arr, it);
    }
    char *line = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (line) {
        gb_send(line);
        free(line);
    }
}

static void cface_json_fill(cJSON *it, const custom_face_t *f)
{
    char bg[10];
    snprintf(bg, sizeof(bg), "#%06X", (unsigned)(f->bg_hex & 0xFFFFFFu));
    cJSON_AddStringToObject(it, "n", f->name);
    cJSON_AddNumberToObject(it, "s", f->style);
    cJSON_AddNumberToObject(it, "a", f->accent);
    if (f->accent_hex & 0x01000000u) {
        char ah[10];
        snprintf(ah, sizeof(ah), "#%06X", (unsigned)(f->accent_hex & 0xFFFFFFu));
        cJSON_AddStringToObject(it, "ah", ah);
    }
    cJSON_AddNumberToObject(it, "p", f->photo_idx);
    cJSON_AddBoolToObject(it, "d", f->show_date != 0);
    cJSON_AddBoolToObject(it, "c", f->show_comps != 0);
    cJSON_AddStringToObject(it, "b", bg);
    cJSON_AddNumberToObject(it, "fx", f->fx);
    cJSON_AddBoolToObject(it, "sec", f->show_sec != 0);
    cJSON_AddNumberToObject(it, "rb", f->rim_bind);
    if (f->rim_text[0]) cJSON_AddStringToObject(it, "rt", f->rim_text);
    cJSON_AddNumberToObject(it, "cx", f->clock_x);
    cJSON_AddNumberToObject(it, "cy", f->clock_y);
    cJSON_AddNumberToObject(it, "dx", f->date_x);
    cJSON_AddNumberToObject(it, "dy", f->date_y);
    cJSON_AddNumberToObject(it, "ky", f->comp_y);
    cJSON_AddNumberToObject(it, "sc", f->clock_scale ? f->clock_scale : 100);
}

static bool parse_hex6(const char *s, uint32_t *out)
{
    if (!s || s[0] != '#' || strlen(s) != 7) return false;
    for (int i = 1; i < 7; i++) {
        char c = s[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) return false;
    }
    *out = (uint32_t)strtoul(s + 1, NULL, 16) & 0xFFFFFFu;
    return true;
}

static int num_within(cJSON *o, const char *key, int def, int lo, int hi)
{
    double v = json_num(o, key, (double)def);
    if (!isfinite(v)) return def;
    if (v < (double)lo) return lo;
    if (v > (double)hi) return hi;
    return (int)lround(v);
}

static void cface_json_parse(cJSON *it, custom_face_t *f)
{
    memset(f, 0, sizeof(*f));
    const char *nm = json_str(it, "n");
    if (!nm[0]) nm = json_str(it, "name");
    text_copy(f->name, sizeof(f->name), nm[0] ? nm : "Custom");
    f->style = (uint8_t)num_within(it, "s", 0, 0, CF_STYLE_COUNT - 1);
    f->accent = (uint8_t)num_within(it, "a", 0, 0, ACCENT_COUNT - 1);
    uint32_t parsed = 0;
    if (parse_hex6(json_str(it, "ah"), &parsed)) f->accent_hex = 0x01000000u | parsed;
    f->photo_idx = (uint8_t)num_within(it, "p", 0, 0, 60);
    f->show_date = cJSON_IsTrue(cJSON_GetObjectItem(it, "d")) ? 1 : 0;
    f->show_comps = cJSON_IsTrue(cJSON_GetObjectItem(it, "c")) ? 1 : 0;
    if (parse_hex6(json_str(it, "b"), &parsed)) f->bg_hex = parsed;
    f->fx = (uint8_t)num_within(it, "fx", 0, 0, CF_FX_COUNT - 1);
    f->show_sec = cJSON_IsTrue(cJSON_GetObjectItem(it, "sec")) ? 1 : 0;
    f->rim_bind = (uint8_t)num_within(it, "rb", 0, 0, CF_RIM_COUNT - 1);
    text_copy(f->rim_text, sizeof(f->rim_text), json_str(it, "rt"));
    f->clock_x = (int8_t)num_within(it, "cx", 0, -60, 60);
    f->clock_y = (int8_t)num_within(it, "cy", 0, -70, 70);
    f->date_x = (int8_t)num_within(it, "dx", 0, -60, 60);
    f->date_y = (int8_t)num_within(it, "dy", 0, -80, 80);
    f->comp_y = (int8_t)num_within(it, "ky", 0, -80, 45);
    f->clock_scale = (uint8_t)num_within(it, "sc", 100, 70, 120);
}

static void cfaces_send(void)
{
    if (!link_app() || !ble_encrypted()) return;
    int n = CUSTOM_FACE_COUNT;
    if (n > CUSTOM_FACE_MAX) n = CUSTOM_FACE_MAX;
    for (int i = 0; i < n; i++) {
        cJSON *root = cJSON_CreateObject();
        cJSON_AddStringToObject(root, "t", "cface");
        cJSON_AddNumberToObject(root, "i", i);
        cJSON_AddNumberToObject(root, "tot", n);
        cface_json_fill(root, &CUSTOM_FACES[i]);
        char *line = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        if (line) {
            gb_send(line);
            free(line);
        }
    }
}

typedef struct {
    int count;
    note_item_t items[NOTE_MAX];
} notes_msg_t;

static void notes_apply(void *arg)
{
    notes_msg_t *m = arg;
    NOTE_COUNT = m->count;
    memcpy(NOTES, m->items, sizeof(NOTES));
    free(m);
    notes_changed();
}

static void notes_message(cJSON *msg)
{
    cJSON *arr = cJSON_GetObjectItem(msg, "list");
    if (!cJSON_IsArray(arr)) return;
    notes_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        if (m->count >= NOTE_MAX) break;
        const char *txt = json_str(it, "t");
        if (!txt[0]) continue;
        text_copy(m->items[m->count].text, sizeof(m->items[0].text), txt);
        m->items[m->count].done = cJSON_IsTrue(cJSON_GetObjectItem(it, "d")) ? 1 : 0;
        m->count++;
    }
    if (!ui_post(notes_apply, m)) free(m);
}

typedef struct {
    int count;
    webhook_t items[WEBHOOK_MAX];
} hooks_msg_t;

static void hooks_apply(void *arg)
{
    hooks_msg_t *m = arg;
    platform_data_lock();
    WEBHOOK_COUNT = m->count;
    memcpy(WEBHOOKS, m->items, sizeof(WEBHOOKS));
    platform_data_unlock();
    free(m);
    webhooks_changed();
}

static void hooks_message(cJSON *msg)
{
    cJSON *arr = cJSON_GetObjectItem(msg, "list");
    if (!cJSON_IsArray(arr)) return;
    hooks_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        if (m->count >= WEBHOOK_MAX) break;
        const char *u = json_str(it, "u");
        if (strncmp(u, "http://", 7) != 0 && strncmp(u, "https://", 8) != 0) continue;
        text_copy(m->items[m->count].label, sizeof(m->items[0].label), json_str(it, "l"));
        strlcpy(m->items[m->count].url, u, sizeof(m->items[0].url));
        m->items[m->count].method = (uint8_t)(json_num(it, "m", 0) ? 1 : 0);
        m->count++;
    }
    if (!ui_post(hooks_apply, m)) free(m);
}

typedef struct {
    int count;
    custom_face_t items[CUSTOM_FACE_MAX];
} cfaces_msg_t;

static void cfaces_apply(void *arg)
{
    cfaces_msg_t *m = arg;
    if (m->count > 0) {
        platform_data_lock();
        CUSTOM_FACE_COUNT = m->count;
        memcpy(CUSTOM_FACES, m->items, sizeof(CUSTOM_FACES));
        platform_data_unlock();
        custom_faces_preview_end();
        custom_faces_changed();
    }
    free(m);
}

static void cfaces_message(cJSON *msg)
{
    cJSON *arr = cJSON_GetObjectItem(msg, "list");
    if (!cJSON_IsArray(arr)) return;
    cfaces_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        if (m->count >= CUSTOM_FACE_MAX) break;
        cface_json_parse(it, &m->items[m->count++]);
    }
    if (!ui_post(cfaces_apply, m)) free(m);
}

typedef struct {
    int slot;
    int total;
    bool live;
    bool cancel;
    bool use;
    bool persist;
    custom_face_t face;
} cface_one_msg_t;

static void cface_one_apply(void *arg)
{
    cface_one_msg_t *m = arg;
    if (m->cancel) {
        custom_faces_preview_end();
    } else if (m->slot >= 0 && m->slot < CUSTOM_FACE_MAX) {
        if (m->live) {
            custom_faces_preview(&m->face);
        } else {
            platform_data_lock();
            CUSTOM_FACES[m->slot] = m->face;
            int want = (m->total >= 1 && m->total <= CUSTOM_FACE_MAX) ? m->total : CUSTOM_FACE_COUNT;
            if (want < m->slot + 1) want = m->slot + 1;
            CUSTOM_FACE_COUNT = want;
            platform_data_unlock();
            custom_faces_preview_end();
            if (m->use) {
                CFG.face = FACE_CUSTOM;
                CFG.custom_face = (uint8_t)m->slot;
            }
            if (m->persist) {
                custom_faces_changed();
                if (m->use) settings_changed();
            } else if (m->use) {
                CUSTOM_FACES_GEN++;
                settings_changed();
            }
        }
    }
    free(m);
}

static void cface_message(cJSON *msg)
{
    bool cancel = cJSON_IsTrue(cJSON_GetObjectItem(msg, "cancel"));
    int slot = num_within(msg, "i", -1, -1, CUSTOM_FACE_MAX - 1);
    if (!cancel && (slot < 0 || slot >= CUSTOM_FACE_MAX)) return;
    cface_one_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->cancel = cancel;
    m->slot = slot;
    m->total = num_within(msg, "tot", 0, 0, CUSTOM_FACE_MAX);
    m->live = cJSON_IsTrue(cJSON_GetObjectItem(msg, "live"));
    m->use = cJSON_IsTrue(cJSON_GetObjectItem(msg, "use"));
    cJSON *save = cJSON_GetObjectItem(msg, "save");
    m->persist = save ? cJSON_IsTrue(save) : !m->live;
    if (!cancel) cface_json_parse(msg, &m->face);
    if (!ui_post(cface_one_apply, m)) free(m);
}

typedef struct {
    int slot;
    int total;
    weather_t w;
} weather2_msg_t;

static void weather2_apply(void *arg)
{
    weather2_msg_t *m = arg;
    if (m->total == 0) {
        S.weather_city_count = 0;
        S.weather.valid = false;
        for (int i = 0; i < WEATHER_CITIES_MAX; i++) S.weather_cities[i].valid = false;
        bus_emit(EVT_WEATHER, NULL);
        free(m);
        return;
    }
    if (m->slot >= 0 && m->slot < WEATHER_CITIES_MAX) {
        if (m->slot == 0) {
            for (int i = 1; i < WEATHER_CITIES_MAX; i++) S.weather_cities[i].valid = false;
        }
        S.weather_cities[m->slot] = m->w;
        int lim = (m->total >= 1 && m->total <= WEATHER_CITIES_MAX) ? m->total : WEATHER_CITIES_MAX;
        for (int i = lim; i < WEATHER_CITIES_MAX; i++) S.weather_cities[i].valid = false;
        int valid_n = 0;
        while (valid_n < lim && S.weather_cities[valid_n].valid) valid_n++;
        S.weather_city_count = valid_n;
        if (m->slot == 0) S.weather = m->w;
        bus_emit(EVT_WEATHER, NULL);
    }
    free(m);
}

static void weather2_message(cJSON *msg)
{
    int tot = num_within(msg, "tot", 1, 0, WEATHER_CITIES_MAX);
    int slot = num_within(msg, "i", 0, -1, WEATHER_CITIES_MAX);
    if (tot > 0 && (slot < 0 || slot >= WEATHER_CITIES_MAX)) return;
    weather2_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->slot = slot;
    m->total = tot;
    if (tot == 0) {
        if (!ui_post(weather2_apply, m)) free(m);
        return;
    }
    m->w.valid = true;
    const char *city = json_str(msg, "city");
    text_copy(m->w.city, sizeof(m->w.city), city[0] ? city : "Current");
    const char *txt = json_str(msg, "txt");
    text_copy(m->w.text, sizeof(m->w.text), txt[0] ? txt : "Weather");
    m->w.temp_c = num_within(msg, "temp", 0, -90, 90);
    m->w.hi_c = num_within(msg, "hi", m->w.temp_c, -90, 90);
    m->w.lo_c = num_within(msg, "lo", m->w.temp_c, -90, 90);
    m->w.feels_c = num_within(msg, "fl", m->w.temp_c, -90, 90);
    m->w.humidity = num_within(msg, "hum", -1, -1, 100);
    m->w.wind_kmh = num_within(msg, "wnd", -1, -1, 300);
    m->w.pressure_hpa = num_within(msg, "prs", 0, 0, 1200);
    m->w.pressure_trend = (int8_t)num_within(msg, "tr", 0, -1, 1);
    m->w.code = (uint8_t)num_within(msg, "code", 255, 0, 255);
    m->w.hour_start = (uint8_t)num_within(msg, "h0", 0, 0, 23);
    cJSON *ht = cJSON_GetObjectItem(msg, "ht");
    cJSON *hp = cJSON_GetObjectItem(msg, "hp");
    if (cJSON_IsArray(ht)) {
        int n = cJSON_GetArraySize(ht);
        if (n > WEATHER_HOURS) n = WEATHER_HOURS;
        m->w.hour_count = (uint8_t)n;
        for (int i = 0; i < n; i++) {
            cJSON *tv = cJSON_GetArrayItem(ht, i);
            double dv = cJSON_IsNumber(tv) ? tv->valuedouble : (double)m->w.temp_c;
            if (!isfinite(dv)) dv = (double)m->w.temp_c;
            if (dv < -90.0) dv = -90.0;
            if (dv > 90.0) dv = 90.0;
            m->w.hour_temp[i] = (int8_t)lround(dv);
            cJSON *pv = cJSON_IsArray(hp) ? cJSON_GetArrayItem(hp, i) : NULL;
            double dp = (pv && cJSON_IsNumber(pv)) ? pv->valuedouble : 0.0;
            if (!isfinite(dp) || dp < 0.0) dp = 0.0;
            if (dp > 100.0) dp = 100.0;
            m->w.hour_pop[i] = (uint8_t)lround(dp);
        }
    }
    if (!ui_post(weather2_apply, m)) free(m);
}

static bool radio_url_ok(const char *u)
{
    if (!u) return false;
    if (strncasecmp(u, "http://", 7) != 0 && strncasecmp(u, "https://", 8) != 0) return false;
    size_t n = strlen(u);
    if (n < 10 || n >= sizeof(RADIO_STATIONS[0].url)) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)u[i];
        if (c <= 0x20 || c == 0x7F) return false;
    }
    return true;
}

static void radio_send(void)
{
    if (!link_app() || !ble_encrypted()) return;
    radio_station_t snap[RADIO_MAX];
    platform_data_lock();
    int n = RADIO_COUNT;
    if (n < 0) n = 0;
    if (n > RADIO_MAX) n = RADIO_MAX;
    if (n > 0) memcpy(snap, RADIO_STATIONS, sizeof(radio_station_t) * (size_t)n);
    platform_data_unlock();

    if (n == 0) {
        gb_send("{\"t\":\"radio\",\"tot\":0}");
        return;
    }
    for (int i = 0; i < n; i++) {
        cJSON *root = cJSON_CreateObject();
        cJSON_AddStringToObject(root, "t", "radio");
        cJSON_AddNumberToObject(root, "i", i);
        cJSON_AddNumberToObject(root, "tot", n);
        cJSON_AddStringToObject(root, "n", snap[i].name);
        cJSON_AddStringToObject(root, "g", snap[i].genre);
        cJSON_AddStringToObject(root, "u", snap[i].url);
        char *line = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        if (line) {
            gb_send(line);
            free(line);
        }
    }
}

typedef struct {
    int slot;
    int total;
    bool persist;
    radio_station_t st;
} radio_msg_t;

static void radio_apply(void *arg)
{
    radio_msg_t *m = arg;
    if (m->total == 0) {
        radio_stage_tot = 0;
        radio_stage_mask = 0;
        if (S.radio.status == RADIO_PLAYING || S.radio.status == RADIO_CONNECTING) svc_radio_stop();
        platform_data_lock();
        RADIO_COUNT = 0;
        memset(RADIO_STATIONS, 0, sizeof(RADIO_STATIONS));
        platform_data_unlock();
        S.radio.station_idx = -1;
        S.radio.station[0] = 0;
        S.radio.track[0] = 0;
        S.radio.error[0] = 0;
        if (S.radio.status == RADIO_ERROR) S.radio.status = RADIO_OFF;
        radio_stations_changed();
        free(m);
        return;
    }
    if (m->total >= 1 && m->total <= RADIO_MAX && m->slot >= 0 && m->slot < m->total) {
        if (m->slot == 0 || m->total != radio_stage_tot) {
            radio_stage_tot = m->total;
            radio_stage_mask = 0;
        }
        radio_stage[m->slot] = m->st;
        radio_stage_mask |= (uint16_t)(1u << m->slot);
        uint16_t want_mask = (uint16_t)((1u << m->total) - 1u);
        if (m->persist && radio_stage_mask == want_mask) {
            bool stop_active = false;
            platform_data_lock();
            if (S.radio.status == RADIO_PLAYING || S.radio.status == RADIO_CONNECTING) {
                if (S.radio.station_idx < 0 || S.radio.station_idx >= m->total ||
                    strcmp(RADIO_STATIONS[S.radio.station_idx].url, radio_stage[S.radio.station_idx].url) != 0) {
                    stop_active = true;
                }
            }
            RADIO_COUNT = m->total;
            memset(RADIO_STATIONS, 0, sizeof(RADIO_STATIONS));
            memcpy(RADIO_STATIONS, radio_stage, sizeof(radio_station_t) * (size_t)m->total);
            platform_data_unlock();
            radio_stage_tot = 0;
            radio_stage_mask = 0;
            if (stop_active) svc_radio_stop();
            if (S.radio.station_idx >= RADIO_COUNT) {
                S.radio.station_idx = -1;
                S.radio.station[0] = 0;
                S.radio.track[0] = 0;
                S.radio.error[0] = 0;
                if (S.radio.status == RADIO_ERROR) S.radio.status = RADIO_OFF;
            }
            radio_stations_changed();
        }
    }
    free(m);
}

static void radio_message(cJSON *msg)
{
    int tot = num_within(msg, "tot", 0, 0, RADIO_MAX);
    if (tot == 0) {
        radio_msg_t *m = calloc(1, sizeof(*m));
        if (!m) return;
        m->total = 0;
        m->persist = true;
        if (!ui_post(radio_apply, m)) free(m);
        return;
    }
    int slot = num_within(msg, "i", -1, -1, RADIO_MAX - 1);
    const char *url = json_str(msg, "u");
    if (slot < 0 || slot >= tot || !radio_url_ok(url)) return;
    radio_msg_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->slot = slot;
    m->total = tot;
    cJSON *save = cJSON_GetObjectItem(msg, "save");
    m->persist = save ? cJSON_IsTrue(save) : (slot == tot - 1);
    const char *name = json_str(msg, "n");
    text_copy(m->st.name, sizeof(m->st.name), name[0] ? name : "Station");
    text_copy(m->st.genre, sizeof(m->st.genre), json_str(msg, "g"));
    strlcpy(m->st.url, url, sizeof(m->st.url));
    if (!ui_post(radio_apply, m)) free(m);
}

/* --------------------------------------------------------------- dispatch */

bool more_handle(const char *type, cJSON *msg)
{
    if (strcmp(type, "place") == 0) place_message(msg);
    else if (strcmp(type, "agenda") == 0) agenda_message(msg);
    else if (strcmp(type, "busy") == 0) busy_message(msg);
    else if (strcmp(type, "day") == 0) day_message(msg);
    else if (strcmp(type, "replies") == 0) replies_message(msg);
    else if (strcmp(type, "phone") == 0) phone_message(msg);
    else if (strcmp(type, "cfg") == 0) cfg_message(msg);
    else if (strcmp(type, "photos") == 0) photos_message(msg);
    else if (strcmp(type, "ota") == 0) ota_message(msg);
    else if (strcmp(type, "notes") == 0) notes_message(msg);
    else if (strcmp(type, "hooks") == 0) hooks_message(msg);
    else if (strcmp(type, "cfaces") == 0) cfaces_message(msg);
    else if (strcmp(type, "cface") == 0) cface_message(msg);
    else if (strcmp(type, "weather2") == 0) weather2_message(msg);
    else if (strcmp(type, "radio") == 0) radio_message(msg);
    else return false;
    return true;
}
