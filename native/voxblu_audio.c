#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define VB_SAMPLE_RATE 16000u
#define VB_CHUNK_FRAMES 320u /* 20 ms */
#define VB_RING_CAP (VB_SAMPLE_RATE * 30u)
#define VB_WAVE_COLS 300u

typedef struct AudioState {
    pthread_mutex_t mu;
    pthread_cond_t open_cond;
    pthread_t thread;
    int running;
    int thread_active;
    int open_done;
    int open_ok;
    int wake_rfd;
    int wake_wfd;
    int use_s16;
    float gain;
    char device[256];
    char last_err[256];

    /* Cached ALSA capture strategy for instant repeat opens */
    char cached_dev[256];
    int cached_valid;
    int cached_use_s16;
    int cached_set_params;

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
    .open_cond = PTHREAD_COND_INITIALIZER,
    .wake_rfd = -1,
    .wake_wfd = -1,
    .gain = 1.0f,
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
    (void)fchmod(fileno(fp), 0600);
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
    float gain = g_audio.gain;
    if (gain < 0.25f) gain = 0.25f;
    if (gain > 4.0f) gain = 4.0f;
    float peak = 0.0f;
    double sum_sq = 0.0;
    for (size_t i = 0; i < n; i++) {
        float s = samples[i] * gain;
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

    int try_cached = 0, c_s16 = 0, c_set_params = 0;
    pthread_mutex_lock(&g_audio.mu);
    if (g_audio.cached_valid && strcmp(g_audio.cached_dev, name) == 0) {
        try_cached = 1;
        c_s16 = g_audio.cached_use_s16;
        c_set_params = g_audio.cached_set_params;
    }
    pthread_mutex_unlock(&g_audio.mu);

    int rc = snd_pcm_open(&pcm, name, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK);
    if (rc < 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Cannot open mic '%s': %s", name, snd_strerror(rc));
        set_audio_err(msg);
        return NULL;
    }

    if (try_cached) {
        int ok = 0;
        if (c_set_params) {
            ok = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                                    1, VB_SAMPLE_RATE, 1, 60000) == 0;
        } else {
            snd_pcm_hw_params_t *hw = NULL;
            if (snd_pcm_hw_params_malloc(&hw) >= 0) {
                snd_pcm_format_t fmt = c_s16 ? SND_PCM_FORMAT_S16_LE : SND_PCM_FORMAT_FLOAT_LE;
                unsigned int rate = VB_SAMPLE_RATE;
                snd_pcm_uframes_t period = VB_CHUNK_FRAMES;
                ok = snd_pcm_hw_params_any(pcm, hw) >= 0 &&
                     snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0 &&
                     snd_pcm_hw_params_set_format(pcm, hw, fmt) >= 0 &&
                     snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, NULL) >= 0 &&
                     rate >= 15500u && rate <= 16500u &&
                     snd_pcm_hw_params_set_channels(pcm, hw, 1) >= 0;
                if (ok) {
                    snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, NULL);
                    ok = snd_pcm_hw_params(pcm, hw) == 0 && snd_pcm_prepare(pcm) == 0;
                }
                snd_pcm_hw_params_free(hw);
            }
        }
        if (ok) {
            *use_s16_out = c_s16;
            return pcm;
        }
        /* Cached strategy failed (e.g. device changed); re-probe below */
        snd_pcm_close(pcm);
        rc = snd_pcm_open(&pcm, name, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK);
        if (rc < 0) return NULL;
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
            int s16 = (fmts[i] == SND_PCM_FORMAT_S16_LE);
            *use_s16_out = s16;
            pthread_mutex_lock(&g_audio.mu);
            snprintf(g_audio.cached_dev, sizeof(g_audio.cached_dev), "%s", name);
            g_audio.cached_use_s16 = s16;
            g_audio.cached_set_params = 0;
            g_audio.cached_valid = 1;
            pthread_mutex_unlock(&g_audio.mu);
            return pcm;
        }
    }

    /* Fallback via plughw/default conversion if raw 16kHz float/s16 failed */
    snd_pcm_close(pcm);
    rc = snd_pcm_open(&pcm, name, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK);
    if (rc < 0) return NULL;
    rc = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                            1, VB_SAMPLE_RATE, 1, 60000);
    if (rc < 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Cannot configure 16 kHz capture on '%s': %s", name, snd_strerror(rc));
        set_audio_err(msg);
        snd_pcm_close(pcm);
        return NULL;
    }
    *use_s16_out = 1;
    pthread_mutex_lock(&g_audio.mu);
    snprintf(g_audio.cached_dev, sizeof(g_audio.cached_dev), "%s", name);
    g_audio.cached_use_s16 = 1;
    g_audio.cached_set_params = 1;
    g_audio.cached_valid = 1;
    pthread_mutex_unlock(&g_audio.mu);
    return pcm;
}

static void *audio_thread_main(void *arg) {
    (void)arg;
    char dev[256];
    int wake_rfd = -1;
    pthread_mutex_lock(&g_audio.mu);
    snprintf(dev, sizeof(dev), "%s", g_audio.device);
    wake_rfd = g_audio.wake_rfd;
    pthread_mutex_unlock(&g_audio.mu);

    int use_s16 = 0;
    snd_pcm_t *pcm = open_pcm_capture(dev, &use_s16);
    if (!pcm) {
        pthread_mutex_lock(&g_audio.mu);
        g_audio.running = 0;
        g_audio.open_ok = 0;
        g_audio.open_done = 1;
        pthread_cond_signal(&g_audio.open_cond);
        pthread_mutex_unlock(&g_audio.mu);
        return NULL;
    }
    /* Start capture stream immediately before signaling ready so opening speech isn't missed */
    snd_pcm_start(pcm);

    pthread_mutex_lock(&g_audio.mu);
    g_audio.open_ok = 1;
    g_audio.open_done = 1;
    pthread_cond_signal(&g_audio.open_cond);
    pthread_mutex_unlock(&g_audio.mu);

    float fbuf[VB_CHUNK_FRAMES];
    int16_t sbuf[VB_CHUNK_FRAMES];
    struct pollfd pfds[16];
    int n_alsa = snd_pcm_poll_descriptors_count(pcm);
    if (n_alsa > 15) n_alsa = 15;

    for (;;) {
        pthread_mutex_lock(&g_audio.mu);
        int run = g_audio.running;
        pthread_mutex_unlock(&g_audio.mu);
        if (!run) break;

        if (n_alsa > 0 && wake_rfd >= 0) {
            int filled = snd_pcm_poll_descriptors(pcm, pfds + 1, (unsigned)n_alsa);
            pfds[0].fd = wake_rfd;
            pfds[0].events = POLLIN;
            pfds[0].revents = 0;
            int prc = poll(pfds, (nfds_t)(filled + 1), 100);
            if (prc > 0 && (pfds[0].revents & POLLIN)) {
                /* Drain any already-captured tail audio non-blockingly, then exit immediately */
                for (int d = 0; d < 8; d++) {
                    snd_pcm_sframes_t got = use_s16
                        ? snd_pcm_readi(pcm, sbuf, VB_CHUNK_FRAMES)
                        : snd_pcm_readi(pcm, fbuf, VB_CHUNK_FRAMES);
                    if (got <= 0) break;
                    if (use_s16) {
                        for (snd_pcm_sframes_t i = 0; i < got; i++) fbuf[i] = (float)sbuf[i] / 32768.0f;
                    }
                    pthread_mutex_lock(&g_audio.mu);
                    push_samples_locked(fbuf, (size_t)got);
                    pthread_mutex_unlock(&g_audio.mu);
                }
                break;
            }
        }

        for (;;) {
            snd_pcm_sframes_t got = use_s16
                ? snd_pcm_readi(pcm, sbuf, VB_CHUNK_FRAMES)
                : snd_pcm_readi(pcm, fbuf, VB_CHUNK_FRAMES);

            if (got == -EAGAIN) break;
            if (got == -EPIPE) {
                snd_pcm_prepare(pcm);
                snd_pcm_start(pcm);
                break;
            }
            if (got < 0) {
                if (snd_pcm_recover(pcm, (int)got, 1) < 0) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Audio read failed: %s", snd_strerror((int)got));
                    set_audio_err(msg);
                    goto done;
                }
                break;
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
    }

done:
    snd_pcm_close(pcm);
    pthread_mutex_lock(&g_audio.mu);
    g_audio.running = 0;
    pthread_mutex_unlock(&g_audio.mu);
    return NULL;
}

static void set_nonblock_cloexec(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int fdfl = fcntl(fd, F_GETFD, 0);
    if (fdfl >= 0) fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC);
}

static int is_pipewire_or_pulse_node(const char *dev) {
    if (!dev || !dev[0]) return 0;
    if (strcmp(dev, "default") == 0 || strcmp(dev, "pipewire") == 0 || strcmp(dev, "pulse") == 0) return 0;
    if (strncmp(dev, "hw:", 3) == 0 || strncmp(dev, "plughw:", 7) == 0 ||
        strncmp(dev, "sysdefault:", 11) == 0 || strncmp(dev, "front:", 6) == 0) return 0;
    return 1;
}

static int has_tool_in_path(const char *name) {
    return voxblu_env_has_tool(name);
}

static void *subproc_audio_thread_main(void *arg) {
    (void)arg;
    char dev[256];
    int wake_rfd = -1;
    pthread_mutex_lock(&g_audio.mu);
    snprintf(dev, sizeof(dev), "%s", g_audio.device);
    wake_rfd = g_audio.wake_rfd;
    pthread_mutex_unlock(&g_audio.mu);

    int use_pw = has_tool_in_path("pw-record");
    int use_pa = !use_pw && has_tool_in_path("parec");
    if (!use_pw && !use_pa) {
        set_audio_err("Install pipewire (pw-record) or pulseaudio-utils (parec) for named devices");
        pthread_mutex_lock(&g_audio.mu);
        g_audio.running = 0;
        g_audio.open_ok = 0;
        g_audio.open_done = 1;
        pthread_cond_signal(&g_audio.open_cond);
        pthread_mutex_unlock(&g_audio.mu);
        return NULL;
    }

    int pfd[2];
    if (pipe(pfd) != 0) {
        set_audio_err("Failed to create audio capture pipe");
        pthread_mutex_lock(&g_audio.mu);
        g_audio.running = 0;
        g_audio.open_ok = 0;
        g_audio.open_done = 1;
        pthread_cond_signal(&g_audio.open_cond);
        pthread_mutex_unlock(&g_audio.mu);
        return NULL;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        set_audio_err("Failed to spawn audio capture process");
        pthread_mutex_lock(&g_audio.mu);
        g_audio.running = 0;
        g_audio.open_ok = 0;
        g_audio.open_done = 1;
        pthread_cond_signal(&g_audio.open_cond);
        pthread_mutex_unlock(&g_audio.mu);
        return NULL;
    }
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        if (use_pw) {
            char *argv[] = {
                "pw-record",
                "--target", dev,
                "--rate", "16000",
                "--channels", "1",
                "--format", "s16",
                "--container", "raw",
                "--latency", "20ms",
                "-", NULL
            };
            execvp("pw-record", argv);
        } else {
            char *argv[] = {
                "parec",
                "-d", dev,
                "--rate=16000",
                "--channels=1",
                "--format=s16le",
                "--latency-msec=20",
                NULL
            };
            execvp("parec", argv);
        }
        _exit(127);
    }
    close(pfd[1]);
    set_nonblock_cloexec(pfd[0]);

    pthread_mutex_lock(&g_audio.mu);
    g_audio.open_ok = 1;
    g_audio.open_done = 1;
    pthread_cond_signal(&g_audio.open_cond);
    pthread_mutex_unlock(&g_audio.mu);

    uint8_t raw[VB_CHUNK_FRAMES * 2u];
    size_t carry = 0;
    float fbuf[VB_CHUNK_FRAMES];
    size_t total_samples = 0;

    for (;;) {
        pthread_mutex_lock(&g_audio.mu);
        int run = g_audio.running;
        pthread_mutex_unlock(&g_audio.mu);
        if (!run) break;

        struct pollfd pfds[2];
        pfds[0].fd = wake_rfd;
        pfds[0].events = POLLIN;
        pfds[0].revents = 0;
        pfds[1].fd = pfd[0];
        pfds[1].events = POLLIN;
        pfds[1].revents = 0;
        int prc = poll(pfds, wake_rfd >= 0 ? 2 : 1, 100);
        if (prc > 0 && wake_rfd >= 0 && (pfds[0].revents & POLLIN)) {
            /* Drain already-buffered tail samples, then exit immediately */
            for (int d = 0; d < 8; d++) {
                ssize_t r = read(pfd[0], raw + carry, sizeof(raw) - carry);
                if (r <= 0) break;
                size_t total_b = carry + (size_t)r;
                size_t frames = total_b / 2u;
                for (size_t i = 0; i < frames; i++) {
                    int16_t s = (int16_t)((uint16_t)raw[i * 2u] | ((uint16_t)raw[i * 2u + 1u] << 8));
                    fbuf[i] = (float)s / 32768.0f;
                }
                carry = total_b & 1u;
                if (carry) raw[0] = raw[frames * 2u];
                if (frames > 0) {
                    pthread_mutex_lock(&g_audio.mu);
                    push_samples_locked(fbuf, frames);
                    pthread_mutex_unlock(&g_audio.mu);
                    total_samples += frames;
                }
            }
            break;
        }
        if (prc > 0 && (pfds[1].revents & (POLLIN | POLLHUP))) {
            int eof = 0;
            for (;;) {
                ssize_t r = read(pfd[0], raw + carry, sizeof(raw) - carry);
                if (r < 0) {
                    if (errno == EINTR) continue;
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    eof = 1;
                    break;
                }
                if (r == 0) { eof = 1; break; }
                size_t total_b = carry + (size_t)r;
                size_t frames = total_b / 2u;
                for (size_t i = 0; i < frames; i++) {
                    int16_t s = (int16_t)((uint16_t)raw[i * 2u] | ((uint16_t)raw[i * 2u + 1u] << 8));
                    fbuf[i] = (float)s / 32768.0f;
                }
                carry = total_b & 1u;
                if (carry) raw[0] = raw[frames * 2u];
                if (frames > 0) {
                    pthread_mutex_lock(&g_audio.mu);
                    push_samples_locked(fbuf, frames);
                    pthread_mutex_unlock(&g_audio.mu);
                    total_samples += frames;
                }
            }
            if (eof) {
                if (total_samples == 0) {
                    char msg[256];
                    snprintf(msg, sizeof(msg), "Cannot capture from '%s' (device disconnected?)", dev);
                    set_audio_err(msg);
                }
                break;
            }
        }
    }

    close(pfd[0]);
    kill(pid, SIGTERM);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    pthread_mutex_lock(&g_audio.mu);
    g_audio.running = 0;
    pthread_mutex_unlock(&g_audio.mu);
    return NULL;
}

int voxblu_audio_start(const char *device) {
    voxblu_audio_stop();
    int wpipe[2] = { -1, -1 };
    if (pipe(wpipe) == 0) {
        set_nonblock_cloexec(wpipe[0]);
        set_nonblock_cloexec(wpipe[1]);
    }
    const char *chosen = (device && device[0]) ? device : "default";
    int use_sub = is_pipewire_or_pulse_node(chosen);
    pthread_mutex_lock(&g_audio.mu);
    snprintf(g_audio.device, sizeof(g_audio.device), "%s", chosen);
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
    g_audio.open_done = 0;
    g_audio.open_ok = 0;
    g_audio.wake_rfd = wpipe[0];
    g_audio.wake_wfd = wpipe[1];
    g_audio.running = 1;
    int rc = pthread_create(&g_audio.thread, NULL, use_sub ? subproc_audio_thread_main : audio_thread_main, NULL);
    if (rc != 0) {
        g_audio.running = 0;
        g_audio.wake_rfd = -1;
        g_audio.wake_wfd = -1;
        if (wpipe[0] >= 0) close(wpipe[0]);
        if (wpipe[1] >= 0) close(wpipe[1]);
        snprintf(g_audio.last_err, sizeof(g_audio.last_err), "pthread_create failed: %d", rc);
        pthread_mutex_unlock(&g_audio.mu);
        return -1;
    }
    g_audio.thread_active = 1;
    /* Wait only until open_pcm_capture finishes (no hardcoded 40 ms sleep!) */
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_nsec += 500000000L; /* 500 ms safety cap */
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }
    while (!g_audio.open_done) {
        if (pthread_cond_timedwait(&g_audio.open_cond, &g_audio.mu, &deadline) == ETIMEDOUT) break;
    }
    int ok = g_audio.open_ok;
    int done = g_audio.open_done;
    pthread_mutex_unlock(&g_audio.mu);
    if (done && !ok) {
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
    int wfd = g_audio.wake_wfd;
    g_audio.thread_active = 0;
    pthread_mutex_unlock(&g_audio.mu);
    if (wfd >= 0) {
        char b = 1;
        ssize_t ignored = write(wfd, &b, 1);
        (void)ignored;
    }
    if (join) pthread_join(th, NULL);
    pthread_mutex_lock(&g_audio.mu);
    if (g_audio.wake_rfd >= 0) { close(g_audio.wake_rfd); g_audio.wake_rfd = -1; }
    if (g_audio.wake_wfd >= 0) { close(g_audio.wake_wfd); g_audio.wake_wfd = -1; }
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

void voxblu_audio_set_gain(int32_t gain_pct) {
    if (gain_pct < 25) gain_pct = 25;
    if (gain_pct > 400) gain_pct = 400;
    pthread_mutex_lock(&g_audio.mu);
    g_audio.gain = (float)gain_pct / 100.0f;
    pthread_mutex_unlock(&g_audio.mu);
}

static void append_dev_line(char *out, size_t cap, size_t *pos, const char *id, const char *label) {
    if (!id || !id[0] || !out || *pos + 4 >= cap) return;
    const char *lbl = (label && label[0]) ? label : id;
    char clean_lbl[256];
    size_t w = 0;
    for (const char *p = lbl; *p && w + 1 < sizeof(clean_lbl); p++) {
        clean_lbl[w++] = (*p == '\t' || *p == '\n' || *p == '\r') ? ' ' : *p;
    }
    clean_lbl[w] = '\0';
    int n = snprintf(out + *pos, cap - *pos, "%s\t%s\n", id, clean_lbl);
    if (n > 0 && (size_t)n < cap - *pos) *pos += (size_t)n;
}

static int list_pactl_devices(int is_sink, char *out, size_t cap) {
    if (!out || cap < 32) return -1;
    size_t pos = 0;
    append_dev_line(out, cap, &pos, "default", "System Default");
    size_t base_pos = pos;

    if (has_tool_in_path("pactl")) {
        int pfd[2];
        if (pipe(pfd) == 0) {
            pid_t pid = fork();
            if (pid == 0) {
                dup2(pfd[1], STDOUT_FILENO);
                close(pfd[0]);
                close(pfd[1]);
                int devnull = open("/dev/null", O_WRONLY);
                if (devnull >= 0) { dup2(devnull, STDERR_FILENO); close(devnull); }
                char *argv[] = { "pactl", "list", is_sink ? "sinks" : "sources", NULL };
                execvp("pactl", argv);
                _exit(127);
            }
            if (pid > 0) {
                close(pfd[1]);
                size_t bcap = 65536u;
                char *buf = (char *)malloc(bcap);
                size_t blen = 0;
                if (buf) {
                    while (blen + 1 < bcap) {
                        ssize_t r = read(pfd[0], buf + blen, bcap - 1 - blen);
                        if (r <= 0) { if (r < 0 && errno == EINTR) continue; break; }
                        blen += (size_t)r;
                    }
                    buf[blen] = '\0';
                }
                close(pfd[0]);
                int st = 0;
                while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
                if (buf && WIFEXITED(st) && WEXITSTATUS(st) == 0) {
                    char cur_name[256] = "";
                    char cur_desc[256] = "";
                    char *line = buf;
                    while (line && *line) {
                        char *nl = strchr(line, '\n');
                        if (nl) *nl = '\0';
                        char *t = line;
                        while (*t == ' ' || *t == '\t') t++;
                        if (strncmp(t, "Name: ", 6) == 0) {
                            if (cur_name[0]) {
                                size_t nlen = strlen(cur_name);
                                int is_mon = (!is_sink && nlen > 8 && strcmp(cur_name + nlen - 8, ".monitor") == 0);
                                if (!is_mon) append_dev_line(out, cap, &pos, cur_name, cur_desc);
                            }
                            snprintf(cur_name, sizeof(cur_name), "%s", t + 6);
                            cur_desc[0] = '\0';
                        } else if (strncmp(t, "Description: ", 13) == 0) {
                            snprintf(cur_desc, sizeof(cur_desc), "%s", t + 13);
                        }
                        line = nl ? (nl + 1) : NULL;
                    }
                    if (cur_name[0]) {
                        size_t nlen = strlen(cur_name);
                        int is_mon = (!is_sink && nlen > 8 && strcmp(cur_name + nlen - 8, ".monitor") == 0);
                        if (!is_mon) append_dev_line(out, cap, &pos, cur_name, cur_desc);
                    }
                }
                free(buf);
            } else {
                close(pfd[0]);
                close(pfd[1]);
            }
        }
    }

    if (pos == base_pos) {
        void **hints = NULL;
        if (snd_device_name_hint(-1, "pcm", &hints) == 0 && hints) {
            for (void **h = hints; *h; h++) {
                char *io = snd_device_name_get_hint(*h, "IOID");
                int skip = 0;
                if (io) {
                    if (is_sink && strcmp(io, "Input") == 0) skip = 1;
                    if (!is_sink && strcmp(io, "Output") == 0) skip = 1;
                    free(io);
                }
                if (skip) continue;
                char *name = snd_device_name_get_hint(*h, "NAME");
                char *desc = snd_device_name_get_hint(*h, "DESC");
                if (name && name[0] && strcmp(name, "default") != 0 && strcmp(name, "null") != 0) {
                    if (strncmp(name, "plughw:", 7) == 0 || strncmp(name, "sysdefault:", 11) == 0 ||
                        strncmp(name, "pipewire", 8) == 0 || strncmp(name, "pulse", 5) == 0 ||
                        strncmp(name, "hw:", 3) == 0) {
                        char short_desc[256] = "";
                        if (desc && desc[0]) {
                            const char *nl = strchr(desc, '\n');
                            size_t dlen = nl ? (size_t)(nl - desc) : strlen(desc);
                            if (dlen >= sizeof(short_desc)) dlen = sizeof(short_desc) - 1;
                            memcpy(short_desc, desc, dlen);
                            short_desc[dlen] = '\0';
                        }
                        append_dev_line(out, cap, &pos, name, short_desc[0] ? short_desc : name);
                    }
                }
                free(name);
                free(desc);
            }
            snd_device_name_free_hint(hints);
        }
    }
    out[pos] = '\0';
    return (int)pos;
}

int voxblu_audio_list_devices(char *out, size_t cap) {
    return list_pactl_devices(0, out, cap);
}

int voxblu_audio_list_outputs(char *out, size_t cap) {
    return list_pactl_devices(1, out, cap);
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
