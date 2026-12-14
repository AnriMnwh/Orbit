/* Orbit core: shared types, device state and the event bus.
 *
 * Everything in core/, ui/ and apps/ is portable C on top of LVGL. It runs
 * unchanged on the watch and in the desktop simulator (sim/), and it only
 * ever runs on the LVGL thread. Hardware lives behind core/svc.h.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "lvgl.h"

#define ORBIT_VERSION "2.2.0"
#define SCR 466 /* round 466 x 466 panel */
#define SCR_C (SCR / 2)
#define ACCENT_COUNT 8

/* ------------------------------------------------------------------ events */

typedef enum {
    EVT_SECOND,   /* once a second while the display is active */
    EVT_MINUTE,   /* minute rolled over (also fires in always-on mode) */
    EVT_BATTERY,
    EVT_LINK,     /* Bluetooth link changed */
    EVT_WIFI,
    EVT_MEDIA,
    EVT_NOTIF,    /* data: notif_t* when one just arrived, else NULL */
    EVT_CALL,
    EVT_GPS,
    EVT_WEATHER,
    EVT_CAMERA,
    EVT_AGENT,
    EVT_PHOTOS,   /* photo library changed */
    EVT_TILE,     /* a map tile finished loading */
    EVT_SETTINGS,
    EVT_DISPLAY,  /* display power state changed */
    EVT_MACROS,
    EVT_AGENDA,   /* the calendar entries from the phone changed */
    EVT_OTA,      /* firmware update progress changed */
    EVT_NOTES,    /* synced checklist changed */
    EVT_MEMOS,    /* voice memos state/list changed */
    EVT_WEBHOOK,  /* smart-home webhook finished */
    EVT_HALATION, /* Halation32 XIAO camera state/frame updated */
    EVT_RADIO,    /* Internet Radio status, track, or station list changed */
} evt_t;

typedef void (*bus_cb_t)(evt_t e, void *data, void *user);

void bus_emit(evt_t e, void *data);
/* Subscribes until `owner` is deleted, so screens never leak subscriptions. */
void bus_watch(lv_obj_t *owner, bus_cb_t cb, void *user);

/* ------------------------------------------------------------------- state */

typedef struct {
    int percent; /* -1 when unknown */
    bool charging;
    bool plugged;
} batt_t;

typedef enum { LINK_OFF, LINK_WAITING, LINK_CONNECTED } link_status_t;
typedef enum { PEER_NONE, PEER_IPHONE, PEER_ANDROID, PEER_KEYS } peer_kind_t;

typedef struct {
    link_status_t status;
    peer_kind_t peer;
    bool keys_mode; /* acting as a Bluetooth keyboard instead of a phone companion */
    bool app;       /* the Orbit phone app is on the other end (richer than Gadgetbridge) */
    char name[32];
} link_t;

typedef struct {
    bool connected;
    bool setup_mode; /* hosting its own hotspot for first-time setup */
    char ssid[33];
    char ip[16];
    char setup_pass[12]; /* password of the setup hotspot, new each time */
    bool joining;        /* trying a network chosen on the watch */
    bool failed;         /* that attempt did not work (wrong password, out of range) */
    bool web_active;     /* setup HTTP server is currently running */
    char web_pin[8];     /* 6-digit session PIN for the setup page */
} wifi_t;

#define WIFI_SCAN_MAX 12
typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secure;
} wifi_net_t;

typedef struct {
    bool valid;
    bool playing;
    char title[64];
    char artist[48];
    char album[48];
    int position_s; /* position when `stamp_ms` was taken */
    int duration_s; /* 0 when unknown */
    int volume;     /* 0..100, -1 when unknown */
    uint32_t stamp_ms;
    /* Extras the Orbit phone app reports. Gadgetbridge and iPhones leave them clear. */
    char app[20];   /* which player, e.g. "Spotify" */
    bool shuffle, repeat;
    bool can_seek, can_shuffle, can_repeat, can_like;
    bool has_art;   /* svc_album_art() has a picture for this track */
} media_t;

#define NOTIF_MAX 16
typedef struct {
    uint32_t id;
    char app[24];
    char title[48];
    char body[160];
    time_t when;
    bool no_reply; /* the phone says this one cannot take a typed reply */
} notif_t;

typedef struct {
    bool active;
    char who[40];
} call_t;

typedef struct {
    bool fix;
    double lat, lon;
    float speed_kmh;
    float course;
    uint32_t stamp_ms;
} gps_t;

#define WEATHER_CITIES_MAX 3
#define WEATHER_HOURS 12
typedef struct {
    bool valid;
    char city[24];
    int temp_c, hi_c, lo_c;
    int feels_c;
    int humidity;          /* 0..100 %, -1 unknown */
    int wind_kmh;          /* >= 0, -1 unknown */
    int pressure_hpa;      /* e.g. 1013, 0 unknown */
    int8_t pressure_trend; /* -1 falling, 0 steady, +1 rising */
    uint8_t code;          /* WMO weather code */
    uint8_t hour_count;    /* 0..WEATHER_HOURS */
    uint8_t hour_start;    /* 0..23 starting hour of hour_temp[0] */
    int8_t hour_temp[WEATHER_HOURS];
    uint8_t hour_pop[WEATHER_HOURS]; /* 0..100 precip probability */
    char text[24];
} weather_t;

typedef enum { CAM_OFF, CAM_CONNECTING, CAM_READY, CAM_ERROR } cam_status_t;
typedef struct {
    cam_status_t status;
    bool recording;
    int battery; /* 0..100, -1 unknown */
    int shots_left;
    char model[24];
    char note[48];
} cam_t;

/* Halation32 XIAO ESP32S3 Sense remote mirror (zero processing or storage on Orbit). */
#define HAL_CAT_MAX   36
#define HAL_ROLLS_MAX 24
#define HAL_GAL_MAX   48

typedef enum { HAL_OFF, HAL_CONNECTING, HAL_READY, HAL_ERROR } hal_status_t;

typedef struct {
    uint8_t  idx;
    uint8_t  is_digital;
    uint8_t  type;       /* 0=color_neg,1=cine,2=slide,3=bw,4=instant,5=digital */
    uint8_t  default_lab;
    uint8_t  default_aspect;
    uint8_t  roll_len;
    uint8_t  is_mono;
    uint16_t iso;
    uint32_t c1, c2, ct; /* Box-End livery colors */
    char     name[24];
    char     maker[20];
} hal_cat_item_t;

typedef struct {
    char     id[16];
    char     name[24];
    uint8_t  look_idx;
    uint8_t  shots;
    uint8_t  length;
    uint8_t  rewound;
    uint8_t  developed;
    uint8_t  lab;
    uint32_t color;
} hal_roll_item_t;

typedef struct {
    char day[16];
    int  count;
} hal_inst_day_t;

typedef struct {
    char name[20];
    char full[80];
    char thumb[80];
} hal_gal_item_t;

typedef struct {
    hal_status_t status;
    char note[56];
    bool cam_ok;
    bool sd_ok;
    bool luts_ok;
    uint32_t sd_free_mb;
    char sensor[16];

    /* Active film / digital camera state from XIAO */
    int      look_idx;
    bool     is_digital;
    bool     is_mono;
    uint8_t  look_type;
    uint16_t look_iso;
    uint32_t color, color2, color_text;
    char     look_name[24];
    char     look_maker[20];

    bool has_roll;
    char roll_id[16];
    int  roll_shots;
    int  roll_length;
    bool roll_full_prompt; /* true right after the final frame of a roll is shot */

    /* Live sensor settings */
    int8_t  ev;       /* -2..+2 */
    uint8_t wb;       /* 0..4 */
    uint8_t aspect;   /* 0=3:2, 1=4:3, 2=1:1, 3=65:24 */
    uint8_t rotation; /* 0..3 */
    uint8_t fit;      /* 0=fill, 1=letterbox */
    uint8_t dbord;    /* digital watermark border */
    uint8_t ddate;    /* digital date stamp */

    bool shutter_busy;
    bool dev_active;
    char dev_roll_id[16];
    int  dev_done;
    int  dev_total;

    /* Dynamic catalog & remote SD lists (allocated in PSRAM, freed on unlink) */
    hal_cat_item_t  *cat;
    int              cat_count;
    int              film_count;
    hal_roll_item_t *rolls;
    int              roll_count;
    hal_inst_day_t  *inst_days;
    int              inst_day_count;
    hal_gal_item_t  *gallery;
    int              gallery_count;
    char             gallery_group[24];

    uint32_t vf_seq;       /* increments on every live viewfinder frame */
    uint32_t preview_seq;  /* increments when a remote gallery 466x466 preview arrives */
    bool     preview_busy;
    char     toast[48];    /* one-shot status toast from worker */
} halation_t;

typedef enum { AGENT_IDLE, AGENT_LISTENING, AGENT_THINKING, AGENT_SPEAKING, AGENT_ERROR } agent_status_t;
typedef struct {
    agent_status_t status;
    float level; /* live audio level 0..1, drives the animation */
    char heard[160];
    char reply[480];
    char error[80];
} agent_t;

#define RADIO_BANDS 16
typedef enum { RADIO_OFF, RADIO_CONNECTING, RADIO_PLAYING, RADIO_ERROR } radio_status_t;
typedef struct {
    radio_status_t status;
    int station_idx; /* -1 when none selected */
    char station[24];
    char track[64];
    char error[44];
} radio_t;

/* One calendar entry, sent by the Orbit phone app. */
#define AGENDA_MAX 64   /* how many upcoming entries the watch holds, and */
#define AGENDA_DAYS 30  /* how far ahead they reach: the phone is told both */
#define DAY_MAX 12      /* entries held for the one day open in Calendar */
#define BUSY_MONTHS 3   /* months whose busy days are remembered */
typedef struct {
    time_t start, end; /* UTC seconds */
    bool all_day;
    char title[64];
    char place[48];
} agenda_item_t;

/* Quick replies chosen in the phone app. */
#define REPLY_MAX 5
#define REPLY_LEN 48

typedef enum { DISPLAY_ACTIVE, DISPLAY_AOD, DISPLAY_OFF } display_state_t;

typedef struct {
    batt_t batt;
    link_t link;
    wifi_t wifi;
    media_t media;
    notif_t notifs[NOTIF_MAX]; /* newest first */
    int notif_count;
    call_t call;
    gps_t gps;
    weather_t weather;
    weather_t weather_cities[WEATHER_CITIES_MAX];
    int weather_city_count;
    cam_t cam;
    halation_t hal;
    agent_t agent;
    uint32_t steps;
    display_state_t display;
    /* Until the power button is pressed: */
    bool theatre;    /* display stays dark */
    bool touch_lock; /* touches are ignored */
    /* Networks found by the last svc_wifi_scan(), strongest first. */
    wifi_net_t scan[WIFI_SCAN_MAX];
    int scan_count;
    bool scanning;
    /* From the Orbit phone app. The calendar and replies outlive the
     * connection; the phone's battery is forgotten when it goes away. */
    agenda_item_t *agenda; /* AGENDA_MAX of them, soonest first; in external RAM */
    int agenda_count;
    bool agenda_known; /* the phone has sent its calendar at least once */
    /* For the Calendar app, both asked of the phone when looked at: which
     * days of a month have something on (bit n is day n; newest month first,
     * year 0 when unused), and the entries of the one day that is open. */
    struct {
        uint16_t year;
        uint8_t month;
        uint32_t days;
    } busy[BUSY_MONTHS];
    struct {
        uint16_t year;
        uint8_t month, day;
        bool known; /* the phone has answered for this day */
        int count;
        agenda_item_t *items; /* DAY_MAX of them */
    } day;
    struct {
        bool known;
        int percent;
        bool charging;
    } phone; /* the phone's own battery */
    char replies[REPLY_MAX][REPLY_LEN];
    int reply_count; /* 0: offer the built-in replies */
    struct {
        bool active;
        uint8_t pct;
        bool ble;
        bool verifying;
    } ota;
    struct {
        bool recording;
        int playing; /* -1 = stopped, else index */
        uint16_t rec_sec;
        int count;
        struct {
            char name[16];
            uint16_t seconds;
        } items[8];
    } memo;
    struct {
        bool busy;
        bool ok;
        char msg[44];
    } webhook;
    radio_t radio;
} orbit_state_t;

extern orbit_state_t S;

void notif_push(const notif_t *n);
void notif_remove(uint32_t id);
void notif_clear(void);

/* ---------------------------------------------------------------- settings */

enum { FACE_DIGITAL, FACE_ANALOG, FACE_MODULAR, FACE_PHOTO, FACE_MINIMAL, FACE_CUSTOM, FACE_COUNT };
enum { AOD_OFF, AOD_CLOCK, AOD_PHOTOS, AOD_COUNT };
/* What the two complication slots on a watch face show. */
enum { COMP_BATTERY, COMP_STEPS, COMP_WEATHER, COMP_DAY, COMP_PET, COMP_AGENDA, COMP_NONE, COMP_COUNT };
/* Tiles beside the watch face. 0 ends the list. */
enum { TILE_NONE, TILE_MUSIC, TILE_ACTIVITY, TILE_WEATHER, TILE_TIMER, TILE_ALARM, TILE_PET, TILE_AGENDA, TILE_KINDS };
#define TILE_SLOTS 6

typedef struct {
    uint8_t version;
    uint8_t brightness;       /* 5..100 */
    uint8_t face;
    uint8_t aod_mode;
    uint8_t timeout_s;        /* seconds of inactivity before the display rests */
    uint8_t raise_to_wake;
    uint8_t dnd;
    uint8_t clock_24h;
    uint8_t accent;           /* index into the accent palette */
    uint8_t photo_minutes;    /* minutes each photo stays up in always-on mode */
    uint8_t sound;
    uint8_t bedtime;          /* display stays dark and silent until a button is pressed */
    int16_t tz_minutes;       /* local time offset from UTC */
    uint8_t saver;            /* battery saver: no always-on, no raise to wake, dimmer */
    uint8_t comp_left, comp_right;
    uint8_t tiles[TILE_SLOTS]; /* first one sits left of the watch face, the rest to the right */
    uint8_t setup_done;       /* the first-boot setup has been completed */
    uint8_t volume;           /* speaker volume, 0..100 */
    uint8_t previews;         /* new notifications take over the screen briefly */
    uint8_t charge_limit;     /* battery health: cap charging at 80% */
    uint8_t custom_face;      /* active slot in CUSTOM_FACES[] when face == FACE_CUSTOM */
    uint16_t step_goal;
    uint8_t face_order[FACE_COUNT]; /* visible watch faces in order; 0xFF ends/unused */
    uint8_t face_style[FACE_COUNT]; /* 0..2 style variant per face */
    uint8_t grid_launcher;          /* 0 = alphabetical list, 1 = compact grid */
    uint8_t theme_light;            /* 0 = Dark (AMOLED black), 1 = Light (Metro white) */
    uint8_t wrist_flick;            /* 1 = flick wrist to dismiss peek / next track */
    uint8_t nightstand;             /* 1 = bedside clock when resting on USB power */
} settings_t;

extern settings_t CFG;

void settings_load(void);
void settings_changed(void); /* persists and tells the UI */

/* ------------------------------------------------------------------ macros */

enum { MACRO_KEYS, MACRO_TEXT, MACRO_MEDIA };
#define MACRO_MAX 14
typedef struct {
    char label[12];
    uint8_t type;
    uint8_t mods;    /* HID modifier bits: 1 ctrl, 2 shift, 4 alt, 8 gui */
    uint8_t key;     /* HID usage id */
    uint16_t usage;  /* consumer usage for MACRO_MEDIA */
    char text[48];
} macro_t;

extern macro_t MACROS[MACRO_MAX];
void macros_load(void);
void macros_changed(void);
void macro_fire(int index);

/* ----------------------------------------------------------- custom faces */

#define CUSTOM_FACE_MAX 6
enum {
    CF_STYLE_DIGITAL = 0,
    CF_STYLE_COMPACT,
    CF_STYLE_ANALOG,
    CF_STYLE_MINIMAL,
    CF_STYLE_LCD,
    CF_STYLE_NEON,
    CF_STYLE_FLIP,
    CF_STYLE_DOT,
    CF_STYLE_COMET,
    CF_STYLE_COUNT
};
enum { CF_FX_NONE = 0, CF_FX_STARS, CF_FX_METEORS, CF_FX_GRID, CF_FX_HALO, CF_FX_COUNT };
enum { CF_RIM_NONE = 0, CF_RIM_DATE, CF_RIM_BATTERY, CF_RIM_STEPS, CF_RIM_WEATHER, CF_RIM_TEXT, CF_RIM_COUNT };

typedef struct {
    char name[16];
    uint8_t style;       /* CF_STYLE_* */
    uint8_t accent;      /* index into accent palette (used when accent_hex == 0) */
    uint8_t photo_idx;   /* 0 = solid bg_hex, 1..N = 1-based photo index */
    uint8_t show_date;
    uint8_t show_comps;
    uint8_t fx;          /* CF_FX_* backdrop effect */
    uint8_t show_sec;    /* 1 = show seconds / live second indicator */
    uint8_t rim_bind;    /* CF_RIM_* top curved bezel text */
    int8_t clock_x;      /* -60..60 px offset */
    int8_t clock_y;      /* -70..70 px offset */
    int8_t date_x;       /* -60..60 px offset */
    int8_t date_y;       /* -80..80 px offset */
    int8_t comp_y;       /* -80..45 px offset */
    uint8_t clock_scale; /* 70..120 percent (0 = 100%) */
    uint32_t bg_hex;     /* solid background colour when photo_idx == 0 */
    uint32_t accent_hex; /* 0 = palette[accent], else 0x01RRGGBB custom hex */
    char rim_text[24];   /* custom curved bezel label when rim_bind == CF_RIM_TEXT */
} custom_face_t;

extern custom_face_t CUSTOM_FACES[CUSTOM_FACE_MAX];
extern int CUSTOM_FACE_COUNT;
extern uint32_t CUSTOM_FACES_GEN;
void custom_faces_load(void);
void custom_faces_changed(void);
void custom_faces_preview(const custom_face_t *face);
void custom_faces_preview_end(void);
bool custom_face_is_previewing(void);
const custom_face_t *custom_face_active(void);

/* ----------------------------------------------------- checklists & hooks */

#define NOTE_MAX 16
typedef struct {
    char text[40];
    uint8_t done;
} note_item_t;

extern note_item_t NOTES[NOTE_MAX];
extern int NOTE_COUNT;
void notes_load(void);
void notes_changed(void);

#define WEBHOOK_MAX 6
typedef struct {
    char label[16];
    char url[128];
    uint8_t method; /* 0 = POST, 1 = GET */
} webhook_t;

extern webhook_t WEBHOOKS[WEBHOOK_MAX];
extern int WEBHOOK_COUNT;
void webhooks_load(void);
void webhooks_changed(void);

#define RADIO_MAX 12
typedef struct {
    char name[24];
    char genre[16];
    char url[128];
} radio_station_t;

extern radio_station_t RADIO_STATIONS[RADIO_MAX];
extern int RADIO_COUNT;
void radio_stations_load(void);
void radio_stations_changed(void);

/* ------------------------------------------------------------------- misc */

void orbit_boot(void); /* load settings + build the UI; call with LVGL ready */
void fmt_clock(char *buf, size_t len, const struct tm *t, bool seconds);
const char *fmt_ampm(const struct tm *t); /* "" in 24 h mode */
