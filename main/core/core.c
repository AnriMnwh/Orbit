#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "orbit.h"
#include "svc.h"

orbit_state_t S = {
    .batt = {.percent = -1},
    .media = {.volume = -1},
    .cam = {.battery = -1, .shots_left = -1},
    .radio = {.station_idx = -1},
};

/* --------------------------------------------------------------------- bus */

#define BUS_MAX 64
static struct {
    bus_cb_t cb;
    void *user;
    lv_obj_t *owner;
} subs[BUS_MAX];

static void owner_deleted(lv_event_t *e)
{
    lv_obj_t *owner = lv_event_get_target_obj(e);
    for (int i = 0; i < BUS_MAX; i++) {
        if (subs[i].owner == owner) subs[i].cb = NULL, subs[i].owner = NULL;
    }
}

void bus_watch(lv_obj_t *owner, bus_cb_t cb, void *user)
{
    bool first = true;
    for (int i = 0; i < BUS_MAX; i++) {
        if (subs[i].owner == owner) first = false;
    }
    for (int i = 0; i < BUS_MAX; i++) {
        if (subs[i].cb) continue;
        subs[i].cb = cb, subs[i].user = user, subs[i].owner = owner;
        if (first) lv_obj_add_event_cb(owner, owner_deleted, LV_EVENT_DELETE, NULL);
        return;
    }
    LV_LOG_WARN("bus full");
}

void bus_emit(evt_t e, void *data)
{
    bus_cb_t cbs[BUS_MAX];
    void *users[BUS_MAX];
    for (int i = 0; i < BUS_MAX; i++) {
        cbs[i] = subs[i].cb;
        users[i] = subs[i].user;
    }
    for (int i = 0; i < BUS_MAX; i++) {
        if (cbs[i] && subs[i].cb == cbs[i]) cbs[i](e, data, users[i]);
    }
}

/* ----------------------------------------------------------- notifications */

void notif_push(const notif_t *n)
{
    /* A repeat of the same id replaces the old entry. */
    for (int i = 0; i < S.notif_count; i++) {
        if (S.notifs[i].id == n->id) {
            memmove(&S.notifs[i], &S.notifs[i + 1], sizeof(notif_t) * (size_t)(S.notif_count - i - 1));
            S.notif_count--;
            break;
        }
    }
    int keep = S.notif_count < NOTIF_MAX ? S.notif_count : NOTIF_MAX - 1;
    memmove(&S.notifs[1], &S.notifs[0], sizeof(notif_t) * (size_t)keep);
    S.notifs[0] = *n;
    S.notif_count = keep + 1;
    bus_emit(EVT_NOTIF, &S.notifs[0]);
}

void notif_remove(uint32_t id)
{
    for (int i = 0; i < S.notif_count; i++) {
        if (S.notifs[i].id != id) continue;
        memmove(&S.notifs[i], &S.notifs[i + 1], sizeof(notif_t) * (size_t)(S.notif_count - i - 1));
        S.notif_count--;
        bus_emit(EVT_NOTIF, NULL);
        return;
    }
}

void notif_clear(void)
{
    S.notif_count = 0;
    bus_emit(EVT_NOTIF, NULL);
}

/* ---------------------------------------------------------------- settings */

#define CFG_VERSION 9

/* Settings v5 and v6 stored only the fields up to step_goal (v5 left
 * custom_face as padding); v7 added face_order, face_style, grid_launcher;
 * v8 added theme_light; v9 added wrist_flick, nightstand. */
#define CFG_OLD_SIZE offsetof(settings_t, face_order)
#define CFG_V7_SIZE offsetof(settings_t, theme_light)
#define CFG_V8_SIZE offsetof(settings_t, wrist_flick)
_Static_assert(CFG_OLD_SIZE == 30, "settings v5/v6 prefix layout changed");

settings_t CFG;

static void settings_defaults(void)
{
    CFG = (settings_t){
        .version = CFG_VERSION,
        .brightness = 70,
        .face = FACE_DIGITAL,
        .aod_mode = AOD_CLOCK,
        .timeout_s = 12,
        .raise_to_wake = 1,
        .dnd = 0,
        .clock_24h = 0,
        .accent = 0, /* Zune Magenta */
        .photo_minutes = 5,
        .sound = 1,
        .tz_minutes = 0,
        .comp_left = COMP_BATTERY,
        .comp_right = COMP_STEPS,
        .tiles = {TILE_MUSIC, TILE_ACTIVITY, TILE_WEATHER, TILE_TIMER, TILE_ALARM, TILE_AGENDA},
        .volume = 70,
        .previews = 1,
        .step_goal = 8000,
        .face_order = {FACE_DIGITAL, FACE_ANALOG, FACE_MODULAR, FACE_PHOTO, FACE_MINIMAL, FACE_CUSTOM},
        .face_style = {0},
        .grid_launcher = 0,
        .theme_light = 0,
        .wrist_flick = 1,
        .nightstand = 1,
    };
}

/* Keeps v5/v6/v7/v8 settings across an OTA upgrade; new fields take their defaults. */
static bool settings_upgrade(void)
{
    static const uint8_t old_faces[] = {FACE_DIGITAL, FACE_ANALOG,  FACE_PHOTO,  FACE_DIGITAL,
                                        FACE_DIGITAL, FACE_MODULAR, FACE_MINIMAL, FACE_CUSTOM};
    settings_t old;
    if (svc_kv_load("cfg", &old, CFG_V8_SIZE) && (old.version == 8 || old.version == 7)) {
        settings_defaults();
        memcpy(&CFG, &old, old.version == 8 ? CFG_V8_SIZE : CFG_V7_SIZE);
        CFG.version = CFG_VERSION;
        return true;
    }
    if (!svc_kv_load("cfg", &old, CFG_OLD_SIZE) || (old.version != 5 && old.version != 6)) return false;
    settings_defaults();
    memcpy(&CFG, &old, CFG_OLD_SIZE);
    CFG.version = CFG_VERSION;
    if (old.version == 5) CFG.custom_face = 0;
    CFG.face = old.face < sizeof(old_faces) ? old_faces[old.face] : FACE_DIGITAL;
    if (CFG.comp_left == 4) CFG.comp_left = COMP_NONE;
    if (CFG.comp_right == 4) CFG.comp_right = COMP_NONE;
    return true;
}

void settings_load(void)
{
    bool upgraded = false;
    if (!svc_kv_load("cfg", &CFG, sizeof(CFG)) || CFG.version != CFG_VERSION) {
        upgraded = settings_upgrade();
        if (!upgraded) settings_defaults();
    }
    if (CFG.brightness < 5) CFG.brightness = 5;
    if (CFG.brightness > 100) CFG.brightness = 100;
    if (CFG.timeout_s < 5) CFG.timeout_s = 5;
    if (CFG.face >= FACE_COUNT) CFG.face = FACE_DIGITAL;
    if (CFG.aod_mode >= AOD_COUNT) CFG.aod_mode = AOD_CLOCK;
    if (CFG.accent >= ACCENT_COUNT) CFG.accent = 0;
    if (CFG.comp_left >= COMP_COUNT) CFG.comp_left = COMP_BATTERY;
    if (CFG.comp_right >= COMP_COUNT) CFG.comp_right = COMP_STEPS;
    if (CFG.volume > 100) CFG.volume = 70;
    if (CFG.step_goal < 1000) CFG.step_goal = 8000;
    CFG.theme_light = CFG.theme_light ? 1 : 0;
    uint16_t seen_t = 0;
    uint8_t packed_t[TILE_SLOTS] = {0};
    int tcount = 0;
    for (int i = 0; i < TILE_SLOTS; i++) {
        uint8_t t = CFG.tiles[i];
        if (t == TILE_NONE) break;
        if (t < TILE_KINDS && !(seen_t & (1u << t))) {
            seen_t |= (uint16_t)(1u << t);
            packed_t[tcount++] = t;
        }
    }
    memcpy(CFG.tiles, packed_t, sizeof(CFG.tiles));
    /* Validate face_order: keep unique valid faces packed at the front. */
    uint8_t seen = 0, packed[FACE_COUNT];
    int count = 0;
    for (int i = 0; i < FACE_COUNT; i++) {
        uint8_t f = CFG.face_order[i];
        if (f < FACE_COUNT && !(seen & (1u << f))) {
            seen |= (uint8_t)(1u << f);
            packed[count++] = f;
        }
        if (CFG.face_style[i] > 2) CFG.face_style[i] = 0;
    }
    if (count == 0) {
        for (int i = 0; i < FACE_COUNT; i++) packed[i] = (uint8_t)i;
        count = FACE_COUNT;
    }
    for (int i = 0; i < FACE_COUNT; i++) CFG.face_order[i] = i < count ? packed[i] : 0xFF;
    bool face_visible = false;
    for (int i = 0; i < count; i++) {
        if (CFG.face_order[i] == CFG.face) face_visible = true;
    }
    if (!face_visible) CFG.face = CFG.face_order[0];
    if (upgraded) svc_kv_save("cfg", &CFG, sizeof(CFG));
    svc_charge_limit(CFG.charge_limit != 0);
}

void settings_changed(void)
{
    svc_kv_save("cfg", &CFG, sizeof(CFG));
    svc_charge_limit(CFG.charge_limit != 0);
    bus_emit(EVT_SETTINGS, NULL);
}

/* ------------------------------------------------------------------ macros */

macro_t MACROS[MACRO_MAX];

/* HID usage ids used by the defaults. */
#define K_C 0x06
#define K_V 0x19
#define K_Z 0x1D
#define K_D 0x07
#define K_L 0x0F
#define K_S 0x16
#define K_TAB 0x2B
#define K_PRTSC 0x46
#define M_CTRL 1
#define M_SHIFT 2
#define M_ALT 4
#define M_GUI 8

static void macros_defaults(void)
{
    static const macro_t d[MACRO_MAX] = {
        {"Mute", MACRO_MEDIA, 0, 0, 0x00E2, ""},
        {"Copy", MACRO_KEYS, M_CTRL, K_C, 0, ""},
        {"Paste", MACRO_KEYS, M_CTRL, K_V, 0, ""},
        {"Undo", MACRO_KEYS, M_CTRL, K_Z, 0, ""},
        {"Snip", MACRO_KEYS, M_GUI | M_SHIFT, K_S, 0, ""},
        {"Desktop", MACRO_KEYS, M_GUI, K_D, 0, ""},
        {"Lock", MACRO_KEYS, M_GUI, K_L, 0, ""},
        {"Play", MACRO_MEDIA, 0, 0, 0x00CD, ""},
        {"Next", MACRO_MEDIA, 0, 0, 0x00B5, ""},
        {"Prev", MACRO_MEDIA, 0, 0, 0x00B6, ""},
        {"Vol +", MACRO_MEDIA, 0, 0, 0x00E9, ""},
        {"Vol -", MACRO_MEDIA, 0, 0, 0x00EA, ""},
        {"Switch", MACRO_KEYS, M_ALT, K_TAB, 0, ""},
        {"Shot", MACRO_KEYS, 0, K_PRTSC, 0, ""},
    };
    memcpy(MACROS, d, sizeof(MACROS));
}

void macros_load(void)
{
    if (!svc_kv_load("macros", MACROS, sizeof(MACROS))) macros_defaults();
    for (int i = 0; i < MACRO_MAX; i++) {
        MACROS[i].label[sizeof(MACROS[i].label) - 1] = 0;
        MACROS[i].text[sizeof(MACROS[i].text) - 1] = 0;
    }
}

void macros_changed(void)
{
    svc_kv_save("macros", MACROS, sizeof(MACROS));
    bus_emit(EVT_MACROS, NULL);
}

void macro_fire(int index)
{
    if (index < 0 || index >= MACRO_MAX) return;
    const macro_t *m = &MACROS[index];
    switch (m->type) {
    case MACRO_KEYS: svc_hid_keys(m->mods, m->key); break;
    case MACRO_TEXT: svc_hid_text(m->text); break;
    case MACRO_MEDIA: svc_hid_consumer(m->usage); break;
    }
}

/* ----------------------------------------------------------- custom faces */

typedef struct {
    char name[16];
    uint8_t style;
    uint8_t accent;
    uint8_t photo_idx;
    uint8_t show_date;
    uint8_t show_comps;
    uint32_t bg_hex;
} custom_face_v1_t;

typedef struct {
    uint8_t count;
    custom_face_v1_t items[CUSTOM_FACE_MAX];
} custom_faces_v1_blob_t;

typedef struct {
    uint8_t version;
    uint8_t count;
    custom_face_t items[CUSTOM_FACE_MAX];
} custom_faces_blob_t;

custom_face_t CUSTOM_FACES[CUSTOM_FACE_MAX];
int CUSTOM_FACE_COUNT;
uint32_t CUSTOM_FACES_GEN;
static bool cf_preview_on;
static custom_face_t cf_preview_item;

static void custom_face_sanitize(custom_face_t *f)
{
    f->name[sizeof(f->name) - 1] = 0;
    f->rim_text[sizeof(f->rim_text) - 1] = 0;
    if (!f->name[0]) strlcpy(f->name, "Custom", sizeof(f->name));
    if (f->style >= CF_STYLE_COUNT) f->style = CF_STYLE_DIGITAL;
    if (f->accent >= ACCENT_COUNT) f->accent = 0;
    if (f->fx >= CF_FX_COUNT) f->fx = CF_FX_NONE;
    if (f->rim_bind >= CF_RIM_COUNT) f->rim_bind = CF_RIM_NONE;
    if (f->clock_x < -60) f->clock_x = -60;
    if (f->clock_x > 60) f->clock_x = 60;
    if (f->clock_y < -70) f->clock_y = -70;
    if (f->clock_y > 70) f->clock_y = 70;
    if (f->date_x < -60) f->date_x = -60;
    if (f->date_x > 60) f->date_x = 60;
    if (f->date_y < -80) f->date_y = -80;
    if (f->date_y > 80) f->date_y = 80;
    if (f->comp_y < -80) f->comp_y = -80;
    if (f->comp_y > 45) f->comp_y = 45;
    if (f->clock_scale == 0) f->clock_scale = 100;
    if (f->clock_scale < 70) f->clock_scale = 70;
    if (f->clock_scale > 120) f->clock_scale = 120;
}

static void custom_faces_defaults(void)
{
    CUSTOM_FACE_COUNT = 3;
    memset(CUSTOM_FACES, 0, sizeof(CUSTOM_FACES));
    CUSTOM_FACES[0] = (custom_face_t){
        .name = "Comet", .style = CF_STYLE_COMET, .accent = 2, .fx = CF_FX_STARS,
        .show_date = 1, .show_comps = 0, .show_sec = 1, .rim_bind = CF_RIM_DATE,
        .clock_scale = 100, .bg_hex = 0x000000,
    };
    CUSTOM_FACES[1] = (custom_face_t){
        .name = "Neon", .style = CF_STYLE_NEON, .accent = 0, .fx = CF_FX_GRID,
        .show_date = 1, .show_comps = 1, .show_sec = 1, .rim_bind = CF_RIM_BATTERY,
        .clock_scale = 100, .bg_hex = 0x050208,
    };
    CUSTOM_FACES[2] = (custom_face_t){
        .name = "Retro LCD", .style = CF_STYLE_LCD, .accent = 3, .fx = CF_FX_NONE,
        .show_date = 1, .show_comps = 1, .show_sec = 1, .rim_bind = CF_RIM_STEPS,
        .clock_scale = 100, .bg_hex = 0x040A04,
    };
}

void custom_faces_load(void)
{
    custom_faces_blob_t b;
    if (svc_kv_load("cfaces2", &b, sizeof(b)) && b.version == 2 && b.count > 0 && b.count <= CUSTOM_FACE_MAX) {
        CUSTOM_FACE_COUNT = b.count;
        memcpy(CUSTOM_FACES, b.items, sizeof(CUSTOM_FACES));
        for (int i = 0; i < CUSTOM_FACE_COUNT; i++) custom_face_sanitize(&CUSTOM_FACES[i]);
        if (CFG.custom_face >= CUSTOM_FACE_COUNT) CFG.custom_face = 0;
        return;
    }
    custom_faces_v1_blob_t v1;
    if (svc_kv_load("cfaces", &v1, sizeof(v1)) && v1.count > 0 && v1.count <= CUSTOM_FACE_MAX) {
        memset(CUSTOM_FACES, 0, sizeof(CUSTOM_FACES));
        CUSTOM_FACE_COUNT = v1.count;
        for (int i = 0; i < CUSTOM_FACE_COUNT; i++) {
            strlcpy(CUSTOM_FACES[i].name, v1.items[i].name, sizeof(CUSTOM_FACES[i].name));
            CUSTOM_FACES[i].style = v1.items[i].style;
            CUSTOM_FACES[i].accent = v1.items[i].accent;
            CUSTOM_FACES[i].photo_idx = v1.items[i].photo_idx;
            CUSTOM_FACES[i].show_date = v1.items[i].show_date;
            CUSTOM_FACES[i].show_comps = v1.items[i].show_comps;
            CUSTOM_FACES[i].bg_hex = v1.items[i].bg_hex;
            CUSTOM_FACES[i].clock_scale = 100;
            custom_face_sanitize(&CUSTOM_FACES[i]);
        }
        if (CFG.custom_face >= CUSTOM_FACE_COUNT) CFG.custom_face = 0;
        return;
    }
    custom_faces_defaults();
}

void custom_faces_changed(void)
{
    if (CUSTOM_FACE_COUNT < 1) custom_faces_defaults();
    if (CUSTOM_FACE_COUNT > CUSTOM_FACE_MAX) CUSTOM_FACE_COUNT = CUSTOM_FACE_MAX;
    for (int i = 0; i < CUSTOM_FACE_COUNT; i++) custom_face_sanitize(&CUSTOM_FACES[i]);
    if (CFG.custom_face >= CUSTOM_FACE_COUNT) CFG.custom_face = 0;
    custom_faces_blob_t b = {.version = 2, .count = (uint8_t)CUSTOM_FACE_COUNT};
    memcpy(b.items, CUSTOM_FACES, sizeof(b.items));
    svc_kv_save("cfaces2", &b, sizeof(b));
    CUSTOM_FACES_GEN++;
    bus_emit(EVT_SETTINGS, NULL);
}

void custom_faces_preview(const custom_face_t *face)
{
    if (!face) return;
    cf_preview_item = *face;
    custom_face_sanitize(&cf_preview_item);
    cf_preview_on = true;
    CUSTOM_FACES_GEN++;
    bus_emit(EVT_SETTINGS, NULL);
}

void custom_faces_preview_end(void)
{
    if (!cf_preview_on) return;
    cf_preview_on = false;
    CUSTOM_FACES_GEN++;
    bus_emit(EVT_SETTINGS, NULL);
}

bool custom_face_is_previewing(void)
{
    return cf_preview_on;
}

const custom_face_t *custom_face_active(void)
{
    if (cf_preview_on) return &cf_preview_item;
    int idx = (CFG.custom_face < CUSTOM_FACE_COUNT) ? CFG.custom_face : 0;
    return &CUSTOM_FACES[idx];
}

/* ----------------------------------------------------- checklists & hooks */

typedef struct {
    uint8_t count;
    note_item_t items[NOTE_MAX];
} notes_blob_t;

note_item_t NOTES[NOTE_MAX];
int NOTE_COUNT;

void notes_load(void)
{
    notes_blob_t b;
    if (!svc_kv_load("notes", &b, sizeof(b)) || b.count > NOTE_MAX) {
        NOTE_COUNT = 0;
        memset(NOTES, 0, sizeof(NOTES));
        return;
    }
    NOTE_COUNT = b.count;
    memcpy(NOTES, b.items, sizeof(NOTES));
    for (int i = 0; i < NOTE_COUNT; i++) NOTES[i].text[sizeof(NOTES[i].text) - 1] = 0;
}

void notes_changed(void)
{
    if (NOTE_COUNT < 0) NOTE_COUNT = 0;
    if (NOTE_COUNT > NOTE_MAX) NOTE_COUNT = NOTE_MAX;
    notes_blob_t b = {.count = (uint8_t)NOTE_COUNT};
    memcpy(b.items, NOTES, sizeof(b.items));
    svc_kv_save("notes", &b, sizeof(b));
    bus_emit(EVT_NOTES, NULL);
}

typedef struct {
    uint8_t count;
    webhook_t items[WEBHOOK_MAX];
} webhooks_blob_t;

webhook_t WEBHOOKS[WEBHOOK_MAX];
int WEBHOOK_COUNT;

void webhooks_load(void)
{
    webhooks_blob_t b;
    if (!svc_kv_load("hooks", &b, sizeof(b)) || b.count > WEBHOOK_MAX) {
        WEBHOOK_COUNT = 0;
        memset(WEBHOOKS, 0, sizeof(WEBHOOKS));
        return;
    }
    WEBHOOK_COUNT = b.count;
    memcpy(WEBHOOKS, b.items, sizeof(WEBHOOKS));
    for (int i = 0; i < WEBHOOK_COUNT; i++) {
        WEBHOOKS[i].label[sizeof(WEBHOOKS[i].label) - 1] = 0;
        WEBHOOKS[i].url[sizeof(WEBHOOKS[i].url) - 1] = 0;
    }
}

void webhooks_changed(void)
{
    if (WEBHOOK_COUNT < 0) WEBHOOK_COUNT = 0;
    if (WEBHOOK_COUNT > WEBHOOK_MAX) WEBHOOK_COUNT = WEBHOOK_MAX;
    webhooks_blob_t b = {.count = (uint8_t)WEBHOOK_COUNT};
    memcpy(b.items, WEBHOOKS, sizeof(b.items));
    svc_kv_save("hooks", &b, sizeof(b));
    bus_emit(EVT_WEBHOOK, NULL);
}

typedef struct {
    uint8_t version;
    uint8_t count;
    radio_station_t items[RADIO_MAX];
} radio_blob_t;

radio_station_t RADIO_STATIONS[RADIO_MAX];
int RADIO_COUNT;

static void radio_defaults(void)
{
    static const radio_station_t defs[] = {
        {"Groove Salad", "Ambient", "https://ice1.somafm.com/groovesalad-128-mp3"},
        {"Drone Zone", "Space", "https://ice1.somafm.com/dronezone-128-mp3"},
        {"DEF CON Radio", "Electronic", "https://ice1.somafm.com/defcon-128-mp3"},
        {"Sonic Universe", "Nu Jazz", "https://ice1.somafm.com/sonicuniverse-128-mp3"},
    };
    memset(RADIO_STATIONS, 0, sizeof(RADIO_STATIONS));
    RADIO_COUNT = (int)(sizeof(defs) / sizeof(defs[0]));
    memcpy(RADIO_STATIONS, defs, sizeof(defs));
}

void radio_stations_load(void)
{
    radio_blob_t b;
    if (!svc_kv_load("radio", &b, sizeof(b)) || b.version != 1 || b.count > RADIO_MAX) {
        radio_defaults();
        return;
    }
    RADIO_COUNT = b.count;
    memcpy(RADIO_STATIONS, b.items, sizeof(RADIO_STATIONS));
    for (int i = 0; i < RADIO_COUNT; i++) {
        RADIO_STATIONS[i].name[sizeof(RADIO_STATIONS[i].name) - 1] = 0;
        RADIO_STATIONS[i].genre[sizeof(RADIO_STATIONS[i].genre) - 1] = 0;
        RADIO_STATIONS[i].url[sizeof(RADIO_STATIONS[i].url) - 1] = 0;
    }
}

void radio_stations_changed(void)
{
    if (RADIO_COUNT < 0) RADIO_COUNT = 0;
    if (RADIO_COUNT > RADIO_MAX) RADIO_COUNT = RADIO_MAX;
    radio_blob_t b = {.version = 1, .count = (uint8_t)RADIO_COUNT};
    memcpy(b.items, RADIO_STATIONS, sizeof(b.items));
    svc_kv_save("radio", &b, sizeof(b));
    bus_emit(EVT_RADIO, NULL);
}

/* -------------------------------------------------------------- formatting */

void fmt_clock(char *buf, size_t len, const struct tm *t, bool seconds)
{
    int h = t->tm_hour;
    if (!CFG.clock_24h) {
        h %= 12;
        if (h == 0) h = 12;
    }
    if (seconds) snprintf(buf, len, CFG.clock_24h ? "%02d:%02d:%02d" : "%d:%02d:%02d", h, t->tm_min, t->tm_sec);
    else snprintf(buf, len, CFG.clock_24h ? "%02d:%02d" : "%d:%02d", h, t->tm_min);
}

const char *fmt_ampm(const struct tm *t)
{
    if (CFG.clock_24h) return "";
    return t->tm_hour < 12 ? "AM" : "PM";
}
