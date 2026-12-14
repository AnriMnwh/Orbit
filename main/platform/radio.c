/* Internet Radio streaming engine (Wi-Fi HTTP/HTTPS MP3 & AAC + ICY metadata
 * + 16-band real-time spectrum analyzer for the circular bezel equalizer).
 *
 * Uses a single persistent worker task with its stack in PSRAM (24 KB), so
 * switching or stopping stations never races over the audio bus or Wi-Fi
 * reference count. Decodes via Espressif's hardware-optimized esp_audio_codec
 * simple decoder (only MP3 and AAC are registered to keep flash lean).
 */
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_audio_simple_dec.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "impl/esp_aac_dec.h"
#include "impl/esp_mp3_dec.h"

#include "platform.h"

static const char *TAG = "radio";

#define RADIO_STACK_BYTES 24576
#define RADIO_IN_CAP 4096
#define RADIO_OUT_INIT 8192
#define RADIO_OUT_MAX 32768
#define RADIO_META_MAX 4080
#define RADIO_URL_CAP 512
#define RADIO_MAX_REDIRECTS 4
#define RADIO_STALL_US (14LL * 1000000LL)
#define RADIO_DFT_N 32

typedef struct {
    int index;
    uint32_t gen;
    char name[24];
    char url[128];
} radio_req_t;

typedef struct {
    radio_status_t status;
    int station_idx;
    char station[24];
    char track[64];
    char error[44];
    uint32_t gen;
} radio_ui_t;

static atomic_uint radio_gen;
static SemaphoreHandle_t req_mux;
static SemaphoreHandle_t wake_sem;
static bool task_started;
static bool req_pending;
static radio_req_t pending_req;
static bool codecs_registered;

static portMUX_TYPE vis_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t vis_bands[RADIO_BANDS];
static float vis_smooth[RADIO_BANDS];
static bool dft_ready;
static float dft_cos[RADIO_BANDS][RADIO_DFT_N];
static float dft_sin[RADIO_BANDS][RADIO_DFT_N];
static float dft_win[RADIO_DFT_N];

/* Copies UTF-8 text without slicing a multi-byte character. */
static void utf8_copy(char *out, size_t size, const char *in)
{
    if (!size) return;
    if (!in) {
        out[0] = 0;
        return;
    }
    size_t n = strlen(in);
    if (n >= size) {
        n = size - 1;
        while (n > 0 && ((uint8_t)in[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, in, n);
    out[n] = 0;
}

static bool url_valid_len(const char *url, size_t max_bytes)
{
    if (!url) return false;
    if (strncasecmp(url, "http://", 7) != 0 && strncasecmp(url, "https://", 8) != 0) return false;
    size_t n = strlen(url);
    if (n < 10 || n >= max_bytes) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20 || c == 0x7F) return false;
    }
    return true;
}

static bool resolve_redirect(const char *base, const char *loc, char *out, size_t out_sz)
{
    if (!base || !loc || !loc[0] || !out || out_sz < 16) return false;
    /* Reject control characters or whitespace in redirect target. */
    for (const char *p = loc; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 0x20 || c == 0x7F) return false;
    }
    int written = -1;
    if (strncasecmp(loc, "http://", 7) == 0 || strncasecmp(loc, "https://", 8) == 0) {
        written = snprintf(out, out_sz, "%s", loc);
    } else if (loc[0] == '/' && loc[1] == '/') {
        const char *scheme = strncasecmp(base, "https://", 8) == 0 ? "https:" : "http:";
        written = snprintf(out, out_sz, "%s%s", scheme, loc);
    } else {
        const char *scheme_end = strstr(base, "://");
        if (!scheme_end) return false;
        const char *host_start = scheme_end + 3;
        const char *path_start = strchr(host_start, '/');
        if (loc[0] == '/') {
            size_t origin_len = path_start ? (size_t)(path_start - base) : strlen(base);
            written = snprintf(out, out_sz, "%.*s%s", (int)origin_len, base, loc);
        } else {
            const char *last_slash = path_start ? strrchr(path_start, '/') : NULL;
            if (last_slash) {
                size_t dir_len = (size_t)(last_slash - base + 1);
                written = snprintf(out, out_sz, "%.*s%s", (int)dir_len, base, loc);
            } else {
                written = snprintf(out, out_sz, "%s/%s", base, loc);
            }
        }
    }
    if (written < 0 || (size_t)written >= out_sz) return false;
    return url_valid_len(out, out_sz);
}

static void radio_vis_clear(void)
{
    portENTER_CRITICAL(&vis_mux);
    memset(vis_bands, 0, sizeof(vis_bands));
    memset(vis_smooth, 0, sizeof(vis_smooth));
    portEXIT_CRITICAL(&vis_mux);
}

static void radio_dft_init(void)
{
    if (dft_ready) return;
    const float two_pi = 6.28318530718f;
    for (int n = 0; n < RADIO_DFT_N; n++) {
        dft_win[n] = 0.5f * (1.0f - cosf(two_pi * (float)n / (float)(RADIO_DFT_N - 1)));
    }
    for (int k = 0; k < RADIO_BANDS; k++) {
        float freq = (float)(k + 1);
        for (int n = 0; n < RADIO_DFT_N; n++) {
            float ang = two_pi * freq * (float)n / (float)RADIO_DFT_N;
            dft_cos[k][n] = cosf(ang);
            dft_sin[k][n] = sinf(ang);
        }
    }
    dft_ready = true;
}

static void radio_vis_feed(const int16_t *pcm, size_t frames, int channels)
{
    if (!pcm || frames < RADIO_DFT_N) return;
    radio_dft_init();

    float x[RADIO_DFT_N];
    size_t step = frames / RADIO_DFT_N;
    if (step < 1) step = 1;
    /* Boxcar-average each decimation block before windowing to reduce aliasing. */
    for (int n = 0; n < RADIO_DFT_N; n++) {
        size_t base = (size_t)n * step;
        float acc = 0.0f;
        for (size_t j = 0; j < step; j++) {
            size_t idx = base + j;
            if (channels == 2) {
                acc += 0.5f * ((float)pcm[idx * 2] + (float)pcm[idx * 2 + 1]);
            } else {
                acc += (float)pcm[idx];
            }
        }
        x[n] = (acc / ((float)step * 32768.0f)) * dft_win[n];
    }

    float raw_bands[RADIO_BANDS];
    for (int k = 0; k < RADIO_BANDS; k++) {
        float re = 0.0f, im = 0.0f;
        for (int n = 0; n < RADIO_DFT_N; n++) {
            re += x[n] * dft_cos[k][n];
            im -= x[n] * dft_sin[k][n];
        }
        float mag = sqrtf(re * re + im * im) / (float)(RADIO_DFT_N / 4);
        mag *= (1.0f + (float)k * 0.16f);
        float scaled = log1pf(mag * 8.0f) / log1pf(8.0f) * 100.0f;
        if (scaled > 100.0f) scaled = 100.0f;
        if (scaled < 0.0f) scaled = 0.0f;
        raw_bands[k] = scaled;
    }

    portENTER_CRITICAL(&vis_mux);
    for (int k = 0; k < RADIO_BANDS; k++) {
        if (raw_bands[k] > vis_smooth[k]) vis_smooth[k] = vis_smooth[k] * 0.40f + raw_bands[k] * 0.60f;
        else vis_smooth[k] = vis_smooth[k] * 0.78f + raw_bands[k] * 0.22f;
        vis_bands[k] = (uint8_t)lroundf(vis_smooth[k]);
    }
    portEXIT_CRITICAL(&vis_mux);
}

static void radio_ui_apply(void *arg)
{
    radio_ui_t *u = arg;
    if (u->gen == atomic_load(&radio_gen)) {
        S.radio.status = u->status;
        S.radio.station_idx = u->station_idx;
        utf8_copy(S.radio.station, sizeof(S.radio.station), u->station);
        utf8_copy(S.radio.track, sizeof(S.radio.track), u->track);
        utf8_copy(S.radio.error, sizeof(S.radio.error), u->error);
        bus_emit(EVT_RADIO, NULL);
    }
    free(u);
}

static void radio_publish(uint32_t gen, radio_status_t status, int idx, const char *station, const char *track,
                          const char *err)
{
    radio_ui_t *u = calloc(1, sizeof(*u));
    if (!u) return;
    u->gen = gen;
    u->status = status;
    u->station_idx = idx;
    utf8_copy(u->station, sizeof(u->station), station);
    utf8_copy(u->track, sizeof(u->track), track);
    utf8_copy(u->error, sizeof(u->error), err);
    if (!ui_post(radio_ui_apply, u)) free(u);
}

/* ----------------------------------------------------- HTTP headers & ICY */

typedef struct {
    int metaint;
    esp_audio_simple_dec_type_t dec_type;
    bool unsupported_type;
    bool location_overflow;
    char location[RADIO_URL_CAP];
    char icy_name[48];
} http_hdr_ctx_t;

static bool str_contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (; *hay; hay++) {
        if (strncasecmp(hay, needle, nlen) == 0) return true;
    }
    return false;
}

static bool url_is_playlist(const char *url)
{
    if (!url) return false;
    const char *q = strchr(url, '?');
    size_t len = q ? (size_t)(q - url) : strlen(url);
    static const char *const exts[] = {".m3u8", ".m3u", ".pls", ".xspf", ".asx"};
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        size_t el = strlen(exts[i]);
        if (len >= el && strncasecmp(url + len - el, exts[i], el) == 0) return true;
    }
    return false;
}

static esp_err_t on_http_hdr(esp_http_client_event_t *evt)
{
    http_hdr_ctx_t *h = evt->user_data;
    if (evt->event_id != HTTP_EVENT_ON_HEADER || !h || !evt->header_key || !evt->header_value) return ESP_OK;
    if (strcasecmp(evt->header_key, "icy-metaint") == 0) {
        long v = strtol(evt->header_value, NULL, 10);
        if (v > 0 && v <= 1048576) h->metaint = (int)v;
    } else if (strcasecmp(evt->header_key, "icy-name") == 0) {
        utf8_copy(h->icy_name, sizeof(h->icy_name), evt->header_value);
    } else if (strcasecmp(evt->header_key, "content-type") == 0) {
        const char *ct = evt->header_value;
        /* Reject playlists and non-MP3/AAC formats before reading body. */
        if (str_contains_ci(ct, "mpegurl") || str_contains_ci(ct, "scpls") || str_contains_ci(ct, "xspf") ||
            str_contains_ci(ct, "text/") || str_contains_ci(ct, "ogg") || str_contains_ci(ct, "flac") ||
            str_contains_ci(ct, "opus") || str_contains_ci(ct, "webm") || str_contains_ci(ct, "vnd.apple")) {
            h->unsupported_type = true;
        } else if (str_contains_ci(ct, "aac")) {
            h->dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;
        } else if (str_contains_ci(ct, "audio/mpeg") || str_contains_ci(ct, "audio/mp3")) {
            h->dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
        }
    } else if (strcasecmp(evt->header_key, "location") == 0) {
        if (strlen(evt->header_value) >= sizeof(h->location)) {
            h->location_overflow = true;
            h->location[0] = 0;
        } else {
            h->location_overflow = false;
            strlcpy(h->location, evt->header_value, sizeof(h->location));
        }
    }
    return ESP_OK;
}

static bool parse_icy_stream_title(const char *meta, char *out, size_t out_sz)
{
    const char *p = strstr(meta, "StreamTitle='");
    if (!p) return false;
    p += 13;
    const char *end = strstr(p, "';");
    if (!end) end = strchr(p, '\'');
    if (!end) end = p + strlen(p);
    while (p < end && isspace((unsigned char)*p)) p++;
    while (end > p && isspace((unsigned char)end[-1])) end--;
    size_t n = (size_t)(end - p);
    if (n == 0) return false;
    char tmp[128];
    if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
    memcpy(tmp, p, n);
    tmp[n] = 0;
    utf8_copy(out, out_sz, tmp);
    return out[0] != 0;
}

/* -------------------------------------------------------- streaming runner */

static bool radio_aborted(uint32_t gen)
{
    return atomic_load(&radio_gen) != gen;
}

static bool radio_decode_buf(esp_audio_simple_dec_handle_t dec, uint8_t *in_buf, size_t *in_len, bool eos,
                             uint8_t **out_buf, size_t *out_cap, bool *stream_open, int *stream_rate, int *bad_frames,
                             const radio_req_t *req, const char *track, const char **err_out)
{
    esp_audio_simple_dec_raw_t raw = {
        .buffer = in_buf,
        .len = (uint32_t)*in_len,
        .eos = eos,
    };

    while (raw.len > 0 && !radio_aborted(req->gen)) {
        esp_audio_simple_dec_out_t out = {
            .buffer = *out_buf,
            .len = (uint32_t)*out_cap,
        };
        raw.consumed = 0;
        esp_audio_err_t ret = esp_audio_simple_dec_process(dec, &raw, &out);
        if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
            if (out.needed_size <= *out_cap || out.needed_size > RADIO_OUT_MAX) {
                if (err_out) *err_out = "Unsupported stream";
                return false;
            }
            uint8_t *grown = heap_caps_realloc(*out_buf, out.needed_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!grown) {
                if (err_out) *err_out = "Out of memory";
                return false;
            }
            *out_buf = grown;
            *out_cap = out.needed_size;
            continue;
        }
        if (ret != ESP_AUDIO_ERR_OK) {
            (*bad_frames)++;
            if (*bad_frames > 64) {
                if (err_out) *err_out = "Unsupported stream";
                return false;
            }
            uint32_t skip = raw.consumed > 0 ? raw.consumed : 1;
            if (skip > raw.len) skip = raw.len;
            raw.buffer += skip;
            raw.len -= skip;
            continue;
        }
        if (out.decoded_size > 0) {
            *bad_frames = 0;
            esp_audio_simple_dec_info_t info = {0};
            if (esp_audio_simple_dec_get_info(dec, &info) != ESP_AUDIO_ERR_OK || info.sample_rate < 8000 ||
                info.sample_rate > 48000 || (info.channel != 1 && info.channel != 2) || info.bits_per_sample != 16) {
                if (err_out) *err_out = "Unsupported format";
                return false;
            }
            if (!*stream_open) {
                if (!audio_stream_open((int)info.sample_rate)) {
                    if (err_out) *err_out = "Audio busy";
                    return false;
                }
                *stream_open = true;
                *stream_rate = (int)info.sample_rate;
                radio_publish(req->gen, RADIO_PLAYING, req->index, req->name, track, "");
            } else if (*stream_rate != (int)info.sample_rate) {
                if (!audio_stream_reopen((int)info.sample_rate)) {
                    *stream_open = false;
                    if (err_out) *err_out = "Audio busy";
                    return false;
                }
                *stream_rate = (int)info.sample_rate;
            }
            size_t frames = out.decoded_size / (size_t)(2 * info.channel);
            if (frames > 0) {
                radio_vis_feed((const int16_t *)out.buffer, frames, info.channel);
                if (!audio_stream_write((const int16_t *)out.buffer, frames, info.channel)) {
                    if (err_out) *err_out = "Audio busy";
                    return false;
                }
            }
        }
        if (raw.consumed == 0) {
            break;
        }
        if (raw.consumed > raw.len) raw.consumed = raw.len;
        raw.buffer += raw.consumed;
        raw.len -= raw.consumed;
    }

    if (raw.len > 0 && raw.buffer != in_buf) {
        memmove(in_buf, raw.buffer, raw.len);
    }
    *in_len = raw.len;
    return true;
}

static void radio_stream_one(const radio_req_t *req)
{
    if (!codecs_registered) {
        esp_mp3_dec_register();
        esp_aac_dec_register();
        codecs_registered = true;
    }

    radio_vis_clear();

    if (!net_online() && !svc_configured(HAS_WIFI)) {
        radio_publish(req->gen, RADIO_ERROR, req->index, req->name, "", "Connect Wi-Fi first");
        return;
    }

    net_acquire(NET_NEED_RADIO);

    int waited = 0;
    while (!net_online() && waited < 12000 && !radio_aborted(req->gen)) {
        vTaskDelay(pdMS_TO_TICKS(150));
        waited += 150;
    }
    if (radio_aborted(req->gen)) {
        net_release(NET_NEED_RADIO);
        return;
    }
    if (!net_online()) {
        radio_publish(req->gen, RADIO_ERROR, req->index, req->name, "", "Connect Wi-Fi first");
        net_release(NET_NEED_RADIO);
        return;
    }

    char *cur_url = heap_caps_malloc(RADIO_URL_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    http_hdr_ctx_t *hdr = heap_caps_calloc(1, sizeof(*hdr), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cur_url || !hdr) {
        free(cur_url);
        free(hdr);
        radio_publish(req->gen, RADIO_ERROR, req->index, req->name, "", "Out of memory");
        net_release(NET_NEED_RADIO);
        return;
    }
    strlcpy(cur_url, req->url, RADIO_URL_CAP);

    esp_http_client_handle_t client = NULL;
    int status = -1;
    const char *early_err = NULL;

    for (int hop = 0; hop <= RADIO_MAX_REDIRECTS && !radio_aborted(req->gen); hop++) {
        if (url_is_playlist(cur_url)) {
            early_err = "Playlist URLs unsupported";
            break;
        }
        memset(hdr, 0, sizeof(*hdr));
        hdr->dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
        if (str_contains_ci(cur_url, ".aac")) hdr->dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;

        esp_http_client_config_t cfg = {
            .url = cur_url,
            .method = HTTP_METHOD_GET,
            .timeout_ms = 1200,
            .event_handler = on_http_hdr,
            .user_data = hdr,
            .buffer_size = 4096,
            .buffer_size_tx = 1024,
            .user_agent = "Orbit-Radio/1.0",
            .disable_auto_redirect = true,
            .keep_alive_enable = false,
        };
        if (strncasecmp(cur_url, "https://", 8) == 0) cfg.crt_bundle_attach = esp_crt_bundle_attach;

        client = esp_http_client_init(&cfg);
        if (!client) break;
        esp_http_client_set_header(client, "Icy-MetaData", "1");

        if (esp_http_client_open(client, 0) != ESP_OK) {
            esp_http_client_cleanup(client);
            client = NULL;
            break;
        }
        esp_http_client_fetch_headers(client);
        status = esp_http_client_get_status_code(client);

        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            char next_url[RADIO_URL_CAP];
            bool ok = !hdr->location_overflow && resolve_redirect(cur_url, hdr->location, next_url, sizeof(next_url));
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            client = NULL;
            if (!ok) {
                early_err = "Invalid redirect URL";
                break;
            }
            strlcpy(cur_url, next_url, RADIO_URL_CAP);
            continue;
        }
        break;
    }

    if (radio_aborted(req->gen)) {
        if (client) {
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
        }
        free(hdr);
        free(cur_url);
        net_release(NET_NEED_RADIO);
        return;
    }

    if (early_err || !client || status < 200 || status >= 300 || hdr->unsupported_type) {
        char err[44];
        if (early_err) snprintf(err, sizeof(err), "%s", early_err);
        else if (hdr->unsupported_type) snprintf(err, sizeof(err), "Unsupported stream");
        else if (status > 0) snprintf(err, sizeof(err), "Stream HTTP %d", status);
        else snprintf(err, sizeof(err), "Station unreachable");
        if (client) {
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
        }
        free(hdr);
        free(cur_url);
        radio_publish(req->gen, RADIO_ERROR, req->index, req->name, "", err);
        net_release(NET_NEED_RADIO);
        return;
    }

    esp_aac_dec_cfg_t aac_cfg = ESP_AAC_DEC_CONFIG_DEFAULT();
    aac_cfg.aac_plus_enable = true;
    esp_audio_simple_dec_cfg_t dec_cfg = {
        .dec_type = hdr->dec_type,
        .dec_cfg = hdr->dec_type == ESP_AUDIO_SIMPLE_DEC_TYPE_AAC ? &aac_cfg : NULL,
        .cfg_size = hdr->dec_type == ESP_AUDIO_SIMPLE_DEC_TYPE_AAC ? (int)sizeof(aac_cfg) : 0,
        .use_frame_dec = false,
    };
    esp_audio_simple_dec_handle_t dec = NULL;
    if (esp_audio_simple_dec_open(&dec_cfg, &dec) != ESP_AUDIO_ERR_OK || !dec) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        free(hdr);
        free(cur_url);
        radio_publish(req->gen, RADIO_ERROR, req->index, req->name, "", "Decoder failed");
        net_release(NET_NEED_RADIO);
        return;
    }

    uint8_t *in_buf = heap_caps_malloc(RADIO_IN_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *out_buf = heap_caps_malloc(RADIO_OUT_INIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *net_buf = heap_caps_malloc(1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *meta_buf = hdr->metaint > 0 ? heap_caps_malloc(RADIO_META_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;

    size_t in_len = 0;
    size_t out_cap = RADIO_OUT_INIT;
    bool stream_open = false;
    int stream_rate = 0;
    int bad_frames = 0;
    char track[64] = "";
    if (hdr->icy_name[0]) utf8_copy(track, sizeof(track), hdr->icy_name);

    /* ICY demux state */
    int icy_audio_left = hdr->metaint;
    bool icy_expect_len = false;
    int icy_meta_rem = 0;
    int icy_meta_pos = 0;

    const char *fail_msg = NULL;
    if (!in_buf || !out_buf || !net_buf || (hdr->metaint > 0 && !meta_buf)) {
        fail_msg = "Out of memory";
    } else {
        int64_t last_data_us = esp_timer_get_time();
        while (!radio_aborted(req->gen)) {
            errno = 0;
            int n = esp_http_client_read(client, (char *)net_buf, 1024);
            if (n < 0) {
                int err = errno;
                if (err == EAGAIN || err == EWOULDBLOCK || err == ETIMEDOUT) {
                    if (esp_timer_get_time() - last_data_us >= RADIO_STALL_US) {
                        fail_msg = "Stream timed out";
                        break;
                    }
                    continue;
                }
                fail_msg = "Stream interrupted";
                break;
            }
            if (n == 0) {
                int err = errno;
                bool timed_out = (err == EAGAIN || err == EWOULDBLOCK || err == ETIMEDOUT);
                if (!timed_out || esp_http_client_is_complete_data_received(client)) {
                    /* Flush any buffered audio (< 1024 B) before ending. */
                    if (in_len > 0 && !radio_aborted(req->gen)) {
                        radio_decode_buf(dec, in_buf, &in_len, true, &out_buf, &out_cap, &stream_open, &stream_rate,
                                         &bad_frames, req, track, &fail_msg);
                    }
                    if (!fail_msg) fail_msg = stream_open ? "Stream ended" : "Unsupported stream";
                    break;
                }
                if (esp_timer_get_time() - last_data_us >= RADIO_STALL_US) {
                    fail_msg = "Stream timed out";
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(30));
                continue;
            }
            last_data_us = esp_timer_get_time();

            int pos = 0;
            while (pos < n && !radio_aborted(req->gen)) {
                if (hdr->metaint > 0 && icy_expect_len) {
                    icy_meta_rem = (int)net_buf[pos++] * 16;
                    icy_meta_pos = 0;
                    icy_expect_len = false;
                    if (icy_meta_rem == 0) icy_audio_left = hdr->metaint;
                    continue;
                }
                if (hdr->metaint > 0 && icy_meta_rem > 0) {
                    int take = n - pos;
                    if (take > icy_meta_rem) take = icy_meta_rem;
                    if (meta_buf && icy_meta_pos + take <= RADIO_META_MAX) {
                        memcpy(meta_buf + icy_meta_pos, net_buf + pos, (size_t)take);
                        icy_meta_pos += take;
                    }
                    pos += take;
                    icy_meta_rem -= take;
                    if (icy_meta_rem == 0) {
                        if (meta_buf) {
                            meta_buf[icy_meta_pos] = 0;
                            char next_track[64];
                            if (parse_icy_stream_title(meta_buf, next_track, sizeof(next_track)) &&
                                strcmp(next_track, track) != 0) {
                                strlcpy(track, next_track, sizeof(track));
                                if (stream_open) {
                                    radio_publish(req->gen, RADIO_PLAYING, req->index, req->name, track, "");
                                }
                            }
                        }
                        icy_audio_left = hdr->metaint;
                    }
                    continue;
                }

                /* Audio payload bytes */
                int take = n - pos;
                if (hdr->metaint > 0 && take > icy_audio_left) take = icy_audio_left;
                size_t room = RADIO_IN_CAP - in_len;
                if (room == 0) {
                    if (!radio_decode_buf(dec, in_buf, &in_len, false, &out_buf, &out_cap, &stream_open, &stream_rate,
                                          &bad_frames, req, track, &fail_msg)) {
                        if (!fail_msg) fail_msg = "Unsupported stream";
                        break;
                    }
                    room = RADIO_IN_CAP - in_len;
                    if (room == 0) {
                        size_t drop = RADIO_IN_CAP / 2;
                        memmove(in_buf, in_buf + drop, in_len - drop);
                        in_len -= drop;
                        room = RADIO_IN_CAP - in_len;
                    }
                }
                if ((size_t)take > room) take = (int)room;
                memcpy(in_buf + in_len, net_buf + pos, (size_t)take);
                in_len += (size_t)take;
                pos += take;
                if (hdr->metaint > 0) {
                    icy_audio_left -= take;
                    if (icy_audio_left == 0) icy_expect_len = true;
                }

                if (in_len >= 1024) {
                    if (!radio_decode_buf(dec, in_buf, &in_len, false, &out_buf, &out_cap, &stream_open, &stream_rate,
                                          &bad_frames, req, track, &fail_msg)) {
                        if (!fail_msg) fail_msg = "Unsupported stream";
                        break;
                    }
                }
            }
            if (fail_msg) break;
        }
    }

    if (stream_open) audio_stream_close();
    radio_vis_clear();
    free(meta_buf);
    free(net_buf);
    free(out_buf);
    free(in_buf);
    free(hdr);
    free(cur_url);
    esp_audio_simple_dec_close(dec);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    net_release(NET_NEED_RADIO);

    if (fail_msg && !radio_aborted(req->gen)) {
        ESP_LOGW(TAG, "station %s failed: %s", req->name, fail_msg);
        radio_publish(req->gen, RADIO_ERROR, req->index, req->name, "", fail_msg);
    }
}

static void radio_task(void *arg)
{
    LV_UNUSED(arg);
    for (;;) {
        xSemaphoreTake(wake_sem, portMAX_DELAY);
        for (;;) {
            radio_req_t req;
            bool have = false;
            xSemaphoreTake(req_mux, portMAX_DELAY);
            if (req_pending) {
                req = pending_req;
                req_pending = false;
                have = true;
            }
            xSemaphoreGive(req_mux);
            if (!have) break;
            if (!radio_aborted(req.gen)) radio_stream_one(&req);
        }
    }
}

static bool radio_worker_ensure(void)
{
    if (!req_mux) req_mux = xSemaphoreCreateMutex();
    if (!wake_sem) wake_sem = xSemaphoreCreateBinary();
    if (!req_mux || !wake_sem) return false;
    if (!task_started) {
        if (xTaskCreateWithCaps(radio_task, "radio", RADIO_STACK_BYTES, NULL, 4, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
            return false;
        }
        task_started = true;
    }
    return true;
}

/* ------------------------------------------------------------ public svc */

static void radio_abort_active(void)
{
    atomic_fetch_add(&radio_gen, 1);
    if (req_mux) {
        xSemaphoreTake(req_mux, portMAX_DELAY);
        req_pending = false;
        xSemaphoreGive(req_mux);
    }
    audio_stop();
    radio_vis_clear();
}

void svc_radio_play(int index)
{
    radio_req_t req = {0};
    platform_data_lock();
    bool ok = index >= 0 && index < RADIO_COUNT && index < RADIO_MAX;
    if (ok) {
        req.index = index;
        utf8_copy(req.name, sizeof(req.name), RADIO_STATIONS[index].name);
        strlcpy(req.url, RADIO_STATIONS[index].url, sizeof(req.url));
    }
    platform_data_unlock();
    if (!ok || !url_valid_len(req.url, sizeof(req.url)) || url_is_playlist(req.url)) {
        radio_abort_active();
        S.radio.status = RADIO_ERROR;
        S.radio.station_idx = ok ? index : -1;
        utf8_copy(S.radio.station, sizeof(S.radio.station), ok ? req.name : "");
        S.radio.track[0] = 0;
        utf8_copy(S.radio.error, sizeof(S.radio.error),
                  (ok && url_is_playlist(req.url)) ? "Playlist URLs unsupported" : "Invalid stream URL");
        bus_emit(EVT_RADIO, NULL);
        return;
    }
    if (!radio_worker_ensure()) {
        radio_abort_active();
        S.radio.status = RADIO_ERROR;
        S.radio.station_idx = index;
        utf8_copy(S.radio.station, sizeof(S.radio.station), req.name);
        S.radio.track[0] = 0;
        utf8_copy(S.radio.error, sizeof(S.radio.error), "Out of memory");
        bus_emit(EVT_RADIO, NULL);
        return;
    }

    uint32_t gen = atomic_fetch_add(&radio_gen, 1) + 1;
    req.gen = gen;
    audio_stop();

    xSemaphoreTake(req_mux, portMAX_DELAY);
    pending_req = req;
    req_pending = true;
    xSemaphoreGive(req_mux);

    S.radio.status = RADIO_CONNECTING;
    S.radio.station_idx = index;
    utf8_copy(S.radio.station, sizeof(S.radio.station), req.name);
    S.radio.track[0] = 0;
    S.radio.error[0] = 0;
    radio_vis_clear();
    bus_emit(EVT_RADIO, NULL);

    xSemaphoreGive(wake_sem);
}

void svc_radio_stop(void)
{
    radio_abort_active();
    S.radio.status = RADIO_OFF;
    S.radio.track[0] = 0;
    S.radio.error[0] = 0;
    bus_emit(EVT_RADIO, NULL);
}

void svc_radio_volume(int percent)
{
    audio_stream_volume(percent);
}

void svc_radio_bands(uint8_t out[RADIO_BANDS])
{
    portENTER_CRITICAL(&vis_mux);
    memcpy(out, vis_bands, RADIO_BANDS);
    portEXIT_CRITICAL(&vis_mux);
}
