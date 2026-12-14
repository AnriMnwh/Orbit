/* The setup page served by the watch, and the small JSON API behind it.
 *
 * Reachable at http://orbit.local on the home network, or at 192.168.4.1 on
 * the setup hotspot. Secrets (Wi-Fi password, API key) can be written here
 * but are never sent back out.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "platform.h"

static const char *TAG = "web";

#define PHOTO_MAX_BYTES (400 * 1024)
#define WEB_IDLE_US (10 * 60 * 1000000ULL)

static httpd_handle_t server;
static esp_timer_handle_t idle_timer;
static SemaphoreHandle_t web_mux;
static SemaphoreHandle_t data_mux;
static char web_pin[8];
static int bad_tries;
static int64_t locked_until_us;

static void web_locks_init(void)
{
    if (!web_mux) web_mux = xSemaphoreCreateMutex();
    if (!data_mux) data_mux = xSemaphoreCreateMutex();
}

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

/* ---------------------------------------------------------------- helpers */

/* A client that goes quiet mid-upload must not hold the one httpd task for
 * ever: after this many receive timeouts in a row the request is given up. */
#define MAX_RECV_TIMEOUTS 4

static void wipe_string(cJSON *obj, const char *key)
{
    cJSON *v = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsString(v) && v->valuestring) secure_zero(v->valuestring, strlen(v->valuestring));
}

static char *read_body(httpd_req_t *req, size_t max, size_t *len)
{
    size_t total = req->content_len;
    if (total == 0 || total > max) return NULL;
    char *buf = malloc(total + 1);
    if (!buf) return NULL;
    size_t got = 0;
    int timeouts = 0;
    while (got < total) {
        int n = httpd_req_recv(req, buf + got, total - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= MAX_RECV_TIMEOUTS) continue;
        if (n <= 0) {
            free(buf);
            return NULL;
        }
        got += (size_t)n;
        timeouts = 0;
    }
    buf[total] = 0;
    if (len) *len = total;
    return buf;
}

static void add_security_headers(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    add_security_headers(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, text ? text : "{}");
    free(text);
    return err;
}

static esp_err_t send_ok(httpd_req_t *req)
{
    add_security_headers(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t fail(httpd_req_t *req, const char *why)
{
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, why);
}

static const char *str_of(cJSON *obj, const char *key)
{
    cJSON *v = cJSON_GetObjectItem(obj, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static bool is_private_ipv4(const char *s)
{
    int o[4] = {0};
    const char *p = s;
    for (int i = 0; i < 4; i++) {
        if (!isdigit((unsigned char)*p)) return false;
        int val = 0, digits = 0;
        if (*p == '0' && isdigit((unsigned char)p[1])) return false;
        while (isdigit((unsigned char)*p)) {
            if (++digits > 3) return false;
            val = val * 10 + (*p++ - '0');
        }
        if (val > 255) return false;
        o[i] = val;
        if (i < 3) {
            if (*p++ != '.') return false;
        }
    }
    if (*p != 0) return false;
    return o[0] == 10 || (o[0] == 192 && o[1] == 168) || (o[0] == 172 && o[1] >= 16 && o[1] <= 31) ||
           (o[0] == 169 && o[1] == 254);
}

static bool host_allowed(const char *host)
{
    if (!host || !host[0]) return false;
    for (const char *p = host; *p; p++) {
        if ((unsigned char)*p <= 0x20 || (unsigned char)*p >= 0x7F) return false;
    }
    char clean[64];
    strlcpy(clean, host, sizeof(clean));
    if (clean[0] == '[') {
        /* Link-local IPv6 literal, e.g. [fe80::1] or [fe80::1]:80 */
        char *rb = strchr(clean, ']');
        if (!rb) return false;
        if (rb[1] == ':') {
            if (!rb[2]) return false;
            for (const char *p = rb + 2; *p; p++) {
                if (!isdigit((unsigned char)*p)) return false;
            }
        } else if (rb[1] != 0) {
            return false;
        }
        *rb = 0;
        return strncasecmp(clean + 1, "fe80:", 5) == 0;
    }
    char *colon = strchr(clean, ':');
    if (colon) {
        if (!colon[1]) return false;
        for (const char *p = colon + 1; *p; p++) {
            if (!isdigit((unsigned char)*p)) return false;
        }
        *colon = 0;
    }
    size_t len = strlen(clean);
    if (len > 1 && clean[len - 1] == '.') clean[len - 1] = 0; /* strip trailing DNS root dot */
    if (strcasecmp(clean, "orbit.local") == 0 || strcasecmp(clean, "orbit") == 0 ||
        strcasecmp(clean, "orbit.lan") == 0 || strcasecmp(clean, "orbit.home") == 0) {
        return true;
    }
    if (strcmp(clean, "192.168.4.1") == 0) return true;
    if (S.wifi.ip[0] && strcmp(clean, S.wifi.ip) == 0) return true;
    if (is_private_ipv4(clean)) return true;
    return false;
}

static bool pin_equal(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb || la == 0) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < la; i++) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

static void web_touch_idle(void)
{
    if (idle_timer) {
        esp_timer_stop(idle_timer);
        esp_timer_start_once(idle_timer, WEB_IDLE_US);
    }
}

static bool check_request(httpd_req_t *req)
{
    char host[64] = "", origin[96] = "", pin[16] = "";
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK || !host_allowed(host)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Invalid host");
        return false;
    }
    esp_err_t oerr = httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin));
    if (oerr == ESP_ERR_HTTPD_RESULT_TRUNC) {
        /* Too long to be any of our names, and not to be mistaken for "no Origin". */
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Origin rejected");
        return false;
    }
    if (oerr == ESP_OK && origin[0]) {
        const char *oh = strstr(origin, "://");
        oh = oh ? oh + 3 : origin;
        char ohost[64];
        strlcpy(ohost, oh, sizeof(ohost));
        char *slash = strchr(ohost, '/');
        if (slash) *slash = 0;
        if (!host_allowed(ohost)) {
            httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Origin rejected");
            return false;
        }
    }
    int64_t now_us = esp_timer_get_time();
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    if (locked_until_us > 0) {
        if (now_us < locked_until_us) {
            if (web_mux) xSemaphoreGive(web_mux);
            httpd_resp_set_status(req, "429 Too Many Requests");
            httpd_resp_send(req, "Too many attempts", HTTPD_RESP_USE_STRLEN);
            return false;
        }
        locked_until_us = 0;
    }
    char cur_pin[8];
    strlcpy(cur_pin, web_pin, sizeof(cur_pin));
    if (web_mux) xSemaphoreGive(web_mux);

    esp_err_t perr = httpd_req_get_hdr_value_str(req, "X-Orbit-Pin", pin, sizeof(pin));
    if (perr != ESP_OK || !pin[0]) {
        /* Missing PIN header (e.g. initial unauthenticated page load) -> 401 without lockout. */
        secure_zero(cur_pin, sizeof(cur_pin));
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "PIN required");
        return false;
    }
    bool match = pin_equal(pin, cur_pin);
    secure_zero(cur_pin, sizeof(cur_pin));
    secure_zero(pin, sizeof(pin));
    if (!match) {
        if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
        if (++bad_tries >= 5) {
            locked_until_us = now_us + 30LL * 1000000LL;
            bad_tries = 0;
        }
        if (web_mux) xSemaphoreGive(web_mux);
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "PIN required");
        return false;
    }
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    bad_tries = 0;
    locked_until_us = 0;
    if (web_mux) xSemaphoreGive(web_mux);
    web_touch_idle();
    return true;
}

/* Photo file names come from the browser, so only plain names are accepted. */
static bool safe_name(const char *name)
{
    size_t n = strlen(name);
    if (n < 5 || n > 20 || strcasecmp(name + n - 4, ".jpg") != 0) return false;
    for (size_t i = 0; i < n; i++) {
        if (!isalnum((unsigned char)name[i]) && name[i] != '.' && name[i] != '_' && name[i] != '-') return false;
    }
    return strstr(name, "..") == NULL;
}

/* ------------------------------------------------------------------ pages */

static esp_err_t h_index(httpd_req_t *req)
{
    add_security_headers(req);
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "default-src 'self'; img-src 'self' data: blob:; style-src 'unsafe-inline'; script-src 'unsafe-inline'");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
}

/* Anything unknown goes to the setup page, which is what makes the hotspot's
 * captive portal open by itself on phones. */
static esp_err_t h_fallback(httpd_req_t *req, httpd_err_code_t err)
{
    LV_UNUSED(err);
    /* Back to whichever address the client used (the hotspot, or the watch's
     * place on the home network), as long as it is one of ours. */
    char host[64] = "", loc[80] = "http://192.168.4.1/";
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) == ESP_OK && host_allowed(host)) {
        snprintf(loc, sizeof(loc), "http://%s/", host);
    }
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", loc);
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t h_status(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char tmp[200];
    uint32_t total = 0, free_kb = 0;
    int done = 0, queued = 0;
    svc_storage_info(&total, &free_kb);
    tiles_progress(&done, &queued);

    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "version", ORBIT_VERSION);
    cJSON_AddBoolToObject(r, "wifi", S.wifi.connected);
    cJSON_AddStringToObject(r, "ssid", S.wifi.ssid);
    cJSON_AddStringToObject(r, "ip", S.wifi.ip);
    cJSON_AddBoolToObject(r, "setup", S.wifi.setup_mode);
    cJSON_AddNumberToObject(r, "battery", S.batt.percent);
    cJSON_AddBoolToObject(r, "charging", S.batt.charging);
    cJSON_AddNumberToObject(r, "photos", svc_photo_count());
    cJSON_AddNumberToObject(r, "storage_total_kb", total);
    cJSON_AddNumberToObject(r, "storage_free_kb", free_kb);
    cJSON_AddBoolToObject(r, "time_valid", svc_time_valid());
    cJSON_AddNumberToObject(r, "accent", CFG.accent);
    cJSON_AddBoolToObject(r, "theme_light", CFG.theme_light != 0);
    /* The key is only tested for, never sent: the buffer fits the longest key the page accepts. */
    cJSON_AddBoolToObject(r, "has_ai_key", net_secret_get("ai_key", tmp, sizeof(tmp)));
    secure_zero(tmp, sizeof(tmp));
    bool has_cam = net_secret_get("cam_ssid", tmp, sizeof(tmp));
    cJSON_AddBoolToObject(r, "has_camera", has_cam);
    cJSON_AddStringToObject(r, "camera_ssid", has_cam ? tmp : "");
    secure_zero(tmp, sizeof(tmp));
    cJSON_AddNumberToObject(r, "tiles_done", done);
    cJSON_AddNumberToObject(r, "tiles_total", queued);
    cJSON_AddStringToObject(r, "phone", S.link.status == LINK_CONNECTED ? S.link.name : "");
    return send_json(req, r);
}

/* ------------------------------------------------------------------ Wi-Fi */

static esp_err_t h_scan(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    cJSON *list = cJSON_CreateArray();
    wifi_scan_config_t cfg = {.show_hidden = false};
    if (esp_wifi_scan_start(&cfg, true) == ESP_OK) {
        uint16_t n = 20;
        wifi_ap_record_t *aps = calloc(n, sizeof(*aps));
        if (aps && esp_wifi_scan_get_ap_records(&n, aps) == ESP_OK) {
            for (int i = 0; i < n; i++) {
                if (!aps[i].ssid[0]) continue;
                char ssid_s[33];
                memcpy(ssid_s, aps[i].ssid, 32);
                ssid_s[32] = 0;
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "ssid", ssid_s);
                cJSON_AddNumberToObject(o, "rssi", aps[i].rssi);
                cJSON_AddBoolToObject(o, "secure", aps[i].authmode != WIFI_AUTH_OPEN);
                cJSON_AddItemToArray(list, o);
            }
        }
        free(aps);
    }
    return send_json(req, list);
}

static void rejoin_task(void *arg)
{
    LV_UNUSED(arg);
    vTaskDelay(pdMS_TO_TICKS(800)); /* let the HTTP reply go out first */
    net_rejoin();
    vTaskDelete(NULL);
}

static esp_err_t h_wifi(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char *body = read_body(req, 512, NULL);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    if (body) {
        secure_zero(body, strlen(body));
        free(body);
    }
    const char *ssid = j ? str_of(j, "ssid") : NULL;
    const char *pass = j ? str_of(j, "pass") : NULL;
    if (!ssid || !ssid[0] || strlen(ssid) > 32 || (pass && strlen(pass) > 64)) {
        if (j) wipe_string(j, "pass");
        cJSON_Delete(j);
        return fail(req, "ssid required");
    }
    bool saved = net_secret_set("wifi_ssid", ssid) && net_secret_set("wifi_pass", pass ? pass : "");
    wipe_string(j, "pass");
    cJSON_Delete(j);
    if (!saved) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "could not save");
    if (xTaskCreate(rejoin_task, "rejoin", 4096, NULL, 4, NULL) != pdPASS) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "saved, but could not join: restart the watch");
    }
    return send_ok(req);
}

/* The phone's browser knows the right time and time zone: take both. */
static esp_err_t h_time(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char *body = read_body(req, 256, NULL);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    free(body);
    cJSON *epoch = j ? cJSON_GetObjectItem(j, "epoch") : NULL;
    cJSON *tz = j ? cJSON_GetObjectItem(j, "tz") : NULL;
    if (!cJSON_IsNumber(epoch) || !cJSON_IsNumber(tz) || tz->valueint < -720 || tz->valueint > 840) {
        cJSON_Delete(j);
        return fail(req, "epoch and tz required");
    }
    clock_set((time_t)epoch->valuedouble, tz->valueint, true);
    cJSON_Delete(j);
    return send_ok(req);
}

/* ----------------------------------------------------------------- photos */

static esp_err_t h_photo_list(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char (*names)[24] = calloc(PHOTO_LIMIT, 24);
    if (!names) return httpd_resp_send_500(req);
    int n = photos_list(names, PHOTO_LIMIT);
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < n; i++) cJSON_AddItemToArray(list, cJSON_CreateString(names[i]));
    free(names);
    return send_json(req, list);
}

static esp_err_t h_photo_get(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    const char *name = strrchr(req->uri, '/');
    char clean[24];
    strlcpy(clean, name ? name + 1 : "", sizeof(clean));
    char *q = strchr(clean, '?');
    if (q) *q = 0;
    if (!safe_name(clean)) return httpd_resp_send_404(req);

    char path[64];
    snprintf(path, sizeof(path), PHOTO_DIR "/%s", clean);
    FILE *f = fopen(path, "rb");
    if (!f) return httpd_resp_send_404(req);
    add_security_headers(req);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "image/jpeg");
    char *buf = malloc(4096);
    size_t n;
    while (buf && (n = fread(buf, 1, 4096, f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, (ssize_t)n) != ESP_OK) break;
    }
    free(buf);
    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t h_photo_add(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char name[24];
    if (req->content_len < 200 || req->content_len > PHOTO_MAX_BYTES) return fail(req, "photo too large");
    if (!photo_has_space(req->content_len)) return fail(req, "not enough storage space");
    const char *tmp = PHOTO_DIR "/upload.tmp";
    FILE *f = fopen(tmp, "wb");
    if (!f) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "storage error");

    char *buf = malloc(4096);
    size_t left = req->content_len;
    bool ok = buf != NULL;
    bool first = true;
    int timeouts = 0;
    while (ok && left > 0) {
        int got = httpd_req_recv(req, buf, left < 4096 ? left : 4096);
        if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= MAX_RECV_TIMEOUTS) continue;
        if (got <= 0) ok = false;
        else {
            timeouts = 0;
            if (first && (got < 2 || (uint8_t)buf[0] != 0xFF || (uint8_t)buf[1] != 0xD8)) ok = false;
            first = false;
            if (ok && fwrite(buf, 1, (size_t)got, f) != (size_t)got) ok = false;
            left -= (size_t)got;
        }
    }
    free(buf);
    ok = fclose(f) == 0 && ok;
    const char *err = ok ? photo_commit_file(tmp, req->content_len, name) : "bad";
    if (err) {
        unlink(tmp);
        if (strcmp(err, "full") == 0) return fail(req, "photo library is full");
        if (strcmp(err, "space") == 0) return fail(req, "not enough storage space");
        return fail(req, "upload failed: photos must be 466 x 466 JPEG files");
    }
    return send_ok(req);
}

static esp_err_t h_photo_delete(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char query[64], name[24];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "name", name, sizeof(name)) != ESP_OK || !safe_name(name)) {
        return fail(req, "bad name");
    }
    char path[64];
    snprintf(path, sizeof(path), PHOTO_DIR "/%s", name);
    if (unlink(path) != 0) return httpd_resp_send_404(req);
    photos_changed();
    return send_ok(req);
}

/* ----------------------------------------------------------------- macros */

static esp_err_t h_macro_get(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    macro_t snap[MACRO_MAX];
    if (data_mux) xSemaphoreTake(data_mux, portMAX_DELAY);
    memcpy(snap, MACROS, sizeof(snap));
    if (data_mux) xSemaphoreGive(data_mux);
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < MACRO_MAX; i++) {
        const macro_t *m = &snap[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "label", m->label);
        cJSON_AddNumberToObject(o, "type", m->type);
        cJSON_AddNumberToObject(o, "mods", m->mods);
        cJSON_AddNumberToObject(o, "key", m->key);
        cJSON_AddNumberToObject(o, "usage", m->usage);
        cJSON_AddStringToObject(o, "text", m->text);
        cJSON_AddItemToArray(list, o);
    }
    return send_json(req, list);
}

static void macros_apply(void *arg)
{
    if (data_mux) xSemaphoreTake(data_mux, portMAX_DELAY);
    memcpy(MACROS, arg, sizeof(MACROS));
    if (data_mux) xSemaphoreGive(data_mux);
    free(arg);
    macros_changed();
}

static int num_of(cJSON *obj, const char *key)
{
    cJSON *v = cJSON_GetObjectItem(obj, key);
    return cJSON_IsNumber(v) ? v->valueint : 0;
}

static esp_err_t h_macro_set(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char *body = read_body(req, 6000, NULL);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    free(body);
    if (!cJSON_IsArray(j)) {
        cJSON_Delete(j);
        return fail(req, "expected a list");
    }
    macro_t *next = calloc(MACRO_MAX, sizeof(macro_t));
    if (!next) {
        cJSON_Delete(j);
        return httpd_resp_send_500(req);
    }
    for (int i = 0; i < MACRO_MAX && i < cJSON_GetArraySize(j); i++) {
        cJSON *o = cJSON_GetArrayItem(j, i);
        const char *label = str_of(o, "label"), *text = str_of(o, "text");
        strlcpy(next[i].label, label ? label : "", sizeof(next[i].label));
        strlcpy(next[i].text, text ? text : "", sizeof(next[i].text));
        int type = num_of(o, "type");
        next[i].type = (uint8_t)(type >= MACRO_KEYS && type <= MACRO_MEDIA ? type : MACRO_KEYS);
        next[i].mods = (uint8_t)(num_of(o, "mods") & 0x0F);
        next[i].key = (uint8_t)num_of(o, "key");
        next[i].usage = (uint16_t)num_of(o, "usage");
    }
    cJSON_Delete(j);
    if (!ui_post(macros_apply, next)) free(next);
    return send_ok(req);
}

static bool parse_hex_rgb(const char *s, uint32_t *out)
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

static void utf8_copy_safe(char *dst, size_t size, const char *src)
{
    if (!dst || !size) return;
    if (!src) { dst[0] = 0; return; }
    size_t i = 0;
    while (src[i]) {
        unsigned char c = (unsigned char)src[i];
        size_t cl = 1;
        if ((c & 0xE0) == 0xC0) cl = 2;
        else if ((c & 0xF0) == 0xE0) cl = 3;
        else if ((c & 0xF8) == 0xF0) cl = 4;
        if (i + cl >= size) break;
        bool ok = true;
        for (size_t k = 1; k < cl; k++) {
            if (((unsigned char)src[i + k] & 0xC0) != 0x80) { ok = false; break; }
        }
        if (!ok) break;
        memcpy(dst + i, src + i, cl);
        i += cl;
    }
    dst[i] = 0;
}

void platform_data_lock(void)
{
    if (data_mux) xSemaphoreTake(data_mux, portMAX_DELAY);
}

void platform_data_unlock(void)
{
    if (data_mux) xSemaphoreGive(data_mux);
}

/* ----------------------------------------------------------- custom faces */

static esp_err_t h_faces_get(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    custom_face_t snap[CUSTOM_FACE_MAX];
    int n = 0;
    if (data_mux) xSemaphoreTake(data_mux, portMAX_DELAY);
    n = CUSTOM_FACE_COUNT;
    if (n > CUSTOM_FACE_MAX) n = CUSTOM_FACE_MAX;
    if (n > 0) memcpy(snap, CUSTOM_FACES, sizeof(custom_face_t) * (size_t)n);
    if (data_mux) xSemaphoreGive(data_mux);
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < n; i++) {
        const custom_face_t *f = &snap[i];
        cJSON *o = cJSON_CreateObject();
        char hex[8];
        snprintf(hex, sizeof(hex), "#%06x", (unsigned)(f->bg_hex & 0xFFFFFF));
        cJSON_AddStringToObject(o, "name", f->name);
        cJSON_AddNumberToObject(o, "style", f->style);
        cJSON_AddNumberToObject(o, "accent", f->accent);
        if (f->accent_hex & 0x01000000u) {
            char ahex[8];
            snprintf(ahex, sizeof(ahex), "#%06x", (unsigned)(f->accent_hex & 0xFFFFFF));
            cJSON_AddStringToObject(o, "accent_hex", ahex);
        }
        cJSON_AddNumberToObject(o, "photo_idx", f->photo_idx);
        cJSON_AddBoolToObject(o, "show_date", f->show_date != 0);
        cJSON_AddBoolToObject(o, "show_comps", f->show_comps != 0);
        cJSON_AddBoolToObject(o, "show_sec", f->show_sec != 0);
        cJSON_AddNumberToObject(o, "fx", f->fx);
        cJSON_AddNumberToObject(o, "rim_bind", f->rim_bind);
        cJSON_AddStringToObject(o, "rim_text", f->rim_text);
        cJSON_AddNumberToObject(o, "clock_x", f->clock_x);
        cJSON_AddNumberToObject(o, "clock_y", f->clock_y);
        cJSON_AddNumberToObject(o, "date_x", f->date_x);
        cJSON_AddNumberToObject(o, "date_y", f->date_y);
        cJSON_AddNumberToObject(o, "comp_y", f->comp_y);
        cJSON_AddNumberToObject(o, "clock_scale", f->clock_scale ? f->clock_scale : 100);
        cJSON_AddStringToObject(o, "bg", hex);
        cJSON_AddItemToArray(list, o);
    }
    return send_json(req, list);
}

typedef struct {
    int count;
    custom_face_t items[CUSTOM_FACE_MAX];
} faces_msg_t;

static void faces_apply(void *arg)
{
    faces_msg_t *m = arg;
    if (data_mux) xSemaphoreTake(data_mux, portMAX_DELAY);
    CUSTOM_FACE_COUNT = m->count;
    memcpy(CUSTOM_FACES, m->items, sizeof(CUSTOM_FACES));
    if (data_mux) xSemaphoreGive(data_mux);
    free(m);
    custom_faces_changed();
}

static esp_err_t h_faces_set(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char *body = read_body(req, 6144, NULL);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    free(body);
    if (!cJSON_IsArray(j) || cJSON_GetArraySize(j) < 1) {
        cJSON_Delete(j);
        return fail(req, "expected at least one face");
    }
    faces_msg_t *m = calloc(1, sizeof(*m));
    if (!m) {
        cJSON_Delete(j);
        return httpd_resp_send_500(req);
    }
    int n = cJSON_GetArraySize(j);
    if (n > CUSTOM_FACE_MAX) n = CUSTOM_FACE_MAX;
    m->count = n;
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_GetArrayItem(j, i);
        const char *name = str_of(o, "name");
        const char *bg = str_of(o, "bg");
        const char *ahex = str_of(o, "accent_hex");
        const char *rt = str_of(o, "rim_text");
        utf8_copy_safe(m->items[i].name, sizeof(m->items[i].name), (name && name[0]) ? name : "Custom");
        int style = num_of(o, "style");
        int accent = num_of(o, "accent");
        int photo_idx = num_of(o, "photo_idx");
        int fx = num_of(o, "fx");
        int rb = num_of(o, "rim_bind");
        int sc = cJSON_IsNumber(cJSON_GetObjectItem(o, "clock_scale")) ? num_of(o, "clock_scale") : 100;
        m->items[i].style = (uint8_t)(style >= 0 && style < CF_STYLE_COUNT ? style : 0);
        m->items[i].accent = (uint8_t)(accent >= 0 && accent < ACCENT_COUNT ? accent : 0);
        m->items[i].photo_idx = (uint8_t)(photo_idx >= 0 && photo_idx <= PHOTO_LIMIT ? photo_idx : 0);
        m->items[i].show_date = cJSON_IsTrue(cJSON_GetObjectItem(o, "show_date")) ? 1 : 0;
        m->items[i].show_comps = cJSON_IsTrue(cJSON_GetObjectItem(o, "show_comps")) ? 1 : 0;
        m->items[i].show_sec = cJSON_IsTrue(cJSON_GetObjectItem(o, "show_sec")) ? 1 : 0;
        m->items[i].fx = (uint8_t)(fx >= 0 && fx < CF_FX_COUNT ? fx : 0);
        m->items[i].rim_bind = (uint8_t)(rb >= 0 && rb < CF_RIM_COUNT ? rb : 0);
        if (rt && rt[0]) utf8_copy_safe(m->items[i].rim_text, sizeof(m->items[i].rim_text), rt);
        int cx = num_of(o, "clock_x"), cy = num_of(o, "clock_y");
        int dx = num_of(o, "date_x"), dy = num_of(o, "date_y"), ky = num_of(o, "comp_y");
        m->items[i].clock_x = (int8_t)(cx < -60 ? -60 : (cx > 60 ? 60 : cx));
        m->items[i].clock_y = (int8_t)(cy < -70 ? -70 : (cy > 70 ? 70 : cy));
        m->items[i].date_x = (int8_t)(dx < -60 ? -60 : (dx > 60 ? 60 : dx));
        m->items[i].date_y = (int8_t)(dy < -80 ? -80 : (dy > 80 ? 80 : dy));
        m->items[i].comp_y = (int8_t)(ky < -80 ? -80 : (ky > 45 ? 45 : ky));
        m->items[i].clock_scale = (uint8_t)(sc < 70 ? 70 : (sc > 120 ? 120 : sc));
        uint32_t parsed = 0;
        if (parse_hex_rgb(bg, &parsed)) m->items[i].bg_hex = parsed;
        if (parse_hex_rgb(ahex, &parsed)) m->items[i].accent_hex = 0x01000000u | parsed;
    }
    cJSON_Delete(j);
    if (!ui_post(faces_apply, m)) free(m);
    return send_ok(req);
}

static esp_err_t h_hooks_get(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    webhook_t snap[WEBHOOK_MAX];
    int n = 0;
    if (data_mux) xSemaphoreTake(data_mux, portMAX_DELAY);
    n = WEBHOOK_COUNT > WEBHOOK_MAX ? WEBHOOK_MAX : WEBHOOK_COUNT;
    if (n > 0) memcpy(snap, WEBHOOKS, sizeof(webhook_t) * (size_t)n);
    if (data_mux) xSemaphoreGive(data_mux);
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "label", snap[i].label);
        cJSON_AddStringToObject(o, "url", snap[i].url);
        cJSON_AddNumberToObject(o, "method", snap[i].method);
        cJSON_AddItemToArray(list, o);
    }
    return send_json(req, list);
}

typedef struct {
    int count;
    webhook_t items[WEBHOOK_MAX];
} hooks_web_t;

static void hooks_web_apply(void *arg)
{
    hooks_web_t *m = arg;
    if (data_mux) xSemaphoreTake(data_mux, portMAX_DELAY);
    WEBHOOK_COUNT = m->count;
    memcpy(WEBHOOKS, m->items, sizeof(WEBHOOKS));
    if (data_mux) xSemaphoreGive(data_mux);
    free(m);
    webhooks_changed();
}

static esp_err_t h_hooks_set(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char *body = read_body(req, 3072, NULL);
    if (!body) return fail(req, "too large");
    cJSON *arr = cJSON_Parse(body);
    free(body);
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(arr);
        return fail(req, "bad json");
    }
    hooks_web_t *m = calloc(1, sizeof(*m));
    if (!m) {
        cJSON_Delete(arr);
        return httpd_resp_send_500(req);
    }
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        if (m->count >= WEBHOOK_MAX) break;
        const char *u = str_of(it, "url");
        if (!u || (strncmp(u, "http://", 7) != 0 && strncmp(u, "https://", 8) != 0)) continue;
        const char *l = str_of(it, "label");
        strlcpy(m->items[m->count].label, l && l[0] ? l : "Action", sizeof(m->items[0].label));
        strlcpy(m->items[m->count].url, u, sizeof(m->items[0].url));
        cJSON *meth = cJSON_GetObjectItem(it, "method");
        m->items[m->count].method = (uint8_t)(cJSON_IsNumber(meth) && meth->valueint ? 1 : 0);
        m->count++;
    }
    cJSON_Delete(arr);
    if (!ui_post(hooks_web_apply, m)) free(m);
    return send_ok(req);
}

/* ---------------------------------------------------------------- secrets */

/* Write-only: values go into flash and are never served back. */
static esp_err_t h_secrets(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    static const char *const keys[] = {"ai_key", "ai_chat", "ai_stt", "ai_tts", "ai_voice", "cam_ssid", "cam_pass", "tile_url"};
    char *body = read_body(req, 1024, NULL);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    if (body) {
        secure_zero(body, strlen(body));
        free(body);
    }
    if (!cJSON_IsObject(j)) {
        cJSON_Delete(j);
        return fail(req, "expected an object");
    }
    /* Check every value against the buffer the code that reads it uses before
     * saving any, so a value that is too long is refused instead of being
     * stored and then silently ignored. */
    bool ok = true;
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        const char *v = str_of(j, keys[i]);
        if (v && strlen(v) > net_secret_max(keys[i])) ok = false;
        if (v && strcmp(keys[i], "tile_url") == 0) {
            for (const char *p = v; *p; p++) {
                if ((unsigned char)*p <= 0x20 || (unsigned char)*p >= 0x7F) ok = false;
            }
        }
    }
    bool saved = ok;
    for (size_t i = 0; ok && i < sizeof(keys) / sizeof(keys[0]); i++) {
        const char *v = str_of(j, keys[i]);
        if (v && !net_secret_set(keys[i], v)) saved = false;
    }
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) wipe_string(j, keys[i]);
    cJSON_Delete(j);
    if (!ok) return fail(req, "a value is too long");
    if (!saved) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "could not save");
    return send_ok(req);
}

static esp_err_t h_tiles(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    char *body = read_body(req, 256, NULL);
    cJSON *j = body ? cJSON_Parse(body) : NULL;
    free(body);
    cJSON *lat = j ? cJSON_GetObjectItem(j, "lat") : NULL;
    cJSON *lon = j ? cJSON_GetObjectItem(j, "lon") : NULL;
    if (!cJSON_IsNumber(lat) || !cJSON_IsNumber(lon) || lat->valuedouble < -85 || lat->valuedouble > 85 ||
        lon->valuedouble < -180 || lon->valuedouble > 180) {
        cJSON_Delete(j);
        return fail(req, "lat and lon required");
    }
    int queued = tiles_preload(lat->valuedouble, lon->valuedouble);
    /* Also remember the spot, so Sun Times works without a phone's GPS. */
    double place[2] = {lat->valuedouble, lon->valuedouble};
    svc_kv_save("place", place, sizeof(place));
    cJSON_Delete(j);
    cJSON *r = cJSON_CreateObject();
    cJSON_AddNumberToObject(r, "queued", queued);
    return send_json(req, r);
}

/* ----------------------------------------------------------------- update */

#define UPDATE_WINDOW_S 300
static int64_t update_until_us; /* esp_timer_get_time() deadline, 0 = closed */

bool web_update_window_open(void)
{
    web_locks_init();
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    bool open = update_until_us > 0 && now < update_until_us;
    if (!open) update_until_us = 0;
    if (web_mux) xSemaphoreGive(web_mux);
    return open;
}

void web_update_window_touch(void)
{
    web_locks_init();
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    if (update_until_us > 0) update_until_us = esp_timer_get_time() + (int64_t)UPDATE_WINDOW_S * 1000000LL;
    if (web_mux) xSemaphoreGive(web_mux);
}

void web_update_window_clear(void)
{
    web_locks_init();
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    update_until_us = 0;
    if (web_mux) xSemaphoreGive(web_mux);
}

typedef struct {
    bool active;
    uint8_t pct;
    bool ble;
    bool verifying;
} ota_ui_t;

static void ota_ui_apply(void *arg)
{
    ota_ui_t *u = arg;
    S.ota.active = u->active;
    S.ota.pct = u->pct;
    S.ota.ble = u->ble;
    S.ota.verifying = u->verifying;
    free(u);
    bus_emit(EVT_OTA, NULL);
}

void web_ota_ui(bool active, uint8_t pct, bool ble, bool verifying)
{
    ota_ui_t *u = calloc(1, sizeof(*u));
    if (!u) return;
    u->active = active, u->pct = pct, u->ble = ble, u->verifying = verifying;
    if (!ui_post(ota_ui_apply, u)) free(u);
}

int svc_update_allow(void)
{
    web_enable(true);
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    update_until_us = esp_timer_get_time() + (int64_t)UPDATE_WINDOW_S * 1000000LL;
    if (web_mux) xSemaphoreGive(web_mux);
    more_ota_notify();
    return UPDATE_WINDOW_S;
}

static void restart_task(void *arg)
{
    LV_UNUSED(arg);
    vTaskDelay(pdMS_TO_TICKS(1200)); /* let the reply reach the browser */
    esp_restart();
}

/* Receives a firmware image into the spare slot and boots into it. Only
 * accepted for a few minutes after "Allow update" is pressed on the watch, so
 * nobody else on the network can replace the firmware. */
static esp_err_t h_update(httpd_req_t *req)
{
    if (!check_request(req)) return ESP_OK;
    if (!web_update_window_open()) {
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "On the watch: Settings, System, Allow update");
    }
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (!slot || req->content_len < 100000 || req->content_len > slot->size) return fail(req, "not a firmware file");

    esp_ota_handle_t ota = 0;
    if (esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) return httpd_resp_send_500(req);
    char *buf = malloc(4096);
    size_t total = req->content_len, left = total;
    bool ok = buf != NULL;
    int timeouts = 0;
    uint8_t last_pct = 255;
    if (ok) {
        web_ota_ui(true, 0, false, false);
        last_pct = 0;
    }
    while (ok && left > 0) {
        int got = httpd_req_recv(req, buf, left < 4096 ? left : 4096);
        if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= MAX_RECV_TIMEOUTS) continue;
        if (got <= 0 || esp_ota_write(ota, buf, (size_t)got) != ESP_OK) {
            ok = false;
        } else {
            left -= (size_t)got, timeouts = 0;
            uint8_t pct = (uint8_t)(((total - left) * 100u) / total);
            if (pct >= last_pct + 2 || left == 0) {
                last_pct = pct;
                web_ota_ui(true, pct, false, false);
            }
        }
    }
    free(buf);
    /* esp_ota_end() checks the image is complete and intact before we switch. */
    if (ok) web_ota_ui(true, 100, false, true);
    if (!ok) esp_ota_abort(ota);
    else ok = esp_ota_end(ota) == ESP_OK && esp_ota_set_boot_partition(slot) == ESP_OK;
    if (!ok) {
        web_ota_ui(false, 0, false, false);
        return fail(req, "the file was not a valid Orbit firmware");
    }

    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    update_until_us = 0;
    if (web_mux) xSemaphoreGive(web_mux);
    ESP_LOGI(TAG, "update installed, restarting");
    if (xTaskCreate(restart_task, "restart", 3072, NULL, 4, NULL) != pdPASS) {
        return fail(req, "installed, but the watch could not restart: restart it by hand");
    }
    return send_ok(req);
}

/* ------------------------------------------------------------------ start */

typedef struct {
    bool active;
    char pin[8];
} web_ui_t;

static void web_apply(void *arg)
{
    web_ui_t *w = arg;
    S.wifi.web_active = w->active;
    strlcpy(S.wifi.web_pin, w->pin, sizeof(S.wifi.web_pin));
    free(w);
    bus_emit(EVT_WIFI, NULL);
}

static void web_publish(void)
{
    web_ui_t *w = calloc(1, sizeof(*w));
    if (!w) return;
    w->active = server != NULL;
    strlcpy(w->pin, server ? web_pin : "", sizeof(w->pin));
    if (!ui_post(web_apply, w)) free(w);
}

static void web_stop_task(void *arg)
{
    LV_UNUSED(arg);
    web_enable(false);
    vTaskDelete(NULL);
}

static void idle_cb(void *arg)
{
    LV_UNUSED(arg);
    xTaskCreate(web_stop_task, "web-stop", 3072, NULL, 4, NULL);
}

const char *web_pin_get(void)
{
    return web_pin;
}

void web_enable(bool on)
{
    web_locks_init();
    if (!on) {
        if (idle_timer) esp_timer_stop(idle_timer);
        if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
        httpd_handle_t s = server;
        server = NULL;
        update_until_us = 0;
        locked_until_us = 0;
        bad_tries = 0;
        secure_zero(web_pin, sizeof(web_pin));
        if (web_mux) xSemaphoreGive(web_mux);
        if (s) {
            httpd_stop(s);
            ESP_LOGI(TAG, "setup page stopped");
        }
        net_release(NET_NEED_SETUP);
        web_publish();
        return;
    }
    net_acquire(NET_NEED_SETUP);
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    if (server) {
        if (web_mux) xSemaphoreGive(web_mux);
        web_touch_idle();
        web_publish();
        return;
    }
    snprintf(web_pin, sizeof(web_pin), "%06u", (unsigned)(esp_random() % 1000000u));
    bad_tries = 0;
    locked_until_us = 0;
    if (web_mux) xSemaphoreGive(web_mux);
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 20;
    cfg.stack_size = 8192;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.lru_purge_enable = true;
    httpd_handle_t started = NULL;
    if (httpd_start(&started, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "setup page did not start");
        if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
        server = NULL;
        secure_zero(web_pin, sizeof(web_pin));
        if (web_mux) xSemaphoreGive(web_mux);
        net_release(NET_NEED_SETUP);
        web_publish();
        return;
    }
    if (web_mux) xSemaphoreTake(web_mux, portMAX_DELAY);
    server = started;
    if (web_mux) xSemaphoreGive(web_mux);
    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = h_index},
        {.uri = "/api/status", .method = HTTP_GET, .handler = h_status},
        {.uri = "/api/scan", .method = HTTP_GET, .handler = h_scan},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = h_wifi},
        {.uri = "/api/time", .method = HTTP_POST, .handler = h_time},
        {.uri = "/api/photos", .method = HTTP_GET, .handler = h_photo_list},
        {.uri = "/api/photos", .method = HTTP_POST, .handler = h_photo_add},
        {.uri = "/api/photos", .method = HTTP_DELETE, .handler = h_photo_delete},
        {.uri = "/photos/*", .method = HTTP_GET, .handler = h_photo_get},
        {.uri = "/api/macros", .method = HTTP_GET, .handler = h_macro_get},
        {.uri = "/api/macros", .method = HTTP_POST, .handler = h_macro_set},
        {.uri = "/api/faces", .method = HTTP_GET, .handler = h_faces_get},
        {.uri = "/api/faces", .method = HTTP_POST, .handler = h_faces_set},
        {.uri = "/api/hooks", .method = HTTP_GET, .handler = h_hooks_get},
        {.uri = "/api/hooks", .method = HTTP_POST, .handler = h_hooks_set},
        {.uri = "/api/secrets", .method = HTTP_POST, .handler = h_secrets},
        {.uri = "/api/tiles", .method = HTTP_POST, .handler = h_tiles},
        {.uri = "/api/update", .method = HTTP_POST, .handler = h_update},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) httpd_register_uri_handler(server, &routes[i]);
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, h_fallback);

    if (!idle_timer) {
        const esp_timer_create_args_t t = {.callback = idle_cb, .name = "web-idle"};
        esp_timer_create(&t, &idle_timer);
    }
    web_touch_idle();
    ESP_LOGI(TAG, "setup page started");
    web_publish();
}

void svc_web_enable(bool on)
{
    web_enable(on);
}
