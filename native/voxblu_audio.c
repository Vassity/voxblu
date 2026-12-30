#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define VB_SAMPLE_RATE 16000u
#define VB_CHUNK_FRAMES 320u /* 20 ms */
#define VB_RING_CAP (VB_SAMPLE_RATE * 30u)
#define VB_WAVE_COLS 300u

typedef struct AudioState {
    pthread_mutex_t mu;
    pthread_t thread;
    int running;
    int thread_active;
    int use_s16;
    char device[256];
    char last_err[256];

    float ring[VB_RING_CAP];
    size_t r_head;
    size_t r_tail;
    size_t r_count;

    float wave[VB_WAVE_COLS];
    size_t w_head;
    size_t w_count;

    float peak;
    float rms;
    float peak_dbfs;
    float held_dbfs;
    int64_t last_meter_ms;
    int acc_count;
    float acc_peak;
} AudioState;

static AudioState g_audio = {
    .mu = PTHREAD_MUTEX_INITIALIZER,
    .peak_dbfs = -120.0f,
    .held_dbfs = -120.0f,
};

/* ---- Common XDG / FS helpers ---- */

static int join_xdg(const char *env_name, const char *fallback_rel, char *buf, size_t cap) {
    if (!buf || cap == 0) return -1;
    const char *base = getenv(env_name);
    if (base && base[0] != '\0') {
        int n = snprintf(buf, cap, "%s/voxblu", base);
        return (n > 0 && (size_t)n < cap) ? 0 : -1;
    }
    const char *home = getenv("HOME");
    if (!home || home[0] == '\0') return -1;
    int n = snprintf(buf, cap, "%s/%s/voxblu", home, fallback_rel);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_xdg_config_dir(char *buf, size_t cap) {
    return join_xdg("XDG_CONFIG_HOME", ".config", buf, cap);
}

int voxblu_xdg_data_dir(char *buf, size_t cap) {
    return join_xdg("XDG_DATA_HOME", ".local/share", buf, cap);
}

int voxblu_xdg_runtime_dir(char *buf, size_t cap) {
    if (!buf || cap == 0) return -1;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && rt[0] != '\0') {
        int n = snprintf(buf, cap, "%s/voxblu", rt);
        return (n > 0 && (size_t)n < cap) ? 0 : -1;
    }
    int n = snprintf(buf, cap, "/tmp/voxblu-%lu", (unsigned long)getuid());
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_mkdir_p(const char *path) {
    if (!path || path[0] == '\0') return -1;
    char tmp[1024];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, path, len + 1);
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0700) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0700) != 0 && errno != EEXIST) return -1;
    return 0;
}

int voxblu_file_exists(const char *path) {
    if (!path || !path[0]) return 0;
    struct stat st;
    return (stat(path, &st) == 0 && S_ISREG(st.st_mode)) ? 1 : 0;
}

int64_t voxblu_file_size(const char *path) {
    if (!path || !path[0]) return -1;
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    return (int64_t)st.st_size;
}

int voxblu_remove_file(const char *path) {
    if (!path || !path[0]) return -1;
    if (unlink(path) == 0 || errno == ENOENT) return 0;
    return -1;
}

int voxblu_read_text_file(const char *path, char *out, size_t cap) {
    if (!path || !out || cap == 0) return -1;
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    size_t n = fread(out, 1, cap - 1, fp);
    int err = ferror(fp);
    fclose(fp);
    if (err) return -1;
    out[n] = '\0';
    return (int)n;
}

int voxblu_write_text_atomic(const char *path, const char *text) {
    if (!path || !text) return -1;
    char dir[1024];
    size_t plen = strlen(path);
    if (plen + 16 >= sizeof(dir)) return -1;
    memcpy(dir, path, plen + 1);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (voxblu_mkdir_p(dir) != 0) return -1;
    }
    char tmp[1040];
    snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", path, (long)getpid());
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return -1;
    size_t len = strlen(text);
    if (len > 0 && fwrite(text, 1, len, fp) != len) {
        fclose(fp);
        unlink(tmp);
        return -1;
    }
    if (fclose(fp) != 0) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int voxblu_append_line(const char *path, const char *line) {
    if (!path || !line) return -1;
    char dir[1024];
    size_t plen = strlen(path);
    if (plen >= sizeof(dir)) return -1;
    memcpy(dir, path, plen + 1);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (voxblu_mkdir_p(dir) != 0) return -1;
    }
    FILE *fp = fopen(path, "ab");
    if (!fp) return -1;
    size_t len = strlen(line);
    int ok = (len == 0 || fwrite(line, 1, len, fp) == len) && fputc('\n', fp) != EOF;
    if (fclose(fp) != 0) ok = 0;
    return ok ? 0 : -1;
}

int64_t voxblu_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void voxblu_sleep_ms(uint32_t ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000u;
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    nanosleep(&ts, NULL);
}

/* ---- Audio ring & capture thread ---- */

static float linear_to_dbfs(float v) {
    if (v <= 1e-6f) return -120.0f;
    float d = 20.0f * log10f(v);
    return d < -120.0f ? -120.0f : (d > 0.0f ? 0.0f : d);
}

static void push_samples_locked(const float *samples, size_t n) {
    if (n == 0) return;
    float peak = 0.0f;
    double sum_sq = 0.0;
    for (size_t i = 0; i < n; i++) {
        float s = samples[i];
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        float a = fabsf(s);
        if (a > peak) peak = a;
        sum_sq += (double)s * (double)s;

        if (g_audio.r_count == VB_RING_CAP) {
            g_audio.r_tail = (g_audio.r_tail + 1) % VB_RING_CAP;
            g_audio.r_count--;
        }
        g_audio.ring[g_audio.r_head] = s;
        g_audio.r_head = (g_audio.r_head + 1) % VB_RING_CAP;
        g_audio.r_count++;

        if (a > g_audio.acc_peak) g_audio.acc_peak = a;
        g_audio.acc_count++;
        if (g_audio.acc_count >= 160) { /* 10 ms column at 16 kHz */
            g_audio.wave[g_audio.w_head] = g_audio.acc_peak;
            g_audio.w_head = (g_audio.w_head + 1) % VB_WAVE_COLS;
            if (g_audio.w_count < VB_WAVE_COLS) g_audio.w_count++;
            g_audio.acc_peak = 0.0f;
            g_audio.acc_count = 0;
        }
    }

    int64_t now = voxblu_now_ms();
    float dt = g_audio.last_meter_ms > 0 ? (float)(now - g_audio.last_meter_ms) / 1000.0f : 0.02f;
    if (dt < 0.001f) dt = 0.001f;
    if (dt > 0.5f) dt = 0.5f;
    g_audio.last_meter_ms = now;

    float rms = (float)sqrt(sum_sq / (double)n);
    float dbfs = linear_to_dbfs(peak);
    g_audio.peak = peak;
    g_audio.rms = rms;
    g_audio.peak_dbfs = dbfs;
    if (dbfs >= g_audio.held_dbfs) {
        g_audio.held_dbfs = dbfs;
    } else {
        g_audio.held_dbfs -= 6.0f * dt;
        if (g_audio.held_dbfs < -120.0f) g_audio.held_dbfs = -120.0f;
    }
}

static void set_audio_err(const char *msg) {
    pthread_mutex_lock(&g_audio.mu);
    snprintf(g_audio.last_err, sizeof(g_audio.last_err), "%s", msg ? msg : "unknown audio error");
    pthread_mutex_unlock(&g_audio.mu);
}

static snd_pcm_t *open_pcm_capture(const char *dev, int *use_s16_out) {
    snd_pcm_t *pcm = NULL;
    const char *name = (dev && dev[0] && strcmp(dev, "default") != 0) ? dev : "default";
    int rc = snd_pcm_open(&pcm, name, SND_PCM_STREAM_CAPTURE, 0);
    if (rc < 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Cannot open mic '%s': %s", name, snd_strerror(rc));
        set_audio_err(msg);
        return NULL;
    }

    snd_pcm_format_t fmts[2] = { SND_PCM_FORMAT_FLOAT_LE, SND_PCM_FORMAT_S16_LE };
    for (int i = 0; i < 2; i++) {
        snd_pcm_hw_params_t *hw = NULL;
        if (snd_pcm_hw_params_malloc(&hw) < 0) continue;
        int ok = snd_pcm_hw_params_any(pcm, hw) >= 0 &&
                 snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0 &&
                 snd_pcm_hw_params_set_format(pcm, hw, fmts[i]) >= 0;
        unsigned int rate = VB_SAMPLE_RATE;
        if (ok) ok = snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, NULL) >= 0 &&
                     rate >= 15500u && rate <= 16500u &&
                     snd_pcm_hw_params_set_channels(pcm, hw, 1) >= 0;
        if (ok) {
            snd_pcm_uframes_t period = VB_CHUNK_FRAMES;
            snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, NULL);
            ok = snd_pcm_hw_params(pcm, hw) == 0 && snd_pcm_prepare(pcm) == 0;
        }
        snd_pcm_hw_params_free(hw);
        if (ok) {
            *use_s16_out = (fmts[i] == SND_PCM_FORMAT_S16_LE);
            return pcm;
        }
    }

    /* Fallback via plughw/default conversion if raw 16kHz float/s16 failed */
    snd_pcm_close(pcm);
    rc = snd_pcm_open(&pcm, name, SND_PCM_STREAM_CAPTURE, 0);
    if (rc < 0) return NULL;
    rc = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                            1, VB_SAMPLE_RATE, 1, 80000);
    if (rc < 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Cannot configure 16 kHz capture on '%s': %s", name, snd_strerror(rc));
        set_audio_err(msg);
        snd_pcm_close(pcm);
        return NULL;
    }
    *use_s16_out = 1;
    return pcm;
}

static void *audio_thread_main(void *arg) {
    (void)arg;
    char dev[256];
    pthread_mutex_lock(&g_audio.mu);
    snprintf(dev, sizeof(dev), "%s", g_audio.device);
    pthread_mutex_unlock(&g_audio.mu);

    int use_s16 = 0;
    snd_pcm_t *pcm = open_pcm_capture(dev, &use_s16);
    if (!pcm) {
        pthread_mutex_lock(&g_audio.mu);
        g_audio.running = 0;
        pthread_mutex_unlock(&g_audio.mu);
        return NULL;
    }

    float fbuf[VB_CHUNK_FRAMES];
    int16_t sbuf[VB_CHUNK_FRAMES];

    for (;;) {
        pthread_mutex_lock(&g_audio.mu);
        int run = g_audio.running;
        pthread_mutex_unlock(&g_audio.mu);
        if (!run) break;

        snd_pcm_sframes_t got = use_s16
            ? snd_pcm_readi(pcm, sbuf, VB_CHUNK_FRAMES)
            : snd_pcm_readi(pcm, fbuf, VB_CHUNK_FRAMES);

        if (got == -EPIPE) {
            snd_pcm_prepare(pcm);
            continue;
        } else if (got == -EAGAIN) {
            voxblu_sleep_ms(5);
            continue;
        } else if (got < 0) {
            if (snd_pcm_recover(pcm, (int)got, 1) < 0) {
                char msg[256];
                snprintf(msg, sizeof(msg), "Audio read failed: %s", snd_strerror((int)got));
                set_audio_err(msg);
                break;
            }
            continue;
        }

        if (got > 0) {
            if (use_s16) {
                for (snd_pcm_sframes_t i = 0; i < got; i++) {
                    fbuf[i] = (float)sbuf[i] / 32768.0f;
                }
            }
            pthread_mutex_lock(&g_audio.mu);
            push_samples_locked(fbuf, (size_t)got);
            pthread_mutex_unlock(&g_audio.mu);
        }
    }

    snd_pcm_close(pcm);
    pthread_mutex_lock(&g_audio.mu);
    g_audio.running = 0;
    pthread_mutex_unlock(&g_audio.mu);
    return NULL;
}

int voxblu_audio_start(const char *device) {
    voxblu_audio_stop();
    pthread_mutex_lock(&g_audio.mu);
    snprintf(g_audio.device, sizeof(g_audio.device), "%s",
             (device && device[0]) ? device : "default");
    g_audio.last_err[0] = '\0';
    g_audio.r_head = 0;
    g_audio.r_tail = 0;
    g_audio.r_count = 0;
    g_audio.w_head = 0;
    g_audio.w_count = 0;
    g_audio.acc_peak = 0.0f;
    g_audio.acc_count = 0;
    g_audio.peak = 0.0f;
    g_audio.rms = 0.0f;
    g_audio.peak_dbfs = -120.0f;
    g_audio.held_dbfs = -120.0f;
    g_audio.last_meter_ms = voxblu_now_ms();
    g_audio.running = 1;
    int rc = pthread_create(&g_audio.thread, NULL, audio_thread_main, NULL);
    if (rc != 0) {
        g_audio.running = 0;
        snprintf(g_audio.last_err, sizeof(g_audio.last_err), "pthread_create failed: %d", rc);
        pthread_mutex_unlock(&g_audio.mu);
        return -1;
    }
    g_audio.thread_active = 1;
    pthread_mutex_unlock(&g_audio.mu);
    /* Wait briefly to catch immediate open failures (e.g. missing mic). */
    voxblu_sleep_ms(40);
    pthread_mutex_lock(&g_audio.mu);
    int failed = (g_audio.last_err[0] != '\0' && !g_audio.running);
    pthread_mutex_unlock(&g_audio.mu);
    if (failed) {
        voxblu_audio_stop();
        return -1;
    }
    return 0;
}

void voxblu_audio_stop(void) {
    pthread_mutex_lock(&g_audio.mu);
    g_audio.running = 0;
    int join = g_audio.thread_active;
    pthread_t th = g_audio.thread;
    g_audio.thread_active = 0;
    pthread_mutex_unlock(&g_audio.mu);
    if (join) pthread_join(th, NULL);
    pthread_mutex_lock(&g_audio.mu);
    g_audio.peak = 0.0f;
    g_audio.rms = 0.0f;
    pthread_mutex_unlock(&g_audio.mu);
}

int voxblu_audio_is_recording(void) {
    pthread_mutex_lock(&g_audio.mu);
    int r = g_audio.running;
    pthread_mutex_unlock(&g_audio.mu);
    return r;
}

size_t voxblu_audio_read(float *out, size_t max_samples) {
    if (!out || max_samples == 0) return 0;
    pthread_mutex_lock(&g_audio.mu);
    size_t n = max_samples < g_audio.r_count ? max_samples : g_audio.r_count;
    for (size_t i = 0; i < n; i++) {
        out[i] = g_audio.ring[g_audio.r_tail];
        g_audio.r_tail = (g_audio.r_tail + 1) % VB_RING_CAP;
    }
    g_audio.r_count -= n;
    pthread_mutex_unlock(&g_audio.mu);
    return n;
}

void voxblu_audio_get_meter(VoxbluMeter *out) {
    if (!out) return;
    pthread_mutex_lock(&g_audio.mu);
    out->peak = g_audio.peak;
    out->rms = g_audio.rms;
    out->peak_dbfs = g_audio.peak_dbfs;
    out->held_dbfs = g_audio.held_dbfs;
    out->recording = g_audio.running;
    out->vad_hint = g_audio.rms > 0.012f ? 1 : 0;
    pthread_mutex_unlock(&g_audio.mu);
}

size_t voxblu_audio_get_wave_ring(float *out, size_t max_cols) {
    if (!out || max_cols == 0) return 0;
    pthread_mutex_lock(&g_audio.mu);
    size_t count = g_audio.w_count;
    if (count > max_cols) count = max_cols;
    size_t start = (g_audio.w_head + VB_WAVE_COLS - count) % VB_WAVE_COLS;
    for (size_t i = 0; i < count; i++) {
        out[i] = g_audio.wave[(start + i) % VB_WAVE_COLS];
    }
    pthread_mutex_unlock(&g_audio.mu);
    return count;
}

int voxblu_audio_list_devices(char *out, size_t cap) {
    if (!out || cap < 16) return -1;
    size_t pos = 0;
    int w = snprintf(out + pos, cap - pos, "default\n");
    if (w < 0 || (size_t)w >= cap - pos) return -1;
    pos += (size_t)w;

    void **hints = NULL;
    if (snd_device_name_hint(-1, "pcm", &hints) == 0 && hints) {
        for (void **h = hints; *h; h++) {
            char *io = snd_device_name_get_hint(*h, "IOID");
            if (io && strcmp(io, "Output") == 0) {
                free(io);
                continue;
            }
            free(io);
            char *name = snd_device_name_get_hint(*h, "NAME");
            if (name && name[0] && strcmp(name, "default") != 0 && strcmp(name, "null") != 0) {
                if (strncmp(name, "plughw:", 7) == 0 || strncmp(name, "pipewire", 8) == 0 ||
                    strncmp(name, "pulse", 5) == 0 || strncmp(name, "hw:", 3) == 0) {
                    size_t nlen = strlen(name);
                    if (pos + nlen + 2 < cap) {
                        memcpy(out + pos, name, nlen);
                        out[pos + nlen] = '\n';
                        pos += nlen + 1;
                    }
                }
            }
            free(name);
        }
        snd_device_name_free_hint(hints);
    }
    out[pos] = '\0';
    return (int)pos;
}

int voxblu_audio_last_error(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    pthread_mutex_lock(&g_audio.mu);
    int n = snprintf(out, cap, "%s", g_audio.last_err);
    pthread_mutex_unlock(&g_audio.mu);
    return n;
}

/* ---- Minimal PCM/Float WAV loader + linear resampler to 16 kHz mono ---- */

static uint16_t rd_u16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int voxblu_read_wav_16k(const char *path, float **out_pcm, size_t *out_len, char *err, size_t err_cap) {
    if (!path || !out_pcm || !out_len) {
        if (err && err_cap) snprintf(err, err_cap, "invalid arguments");
        return -1;
    }
    *out_pcm = NULL;
    *out_len = 0;

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        if (err && err_cap) snprintf(err, err_cap, "cannot open WAV: %s", strerror(errno));
        return -1;
    }

    uint8_t hdr[12];
    if (fread(hdr, 1, 12, fp) != 12 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fclose(fp);
        if (err && err_cap) snprintf(err, err_cap, "not a RIFF/WAVE file");
        return -1;
    }

    uint16_t fmt = 0, channels = 0, bits = 0;
    uint32_t sample_rate = 0;
    uint8_t *data = NULL;
    uint32_t data_size = 0;

    while (!feof(fp)) {
        uint8_t chdr[8];
        if (fread(chdr, 1, 8, fp) != 8) break;
        uint32_t csz = rd_u32(chdr + 4);
        if (memcmp(chdr, "fmt ", 4) == 0 && csz >= 16) {
            uint8_t fbuf[64];
            uint32_t rd = csz < sizeof(fbuf) ? csz : sizeof(fbuf);
            if (fread(fbuf, 1, rd, fp) != rd) break;
            if (csz > rd) fseek(fp, (long)(csz - rd), SEEK_CUR);
            fmt = rd_u16(fbuf);
            channels = rd_u16(fbuf + 2);
            sample_rate = rd_u32(fbuf + 4);
            bits = rd_u16(fbuf + 14);
        } else if (memcmp(chdr, "data", 4) == 0) {
            data = (uint8_t *)malloc(csz ? csz : 1);
            if (!data) {
                fclose(fp);
                if (err && err_cap) snprintf(err, err_cap, "out of memory");
                return -1;
            }
            if (csz > 0 && fread(data, 1, csz, fp) != csz) {
                free(data);
                fclose(fp);
                if (err && err_cap) snprintf(err, err_cap, "truncated WAV data chunk");
                return -1;
            }
            data_size = csz;
        } else {
            fseek(fp, (long)csz, SEEK_CUR);
        }
        if (csz & 1u) fseek(fp, 1, SEEK_CUR);
    }
    fclose(fp);

    if (!data || channels == 0 || sample_rate == 0 ||
        !((fmt == 1 && bits == 16) || (fmt == 3 && bits == 32))) {
        free(data);
        if (err && err_cap) snprintf(err, err_cap, "unsupported WAV format (need PCM16 or Float32)");
        return -1;
    }

    size_t bps = bits / 8u;
    size_t frame_bytes = (size_t)channels * bps;
    size_t frames = data_size / frame_bytes;
    float *mono = (float *)malloc((frames ? frames : 1) * sizeof(float));
    if (!mono) {
        free(data);
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }

    for (size_t i = 0; i < frames; i++) {
        float acc = 0.0f;
        for (uint16_t c = 0; c < channels; c++) {
            const uint8_t *p = data + i * frame_bytes + (size_t)c * bps;
            if (fmt == 1) {
                int16_t s = (int16_t)rd_u16(p);
                acc += (float)s / 32768.0f;
            } else {
                float f;
                memcpy(&f, p, 4);
                acc += f;
            }
        }
        mono[i] = acc / (float)channels;
    }
    free(data);

    if (sample_rate == VB_SAMPLE_RATE) {
        *out_pcm = mono;
        *out_len = frames;
        return 0;
    }

    double ratio = (double)VB_SAMPLE_RATE / (double)sample_rate;
    size_t out_frames = (size_t)((double)frames * ratio);
    float *rs = (float *)malloc((out_frames ? out_frames : 1) * sizeof(float));
    if (!rs) {
        free(mono);
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }
    for (size_t i = 0; i < out_frames; i++) {
        double src = (double)i / ratio;
        size_t idx = (size_t)src;
        float frac = (float)(src - (double)idx);
        float a = idx < frames ? mono[idx] : 0.0f;
        float b = (idx + 1 < frames) ? mono[idx + 1] : a;
        rs[i] = a + (b - a) * frac;
    }
    free(mono);
    *out_pcm = rs;
    *out_len = out_frames;
    return 0;
}

void voxblu_free_pcm(float *pcm) {
    free(pcm);
}
