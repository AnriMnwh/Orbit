/* Halation32 XIAO ESP32S3 Sense thin client for Orbit watch.
 *
 * Strict separation:
 *   - ZERO image processing on Orbit (only decodes incoming ready-to-display JPEGs).
 *   - ZERO automatic storage on Orbit (only saves a single XIAO-resized 466x466
 *     JPEG into /data/photos when the user explicitly taps "Save to Watch").
 *   - Joins the XIAO "Halation32" Wi-Fi hotspot via net_join_camera() and restores
 *     Orbit's normal Wi-Fi cleanly when the app closes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_jpeg_common.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

#include "http.h"
#include "platform.h"

static const char *TAG = "halation";

#define HAL_AP_SSID     "Halation32"
#define HAL_AP_DEF_PASS "halation32"
#define HAL_MAX_JPG     (180 * 1024)

enum {
    JOB_LINK = 1,
    JOB_UNLINK,
    JOB_SHUTTER,
    JOB_LOAD,
    JOB_SET,
    JOB_REWIND,
    JOB_DEVELOP,
    JOB_ROLLS,
    JOB_GALLERY,
    JOB_FETCH_PHOTO,
    JOB_SAVE_PHOTO,
    JOB_POLL_STATE,
};

typedef struct {
    int  cmd;
    int  a, b, c, d, e, f, g, h, i;
    char s1[80];
} hal_job_t;

static QueueHandle_t s_jobs;
static SemaphoreHandle_t s_fb_mux;
static volatile bool s_cancel;
static volatile bool s_linked;
static volatile bool s_want_stream;
static volatile bool s_stream_running;
static char s_base[40];       /* "http://192.168.4.1" */
static char s_stream_url[56]; /* "http://192.168.4.1:81/stream" */

/* Double-buffered live viewfinder RGB565 frame in PSRAM (allocated only while linked) */
static uint16_t *s_vf_buf[2];
static lv_image_dsc_t s_vf_dsc[2];
static int s_vf_front;
static uint32_t s_vf_seq;

/* Remote gallery 466x466 display-only preview buffer in PSRAM (freed on unlink) */
static uint16_t *s_prev_buf;
static lv_image_dsc_t s_prev_dsc;
static uint32_t s_prev_seq;
static uint8_t *s_prev_jpg;
static size_t s_prev_jpg_len;
static char s_prev_path[80];

/* Worker-owned mirror pushed atomically to S.hal on the LVGL thread */
static halation_t s_st;

/* --------------------------------------------------------------- UI bridge */

static void hal_apply_ui(void *arg)
{
    halation_t *snap = arg;
    /* Preserve dynamic pointers already owned by s_st */
    S.hal = *snap;
    free(snap);
    bus_emit(EVT_HALATION, NULL);
}

static void publish_state(const char *toast)
{
    if (toast) strlcpy(s_st.toast, toast, sizeof(s_st.toast));
    halation_t *snap = heap_caps_malloc(sizeof(*snap), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!snap) return;
    *snap = s_st;
    s_st.toast[0] = 0;
    s_st.roll_full_prompt = false;
    if (!ui_post(hal_apply_ui, snap)) free(snap);
}

static void vf_notify_ui(void *arg)
{
    LV_UNUSED(arg);
    S.hal.vf_seq = s_vf_seq;
    bus_emit(EVT_HALATION, NULL);
}

/* ------------------------------------------------------------------- HTTP */

static bool api_call(const char *path, const char *post_json, http_reply_t *out, int timeout_ms)
{
    char url[192];
    snprintf(url, sizeof(url), "%s%s", s_base, path);
    http_request_t q = {
        .url = url,
        .body = post_json,
        .body_len = post_json ? strlen(post_json) : 0,
        .content_type = post_json ? "application/json" : NULL,
        .timeout_ms = timeout_ms ? timeout_ms : 6000,
    };
    http_reply_t r = {.max = out && out->max ? out->max : 32 * 1024};
    int code = http_request(&q, &r);
    bool ok = (code == 200 && r.data != NULL);
    if (!ok) ESP_LOGW(TAG, "%s -> HTTP %d", path, code);
    if (out) *out = r;
    else http_free(&r);
    return ok;
}

static void parse_state_json(const char *txt)
{
    cJSON *j = cJSON_Parse(txt);
    if (!j) return;
    cJSON *it;
    if ((it = cJSON_GetObjectItem(j, "cam_ok"))) s_st.cam_ok = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "sd_ok"))) s_st.sd_ok = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "luts_ok"))) s_st.luts_ok = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "sd_free_mb")) && cJSON_IsNumber(it)) s_st.sd_free_mb = (uint32_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "sensor")) && cJSON_IsString(it)) strlcpy(s_st.sensor, it->valuestring, sizeof(s_st.sensor));

    if ((it = cJSON_GetObjectItem(j, "look_idx")) && cJSON_IsNumber(it)) s_st.look_idx = it->valueint;
    if ((it = cJSON_GetObjectItem(j, "is_digital"))) s_st.is_digital = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "is_mono"))) s_st.is_mono = cJSON_IsTrue(it);
    if ((it = cJSON_GetObjectItem(j, "look_type")) && cJSON_IsNumber(it)) s_st.look_type = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "look_iso")) && cJSON_IsNumber(it)) s_st.look_iso = (uint16_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "color")) && cJSON_IsNumber(it)) s_st.color = (uint32_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "color2")) && cJSON_IsNumber(it)) s_st.color2 = (uint32_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "color_text")) && cJSON_IsNumber(it)) s_st.color_text = (uint32_t)it->valuedouble;
    if ((it = cJSON_GetObjectItem(j, "look_name")) && cJSON_IsString(it)) strlcpy(s_st.look_name, it->valuestring, sizeof(s_st.look_name));
    if ((it = cJSON_GetObjectItem(j, "look_maker")) && cJSON_IsString(it)) strlcpy(s_st.look_maker, it->valuestring, sizeof(s_st.look_maker));

    if ((it = cJSON_GetObjectItem(j, "ev")) && cJSON_IsNumber(it)) s_st.ev = (int8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "wb")) && cJSON_IsNumber(it)) s_st.wb = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "aspect")) && cJSON_IsNumber(it)) s_st.aspect = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "rotation")) && cJSON_IsNumber(it)) s_st.rotation = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "fit")) && cJSON_IsNumber(it)) s_st.fit = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "dbord")) && cJSON_IsNumber(it)) s_st.dbord = (uint8_t)it->valueint;
    if ((it = cJSON_GetObjectItem(j, "ddate")) && cJSON_IsNumber(it)) s_st.ddate = (uint8_t)it->valueint;

    s_st.has_roll = cJSON_IsTrue(cJSON_GetObjectItem(j, "has_roll"));
    cJSON *ro = cJSON_GetObjectItem(j, "roll");
    if (s_st.has_roll && ro) {
        if ((it = cJSON_GetObjectItem(ro, "id")) && cJSON_IsString(it)) strlcpy(s_st.roll_id, it->valuestring, sizeof(s_st.roll_id));
        if ((it = cJSON_GetObjectItem(ro, "shots")) && cJSON_IsNumber(it)) s_st.roll_shots = it->valueint;
        if ((it = cJSON_GetObjectItem(ro, "length")) && cJSON_IsNumber(it)) s_st.roll_length = it->valueint;
    }

    cJSON *dv = cJSON_GetObjectItem(j, "dev");
    if (dv) {
        s_st.dev_active = cJSON_IsTrue(cJSON_GetObjectItem(dv, "active"));
        if ((it = cJSON_GetObjectItem(dv, "roll_id")) && cJSON_IsString(it)) strlcpy(s_st.dev_roll_id, it->valuestring, sizeof(s_st.dev_roll_id));
        if ((it = cJSON_GetObjectItem(dv, "done")) && cJSON_IsNumber(it)) s_st.dev_done = it->valueint;
        if ((it = cJSON_GetObjectItem(dv, "total")) && cJSON_IsNumber(it)) s_st.dev_total = it->valueint;
    }
    cJSON_Delete(j);
}

static void fetch_catalog(void)
{
    http_reply_t r = {.max = 24 * 1024};
    if (!api_call("/api/catalog", NULL, &r, 5000)) return;
    cJSON *j = cJSON_Parse(r.data);
    http_free(&r);
    if (!j) return;

    cJSON *items = cJSON_GetObjectItem(j, "items");
    if (cJSON_IsArray(items)) {
        if (!s_st.cat) s_st.cat = heap_caps_calloc(HAL_CAT_MAX, sizeof(hal_cat_item_t), MALLOC_CAP_SPIRAM);
        int n = 0;
        cJSON *fc = cJSON_GetObjectItem(j, "films");
        s_st.film_count = fc && cJSON_IsNumber(fc) ? fc->valueint : 0;
        cJSON *el;
        cJSON_ArrayForEach(el, items) {
            if (n >= HAL_CAT_MAX) break;
            hal_cat_item_t *c = &s_st.cat[n++];
            memset(c, 0, sizeof(*c));
            cJSON *it;
            if ((it = cJSON_GetObjectItem(el, "idx"))) c->idx = (uint8_t)it->valueint;
            if ((it = cJSON_GetObjectItem(el, "dig"))) c->is_digital = cJSON_IsTrue(it) ? 1 : 0;
            if ((it = cJSON_GetObjectItem(el, "type"))) c->type = (uint8_t)it->valueint;
            if ((it = cJSON_GetObjectItem(el, "iso"))) c->iso = (uint16_t)it->valueint;
            if ((it = cJSON_GetObjectItem(el, "lab"))) c->default_lab = (uint8_t)it->valueint;
            if ((it = cJSON_GetObjectItem(el, "asp"))) c->default_aspect = (uint8_t)it->valueint;
            if ((it = cJSON_GetObjectItem(el, "rlen"))) c->roll_len = (uint8_t)it->valueint;
            if ((it = cJSON_GetObjectItem(el, "mono"))) c->is_mono = cJSON_IsTrue(it) ? 1 : 0;
            if ((it = cJSON_GetObjectItem(el, "c1"))) c->c1 = (uint32_t)it->valuedouble;
            if ((it = cJSON_GetObjectItem(el, "c2"))) c->c2 = (uint32_t)it->valuedouble;
            if ((it = cJSON_GetObjectItem(el, "ct"))) c->ct = (uint32_t)it->valuedouble;
            if ((it = cJSON_GetObjectItem(el, "name")) && cJSON_IsString(it)) strlcpy(c->name, it->valuestring, sizeof(c->name));
            if ((it = cJSON_GetObjectItem(el, "maker")) && cJSON_IsString(it)) strlcpy(c->maker, it->valuestring, sizeof(c->maker));
        }
        s_st.cat_count = n;
    }
    cJSON_Delete(j);
}

static void fetch_rolls(void)
{
    http_reply_t r = {.max = 16 * 1024};
    if (!api_call("/api/rolls", NULL, &r, 5000)) return;
    cJSON *j = cJSON_Parse(r.data);
    http_free(&r);
    if (!j) return;

    if (!s_st.rolls) s_st.rolls = heap_caps_calloc(HAL_ROLLS_MAX, sizeof(hal_roll_item_t), MALLOC_CAP_SPIRAM);
    if (!s_st.inst_days) s_st.inst_days = heap_caps_calloc(16, sizeof(hal_inst_day_t), MALLOC_CAP_SPIRAM);

    int rn = 0;
    cJSON *el;
    cJSON_ArrayForEach(el, cJSON_GetObjectItem(j, "rolls")) {
        if (rn >= HAL_ROLLS_MAX) break;
        hal_roll_item_t *o = &s_st.rolls[rn++];
        memset(o, 0, sizeof(*o));
        cJSON *it;
        if ((it = cJSON_GetObjectItem(el, "id")) && cJSON_IsString(it)) strlcpy(o->id, it->valuestring, sizeof(o->id));
        if ((it = cJSON_GetObjectItem(el, "name")) && cJSON_IsString(it)) strlcpy(o->name, it->valuestring, sizeof(o->name));
        if ((it = cJSON_GetObjectItem(el, "look_idx"))) o->look_idx = (uint8_t)it->valueint;
        if ((it = cJSON_GetObjectItem(el, "shots"))) o->shots = (uint8_t)it->valueint;
        if ((it = cJSON_GetObjectItem(el, "length"))) o->length = (uint8_t)it->valueint;
        if ((it = cJSON_GetObjectItem(el, "rewound"))) o->rewound = cJSON_IsTrue(it) ? 1 : 0;
        if ((it = cJSON_GetObjectItem(el, "developed"))) o->developed = cJSON_IsTrue(it) ? 1 : 0;
        if ((it = cJSON_GetObjectItem(el, "lab"))) o->lab = (uint8_t)it->valueint;
        if ((it = cJSON_GetObjectItem(el, "color"))) o->color = (uint32_t)it->valuedouble;
    }
    s_st.roll_count = rn;

    int dn = 0;
    cJSON_ArrayForEach(el, cJSON_GetObjectItem(j, "instant")) {
        if (dn >= 16) break;
        hal_inst_day_t *d = &s_st.inst_days[dn++];
        cJSON *it;
        if ((it = cJSON_GetObjectItem(el, "day")) && cJSON_IsString(it)) strlcpy(d->day, it->valuestring, sizeof(d->day));
        if ((it = cJSON_GetObjectItem(el, "count"))) d->count = it->valueint;
    }
    s_st.inst_day_count = dn;
    cJSON_Delete(j);
}

static void fetch_gallery(const char *group)
{
    char path[128];
    snprintf(path, sizeof(path), "/api/gallery?group=%.64s", group);
    http_reply_t r = {.max = 16 * 1024};
    if (!api_call(path, NULL, &r, 5000)) return;
    cJSON *j = cJSON_Parse(r.data);
    http_free(&r);
    if (!j) return;

    if (!s_st.gallery) s_st.gallery = heap_caps_calloc(HAL_GAL_MAX, sizeof(hal_gal_item_t), MALLOC_CAP_SPIRAM);
    int n = 0;
    cJSON *el;
    cJSON_ArrayForEach(el, cJSON_GetObjectItem(j, "photos")) {
        if (n >= HAL_GAL_MAX) break;
        hal_gal_item_t *p = &s_st.gallery[n++];
        memset(p, 0, sizeof(*p));
        cJSON *it;
        if ((it = cJSON_GetObjectItem(el, "name")) && cJSON_IsString(it)) strlcpy(p->name, it->valuestring, sizeof(p->name));
        if ((it = cJSON_GetObjectItem(el, "full")) && cJSON_IsString(it)) strlcpy(p->full, it->valuestring, sizeof(p->full));
        if ((it = cJSON_GetObjectItem(el, "thumb")) && cJSON_IsString(it)) strlcpy(p->thumb, it->valuestring, sizeof(p->thumb));
    }
    s_st.gallery_count = n;
    strlcpy(s_st.gallery_group, group, sizeof(s_st.gallery_group));
    cJSON_Delete(j);
}

/* ------------------------------------------- MJPEG Live Viewfinder Stream */

/* Decodes a live viewfinder JPEG into RGB565 and blits into double-buffered
 * 466x466 PSRAM buffer (2x pixel-double for 240x240 Fill, or centered 1:1 for
 * 320x240 Fit/Letterbox). Zero image processing — pure display blit! */
static bool decode_vf_frame(const uint8_t *jpg, size_t len)
{
    jpeg_dec_handle_t dec = NULL;
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) return false;

    jpeg_dec_io_t io = {.inbuf = (uint8_t *)jpg, .inbuf_len = (int)len};
    jpeg_dec_header_info_t info;
    if (jpeg_dec_parse_header(dec, &io, &info) != JPEG_ERR_OK ||
        info.width <= 0 || info.height <= 0 || info.width > 360 || info.height > 360) {
        jpeg_dec_close(dec);
        return false;
    }

    static uint16_t *s_tmp;
    static size_t s_tmp_cap;
    size_t need = (size_t)info.width * (size_t)info.height * 2;
    if (!s_tmp || s_tmp_cap < need) {
        if (s_tmp) jpeg_free_align(s_tmp);
        s_tmp = jpeg_calloc_align(need, 16);
        s_tmp_cap = s_tmp ? need : 0;
    }
    if (!s_tmp) {
        jpeg_dec_close(dec);
        return false;
    }

    io.outbuf = (uint8_t *)s_tmp;
    bool ok = (jpeg_dec_process(dec, &io) == JPEG_ERR_OK);
    jpeg_dec_close(dec);
    if (!ok) return false;

    int back = 1 - s_vf_front;
    if (!s_vf_buf[back]) s_vf_buf[back] = heap_caps_malloc(SCR * SCR * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_vf_buf[back]) return false;

    uint16_t *dst = s_vf_buf[back];
    int w = info.width, h = info.height;

    if (w <= 248 && h <= 248) {
        /* 2x integer pixel-double centered into 466x466 (fills entire round AMOLED!) */
        int sx0 = (w * 2 > SCR) ? (w * 2 - SCR) / 4 : 0;
        int sy0 = (h * 2 > SCR) ? (h * 2 - SCR) / 4 : 0;
        int dx0 = (w * 2 < SCR) ? (SCR - w * 2) / 2 : 0;
        int dy0 = (h * 2 < SCR) ? (SCR - h * 2) / 2 : 0;
        if (dx0 > 0 || dy0 > 0) memset(dst, 0, SCR * SCR * 2);

        for (int dy = dy0; dy + 1 < SCR; dy += 2) {
            int sy = sy0 + (dy - dy0) / 2;
            if (sy >= h) break;
            const uint16_t *srow = s_tmp + sy * w + sx0;
            uint16_t *d0 = dst + dy * SCR + dx0;
            uint16_t *d1 = d0 + SCR;
            int max_dx = (SCR - dx0) / 2;
            if (sx0 + max_dx > w) max_dx = w - sx0;
            for (int i = 0; i < max_dx; i++) {
                uint16_t px = srow[i];
                d0[2 * i] = d0[2 * i + 1] = px;
                d1[2 * i] = d1[2 * i + 1] = px;
            }
        }
    } else {
        /* 1:1 centered letterbox inside 466x466 (320x240 fits 100% unclipped inside round bezel!) */
        memset(dst, 0, SCR * SCR * 2);
        int ox = (SCR - w) / 2;
        int oy = (SCR - h) / 2;
        for (int y = 0; y < h; y++) {
            int dy = oy + y;
            if (dy < 0 || dy >= SCR) continue;
            int cw = w;
            int sx = 0, dx = ox;
            if (dx < 0) { sx = -dx; cw += dx; dx = 0; }
            if (dx + cw > SCR) cw = SCR - dx;
            if (cw > 0) memcpy(dst + dy * SCR + dx, s_tmp + y * w + sx, (size_t)cw * 2);
        }
    }

    xSemaphoreTake(s_fb_mux, portMAX_DELAY);
    s_vf_dsc[back] = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = SCR, .h = SCR, .stride = SCR * 2},
        .data_size = SCR * SCR * 2,
        .data = (const uint8_t *)dst,
    };
    s_vf_front = back;
    s_vf_seq++;
    xSemaphoreGive(s_fb_mux);

    ui_post(vf_notify_ui, NULL);
    return true;
}

static void stream_task(void *arg)
{
    LV_UNUSED(arg);
    uint8_t *rx = heap_caps_malloc(96 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *chunk = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rx || !chunk) {
        free(rx);
        free(chunk);
        s_stream_running = false;
        vTaskDelete(NULL);
        return;
    }

    while (s_linked && !s_cancel) {
        if (!s_want_stream || s_st.shutter_busy || s_st.dev_active) {
            vTaskDelay(pdMS_TO_TICKS(60));
            continue;
        }

        esp_http_client_config_t cfg = {
            .url = s_stream_url,
            .timeout_ms = 4000,
            .buffer_size = 4096,
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) {
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }
        if (esp_http_client_open(c, 0) != ESP_OK) {
            esp_http_client_cleanup(c);
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }
        esp_http_client_fetch_headers(c);

        /* Simple SOI (0xFF 0xD8) .. EOI (0xFF 0xD9) scanner over MJPEG stream */
        bool in_jpg = false;
        size_t jlen = 0;
        uint8_t prev = 0;

        while (s_linked && !s_cancel && s_want_stream && !s_st.shutter_busy && !s_st.dev_active) {
            int n = esp_http_client_read(c, (char *)chunk, 4096);
            if (n <= 0) break;
            for (int i = 0; i < n; i++) {
                uint8_t b = chunk[i];
                if (!in_jpg) {
                    if (prev == 0xFF && b == 0xD8) {
                        in_jpg = true;
                        rx[0] = 0xFF;
                        rx[1] = 0xD8;
                        jlen = 2;
                    }
                } else {
                    if (jlen < 96 * 1024) rx[jlen++] = b;
                    else { in_jpg = false; jlen = 0; }
                    if (prev == 0xFF && b == 0xD9) {
                        in_jpg = false;
                        if (jlen > 400) decode_vf_frame(rx, jlen);
                        jlen = 0;
                    }
                }
                prev = b;
            }
        }
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    free(rx);
    free(chunk);
    s_stream_running = false;
    vTaskDelete(NULL);
}

/* --------------------------------------------------- Main Command Worker */

static void sync_time_to_xiao(void)
{
    if (!svc_time_valid()) return;
    char body[64];
    snprintf(body, sizeof(body), "{\"utc\":%lld,\"tz\":%d}", (long long)svc_time(), (int)CFG.tz_minutes);
    api_call("/api/time", body, NULL, 3000);
}

static void link_up(void)
{
    char pass[33] = HAL_AP_DEF_PASS;
    nvs_handle_t h;
    if (nvs_open("secrets", NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(pass);
        if (nvs_get_str(h, "hal_pass", pass, &len) != ESP_OK || strlen(pass) < 8) {
            strlcpy(pass, HAL_AP_DEF_PASS, sizeof(pass));
        }
        nvs_close(h);
    }

    s_st.status = HAL_CONNECTING;
    strlcpy(s_st.note, "Joining Halation32 Wi-Fi...", sizeof(s_st.note));
    publish_state(NULL);

    bool joined = net_join_camera(HAL_AP_SSID, pass, &s_cancel);
    secure_zero(pass, sizeof(pass));
    if (!joined) {
        net_leave_camera();
        s_st.status = s_cancel ? HAL_OFF : HAL_ERROR;
        strlcpy(s_st.note, s_cancel ? "" : "Halation32 not found.\nPower on your XIAO Sense.", sizeof(s_st.note));
        publish_state(NULL);
        return;
    }

    esp_netif_ip_info_t ip = {0};
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (sta) esp_netif_get_ip_info(sta, &ip);
    if (ip.gw.addr) {
        snprintf(s_base, sizeof(s_base), "http://" IPSTR, IP2STR(&ip.gw));
        snprintf(s_stream_url, sizeof(s_stream_url), "http://" IPSTR ":81/stream", IP2STR(&ip.gw));
    } else {
        strlcpy(s_base, "http://192.168.4.1", sizeof(s_base));
        strlcpy(s_stream_url, "http://192.168.4.1:81/stream", sizeof(s_stream_url));
    }

    strlcpy(s_st.note, "Syncing Halation catalog...", sizeof(s_st.note));
    publish_state(NULL);

    sync_time_to_xiao();
    fetch_catalog();

    http_reply_t r = {.max = 8192};
    if (!api_call("/api/state", NULL, &r, 4000)) {
        net_leave_camera();
        s_st.status = HAL_ERROR;
        strlcpy(s_st.note, "XIAO did not respond", sizeof(s_st.note));
        publish_state(NULL);
        return;
    }
    parse_state_json(r.data);
    http_free(&r);

    s_linked = true;
    s_st.status = HAL_READY;
    s_st.note[0] = 0;
    publish_state(NULL);

    if (!s_stream_running) {
        s_stream_running = true;
        if (xTaskCreateWithCaps(stream_task, "hal-vf", 6144, NULL, 3, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
            s_stream_running = false;
        }
    }
}

static void link_down(void)
{
    s_linked = false;
    s_want_stream = false;
    for (int i = 0; i < 30 && s_stream_running; i++) vTaskDelay(pdMS_TO_TICKS(50));
    net_leave_camera();

    /* Release temporary PSRAM buffers cleanly when Halation closes */
    xSemaphoreTake(s_fb_mux, portMAX_DELAY);
    for (int i = 0; i < 2; i++) { free(s_vf_buf[i]); s_vf_buf[i] = NULL; }
    if (s_prev_buf) { jpeg_free_align(s_prev_buf); s_prev_buf = NULL; }
    free(s_prev_jpg); s_prev_jpg = NULL; s_prev_jpg_len = 0; s_prev_path[0] = 0;
    xSemaphoreGive(s_fb_mux);

    free(s_st.cat); s_st.cat = NULL; s_st.cat_count = 0;
    free(s_st.rolls); s_st.rolls = NULL; s_st.roll_count = 0;
    free(s_st.inst_days); s_st.inst_days = NULL; s_st.inst_day_count = 0;
    free(s_st.gallery); s_st.gallery = NULL; s_st.gallery_count = 0;
    s_st.status = HAL_OFF;
    s_st.note[0] = 0;
    publish_state(NULL);
}

static void fetch_remote_preview(const char *rel_path)
{
    s_st.preview_busy = true;
    publish_state(NULL);

    char url[160];
    snprintf(url, sizeof(url), "/api/photo?path=%s", rel_path);
    http_reply_t r = {.max = HAL_MAX_JPG};
    bool ok = api_call(url, NULL, &r, 8000);
    if (ok && r.len > 200) {
        if (!s_prev_buf) s_prev_buf = jpeg_calloc_align(SCR * SCR * 2, 16);
        if (s_prev_buf && jpeg_to_rgb565((const uint8_t *)r.data, r.len, SCR, SCR, s_prev_buf)) {
            xSemaphoreTake(s_fb_mux, portMAX_DELAY);
            s_prev_dsc = (lv_image_dsc_t){
                .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = SCR, .h = SCR, .stride = SCR * 2},
                .data_size = SCR * SCR * 2,
                .data = (const uint8_t *)s_prev_buf,
            };
            s_prev_seq++;
            /* Keep raw bytes in volatile RAM only so an explicit Save tap doesn't need to re-fetch */
            free(s_prev_jpg);
            s_prev_jpg = heap_caps_malloc(r.len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (s_prev_jpg) {
                memcpy(s_prev_jpg, r.data, r.len);
                s_prev_jpg_len = r.len;
                strlcpy(s_prev_path, rel_path, sizeof(s_prev_path));
            }
            xSemaphoreGive(s_fb_mux);
        }
    }
    http_free(&r);
    s_st.preview_busy = false;
    s_st.preview_seq = s_prev_seq;
    publish_state(NULL);
}

static void worker_task(void *arg)
{
    LV_UNUSED(arg);
    hal_job_t j;
    for (;;) {
        uint32_t wait_ms = (s_linked && s_st.dev_active) ? 600 : 3000;
        if (xQueueReceive(s_jobs, &j, pdMS_TO_TICKS(wait_ms)) != pdTRUE) {
            if (s_linked && (s_st.dev_active || !s_want_stream)) {
                http_reply_t r = {.max = 8192};
                if (api_call("/api/state", NULL, &r, 3000)) {
                    bool was_dev = s_st.dev_active;
                    parse_state_json(r.data);
                    http_free(&r);
                    if (was_dev && !s_st.dev_active) {
                        fetch_rolls();
                        publish_state("Roll developed!");
                    } else {
                        publish_state(NULL);
                    }
                }
            }
            continue;
        }

        if (j.cmd == JOB_LINK) {
            if (!s_linked) link_up();
        } else if (j.cmd == JOB_UNLINK) {
            if (s_linked || s_st.status != HAL_OFF) link_down();
        } else if (!s_linked) {
            continue;
        } else if (j.cmd == JOB_SHUTTER) {
            s_st.shutter_busy = true;
            publish_state(NULL);
            http_reply_t r = {.max = 4096};
            bool ok = api_call("/api/shutter", "{}", &r, 15000);
            bool roll_full = false;
            if (ok && r.data) {
                cJSON *res = cJSON_Parse(r.data);
                if (res) {
                    roll_full = cJSON_IsTrue(cJSON_GetObjectItem(res, "roll_full"));
                    cJSON_Delete(res);
                }
            }
            http_free(&r);
            http_reply_t sr = {.max = 8192};
            if (api_call("/api/state", NULL, &sr, 4000)) {
                parse_state_json(sr.data);
                http_free(&sr);
            }
            s_st.shutter_busy = false;
            s_st.roll_full_prompt = roll_full;
            publish_state(ok ? (s_st.is_digital ? "Saved to SD" : NULL) : "Capture failed");
        } else if (j.cmd == JOB_LOAD) {
            char body[64];
            snprintf(body, sizeof(body), "{\"look_idx\":%d,\"length\":%d}", j.a, j.b);
            http_reply_t r = {.max = 8192};
            if (api_call("/api/load", body, &r, 5000)) {
                parse_state_json(r.data);
                http_free(&r);
                publish_state(s_st.is_digital ? s_st.look_name : "Roll loaded");
            } else {
                publish_state("Load failed");
            }
        } else if (j.cmd == JOB_SET) {
            char body[96];
            snprintf(body, sizeof(body), "{\"%.24s\":%d}", j.s1, j.a);
            http_reply_t r = {.max = 8192};
            if (api_call("/api/settings", body, &r, 4000)) {
                parse_state_json(r.data);
                http_free(&r);
                publish_state(NULL);
            }
        } else if (j.cmd == JOB_REWIND) {
            if (api_call("/api/rewind", "{}", NULL, 4000)) {
                http_reply_t sr = {.max = 8192};
                if (api_call("/api/state", NULL, &sr, 4000)) {
                    parse_state_json(sr.data);
                    http_free(&sr);
                }
                fetch_rolls();
                publish_state("Roll rewound to Lab");
            }
        } else if (j.cmd == JOB_DEVELOP) {
            char body[256];
            snprintf(body, sizeof(body),
                     "{\"roll_id\":\"%.15s\",\"lab\":%d,\"push\":%d,\"border\":%d,\"date_stamp\":%d,"
                     "\"light_leaks\":%d,\"grain\":%d,\"halation\":%d,\"toning\":%d,\"bw_grade\":%d}",
                     j.s1, j.a, j.b, j.c, j.d, j.e, j.f, j.g, j.h, j.i);
            if (api_call("/api/develop", body, NULL, 5000)) {
                http_reply_t sr = {.max = 8192};
                if (api_call("/api/state", NULL, &sr, 4000)) {
                    parse_state_json(sr.data);
                    http_free(&sr);
                }
                publish_state("Developing in Lab...");
            } else {
                publish_state("Lab busy");
            }
        } else if (j.cmd == JOB_ROLLS) {
            fetch_rolls();
            publish_state(NULL);
        } else if (j.cmd == JOB_GALLERY) {
            fetch_gallery(j.s1);
            publish_state(NULL);
        } else if (j.cmd == JOB_FETCH_PHOTO) {
            fetch_remote_preview(j.s1);
        } else if (j.cmd == JOB_SAVE_PHOTO) {
            /* ONLY path that ever writes a Halation photo to Orbit storage — strictly on explicit user tap! */
            uint8_t *jpg = NULL;
            size_t jlen = 0;
            xSemaphoreTake(s_fb_mux, portMAX_DELAY);
            if (s_prev_jpg && s_prev_jpg_len > 200 && strcmp(s_prev_path, j.s1) == 0) {
                jpg = heap_caps_malloc(s_prev_jpg_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (jpg) {
                    memcpy(jpg, s_prev_jpg, s_prev_jpg_len);
                    jlen = s_prev_jpg_len;
                }
            }
            xSemaphoreGive(s_fb_mux);
            if (!jpg) {
                char url[160];
                snprintf(url, sizeof(url), "/api/photo?path=%s", j.s1);
                http_reply_t r = {.max = HAL_MAX_JPG};
                if (api_call(url, NULL, &r, 8000) && r.len > 200) {
                    jpg = (uint8_t *)r.data;
                    jlen = r.len;
                } else {
                    http_free(&r);
                }
            }
            if (jpg) {
                char name[24] = {0};
                const char *err = photo_add(jpg, jlen, name);
                free(jpg);
                publish_state(err ? "Watch storage full" : "Saved to Watch Photos");
            } else {
                publish_state("Download failed");
            }
        }
    }
}

/* --------------------------------------------------------------- Services */

static void post_job(const hal_job_t *j)
{
    if (s_jobs) xQueueSend(s_jobs, j, pdMS_TO_TICKS(50));
}

void svc_halation_link(bool on)
{
    static bool started;
    s_cancel = !on;
    if (on && s_jobs && !started) {
        /* Internal RAM stack required because JOB_SAVE_PHOTO writes FATFS flash */
        started = xTaskCreate(worker_task, "halation", 6144, NULL, 4, NULL) == pdPASS;
    }
    hal_job_t j = {.cmd = on ? JOB_LINK : JOB_UNLINK};
    if (started) post_job(&j);
}

void svc_halation_stream(bool on) { s_want_stream = on; }

void svc_halation_shutter(void)
{
    hal_job_t j = {.cmd = JOB_SHUTTER};
    post_job(&j);
}

void svc_halation_load(int look_idx, int roll_len)
{
    hal_job_t j = {.cmd = JOB_LOAD, .a = look_idx, .b = roll_len};
    post_job(&j);
}

void svc_halation_set(const char *key, int val)
{
    hal_job_t j = {.cmd = JOB_SET, .a = val};
    strlcpy(j.s1, key, sizeof(j.s1));
    post_job(&j);
}

void svc_halation_rewind(void)
{
    hal_job_t j = {.cmd = JOB_REWIND};
    post_job(&j);
}

void svc_halation_develop(const char *roll_id, int lab, int push, int border,
                          int date_stamp, int light_leaks, int grain, int halation,
                          int toning, int bw_grade)
{
    hal_job_t j = {.cmd = JOB_DEVELOP, .a = lab, .b = push, .c = border, .d = date_stamp,
                   .e = light_leaks, .f = grain, .g = halation, .h = toning, .i = bw_grade};
    strlcpy(j.s1, roll_id, sizeof(j.s1));
    post_job(&j);
}

void svc_halation_refresh_rolls(void)
{
    hal_job_t j = {.cmd = JOB_ROLLS};
    post_job(&j);
}

void svc_halation_open_group(const char *group)
{
    hal_job_t j = {.cmd = JOB_GALLERY};
    strlcpy(j.s1, group, sizeof(j.s1));
    post_job(&j);
}

void svc_halation_fetch_photo(const char *rel_path)
{
    hal_job_t j = {.cmd = JOB_FETCH_PHOTO};
    strlcpy(j.s1, rel_path, sizeof(j.s1));
    post_job(&j);
}

void svc_halation_save_photo(const char *rel_path)
{
    hal_job_t j = {.cmd = JOB_SAVE_PHOTO};
    strlcpy(j.s1, rel_path, sizeof(j.s1));
    post_job(&j);
}

const lv_image_dsc_t *svc_halation_frame(uint32_t *out_seq)
{
    if (!s_fb_mux) return NULL;
    xSemaphoreTake(s_fb_mux, portMAX_DELAY);
    const lv_image_dsc_t *dsc = s_vf_buf[s_vf_front] ? &s_vf_dsc[s_vf_front] : NULL;
    if (out_seq) *out_seq = s_vf_seq;
    xSemaphoreGive(s_fb_mux);
    return dsc;
}

const lv_image_dsc_t *svc_halation_preview(uint32_t *out_seq)
{
    if (!s_fb_mux) return NULL;
    xSemaphoreTake(s_fb_mux, portMAX_DELAY);
    const lv_image_dsc_t *dsc = s_prev_buf && s_prev_seq ? &s_prev_dsc : NULL;
    if (out_seq) *out_seq = s_prev_seq;
    xSemaphoreGive(s_fb_mux);
    return dsc;
}

void halation_init(void)
{
    s_jobs = xQueueCreate(10, sizeof(hal_job_t));
    s_fb_mux = xSemaphoreCreateMutex();
}
