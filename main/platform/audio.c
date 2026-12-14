/* Speaker (ES8311) and microphones (ES7210).
 *
 * Both chips share one I2S bus, so they are always opened together with the
 * same format: 16-bit stereo at the requested rate. Mono audio is doubled on
 * the way out and averaged on the way in.
 */
#include <dirent.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "platform.h"

static const char *TAG = "audio";

#define REC_RATE 16000
#define REC_MAX_SECONDS 20
#define CHUNK 512

static esp_codec_dev_handle_t spk, mic;
static SemaphoreHandle_t bus_lock;  /* one user of the audio bus at a time */
static SemaphoreHandle_t rec_done;
static QueueHandle_t sounds;
static volatile bool stop_flag, recording, streaming;
static volatile int stream_vol = -1;
static int stream_vol_applied = -1;
static volatile float level;
static int16_t bus_stereo[CHUNK * 2]; /* shared under bus_lock to save internal BSS */

float audio_level(void)
{
    return level;
}

static bool bus_open_vol(int rate, int vol)
{
    if (!spk || !mic) return false;
    esp_codec_dev_sample_info_t fs = {.sample_rate = (uint32_t)rate, .channel = 2, .bits_per_sample = 16};
    if (esp_codec_dev_open(spk, &fs) != ESP_CODEC_DEV_OK) return false;
    if (esp_codec_dev_open(mic, &fs) != ESP_CODEC_DEV_OK) {
        esp_codec_dev_close(spk);
        return false;
    }
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    esp_codec_dev_set_out_vol(spk, vol); /* Settings > Sound & alerts */
    esp_codec_dev_set_in_gain(mic, 30.0f);
    return true;
}

static bool bus_open(int rate)
{
    return bus_open_vol(rate, CFG.volume);
}

static void bus_close(void)
{
    esp_codec_dev_close(spk);
    esp_codec_dev_close(mic);
    level = 0;
}

static float peak_of(const int16_t *s, size_t n, size_t step)
{
    int peak = 0;
    for (size_t i = 0; i < n; i += step) {
        int v = s[i] < 0 ? -s[i] : s[i];
        if (v > peak) peak = v;
    }
    float f = (float)peak / 12000.0f;
    return f > 1 ? 1 : f;
}

static volatile uint32_t stop_gen;

void audio_stop(void)
{
    stop_gen++;
    stop_flag = true;
}

void audio_play(const int16_t *pcm, size_t samples, int rate)
{
    if (!bus_lock || recording || streaming) return;
    uint32_t gen = stop_gen;
    xSemaphoreTake(bus_lock, portMAX_DELAY);
    if (stop_gen != gen || recording || streaming) {
        xSemaphoreGive(bus_lock);
        return;
    }
    stop_flag = false;
    if (bus_open(rate)) {
        for (size_t off = 0; off < samples && !stop_flag && stop_gen == gen; off += CHUNK) {
            size_t n = samples - off < CHUNK ? samples - off : CHUNK;
            for (size_t i = 0; i < n; i++) bus_stereo[2 * i] = bus_stereo[2 * i + 1] = pcm[off + i];
            level = peak_of(pcm + off, n, 4);
            esp_codec_dev_write(spk, bus_stereo, (int)(n * 4));
        }
        bus_close();
    }
    xSemaphoreGive(bus_lock);
}

bool audio_stream_open(int rate)
{
    if (!bus_lock || !spk || !mic || recording || rate < 8000 || rate > 48000) return false;
    if (xSemaphoreTake(bus_lock, pdMS_TO_TICKS(1500)) != pdTRUE) return false;
    if (recording) {
        xSemaphoreGive(bus_lock);
        return false;
    }
    stop_flag = false;
    int vol = stream_vol >= 0 ? stream_vol : (int)CFG.volume;
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    if (!bus_open_vol(rate, vol)) {
        xSemaphoreGive(bus_lock);
        return false;
    }
    stream_vol_applied = vol;
    if (stream_vol < 0) stream_vol = vol;
    streaming = true;
    return true;
}

bool audio_stream_reopen(int rate)
{
    if (!streaming || stop_flag || recording || rate < 8000 || rate > 48000) return false;
    bus_close();
    int vol = stream_vol >= 0 ? stream_vol : (int)CFG.volume;
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    if (!bus_open_vol(rate, vol)) {
        streaming = false;
        xSemaphoreGive(bus_lock);
        return false;
    }
    stream_vol_applied = vol;
    return true;
}

void audio_stream_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    stream_vol = percent;
}

bool audio_stream_write(const int16_t *pcm, size_t frames, int channels)
{
    if (!streaming || stop_flag || recording || !pcm || (channels != 1 && channels != 2)) return false;
    int want_vol = stream_vol;
    if (want_vol >= 0 && want_vol != stream_vol_applied) {
        esp_codec_dev_set_out_vol(spk, want_vol);
        stream_vol_applied = want_vol;
    }
    for (size_t off = 0; off < frames; off += CHUNK) {
        if (stop_flag || recording) return false;
        size_t n = frames - off < CHUNK ? frames - off : CHUNK;
        if (channels == 1) {
            for (size_t i = 0; i < n; i++) bus_stereo[2 * i] = bus_stereo[2 * i + 1] = pcm[off + i];
        } else {
            memcpy(bus_stereo, pcm + off * 2, n * 4);
        }
        level = peak_of(bus_stereo, n * 2, 8);
        if (esp_codec_dev_write(spk, bus_stereo, (int)(n * 4)) != ESP_CODEC_DEV_OK) return false;
    }
    return true;
}

void audio_stream_close(void)
{
    if (!streaming) return;
    streaming = false;
    bus_close();
    xSemaphoreGive(bus_lock);
}

/* ---------------------------------------------------------------- record */

/* One recording. The record task and audio_record_stop() share it: whichever
 * finishes last frees it, so a stop that times out (the task still blocked
 * reading the microphone) can never leave the task writing into freed memory. */
enum { REC_RUNNING, REC_DONE, REC_ABANDONED };

typedef struct {
    int16_t *buf;
    size_t len;
    volatile bool stop;
    atomic_int state;
} rec_t;

static rec_t *rec; /* the recording audio_record_stop() will collect */

static void record_task(void *arg)
{
    rec_t *r = arg;
    const size_t cap = REC_RATE * REC_MAX_SECONDS;
    xSemaphoreTake(bus_lock, portMAX_DELAY);
    if (bus_open(REC_RATE)) {
        while (!r->stop && r->len + CHUNK <= cap) {
            if (esp_codec_dev_read(mic, bus_stereo, sizeof(bus_stereo)) != ESP_CODEC_DEV_OK) break;
            for (size_t i = 0; i < CHUNK; i++) r->buf[r->len + i] = (int16_t)((bus_stereo[2 * i] + bus_stereo[2 * i + 1]) / 2);
            level = peak_of(r->buf + r->len, CHUNK, 4);
            r->len += CHUNK;
        }
        bus_close();
    }
    if (rec == r) recording = false; /* ran out of room or the codec failed */
    xSemaphoreGive(bus_lock);
    int before = atomic_exchange(&r->state, REC_DONE);
    if (before == REC_ABANDONED) {
        free(r->buf);
        free(r);
    } else {
        xSemaphoreGive(rec_done);
    }
    vTaskDelete(NULL);
}

bool audio_record_start(void)
{
    if (!mic || !bus_lock || recording) return false;
    rec_t *r = calloc(1, sizeof(*r));
    if (!r) return false;
    r->buf = heap_caps_malloc(REC_RATE * REC_MAX_SECONDS * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!r->buf) {
        free(r);
        return false;
    }
    stop_flag = true; /* cut off anything still playing */
    rec = r;
    recording = true;
    xSemaphoreTake(rec_done, 0);
    if (xTaskCreate(record_task, "record", 4096, r, 6, NULL) != pdPASS) {
        recording = false;
        rec = NULL;
        free(r->buf);
        free(r);
        return false;
    }
    return true;
}

/* Returns the recording (caller frees), or NULL with *samples = 0 if there is
 * none or the microphone did not let go in time. */
int16_t *audio_record_stop(size_t *samples)
{
    *samples = 0;
    rec_t *r = rec;
    if (!r) return NULL;
    rec = NULL;
    r->stop = true;
    recording = false;
    if (xSemaphoreTake(rec_done, pdMS_TO_TICKS(2000)) != pdTRUE) {
        int expected = REC_RUNNING;
        if (atomic_compare_exchange_strong(&r->state, &expected, REC_ABANDONED)) {
            return NULL; /* the task still owns it and frees it when it ends */
        }
        /* It finished just now; its give is on the way. */
        xSemaphoreTake(rec_done, pdMS_TO_TICKS(1000));
    }
    int16_t *out = r->buf;
    *samples = r->len;
    free(r);
    return out;
}

/* ----------------------------------------------------------- UI sounds */

typedef struct {
    uint16_t hz, ms;
} tone_t;

static void play_tones(const tone_t *t, int n)
{
    if (!bus_lock || recording || streaming) return;
    uint32_t gen = stop_gen;
    xSemaphoreTake(bus_lock, portMAX_DELAY);
    if (recording || streaming || stop_gen != gen) {
        xSemaphoreGive(bus_lock);
        return;
    }
    stop_flag = false;
    /* Open the codec and PA once for the whole tone sequence so multi-beep
     * alerts and alarms do not pop or clip between notes. */
    if (bus_open(REC_RATE)) {
        for (int k = 0; k < n && !stop_flag && stop_gen == gen; k++) {
            size_t len = (size_t)REC_RATE * t[k].ms / 1000;
            if (len > REC_RATE / 4) len = REC_RATE / 4;
            /* Each chunk is computed straight into the shared stereo buffer, so no
             * tone-sized buffer sits in internal RAM. */
            for (size_t off = 0; off < len && !stop_flag && stop_gen == gen; off += CHUNK) {
                size_t chunk = len - off < CHUNK ? len - off : CHUNK;
                for (size_t j = 0; j < chunk; j++) {
                    size_t i = off + j;
                    /* Quick fade in and out so tones do not click. */
                    float env = 1.0f;
                    if (i < 80) env = (float)i / 80.0f;
                    if (len - i < 240) env = (float)(len - i) / 240.0f;
                    int16_t v = t[k].hz ? (int16_t)(9000.0f * env * sinf(6.2831853f * t[k].hz * (float)i / REC_RATE)) : 0;
                    bus_stereo[2 * j] = bus_stereo[2 * j + 1] = v;
                }
                esp_codec_dev_write(spk, bus_stereo, (int)(chunk * 4));
            }
        }
        bus_close();
    }
    xSemaphoreGive(bus_lock);
}

static void play_shutter(bool film_advance)
{
    if (!bus_lock || recording || streaming) return;
    uint32_t gen = stop_gen;
    xSemaphoreTake(bus_lock, portMAX_DELAY);
    if (recording || streaming || stop_gen != gen) {
        xSemaphoreGive(bus_lock);
        return;
    }
    stop_flag = false;
    if (bus_open(REC_RATE)) {
        size_t total = (size_t)REC_RATE * (film_advance ? 210u : 75u) / 1000u;
        uint32_t rng = 0x5A3C9E1Du;
        for (size_t off = 0; off < total && !stop_flag && stop_gen == gen; off += CHUNK) {
            size_t chunk = total - off < CHUNK ? total - off : CHUNK;
            for (size_t j = 0; j < chunk; j++) {
                size_t i = off + j;
                float t_ms = (float)i * 1000.0f / (float)REC_RATE;
                rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                float n = ((float)(int32_t)(rng & 0xFFFF) / 32768.0f) - 1.0f;
                float s = 0.0f;
                /* First curtain metallic click (0..18 ms) */
                if (t_ms < 18.0f) {
                    float env = expf(-t_ms * 0.35f);
                    s += env * (0.55f * n + 0.45f * sinf(6.2831853f * 2400.0f * (float)i / REC_RATE));
                }
                /* Second curtain mechanical slap (38..62 ms) */
                if (t_ms >= 38.0f && t_ms < 62.0f) {
                    float dt = t_ms - 38.0f;
                    float env = expf(-dt * 0.28f);
                    s += env * (0.50f * n + 0.50f * sinf(6.2831853f * 1150.0f * (float)i / REC_RATE));
                }
                /* Mechanical film-advance ratchet whirr (80..205 ms) */
                if (film_advance && t_ms >= 80.0f && t_ms < 205.0f) {
                    float dt = t_ms - 80.0f;
                    float env = (dt < 12.0f ? dt / 12.0f : 1.0f) * (dt > 105.0f ? (125.0f - dt) / 20.0f : 1.0f);
                    float mod = 0.5f + 0.5f * sinf(6.2831853f * 58.0f * dt / 1000.0f);
                    s += 0.22f * env * mod * (0.65f * n + 0.35f * sinf(6.2831853f * 420.0f * (float)i / REC_RATE));
                }
                int32_t v = (int32_t)(s * 14000.0f);
                if (v > 32000) v = 32000;
                if (v < -32000) v = -32000;
                bus_stereo[2 * j] = bus_stereo[2 * j + 1] = (int16_t)v;
            }
            esp_codec_dev_write(spk, bus_stereo, (int)(chunk * 4));
        }
        bus_close();
    }
    xSemaphoreGive(bus_lock);
}

static void sound_task(void *arg)
{
    LV_UNUSED(arg);
    static const tone_t tap[] = {{1900, 14}};
    static const tone_t notify[] = {{880, 70}, {1320, 110}};
    static const tone_t alarm[] = {{1568, 130}, {0, 70}, {1568, 130}, {0, 70}, {1568, 130}, {0, 220},
                                   {1568, 130}, {0, 70}, {1568, 130}, {0, 70}, {1568, 130}};
    static const tone_t good[] = {{1047, 60}, {1568, 100}};
    static const tone_t bad[] = {{392, 90}, {294, 150}};
    static const tone_t tick[] = {{1650, 14}};
    static const tone_t tock[] = {{1080, 14}};
    static const tone_t chime[] = {{528, 110}, {660, 160}};
    for (;;) {
        int id;
        if (xQueueReceive(sounds, &id, portMAX_DELAY) != pdTRUE) continue;
        switch (id) {
        case SND_TAP: play_tones(tap, 1); break;
        case SND_NOTIFY: play_tones(notify, 2); break;
        case SND_ALARM: play_tones(alarm, 11); break;
        case SND_OK: play_tones(good, 2); break;
        case SND_ERROR: play_tones(bad, 2); break;
        case SND_TICK: play_tones(tick, 1); break;
        case SND_TOCK: play_tones(tock, 1); break;
        case SND_CHIME: play_tones(chime, 2); break;
        case SND_SHUTTER: play_shutter(false); break;
        case SND_SHUTTER_FILM: play_shutter(true); break;
        }
    }
}

/* ------------------------------------------- live mic monitor (dB + pitch) */

static volatile bool mon_want, mon_running;
static volatile float mon_db = 32.0f, mon_hz = 0.0f, mon_lvl = 0.0f;

static float detect_pitch_hz(const int16_t *x, int n, int rate)
{
    /* Normalized autocorrelation over 70..1000 Hz (lags 16..228 at 16 kHz). */
    int min_lag = rate / 1000;
    int max_lag = rate / 70;
    if (max_lag >= n - 64) max_lag = n - 64;
    if (min_lag < 8 || max_lag <= min_lag) return 0.0f;

    float best_r = 0.0f;
    int best_lag = 0;
    float prev_r = 0.0f, next_r = 0.0f;
    int win = n - max_lag;
    /* Pre-step by 2 for fast coarse scan, then refine around peak. */
    for (int lag = min_lag; lag <= max_lag; lag += 2) {
        float num = 0.0f, d1 = 0.0f, d2 = 0.0f;
        for (int i = 0; i < win; i += 2) {
            float a = (float)x[i], b = (float)x[i + lag];
            num += a * b;
            d1 += a * a;
            d2 += b * b;
        }
        float den = sqrtf(d1 * d2);
        float r = den > 1.0f ? num / den : 0.0f;
        if (r > best_r) best_r = r, best_lag = lag;
    }
    if (best_r < 0.52f || best_lag <= min_lag || best_lag >= max_lag) return 0.0f;
    /* Fine scan ±2 lags at full resolution. */
    float fine_best = 0.0f;
    int fine_lag = best_lag;
    for (int lag = best_lag - 2; lag <= best_lag + 2; lag++) {
        if (lag < min_lag || lag > max_lag) continue;
        float num = 0.0f, d1 = 0.0f, d2 = 0.0f;
        for (int i = 0; i < win; i++) {
            float a = (float)x[i], b = (float)x[i + lag];
            num += a * b;
            d1 += a * a;
            d2 += b * b;
        }
        float den = sqrtf(d1 * d2);
        float r = den > 1.0f ? num / den : 0.0f;
        if (r > fine_best) fine_best = r, fine_lag = lag;
    }
    if (fine_best < 0.55f) return 0.0f;
    /* Parabolic interpolation with neighbours for sub-cent accuracy. */
    for (int d = -1; d <= 1; d += 2) {
        int lag = fine_lag + d;
        float num = 0.0f, d1 = 0.0f, d2 = 0.0f;
        for (int i = 0; i < win; i++) {
            float a = (float)x[i], b = (float)x[i + lag];
            num += a * b;
            d1 += a * a;
            d2 += b * b;
        }
        float den = sqrtf(d1 * d2);
        float r = den > 1.0f ? num / den : 0.0f;
        if (d < 0) prev_r = r;
        else next_r = r;
    }
    float denom = 2.0f * (prev_r - 2.0f * fine_best + next_r);
    float shift = fabsf(denom) > 1e-4f ? (prev_r - next_r) / denom : 0.0f;
    if (shift < -0.5f || shift > 0.5f) shift = 0.0f;
    return (float)rate / ((float)fine_lag + shift);
}

static void mic_mon_task(void *arg)
{
    LV_UNUSED(arg);
    int16_t *mono = heap_caps_malloc(1024 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (mono && bus_lock && xSemaphoreTake(bus_lock, pdMS_TO_TICKS(1500)) == pdTRUE) {
        if (bus_open(REC_RATE)) {
            while (mon_want && !recording) {
                bool ok = true;
                for (int b = 0; b < 2; b++) {
                    if (esp_codec_dev_read(mic, bus_stereo, sizeof(bus_stereo)) != ESP_CODEC_DEV_OK) {
                        ok = false;
                        break;
                    }
                    for (int i = 0; i < CHUNK; i++) {
                        mono[b * CHUNK + i] = (int16_t)((bus_stereo[2 * i] + bus_stereo[2 * i + 1]) / 2);
                    }
                }
                if (!ok) break;
                double sum = 0.0;
                for (int i = 0; i < 1024; i++) {
                    double v = (double)mono[i];
                    sum += v * v;
                }
                float rms = (float)sqrt(sum / 1024.0);
                float db = rms > 1.0f ? (20.0f * log10f(rms / 32768.0f) + 104.0f) : 28.0f;
                if (db < 28.0f) db = 28.0f;
                if (db > 115.0f) db = 115.0f;
                mon_db = mon_db * 0.6f + db * 0.4f;
                mon_lvl = peak_of(mono, 1024, 4);
                mon_hz = rms > 180.0f ? detect_pitch_hz(mono, 1024, REC_RATE) : 0.0f;
            }
            bus_close();
        }
        xSemaphoreGive(bus_lock);
    }
    free(mono);
    mon_running = false;
    mon_hz = 0.0f;
    mon_lvl = 0.0f;
    vTaskDelete(NULL);
}

void svc_mic_monitor(bool on)
{
    mon_want = on;
    if (!on || mon_running || !mic || !bus_lock) return;
    mon_running = true;
    if (xTaskCreateWithCaps(mic_mon_task, "mic-mon", 4096, NULL, 4, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        mon_running = false;
    }
}

bool svc_mic_stats(float *db, float *hz, float *lvl)
{
    if (db) *db = mon_db;
    if (hz) *hz = mon_hz;
    if (lvl) *lvl = mon_lvl;
    return mon_running;
}

/* ------------------------------------------------------------ voice memos */

#define MEMO_DIR "/data/memos"
#define MEMO_RATE 8000
#define MEMO_MAX_SEC 15

static volatile bool memo_rec_flag;
static volatile int memo_play_idx = -1;

typedef struct {
    bool recording;
    int playing;
    uint16_t rec_sec;
    int count;
    struct {
        char name[16];
        uint16_t seconds;
    } items[8];
} memo_snap_t;

static void memo_apply(void *arg)
{
    memo_snap_t *m = arg;
    S.memo.recording = m->recording;
    S.memo.playing = m->playing;
    S.memo.rec_sec = m->rec_sec;
    S.memo.count = m->count;
    memcpy(S.memo.items, m->items, sizeof(S.memo.items));
    free(m);
    bus_emit(EVT_MEMOS, NULL);
}

static void memo_scan_publish(uint16_t rec_sec)
{
    mkdir(MEMO_DIR, 0755);
    memo_snap_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->recording = memo_rec_flag;
    m->playing = memo_play_idx;
    m->rec_sec = rec_sec;
    DIR *d = opendir(MEMO_DIR);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && m->count < 8) {
            if (e->d_name[0] != 'm' || !strstr(e->d_name, ".pcm")) continue;
            char path[64];
            snprintf(path, sizeof(path), MEMO_DIR "/%.15s", e->d_name);
            struct stat st;
            if (stat(path, &st) != 0 || st.st_size < 1600) continue;
            strlcpy(m->items[m->count].name, e->d_name, sizeof(m->items[0].name));
            uint32_t sec = (uint32_t)((st.st_size / 2 + MEMO_RATE / 2) / MEMO_RATE);
            m->items[m->count].seconds = (uint16_t)(sec ? sec : 1);
            m->count++;
        }
        closedir(d);
    }
    /* Sort newest first by filename (mNNNN.pcm). */
    for (int i = 0; i < m->count; i++) {
        for (int j = i + 1; j < m->count; j++) {
            if (strcmp(m->items[j].name, m->items[i].name) > 0) {
                char tn[16];
                uint16_t ts = m->items[i].seconds;
                strlcpy(tn, m->items[i].name, sizeof(tn));
                strlcpy(m->items[i].name, m->items[j].name, sizeof(m->items[i].name));
                m->items[i].seconds = m->items[j].seconds;
                strlcpy(m->items[j].name, tn, sizeof(m->items[j].name));
                m->items[j].seconds = ts;
            }
        }
    }
    if (!ui_post(memo_apply, m)) free(m);
}

static void memo_rec_task(void *arg)
{
    LV_UNUSED(arg);
    mon_want = false;
    mkdir(MEMO_DIR, 0755);
    /* Pick next free filename mNNNN.pcm. */
    int hi = 0;
    DIR *d = opendir(MEMO_DIR);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            int n = 0;
            if (sscanf(e->d_name, "m%d.pcm", &n) == 1 && n > hi) hi = n;
        }
        closedir(d);
    }
    char path[64];
    snprintf(path, sizeof(path), MEMO_DIR "/m%04d.pcm", hi + 1);
    FILE *f = fopen(path, "wb");
    int16_t mono[CHUNK];
    size_t written = 0;
    if (f && bus_lock && xSemaphoreTake(bus_lock, pdMS_TO_TICKS(2000)) == pdTRUE) {
        if (bus_open(MEMO_RATE)) {
            uint16_t last_sec = 0;
            while (memo_rec_flag && written + CHUNK <= (size_t)MEMO_RATE * MEMO_MAX_SEC) {
                if (esp_codec_dev_read(mic, bus_stereo, sizeof(bus_stereo)) != ESP_CODEC_DEV_OK) break;
                for (int i = 0; i < CHUNK; i++) mono[i] = (int16_t)((bus_stereo[2 * i] + bus_stereo[2 * i + 1]) / 2);
                if (fwrite(mono, sizeof(int16_t), CHUNK, f) != CHUNK) break;
                written += CHUNK;
                level = peak_of(mono, CHUNK, 4);
                uint16_t sec = (uint16_t)(written / MEMO_RATE);
                if (sec != last_sec) {
                    last_sec = sec;
                    memo_scan_publish(sec);
                }
            }
            bus_close();
        }
        xSemaphoreGive(bus_lock);
    }
    recording = false;
    if (f) fclose(f);
    if (written < MEMO_RATE / 2) unlink(path);
    memo_rec_flag = false;
    memo_scan_publish(0);
    vTaskDelete(NULL);
}

static void memo_play_task(void *arg)
{
    char *name = arg;
    char path[64];
    snprintf(path, sizeof(path), MEMO_DIR "/%.15s", name);
    free(name);
    FILE *f = fopen(path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz <= (long)(MEMO_RATE * MEMO_MAX_SEC * 2)) {
            int16_t *pcm = heap_caps_malloc((size_t)sz, MALLOC_CAP_SPIRAM);
            if (pcm) {
                size_t got = fread(pcm, 1, (size_t)sz, f);
                audio_play(pcm, got / 2, MEMO_RATE);
                free(pcm);
            }
        }
        fclose(f);
    }
    memo_play_idx = -1;
    memo_scan_publish(0);
    vTaskDelete(NULL);
}

void svc_memo_record(bool on)
{
    if (!on) {
        memo_rec_flag = false;
        return;
    }
    if (memo_rec_flag || recording || !mic || !bus_lock) return;
    recording = true;
    audio_stop();
    memo_play_idx = -1;
    memo_rec_flag = true;
    memo_scan_publish(0);
    /* Internal RAM stack required because fwrite touches FATFS flash. */
    if (xTaskCreate(memo_rec_task, "memo-rec", 4096, NULL, 5, NULL) != pdPASS) {
        recording = false;
        memo_rec_flag = false;
        memo_scan_publish(0);
    }
}

void svc_memo_play(int index)
{
    audio_stop();
    if (index < 0 || index >= S.memo.count) {
        memo_play_idx = -1;
        memo_scan_publish(0);
        return;
    }
    char *name = strdup(S.memo.items[index].name);
    if (!name) return;
    memo_play_idx = index;
    memo_scan_publish(0);
    if (xTaskCreate(memo_play_task, "memo-play", 4096, name, 4, NULL) != pdPASS) {
        free(name);
        memo_play_idx = -1;
        memo_scan_publish(0);
    }
}

static void memo_del_task(void *arg)
{
    char *name = arg;
    char path[64];
    snprintf(path, sizeof(path), MEMO_DIR "/%.15s", name);
    free(name);
    unlink(path);
    memo_scan_publish(0);
    vTaskDelete(NULL);
}

void svc_memo_delete(int index)
{
    if (index < 0 || index >= S.memo.count) return;
    if (memo_play_idx == index) audio_stop();
    char *name = strdup(S.memo.items[index].name);
    if (!name) return;
    if (xTaskCreate(memo_del_task, "memo-del", 3072, name, 3, NULL) != pdPASS) free(name);
}

void svc_sound(int id)
{
    if (sounds && !recording && !streaming) xQueueSend(sounds, &id, 0);
}

void audio_init(void)
{
    spk = bsp_audio_codec_speaker_init();
    mic = bsp_audio_codec_microphone_init();
    if (!spk || !mic) {
        ESP_LOGW(TAG, "audio chips did not start: sounds and the assistant are off");
        return;
    }
    bus_lock = xSemaphoreCreateMutex();
    rec_done = xSemaphoreCreateBinary();
    sounds = xQueueCreate(4, sizeof(int));
    /* Stacks in external RAM: these tasks never touch flash, and internal RAM is scarce. */
    xTaskCreateWithCaps(sound_task, "sound", 4096, NULL, 4, NULL, MALLOC_CAP_SPIRAM);
    memo_scan_publish(0);
}
