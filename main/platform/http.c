/* One blocking HTTP(S) request with the whole reply collected in memory.
 * Shared by map tiles, the camera remote and the assistant. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#include "http.h"
#include "platform.h"

static bool has_ctl(const char *s)
{
    for (; s && *s; s++) {
        if ((unsigned char)*s < 0x20 || (unsigned char)*s == 0x7F) return true;
    }
    return false;
}

static esp_err_t on_data(esp_http_client_event_t *e)
{
    http_reply_t *r = e->user_data;
    if (e->event_id != HTTP_EVENT_ON_DATA || !r || e->data_len <= 0) return ESP_OK;
    size_t need = r->len + (size_t)e->data_len + 1;
    if (need > r->max) {
        r->overflow = true;
        return ESP_FAIL;
    }
    if (need > r->cap) {
        size_t cap = r->cap ? r->cap * 2 : 4096;
        while (cap < need) cap *= 2;
        if (cap > r->max) cap = r->max;
        char *grown = heap_caps_realloc(r->data, cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!grown) {
            r->overflow = true;
            return ESP_FAIL;
        }
        r->data = grown, r->cap = cap;
    }
    memcpy(r->data + r->len, e->data, (size_t)e->data_len);
    r->len += (size_t)e->data_len;
    r->data[r->len] = 0;
    return ESP_OK;
}

int http_request(const http_request_t *q, http_reply_t *reply)
{
    reply->data = NULL, reply->len = 0, reply->cap = 0, reply->overflow = false;
    if (!reply->max) reply->max = 64 * 1024;

    esp_http_client_config_t cfg = {
        .url = q->url,
        .method = q->body ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = q->timeout_ms ? q->timeout_ms : 15000,
        .event_handler = on_data,
        .user_data = reply,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .user_agent = "Orbit-watch/0.1",
        .keep_alive_enable = false,
    };
    if (strncmp(q->url, "https://", 8) == 0) cfg.crt_bundle_attach = esp_crt_bundle_attach;

    char auth[8 + 200]; /* "Bearer " plus the longest key the setup page accepts */
    if (q->bearer && (strlen(q->bearer) + 8 > sizeof(auth) || has_ctl(q->bearer))) return -1;
    if (q->content_type && has_ctl(q->content_type)) return -1;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return -1;
    if (q->bearer) {
        memcpy(auth, "Bearer ", 7);
        memcpy(auth + 7, q->bearer, strlen(q->bearer) + 1);
        esp_http_client_set_header(c, "Authorization", auth);
        secure_zero(auth, sizeof(auth));
    }
    if (q->content_type) esp_http_client_set_header(c, "Content-Type", q->content_type);
    if (q->body) esp_http_client_set_post_field(c, q->body, (int)q->body_len);

    int status = -1;
    if (esp_http_client_perform(c) == ESP_OK) status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    if (reply->overflow) status = -1;
    return status;
}

void http_free(http_reply_t *reply)
{
    free(reply->data);
    reply->data = NULL, reply->len = 0, reply->cap = 0;
}

/* ----------------------------------------------------- smart-home webhooks */

typedef struct {
    char label[16];
    char url[128];
    uint8_t method;
} hook_job_t;

typedef struct {
    bool busy, ok;
    char msg[44];
} hook_ui_t;

static void hook_ui_apply(void *arg)
{
    hook_ui_t *u = arg;
    S.webhook.busy = u->busy;
    S.webhook.ok = u->ok;
    strlcpy(S.webhook.msg, u->msg, sizeof(S.webhook.msg));
    free(u);
    bus_emit(EVT_WEBHOOK, NULL);
}

static void hook_publish(bool busy, bool ok, const char *msg)
{
    hook_ui_t *u = calloc(1, sizeof(*u));
    if (!u) return;
    u->busy = busy, u->ok = ok;
    strlcpy(u->msg, msg ? msg : "", sizeof(u->msg));
    if (!ui_post(hook_ui_apply, u)) free(u);
}

static void hook_task(void *arg)
{
    hook_job_t *j = arg;
    net_acquire(NET_NEED_AGENT);
    int waited = 0;
    while (!net_online() && waited < 8000) {
        vTaskDelay(pdMS_TO_TICKS(200));
        waited += 200;
    }
    char msg[44];
    bool ok = false;
    if (!net_online()) {
        snprintf(msg, sizeof(msg), "No Wi-Fi");
    } else {
        http_request_t q = {
            .url = j->url,
            .body = j->method == 0 ? "{}" : NULL,
            .body_len = j->method == 0 ? 2 : 0,
            .content_type = j->method == 0 ? "application/json" : NULL,
            .timeout_ms = 6000,
        };
        http_reply_t r = {.max = 4096};
        int code = http_request(&q, &r);
        http_free(&r);
        ok = code >= 200 && code < 300;
        if (ok) snprintf(msg, sizeof(msg), "%s: OK", j->label);
        else if (code > 0) snprintf(msg, sizeof(msg), "%s: HTTP %d", j->label, code);
        else snprintf(msg, sizeof(msg), "%s: unreachable", j->label);
    }
    net_release(NET_NEED_AGENT);
    hook_publish(false, ok, msg);
    free(j);
    vTaskDelete(NULL);
}

void svc_webhook_fire(int index)
{
    if (index < 0 || index >= WEBHOOK_COUNT || S.webhook.busy) return;
    const webhook_t *w = &WEBHOOKS[index];
    if (strncmp(w->url, "http://", 7) != 0 && strncmp(w->url, "https://", 8) != 0) {
        hook_publish(false, false, "Invalid URL");
        return;
    }
    hook_job_t *j = calloc(1, sizeof(*j));
    if (!j) return;
    strlcpy(j->label, w->label[0] ? w->label : "Action", sizeof(j->label));
    strlcpy(j->url, w->url, sizeof(j->url));
    j->method = w->method;
    hook_publish(true, true, "Sending...");
    if (xTaskCreateWithCaps(hook_task, "webhook", 6144, j, 3, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        free(j);
        hook_publish(false, false, "Out of memory");
    }
}
