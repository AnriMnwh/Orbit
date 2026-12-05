/* Wi-Fi: home network, the setup hotspot, and hopping onto the camera's own
 * network. Also keeps the clock right (NTP) and answers to "orbit.local". */
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"
#include "nvs.h"

#include "platform.h"

static const char *TAG = "net";

#define GOT_IP BIT0
#define SETUP_SSID "Orbit-Setup"
#define SETUP_IDLE_US (10 * 60 * 1000000ULL)
#define NTP_TIMEOUT_US (30 * 1000000ULL)

static EventGroupHandle_t events;
static SemaphoreHandle_t net_mux;
static QueueHandle_t net_q;
static esp_timer_handle_t retry_timer, setup_timer, ntp_timer;
/* Guarded by net_mux; volatile for fast read-only polls (net_online, dns_task). */
static volatile bool wifi_up, want_link, online, setup_mode, camera_mode, sntp_started;
static volatile bool joining, failed; /* a network picked on the watch is being tried / was refused */
static uint8_t net_needs;
static int join_tries;
static char link_ssid[33], link_ip[16], setup_pass[12];
static volatile bool dns_running;

enum { NET_CMD_RETRY, NET_CMD_NTP_DONE, NET_CMD_NTP_TIMEOUT, NET_CMD_SETUP_OFF };
typedef struct {
    int cmd;
    time_t utc;
} net_msg_t;

static void net_lock(void)
{
    if (net_mux) xSemaphoreTakeRecursive(net_mux, portMAX_DELAY);
}
static void net_unlock(void)
{
    if (net_mux) xSemaphoreGiveRecursive(net_mux);
}

/* ---------------------------------------------------------------- secrets */

/* The setup-page values live in NVS, but are read by the httpd, tiles, LVGL
 * and agent tasks often (every status poll, every map tile), so they are
 * kept in RAM too: loaded once at boot and updated by net_secret_set(). Each
 * buffer is as big as the code that reads the value expects; the setup page
 * refuses anything longer. */
static char v_wifi_ssid[33], v_wifi_pass[65], v_ai_key[200], v_ai_chat[48], v_ai_stt[48], v_ai_tts[48],
    v_ai_voice[24], v_cam_ssid[33], v_cam_pass[65], v_tile_url[200];

static struct {
    const char *key;
    char *val;
    uint8_t cap;
    bool loaded;
} secrets[] = {
    {"wifi_ssid", v_wifi_ssid, sizeof(v_wifi_ssid), false}, {"wifi_pass", v_wifi_pass, sizeof(v_wifi_pass), false},
    {"ai_key", v_ai_key, sizeof(v_ai_key), false},          {"ai_chat", v_ai_chat, sizeof(v_ai_chat), false},
    {"ai_stt", v_ai_stt, sizeof(v_ai_stt), false},          {"ai_tts", v_ai_tts, sizeof(v_ai_tts), false},
    {"ai_voice", v_ai_voice, sizeof(v_ai_voice), false},    {"cam_ssid", v_cam_ssid, sizeof(v_cam_ssid), false},
    {"cam_pass", v_cam_pass, sizeof(v_cam_pass), false},    {"tile_url", v_tile_url, sizeof(v_tile_url), false},
};
#define SECRET_COUNT (sizeof(secrets) / sizeof(secrets[0]))

/* Guards the buffers above; only ever held for a short copy. */
static portMUX_TYPE secret_mux = portMUX_INITIALIZER_UNLOCKED;

static int secret_slot(const char *key)
{
    for (size_t i = 0; i < SECRET_COUNT; i++) {
        if (strcmp(secrets[i].key, key) == 0) return (int)i;
    }
    return -1;
}

size_t net_secret_max(const char *key)
{
    int s = secret_slot(key);
    return s < 0 ? 0 : secrets[s].cap - 1u;
}

/* Reads one value from flash into the cache. A value too long for its
 * buffer (saved by an older firmware) counts as not set. */
static void secret_load(int s)
{
    char tmp[200];
    size_t len = secrets[s].cap;
    nvs_handle_t h;
    esp_err_t err = nvs_open("secrets", NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        tmp[0] = 0; /* nothing was ever saved */
    } else if (err != ESP_OK) {
        return; /* try again on the next read */
    } else {
        err = nvs_get_str(h, secrets[s].key, tmp, &len);
        nvs_close(h);
        if (err != ESP_OK) tmp[0] = 0;
    }
    portENTER_CRITICAL(&secret_mux);
    if (!secrets[s].loaded) {
        strlcpy(secrets[s].val, tmp, secrets[s].cap);
        secrets[s].loaded = true;
    }
    portEXIT_CRITICAL(&secret_mux);
    secure_zero(tmp, sizeof(tmp));
}

static void secrets_preload(void)
{
    for (size_t i = 0; i < SECRET_COUNT; i++) secret_load((int)i);
}

bool net_secret_get(const char *key, char *out, size_t len)
{
    out[0] = 0;
    int s = secret_slot(key);
    if (s < 0) return false;
    for (int attempt = 0; attempt < 2; attempt++) {
        bool loaded;
        portENTER_CRITICAL(&secret_mux);
        loaded = secrets[s].loaded;
        size_t n = loaded ? strlen(secrets[s].val) : 0;
        if (loaded && n < len) memcpy(out, secrets[s].val, n + 1);
        portEXIT_CRITICAL(&secret_mux);
        if (loaded) return out[0] != 0;
        secret_load(s);
    }
    return false;
}

bool net_secret_set(const char *key, const char *value)
{
    int s = secret_slot(key);
    if (s < 0) return false;
    bool has = value && value[0];
    if (has && strlen(value) >= secrets[s].cap) return false;
    nvs_handle_t h;
    if (nvs_open("secrets", NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = has ? nvs_set_str(h, key, value) : nvs_erase_key(h, key);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK; /* erasing what was never there */
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "could not save %s: %s", key, esp_err_to_name(err));
        return false;
    }
    portENTER_CRITICAL(&secret_mux);
    strlcpy(secrets[s].val, has ? value : "", secrets[s].cap);
    secrets[s].loaded = true;
    portEXIT_CRITICAL(&secret_mux);
    return true;
}

/* ------------------------------------------------------------ UI updates */

static void wifi_apply(void *arg)
{
    wifi_t *w = arg;
    bool web_active = S.wifi.web_active;
    char web_pin[sizeof(S.wifi.web_pin)];
    memcpy(web_pin, S.wifi.web_pin, sizeof(web_pin));
    S.wifi = *w;
    S.wifi.web_active = web_active;
    memcpy(S.wifi.web_pin, web_pin, sizeof(S.wifi.web_pin));
    free(w);
    bus_emit(EVT_WIFI, NULL);
}

static void publish(void)
{
    wifi_t *w = calloc(1, sizeof(*w));
    if (!w) return;
    net_lock();
    w->connected = online && !camera_mode;
    w->setup_mode = setup_mode;
    strlcpy(w->ssid, link_ssid, sizeof(w->ssid));
    strlcpy(w->ip, link_ip, sizeof(w->ip));
    strlcpy(w->setup_pass, setup_pass, sizeof(w->setup_pass));
    w->joining = joining;
    w->failed = failed;
    net_unlock();
    if (!ui_post(wifi_apply, w)) free(w);
}

bool net_online(void)
{
    return online && !camera_mode;
}

/* ------------------------------------------------------------------ clock */

static void on_time_sync(struct timeval *tv)
{
    net_msg_t m = {.cmd = NET_CMD_NTP_DONE, .utc = tv->tv_sec};
    if (net_q) xQueueSend(net_q, &m, 0);
}

static void sntp_begin(void)
{
    if (sntp_started) return;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = on_time_sync;
    sntp_started = esp_netif_sntp_init(&cfg) == ESP_OK;
}

/* ----------------------------------------------------------------- events */

static void retry_cb(void *arg)
{
    LV_UNUSED(arg);
    net_msg_t m = {.cmd = NET_CMD_RETRY};
    if (net_q) xQueueSend(net_q, &m, 0);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    LV_UNUSED(arg);
    net_lock();
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (want_link) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        online = false;
        link_ip[0] = 0;
        xEventGroupClearBits(events, GOT_IP);
        if (joining && ++join_tries >= 4) {
            joining = false, failed = true, want_link = false;
            net_secret_set("wifi_ssid", "");
        }
        publish();
        if (want_link) {
            esp_timer_stop(retry_timer);
            esp_timer_start_once(retry_timer, 6 * 1000000ULL);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = data;
        snprintf(link_ip, sizeof(link_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        online = true;
        joining = false, failed = false;
        xEventGroupSetBits(events, GOT_IP);
        if (!camera_mode) sntp_begin();
        publish();
        ESP_LOGI(TAG, "joined %s as %s", link_ssid, link_ip);
    }
    net_unlock();
}

/* ------------------------------------------------------------------- core */

static void set_station(const char *ssid, const char *password)
{
    wifi_config_t c = {0};
    strlcpy((char *)c.sta.ssid, ssid, sizeof(c.sta.ssid));
    if (password) {
        size_t plen = strlen(password);
        if (plen == 64) memcpy(c.sta.password, password, 64);
        else strlcpy((char *)c.sta.password, password, sizeof(c.sta.password));
    }
    c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    esp_wifi_set_config(WIFI_IF_STA, &c);
    secure_zero(c.sta.password, sizeof(c.sta.password));
    strlcpy(link_ssid, ssid, sizeof(link_ssid));
}

static void apply_mode(void)
{
    wifi_mode_t mode = setup_mode ? WIFI_MODE_APSTA : (want_link ? WIFI_MODE_STA : WIFI_MODE_NULL);
    if (mode == WIFI_MODE_NULL) {
        if (wifi_up) esp_wifi_stop();
        wifi_up = false;
        online = false;
        link_ip[0] = 0;
        return;
    }
    esp_wifi_set_mode(mode);
    if (!wifi_up) {
        esp_wifi_start();
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
        wifi_up = true;
    } else if (want_link && !online) {
        esp_wifi_connect();
    }
}

/* Join the home network saved by the setup page (or stay off if none). */
static void join_home(void)
{
    char ssid[33], pass[65];
    net_lock();
    camera_mode = false;
    bool have = net_secret_get("wifi_ssid", ssid, sizeof(ssid));
    want_link = have && (net_needs != 0 || joining);
    if (want_link) {
        net_secret_get("wifi_pass", pass, sizeof(pass));
        set_station(ssid, pass);
        secure_zero(pass, sizeof(pass));
    } else {
        link_ssid[0] = 0;
    }
    apply_mode();
    net_unlock();
    secure_zero(ssid, sizeof(ssid));
    publish();
}

void net_acquire(uint8_t reason)
{
    net_lock();
    uint8_t prev = net_needs;
    net_needs |= reason;
    if (prev == 0 && net_needs != 0 && !camera_mode) join_home();
    net_unlock();
}

void net_release(uint8_t reason)
{
    net_lock();
    uint8_t prev = net_needs;
    net_needs &= (uint8_t)~reason;
    if (prev != 0 && net_needs == 0 && !camera_mode && !joining && !setup_mode) join_home();
    net_unlock();
}

void svc_wifi_enable(bool on)
{
    if (on) net_acquire(NET_NEED_MANUAL);
    else net_release(NET_NEED_MANUAL | NET_NEED_SETUP | NET_NEED_NTP);
}

/* Called by the setup page after new credentials are saved. */
void net_rejoin(void)
{
    net_lock();
    if (wifi_up) esp_wifi_disconnect();
    online = false;
    join_home();
    net_unlock();
}

bool net_join_camera(const char *ssid, const char *password, volatile bool *cancel)
{
    net_lock();
    camera_mode = true;
    want_link = true;
    if (wifi_up) esp_wifi_disconnect();
    online = false;
    xEventGroupClearBits(events, GOT_IP);
    esp_wifi_set_mode(setup_mode ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    set_station(ssid, password);
    if (!wifi_up) {
        esp_wifi_start();
        wifi_up = true;
    } else {
        esp_wifi_connect();
    }
    net_unlock();
    publish();
    for (int i = 0; i < 60; i++) {
        if (cancel && *cancel) return false;
        if (xEventGroupWaitBits(events, GOT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(250)) & GOT_IP) return true;
    }
    return false;
}

void net_leave_camera(void)
{
    net_lock();
    if (!camera_mode) {
        net_unlock();
        return;
    }
    if (wifi_up) esp_wifi_disconnect();
    online = false;
    join_home();
    net_unlock();
}

/* ---------------------------------------------------------- setup hotspot */

/* While the hotspot is up, every DNS lookup is answered with our own address,
 * which makes phones pop the setup page open on their own. */
static void dns_task(void *arg)
{
    LV_UNUSED(arg);
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        if (sock >= 0) close(sock);
        dns_running = false;
        vTaskDelete(NULL);
    }
    struct timeval tv = {.tv_sec = 0, .tv_usec = 250000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    static uint8_t pkt[300];
    while (setup_mode) {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int n = recvfrom(sock, pkt, sizeof(pkt) - 16, 0, (struct sockaddr *)&from, &flen);
        if (n < 17) continue;
        /* The answer must follow the question directly, so find where the
         * question ends and drop anything the client added after it. */
        int q = 12;
        while (q < n && pkt[q]) q += pkt[q] + 1;
        q += 5; /* name terminator, type, class */
        if (q > n) continue;
        pkt[2] = 0x81, pkt[3] = 0x80;            /* response, recursion available */
        pkt[4] = 0, pkt[5] = 1;                  /* one question */
        pkt[6] = 0, pkt[7] = 1;                  /* one answer */
        pkt[8] = pkt[9] = pkt[10] = pkt[11] = 0; /* no authority / additional */
        static const uint8_t answer[16] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1};
        memcpy(pkt + q, answer, sizeof(answer));
        sendto(sock, pkt, (size_t)q + sizeof(answer), 0, (struct sockaddr *)&from, flen);
    }
    close(sock);
    dns_running = false;
    vTaskDelete(NULL);
}

static void setup_begin(void *arg)
{
    bool on = (uintptr_t)arg;
    net_lock();
    if (on == setup_mode) {
        net_unlock();
        return;
    }
    setup_mode = on;
    if (on) {
        snprintf(setup_pass, sizeof(setup_pass), "%08u", (unsigned)(esp_random() % 100000000u));
        wifi_config_t ap = {.ap = {.ssid = SETUP_SSID, .ssid_len = strlen(SETUP_SSID), .channel = 1,
                                   .max_connection = 2, .authmode = WIFI_AUTH_WPA2_PSK}};
        strlcpy((char *)ap.ap.password, setup_pass, sizeof(ap.ap.password));
        esp_err_t ap_err = esp_wifi_set_mode(WIFI_MODE_APSTA);
        if (ap_err == ESP_OK) ap_err = esp_wifi_set_config(WIFI_IF_AP, &ap);
        secure_zero(ap.ap.password, sizeof(ap.ap.password));
        if (ap_err != ESP_OK) {
            ESP_LOGE(TAG, "hotspot config rejected: %s", esp_err_to_name(ap_err));
            setup_mode = false;
            secure_zero(setup_pass, sizeof(setup_pass));
            apply_mode();
            net_unlock();
            publish();
            return;
        }
        if (!wifi_up) {
            esp_wifi_start();
            esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
            wifi_up = true;
        }
        if (!dns_running) {
            dns_running = true;
            if (xTaskCreate(dns_task, "dns", 3072, NULL, 4, NULL) != pdPASS) dns_running = false;
        }
        if (setup_timer) {
            esp_timer_stop(setup_timer);
            esp_timer_start_once(setup_timer, SETUP_IDLE_US);
        }
    } else {
        if (setup_timer) esp_timer_stop(setup_timer);
        apply_mode();
    }
    net_unlock();
    publish();
}

/* Wi-Fi calls can block for a moment, so they run off the LVGL thread. */
static void worker(void *arg)
{
    setup_begin(arg);
    vTaskDelete(NULL);
}

void svc_wifi_setup_mode(bool on)
{
    xTaskCreate(worker, "wifi-setup", 4096, (void *)(uintptr_t)on, 4, NULL);
}

/* ------------------------------------------- choosing a network on the watch */

typedef struct {
    int count;
    wifi_net_t nets[WIFI_SCAN_MAX];
} scan_result_t;

static void scan_apply(void *arg)
{
    scan_result_t *r = arg;
    memcpy(S.scan, r->nets, sizeof(S.scan));
    S.scan_count = r->count;
    S.scanning = false;
    free(r);
    bus_emit(EVT_WIFI, NULL);
}

static void scan_task(void *arg)
{
    LV_UNUSED(arg);
    scan_result_t *r = calloc(1, sizeof(*r));
    /* Scanning needs the radio in station mode, even with no network saved. */
    net_lock();
    bool started_for_scan = false;
    if (!wifi_up) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        wifi_up = esp_wifi_start() == ESP_OK;
        started_for_scan = wifi_up;
    }
    net_unlock();
    wifi_scan_config_t cfg = {.show_hidden = false};
    uint16_t n = 24;
    wifi_ap_record_t *aps = calloc(n, sizeof(*aps));
    if (r && aps && esp_wifi_scan_start(&cfg, true) == ESP_OK && esp_wifi_scan_get_ap_records(&n, aps) == ESP_OK) {
        for (int i = 0; i < n && r->count < WIFI_SCAN_MAX; i++) {
            bool seen = !aps[i].ssid[0];
            for (int k = 0; k < r->count && !seen; k++) seen = strcmp(r->nets[k].ssid, (const char *)aps[i].ssid) == 0;
            if (seen) continue;
            wifi_net_t *net = &r->nets[r->count++];
            strlcpy(net->ssid, (const char *)aps[i].ssid, sizeof(net->ssid));
            net->rssi = aps[i].rssi;
            net->secure = aps[i].authmode != WIFI_AUTH_OPEN;
        }
    }
    free(aps);
    if (started_for_scan) {
        net_lock();
        if (!want_link && !setup_mode && !joining && net_needs == 0) apply_mode();
        net_unlock();
    }
    if (r && !ui_post(scan_apply, r)) free(r);
    vTaskDelete(NULL);
}

void svc_wifi_scan(void)
{
    if (S.scanning) return;
    S.scanning = true;
    S.scan_count = 0;
    bus_emit(EVT_WIFI, NULL);
    if (xTaskCreate(scan_task, "wifi-scan", 4096, NULL, 4, NULL) != pdPASS) S.scanning = false;
}

typedef struct {
    char ssid[33], pass[65];
} join_t;

static void join_task(void *arg)
{
    join_t *j = arg;
    net_secret_set("wifi_ssid", j->ssid);
    net_secret_set("wifi_pass", j->pass);
    net_lock();
    joining = j->ssid[0] != 0, failed = false, join_tries = 0;
    net_unlock();
    secure_zero(j, sizeof(*j));
    free(j);
    net_rejoin();
    vTaskDelete(NULL);
}

void svc_wifi_join(const char *ssid, const char *password)
{
    join_t *j = calloc(1, sizeof(*j));
    if (!j) return;
    strlcpy(j->ssid, ssid, sizeof(j->ssid));
    strlcpy(j->pass, password ? password : "", sizeof(j->pass));
    if (xTaskCreate(join_task, "wifi-join", 4096, j, 4, NULL) != pdPASS) {
        secure_zero(j, sizeof(*j));
        free(j);
    }
}

void svc_wifi_forget(void)
{
    svc_wifi_join("", ""); /* saving an empty name erases it; rejoining then switches Wi-Fi off */
}

bool svc_configured(int what)
{
    static const char *const keys[] = {[HAS_WIFI] = "wifi_ssid", [HAS_AI_KEY] = "ai_key", [HAS_CAMERA] = "cam_ssid"};
    char value[200];
    bool ok = what >= 0 && what <= HAS_CAMERA && net_secret_get(keys[what], value, sizeof(value));
    secure_zero(value, sizeof(value));
    return ok;
}

static void net_worker_task(void *arg)
{
    LV_UNUSED(arg);
    net_msg_t m;
    for (;;) {
        if (xQueueReceive(net_q, &m, portMAX_DELAY) != pdTRUE) continue;
        if (m.cmd == NET_CMD_RETRY) {
            net_lock();
            if (want_link && !online && wifi_up) esp_wifi_connect();
            net_unlock();
        } else if (m.cmd == NET_CMD_NTP_DONE) {
            clock_set(m.utc, 0, false);
            net_release(NET_NEED_NTP);
        } else if (m.cmd == NET_CMD_NTP_TIMEOUT) {
            net_release(NET_NEED_NTP);
        } else if (m.cmd == NET_CMD_SETUP_OFF) {
            setup_begin((void *)0);
        }
    }
}

static void setup_timeout_cb(void *arg)
{
    LV_UNUSED(arg);
    net_msg_t m = {.cmd = NET_CMD_SETUP_OFF};
    if (net_q) xQueueSend(net_q, &m, 0);
}

static void ntp_timeout_cb(void *arg)
{
    LV_UNUSED(arg);
    net_msg_t m = {.cmd = NET_CMD_NTP_TIMEOUT};
    if (net_q) xQueueSend(net_q, &m, 0);
}

void net_init(void)
{
    secrets_preload();
    net_mux = xSemaphoreCreateRecursiveMutex();
    net_q = xQueueCreate(8, sizeof(net_msg_t));
    xTaskCreate(net_worker_task, "net-work", 4096, NULL, 4, NULL);
    events = xEventGroupCreate();
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi did not start");
        return;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    const esp_timer_create_args_t t = {.callback = retry_cb, .name = "wifi-retry"};
    esp_timer_create(&t, &retry_timer);
    const esp_timer_create_args_t st = {.callback = setup_timeout_cb, .name = "setup-timeout"};
    esp_timer_create(&st, &setup_timer);
    const esp_timer_create_args_t nt = {.callback = ntp_timeout_cb, .name = "ntp-timeout"};
    esp_timer_create(&nt, &ntp_timer);

    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("orbit");
        mdns_instance_name_set("Orbit watch");
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    }
    if (!svc_time_valid() && svc_configured(HAS_WIFI)) {
        net_needs |= NET_NEED_NTP;
        esp_timer_start_once(ntp_timer, NTP_TIMEOUT_US);
    }
    join_home();
}
