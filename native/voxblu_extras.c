#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <ctype.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* ---- WAV Writer (16 kHz mono PCM16) ---- */
int voxblu_write_wav_16k(const char *path, const float *pcm, size_t n) {
    if (!path || !path[0]) return -1;
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    uint32_t data_bytes = (uint32_t)(n * 2u);
    uint32_t riff_size = 36u + data_bytes;
    uint32_t sr = 16000u, br = 32000u;
    uint16_t audio_fmt = 1u, chans = 1u, align = 2u, bps = 16u;
    uint32_t fmt_sz = 16u;

    fwrite("RIFF", 1, 4, fp);
    fwrite(&riff_size, 4, 1, fp);
    fwrite("WAVEfmt ", 1, 8, fp);
    fwrite(&fmt_sz, 4, 1, fp);
    fwrite(&audio_fmt, 2, 1, fp);
    fwrite(&chans, 2, 1, fp);
    fwrite(&sr, 4, 1, fp);
    fwrite(&br, 4, 1, fp);
    fwrite(&align, 2, 1, fp);
    fwrite(&bps, 2, 1, fp);
    fwrite("data", 1, 4, fp);
    fwrite(&data_bytes, 4, 1, fp);

    int16_t chunk[1024];
    size_t off = 0;
    while (off < n) {
        size_t take = (n - off < 1024u) ? (n - off) : 1024u;
        for (size_t i = 0; i < take; i++) {
            float v = pcm[off + i];
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            chunk[i] = (int16_t)(v * 32767.0f);
        }
        fwrite(chunk, 2, take, fp);
        off += take;
    }
    return fclose(fp) == 0 ? 0 : -1;
}

/* ---- Recursive directory removal (bounded strictly to valid non-root absolute paths) ---- */
int voxblu_remove_dir_r(const char *path) {
    if (!path || strlen(path) < 12 || strstr(path, "..") != NULL) return -1;
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) return unlink(path);
    DIR *d = opendir(path);
    if (!d) return -1;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char sub[1024];
        snprintf(sub, sizeof(sub), "%s/%s", path, ent->d_name);
        voxblu_remove_dir_r(sub);
    }
    closedir(d);
    return rmdir(path);
}

/* ---- Sound Feedback Chimes (synthesized soft tones, zero external assets) ---- */
typedef struct ChimeJob {
    int32_t kind; /* 0=start, 1=stop, 2=pasted, 3=error */
    int32_t volume_pct;
    int32_t style; /* 0=marimba, 1=soft-pop, 2=crisp-bell, 3=subtle-click */
    char output_device[256];
} ChimeJob;

static int run_player_argv(char *const argv[]) {
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    if (pid > 0) {
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
    }
    return -1;
}

static void *chime_thread(void *arg) {
    ChimeJob *job = (ChimeJob *)arg;
    int32_t kind = job->kind;
    int32_t style = job->style;
    if (style < 0 || style > 3) style = 0;
    float gain = (float)(job->volume_pct < 0 ? 0 : (job->volume_pct > 100 ? 100 : job->volume_pct)) / 100.0f;
    char target[256];
    snprintf(target, sizeof(target), "%s", job->output_device);
    free(job);
    if (gain <= 0.01f) return NULL;

    char rt[512];
    if (voxblu_xdg_runtime_dir(rt, sizeof(rt)) != 0) return NULL;
    voxblu_mkdir_p(rt);
    char wav[600];
    snprintf(wav, sizeof(wav), "%s/chime-%d-%d.wav", rt, (int)style, (int)kind);

    const size_t sr = 16000u;
    size_t total = (style == 3) ? 640u : ((style == 1) ? 1400u : ((kind == 2) ? 3200u : 2400u));
    float *pcm = (float *)calloc(total, sizeof(float));
    if (!pcm) return NULL;

    float f1 = 587.33f, f2 = 880.0f; /* start: soft D5 -> A5 */
    if (kind == 1) { f1 = 659.25f; f2 = 493.88f; }      /* stop: E5 -> B4 */
    else if (kind == 2) { f1 = 523.25f; f2 = 783.99f; } /* pasted: C5 -> G5 */
    else if (kind == 3) { f1 = 311.13f; f2 = 246.94f; } /* error: Eb4 -> B3 */

    const double pi2 = 6.283185307179586;
    size_t half = total / 2u;
    for (size_t i = 0; i < total; i++) {
        double t = (double)i / (double)sr;
        double s = 0.0;
        if (style == 1) {
            /* soft-pop: quick warm pitch bend */
            double lt = (double)i / (double)total;
            double f = (kind == 1 || kind == 3) ? (f1 * (1.0 - 0.35 * lt)) : (f1 * (0.72 + 0.38 * lt));
            double env = sin(3.14159265 * (lt < 0.12 ? lt / 0.12 * 0.5 : 0.5)) * exp(-lt * 5.2);
            s = sin(pi2 * f * t) * env * 0.34;
        } else if (style == 2) {
            /* crisp-bell: bright harmonic chime */
            double lt = (double)i / (double)total;
            double f = (kind == 1) ? f2 : ((kind == 3) ? 261.63 : f1);
            double env = exp(-lt * 3.8);
            s = (sin(pi2 * f * t) + 0.35 * sin(pi2 * f * 2.0 * t) * exp(-lt * 6.0)) * env * 0.24;
        } else if (style == 3) {
            /* subtle-click: tiny tactile tick */
            double lt = (double)i / (double)total;
            double f = (kind == 0) ? 1400.0 : ((kind == 1) ? 980.0 : ((kind == 2) ? 1680.0 : 420.0));
            double env = exp(-lt * 10.0);
            s = sin(pi2 * f * t) * env * 0.28;
        } else {
            /* marimba: warm two-note chime */
            float freq = (i < half) ? f1 : f2;
            size_t li = (i < half) ? i : (i - half);
            size_t len = (i < half) ? half : (total - half);
            double lt = (double)li / (double)len;
            double env = sin(3.14159265 * (lt < 0.08 ? lt / 0.08 * 0.5 : 0.5)) * exp(-lt * 4.2);
            s = sin(pi2 * freq * t) * env * 0.30;
        }
        pcm[i] = (float)(s * gain);
    }
    int wrc = voxblu_write_wav_16k(wav, pcm, total);
    free(pcm);
    if (wrc != 0) return NULL;

    int has_target = (target[0] != '\0' && strcmp(target, "default") != 0);
#ifdef __APPLE__
    char *argv[] = { "afplay", wav, NULL };
    (void)has_target;
    (void)run_player_argv(argv);
#else
    if (voxblu_env_has_tool("pw-play")) {
        if (has_target) {
            char *argv[] = { "pw-play", "--target", target, wav, NULL };
            if (run_player_argv(argv) == 0) return NULL;
        }
        char *fb[] = { "pw-play", wav, NULL };
        (void)run_player_argv(fb);
    } else if (voxblu_env_has_tool("paplay")) {
        if (has_target) {
            char dev_arg[300];
            snprintf(dev_arg, sizeof(dev_arg), "--device=%s", target);
            char *argv[] = { "paplay", dev_arg, wav, NULL };
            if (run_player_argv(argv) == 0) return NULL;
        }
        char *fb[] = { "paplay", wav, NULL };
        (void)run_player_argv(fb);
    } else if (voxblu_env_has_tool("aplay")) {
        if (has_target) {
            char *argv[] = { "aplay", "-q", "-D", target, wav, NULL };
            if (run_player_argv(argv) == 0) return NULL;
        }
        char *fb[] = { "aplay", "-q", wav, NULL };
        (void)run_player_argv(fb);
    }
#endif
    return NULL;
}

int voxblu_play_chime(int32_t kind, int32_t volume_pct, int32_t style, const char *output_device) {
    if (volume_pct <= 0) return 0;
    ChimeJob *job = (ChimeJob *)malloc(sizeof(ChimeJob));
    if (!job) return -1;
    job->kind = kind;
    job->volume_pct = volume_pct;
    job->style = style;
    snprintf(job->output_device, sizeof(job->output_device), "%s",
             (output_device && output_device[0]) ? output_device : "default");
    pthread_t th;
    if (pthread_create(&th, NULL, chime_thread, job) != 0) {
        free(job);
        return -1;
    }
    pthread_detach(th);
    return 0;
}

/* ---- Optional Mute Output Audio While Recording ---- */
#ifndef __APPLE__
static pthread_mutex_t g_mute_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_we_muted = 0;
static char g_muted_sink[256] = "";

static int run_out_cmd(char *const argv[], char *out, size_t cap) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]); close(pfd[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); close(devnull); }
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t pos = 0;
    if (out && cap > 0) {
        while (pos + 1 < cap) {
            ssize_t r = read(pfd[0], out + pos, cap - 1 - pos);
            if (r <= 0) { if (r < 0 && errno == EINTR) continue; break; }
            pos += (size_t)r;
        }
        out[pos] = '\0';
    }
    close(pfd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}
#endif

int voxblu_set_system_mute(int32_t mute, const char *output_device) {
#ifdef __APPLE__
    (void)mute; (void)output_device;
    return 0;
#else
    pthread_mutex_lock(&g_mute_mu);
    int has_dev = (output_device && output_device[0] && strcmp(output_device, "default") != 0);
    if (mute) {
        if (g_we_muted) { pthread_mutex_unlock(&g_mute_mu); return 0; }
        char out[128];
        out[0] = '\0';
        int already_muted = 0;
        if (has_dev && voxblu_env_has_tool("pactl")) {
            char *q[] = { "pactl", "get-sink-mute", (char *)output_device, NULL };
            if (run_out_cmd(q, out, sizeof(out)) == 0) {
                if (strstr(out, "yes") != NULL) already_muted = 1;
                if (!already_muted) {
                    char *s[] = { "pactl", "set-sink-mute", (char *)output_device, "1", NULL };
                    if (run_out_cmd(s, NULL, 0) == 0) {
                        g_we_muted = 1;
                        snprintf(g_muted_sink, sizeof(g_muted_sink), "%s", output_device);
                    }
                }
            }
        } else if (voxblu_env_has_tool("wpctl")) {
            char *q[] = { "wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL };
            if (run_out_cmd(q, out, sizeof(out)) == 0) {
                if (strstr(out, "MUTED") != NULL) already_muted = 1;
                if (!already_muted) {
                    char *s[] = { "wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "1", NULL };
                    if (run_out_cmd(s, NULL, 0) == 0) {
                        g_we_muted = 1;
                        g_muted_sink[0] = '\0';
                    }
                }
            }
        } else if (voxblu_env_has_tool("pactl")) {
            char *q[] = { "pactl", "get-sink-mute", "@DEFAULT_SINK@", NULL };
            if (run_out_cmd(q, out, sizeof(out)) == 0) {
                if (strstr(out, "yes") != NULL) already_muted = 1;
                if (!already_muted) {
                    char *s[] = { "pactl", "set-sink-mute", "@DEFAULT_SINK@", "1", NULL };
                    if (run_out_cmd(s, NULL, 0) == 0) {
                        g_we_muted = 1;
                        g_muted_sink[0] = '\0';
                    }
                }
            }
        }
    } else {
        if (g_we_muted) {
            if (g_muted_sink[0] && voxblu_env_has_tool("pactl")) {
                char *s[] = { "pactl", "set-sink-mute", g_muted_sink, "0", NULL };
                run_out_cmd(s, NULL, 0);
            } else if (voxblu_env_has_tool("wpctl")) {
                char *s[] = { "wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "0", NULL };
                run_out_cmd(s, NULL, 0);
            } else if (voxblu_env_has_tool("pactl")) {
                char *s[] = { "pactl", "set-sink-mute", "@DEFAULT_SINK@", "0", NULL };
                run_out_cmd(s, NULL, 0);
            }
            g_we_muted = 0;
            g_muted_sink[0] = '\0';
        }
    }
    pthread_mutex_unlock(&g_mute_mu);
    return 0;
#endif
}

/* ---- Autostart (Linux XDG desktop entry) ---- */
static int autostart_path(char *out, size_t cap) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) return snprintf(out, cap, "%s/autostart/voxblu.desktop", xdg) < (int)cap ? 0 : -1;
    const char *home = getenv("HOME");
    if (!home || !home[0]) return -1;
    return snprintf(out, cap, "%s/.config/autostart/voxblu.desktop", home) < (int)cap ? 0 : -1;
}

int voxblu_autostart_get(void) {
#ifdef __APPLE__
    return 0;
#else
    char p[1024];
    if (autostart_path(p, sizeof(p)) != 0) return 0;
    return voxblu_file_exists(p) ? 1 : 0;
#endif
}

int voxblu_autostart_set(int32_t enable) {
#ifdef __APPLE__
    (void)enable;
    return 0;
#else
    char p[1024];
    if (autostart_path(p, sizeof(p)) != 0) return -1;
    if (!enable) {
        if (voxblu_file_exists(p)) return unlink(p);
        return 0;
    }
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", p);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = '\0'; voxblu_mkdir_p(dir); }

    const char *home = getenv("HOME");
    char exec_cmd[1024];
    if (home && home[0]) {
        char wrapper[1024];
        snprintf(wrapper, sizeof(wrapper), "%s/.local/bin/voxblu", home);
        if (access(wrapper, X_OK) == 0) {
            snprintf(exec_cmd, sizeof(exec_cmd), "%s --hidden", wrapper);
        } else {
            snprintf(exec_cmd, sizeof(exec_cmd), "voxblu --hidden");
        }
    } else {
        snprintf(exec_cmd, sizeof(exec_cmd), "voxblu --hidden");
    }

    char body[1536];
    snprintf(body, sizeof(body),
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=VoxBlu\n"
             "Comment=Offline speech-to-text dictation\n"
             "Exec=%s\n"
             "Icon=voxblu\n"
             "Terminal=false\n"
             "X-GNOME-Autostart-enabled=true\n",
             exec_cmd);
    return voxblu_write_text_atomic(p, body);
#endif
}

/* ---- Safe HTTPS URL launcher ---- */
int voxblu_open_url(const char *url) {
    if (!url || strncmp(url, "https://", 8) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); close(devnull); }
#ifdef __APPLE__
        char *argv[] = { "open", (char *)url, NULL };
#else
        char *argv[] = { "xdg-open", (char *)url, NULL };
#endif
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

int voxblu_open_path(const char *path) {
    if (!path || !path[0] || strstr(path, "..") != NULL) return -1;
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); close(devnull); }
#ifdef __APPLE__
        char *argv[] = { "open", (char *)path, NULL };
#else
        char *argv[] = { "xdg-open", (char *)path, NULL };
#endif
        execvp(argv[0], argv);
        _exit(127);
    }
    int wst = 0;
    while (waitpid(pid, &wst, 0) < 0 && errno == EINTR) {}
    return (WIFEXITED(wst) && WEXITSTATUS(wst) == 0) ? 0 : -1;
}

/* ---- Safe .tar.bz2 extraction (zero shell strings) ---- */
int voxblu_extract_tar_bz2(const char *archive_path, const char *dest_dir, char *err, size_t err_cap) {
    if (!archive_path || !dest_dir || strstr(dest_dir, "..") != NULL) {
        if (err && err_cap) snprintf(err, err_cap, "invalid archive extraction path");
        return -1;
    }
    if (voxblu_mkdir_p(dest_dir) != 0) {
        if (err && err_cap) snprintf(err, err_cap, "cannot create destination folder");
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        if (err && err_cap) snprintf(err, err_cap, "fork failed");
        return -1;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); close(devnull); }
        char *argv[] = {
            "tar", "-xjf", (char *)archive_path, "-C", (char *)dest_dir, "--strip-components=1", NULL
        };
        execvp("tar", argv);
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) {
        if (err && err_cap) snprintf(err, err_cap, "tar extraction failed (need tar + bzip2)");
        return -1;
    }
    return 0;
}

/* ---- External sherpa-onnx runner (Parakeet v3 / Whisper Turbo / Qwen3-ASR / SenseVoice / Moonshine) ---- */
static int find_matching_file(const char *dir, const char *sub1, const char *sub2, const char *ext, char *out, size_t cap) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    int found = -1;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *n = ent->d_name;
        if (n[0] == '.') continue;
        if (ext && (!strstr(n, ext))) continue;
        if (sub1 && !strstr(n, sub1)) continue;
        if (sub2 && !strstr(n, sub2)) continue;
        snprintf(out, cap, "%s/%s", dir, n);
        found = 0;
        break;
    }
    closedir(d);
    return found;
}

static int find_file_prefer_int8(const char *dir, const char *sub1, const char *ext, char *out, size_t cap) {
    if (find_matching_file(dir, sub1, "int8", ext, out, cap) == 0) return 0;
    return find_matching_file(dir, sub1, NULL, ext, out, cap);
}

int voxblu_ext_engine_ready(const char *runtime_dir) {
    if (!runtime_dir || !runtime_dir[0]) return 0;
    char bin[1024];
    snprintf(bin, sizeof(bin), "%s/bin/sherpa-onnx-offline", runtime_dir);
    return access(bin, X_OK) == 0 ? 1 : 0;
}

int voxblu_ext_model_ready(const char *engine_id, const char *model_dir) {
    if (!engine_id || !model_dir || !model_dir[0]) return 0;
    char tmp[1024];
    if (strcmp(engine_id, "qwen3-asr") == 0) {
        return find_file_prefer_int8(model_dir, "encoder", ".onnx", tmp, sizeof(tmp)) == 0 &&
               find_file_prefer_int8(model_dir, "decoder", ".onnx", tmp, sizeof(tmp)) == 0;
    }
    snprintf(tmp, sizeof(tmp), "%s/tokens.txt", model_dir);
    if (!voxblu_file_exists(tmp)) return 0;
    return find_file_prefer_int8(model_dir, "encoder", ".onnx", tmp, sizeof(tmp)) == 0 ||
           find_file_prefer_int8(model_dir, "encode", ".onnx", tmp, sizeof(tmp)) == 0 ||
           find_file_prefer_int8(model_dir, "model", ".onnx", tmp, sizeof(tmp)) == 0;
}

static int parse_sherpa_output(const char *raw, char *out, size_t cap) {
    if (!raw || !out || cap == 0) return -1;
    out[0] = '\0';
    /* Look for JSON block {"text": "..."} emitted by sherpa-onnx-offline */
    const char *p = strstr(raw, "\"text\":");
    if (!p) p = strstr(raw, "\"text\" :");
    if (p) {
        p = strchr(p, ':');
        if (p) {
            p = strchr(p, '"');
            if (p) {
                p++;
                size_t w = 0;
                while (*p && *p != '"' && w + 1 < cap) {
                    if (*p == '\\' && p[1]) {
                        p++;
                        if (*p == 'n') out[w++] = '\n';
                        else if (*p == 't') out[w++] = '\t';
                        else out[w++] = *p;
                        p++;
                    } else {
                        out[w++] = *p++;
                    }
                }
                out[w] = '\0';
                /* Trim leading/trailing whitespace */
                while (w > 0 && isspace((unsigned char)out[w - 1])) out[--w] = '\0';
                size_t s = 0;
                while (out[s] && isspace((unsigned char)out[s])) s++;
                if (s > 0) memmove(out, out + s, strlen(out + s) + 1);
                return 0;
            }
        }
    }
    return -1;
}

int voxblu_ext_transcribe(const char *runtime_dir,
                          const char *engine_id,
                          const char *model_dir,
                          const float *pcm,
                          size_t n,
                          const char *lang,
                          int32_t use_gpu,
                          int32_t num_threads,
                          char *text_out,
                          size_t text_cap,
                          int64_t *elapsed_ms_out,
                          char *err,
                          size_t err_cap) {
    if (!voxblu_ext_engine_ready(runtime_dir)) {
        if (err && err_cap) snprintf(err, err_cap, "sherpa-onnx runtime not installed");
        return -1;
    }
    if (!voxblu_ext_model_ready(engine_id, model_dir)) {
        if (err && err_cap) snprintf(err, err_cap, "model files missing for %s", engine_id ? engine_id : "engine");
        return -1;
    }
    char rt_dir[512];
    if (voxblu_xdg_runtime_dir(rt_dir, sizeof(rt_dir)) != 0) snprintf(rt_dir, sizeof(rt_dir), "/tmp");
    voxblu_mkdir_p(rt_dir);
    char wav[640];
    snprintf(wav, sizeof(wav), "%s/ext-input-%ld.wav", rt_dir, (long)getpid());
    if (voxblu_write_wav_16k(wav, pcm, n) != 0) {
        if (err && err_cap) snprintf(err, err_cap, "failed to write temp audio WAV");
        return -1;
    }

    char bin[640], libdir[640];
    snprintf(bin, sizeof(bin), "%s/bin/sherpa-onnx-offline", runtime_dir);
    snprintf(libdir, sizeof(libdir), "%s/lib", runtime_dir);

    int threads = num_threads;
    if (threads <= 0) {
        long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
        threads = (ncpu > 0) ? (int)(ncpu / 2) : 4;
        if (threads < 4) threads = 4;
        if (threads > 8) threads = 8;
    } else if (threads > 16) {
        threads = 16;
    }

    char arg_thr[64], arg_prov[64];
    snprintf(arg_thr, sizeof(arg_thr), "--num-threads=%d", threads);
    snprintf(arg_prov, sizeof(arg_prov), "--provider=%s", use_gpu ? "cuda" : "cpu");

    char f1[1024], f2[1024], f3[1024], f4[1024], f5[1024];
    char a1[1088], a2[1088], a3[1088], a4[1088], a5[1088], a6[128];
    char *argv[20];
    int ac = 0;
    argv[ac++] = bin;
    argv[ac++] = arg_thr;
    argv[ac++] = arg_prov;

    if (strcmp(engine_id, "parakeet-v3") == 0) {
        snprintf(f1, sizeof(f1), "%s/tokens.txt", model_dir);
        if (find_file_prefer_int8(model_dir, "encoder", ".onnx", f2, sizeof(f2)) != 0 ||
            find_file_prefer_int8(model_dir, "decoder", ".onnx", f3, sizeof(f3)) != 0 ||
            find_file_prefer_int8(model_dir, "joiner", ".onnx", f4, sizeof(f4)) != 0) {
            unlink(wav);
            if (err && err_cap) snprintf(err, err_cap, "missing parakeet ONNX files");
            return -1;
        }
        snprintf(a1, sizeof(a1), "--tokens=%s", f1);
        snprintf(a2, sizeof(a2), "--encoder=%s", f2);
        snprintf(a3, sizeof(a3), "--decoder=%s", f3);
        snprintf(a4, sizeof(a4), "--joiner=%s", f4);
        argv[ac++] = a1; argv[ac++] = a2; argv[ac++] = a3; argv[ac++] = a4;
        argv[ac++] = "--model-type=nemo_transducer";
    } else if (strcmp(engine_id, "whisper-turbo") == 0) {
        find_matching_file(model_dir, "tokens", NULL, ".txt", f1, sizeof(f1));
        if (!f1[0]) snprintf(f1, sizeof(f1), "%s/tokens.txt", model_dir);
        if (find_file_prefer_int8(model_dir, "encoder", ".onnx", f2, sizeof(f2)) != 0 ||
            find_file_prefer_int8(model_dir, "decoder", ".onnx", f3, sizeof(f3)) != 0) {
            unlink(wav);
            if (err && err_cap) snprintf(err, err_cap, "missing whisper ONNX files");
            return -1;
        }
        snprintf(a1, sizeof(a1), "--tokens=%s", f1);
        snprintf(a2, sizeof(a2), "--whisper-encoder=%s", f2);
        snprintf(a3, sizeof(a3), "--whisper-decoder=%s", f3);
        argv[ac++] = a1; argv[ac++] = a2; argv[ac++] = a3;
        if (lang && lang[0] && strcmp(lang, "auto") != 0) {
            snprintf(a6, sizeof(a6), "--whisper-language=%s", lang);
            argv[ac++] = a6;
        }
    } else if (strcmp(engine_id, "sense-voice") == 0) {
        snprintf(f1, sizeof(f1), "%s/tokens.txt", model_dir);
        if (find_file_prefer_int8(model_dir, "model", ".onnx", f2, sizeof(f2)) != 0) {
            unlink(wav);
            if (err && err_cap) snprintf(err, err_cap, "missing sense-voice ONNX model");
            return -1;
        }
        snprintf(a1, sizeof(a1), "--tokens=%s", f1);
        snprintf(a2, sizeof(a2), "--sense-voice-model=%s", f2);
        argv[ac++] = a1; argv[ac++] = a2;
        argv[ac++] = "--sense-voice-use-itn=1";
    } else if (strcmp(engine_id, "moonshine-tiny") == 0) {
        snprintf(f1, sizeof(f1), "%s/tokens.txt", model_dir);
        if (find_matching_file(model_dir, "preprocess", NULL, ".onnx", f2, sizeof(f2)) != 0 ||
            find_file_prefer_int8(model_dir, "encode", ".onnx", f3, sizeof(f3)) != 0 ||
            find_file_prefer_int8(model_dir, "uncached_decode", ".onnx", f4, sizeof(f4)) != 0 ||
            find_file_prefer_int8(model_dir, "cached_decode", ".onnx", f5, sizeof(f5)) != 0) {
            unlink(wav);
            if (err && err_cap) snprintf(err, err_cap, "missing moonshine ONNX files");
            return -1;
        }
        snprintf(a1, sizeof(a1), "--tokens=%s", f1);
        snprintf(a2, sizeof(a2), "--moonshine-preprocessor=%s", f2);
        snprintf(a3, sizeof(a3), "--moonshine-encoder=%s", f3);
        snprintf(a4, sizeof(a4), "--moonshine-uncached-decoder=%s", f4);
        snprintf(a5, sizeof(a5), "--moonshine-cached-decoder=%s", f5);
        argv[ac++] = a1; argv[ac++] = a2; argv[ac++] = a3; argv[ac++] = a4; argv[ac++] = a5;
    } else if (strcmp(engine_id, "qwen3-asr") == 0) {
        if (find_matching_file(model_dir, "conv_frontend", NULL, ".onnx", f1, sizeof(f1)) != 0 ||
            find_file_prefer_int8(model_dir, "encoder", ".onnx", f2, sizeof(f2)) != 0 ||
            find_file_prefer_int8(model_dir, "decoder", ".onnx", f3, sizeof(f3)) != 0) {
            unlink(wav);
            if (err && err_cap) snprintf(err, err_cap, "missing qwen3-asr ONNX files");
            return -1;
        }
        snprintf(f4, sizeof(f4), "%s/tokenizer", model_dir);
        snprintf(a1, sizeof(a1), "--qwen3-asr-conv-frontend=%s", f1);
        snprintf(a2, sizeof(a2), "--qwen3-asr-encoder=%s", f2);
        snprintf(a3, sizeof(a3), "--qwen3-asr-decoder=%s", f3);
        snprintf(a4, sizeof(a4), "--qwen3-asr-tokenizer=%s", f4);
        argv[ac++] = a1; argv[ac++] = a2; argv[ac++] = a3; argv[ac++] = a4;
    } else {
        unlink(wav);
        if (err && err_cap) snprintf(err, err_cap, "unknown external engine");
        return -1;
    }

    argv[ac++] = wav;
    argv[ac] = NULL;

    int64_t t0 = voxblu_now_ms();
    int pfd[2];
    if (pipe(pfd) != 0) { unlink(wav); return -1; }
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); unlink(wav); return -1; }
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[0]); close(pfd[1]);
#ifdef __APPLE__
        setenv("DYLD_LIBRARY_PATH", libdir, 1);
#else
        setenv("LD_LIBRARY_PATH", libdir, 1);
#endif
        execvp(bin, argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t cap = 65536u;
    char *buf = (char *)malloc(cap);
    size_t pos = 0;
    if (buf) {
        while (pos + 1 < cap) {
            ssize_t r = read(pfd[0], buf + pos, cap - 1 - pos);
            if (r <= 0) { if (r < 0 && errno == EINTR) continue; break; }
            pos += (size_t)r;
        }
        buf[pos] = '\0';
    }
    close(pfd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    int64_t elapsed = voxblu_now_ms() - t0;
    if (elapsed_ms_out) *elapsed_ms_out = elapsed < 0 ? 0 : elapsed;
    unlink(wav);

    if (!buf || !(WIFEXITED(st) && WEXITSTATUS(st) == 0)) {
        if (err && err_cap) snprintf(err, err_cap, "external engine failed (exit %d)", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
        free(buf);
        return -1;
    }
    int prc = parse_sherpa_output(buf, text_out, text_cap);
    if (prc != 0 && err && err_cap) snprintf(err, err_cap, "could not parse engine output");
    free(buf);
    return prc;
}

/* ---- Async GitHub Release Update Checker (zero telemetry, unauthenticated HTTPS) ---- */
typedef struct MemBuf {
    char *data;
    size_t len;
    size_t cap;
} MemBuf;

static size_t mem_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    MemBuf *mb = (MemBuf *)userdata;
    size_t add = size * nmemb;
    if (mb->len + add + 1 > mb->cap) return 0; /* cap at 128 KB */
    memcpy(mb->data + mb->len, ptr, add);
    mb->len += add;
    mb->data[mb->len] = '\0';
    return add;
}

static int extract_json_str(const char *json, const char *key, char *out, size_t cap) {
    if (!json || !key || !out || cap == 0) return -1;
    out[0] = '\0';
    char pat[80];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return -1;
    p = strchr(p + strlen(pat), ':');
    if (!p) return -1;
    p++;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p != '"') return -1;
    p++;
    size_t w = 0;
    while (*p && *p != '"' && w + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n' || *p == 'r') {
                if (w > 0) out[w++] = ' ';
            } else {
                out[w++] = *p;
            }
            p++;
        } else {
            out[w++] = *p++;
        }
    }
    out[w] = '\0';
    return 0;
}

static int parse_semver(const char *s, int *maj, int *min, int *pat) {
    *maj = *min = *pat = 0;
    if (!s) return 0;
    if (*s == 'v' || *s == 'V') s++;
    return sscanf(s, "%d.%d.%d", maj, min, pat) >= 2;
}

static int version_is_newer(const char *latest, const char *current) {
    int lm, ln, lp, cm, cn, cp;
    if (!parse_semver(latest, &lm, &ln, &lp)) return 0;
    if (!parse_semver(current, &cm, &cn, &cp)) return 0;
    if (lm != cm) return lm > cm;
    if (ln != cn) return ln > cn;
    return lp > cp;
}

typedef struct UpdJob {
    pthread_mutex_t mu;
    int active;
    VoxbluUpdateStatus st;
    char repo[128];
    char cur[64];
} UpdJob;

static UpdJob g_upd = { .mu = PTHREAD_MUTEX_INITIALIZER };

static void *upd_thread(void *arg) {
    (void)arg;
    char repo[128], cur[64];
    pthread_mutex_lock(&g_upd.mu);
    snprintf(repo, sizeof(repo), "%s", g_upd.repo);
    snprintf(cur, sizeof(cur), "%s", g_upd.cur);
    pthread_mutex_unlock(&g_upd.mu);

    char url[256];
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases/latest", repo);
    char *buf = (char *)calloc(1, 131072u);
    if (!buf) {
        pthread_mutex_lock(&g_upd.mu);
        g_upd.st.state = 4;
        snprintf(g_upd.st.error, sizeof(g_upd.st.error), "out of memory");
        g_upd.active = 0;
        pthread_mutex_unlock(&g_upd.mu);
        return NULL;
    }
    MemBuf mb = { .data = buf, .len = 0, .cap = 131072u };
    curl_global_init(CURL_GLOBAL_DEFAULT);
    CURL *curl = curl_easy_init();
    long code = 0;
    CURLcode res = CURLE_FAILED_INIT;
    if (curl) {
        char ua[96];
        snprintf(ua, sizeof(ua), "VoxBlu/%s", cur);
        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 12L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, ua);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &mb);
        res = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_cleanup(curl);
    }

    pthread_mutex_lock(&g_upd.mu);
    if (res == CURLE_OK && code == 404) {
        g_upd.st.state = 2; /* up to date; no published GitHub release yet */
        snprintf(g_upd.st.notes, sizeof(g_upd.st.notes), "No newer release published yet");
    } else if (res == CURLE_OK && code == 200) {
        char tag[64], html[256], body[256];
        extract_json_str(buf, "tag_name", tag, sizeof(tag));
        extract_json_str(buf, "html_url", html, sizeof(html));
        extract_json_str(buf, "body", body, sizeof(body));
        snprintf(g_upd.st.tag, sizeof(g_upd.st.tag), "%s", tag);
        snprintf(g_upd.st.url, sizeof(g_upd.st.url), "%s", html[0] ? html : "https://github.com/Vassity/voxblu/releases");
        snprintf(g_upd.st.notes, sizeof(g_upd.st.notes), "%.160s", body);
        g_upd.st.state = version_is_newer(tag, cur) ? 3 : 2;
    } else {
        g_upd.st.state = 4;
        snprintf(g_upd.st.error, sizeof(g_upd.st.error), "Update check failed (offline or HTTP %ld)", code);
    }
    g_upd.active = 0;
    pthread_mutex_unlock(&g_upd.mu);
    free(buf);
    return NULL;
}

int voxblu_update_check_start(const char *repo, const char *current_version) {
    if (!repo || !repo[0] || !current_version || !current_version[0]) return -1;
    pthread_mutex_lock(&g_upd.mu);
    if (g_upd.active) { pthread_mutex_unlock(&g_upd.mu); return 0; }
    memset(&g_upd.st, 0, sizeof(g_upd.st));
    g_upd.st.state = 1;
    snprintf(g_upd.repo, sizeof(g_upd.repo), "%s", repo);
    snprintf(g_upd.cur, sizeof(g_upd.cur), "%s", current_version);
    g_upd.active = 1;
    pthread_t th;
    if (pthread_create(&th, NULL, upd_thread, NULL) != 0) {
        g_upd.active = 0;
        g_upd.st.state = 4;
        snprintf(g_upd.st.error, sizeof(g_upd.st.error), "failed to spawn update thread");
        pthread_mutex_unlock(&g_upd.mu);
        return -1;
    }
    pthread_detach(th);
    pthread_mutex_unlock(&g_upd.mu);
    return 0;
}

void voxblu_update_poll(VoxbluUpdateStatus *out) {
    if (!out) return;
    pthread_mutex_lock(&g_upd.mu);
    *out = g_upd.st;
    pthread_mutex_unlock(&g_upd.mu);
}

/* ---- Optional Handy-style Post-Processing (OpenAI-compatible / local Ollama) ---- */
static void json_escape_append(const char *src, char *dst, size_t cap, size_t *pos) {
    for (const char *p = src; p && *p && *pos + 6 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '\\') { dst[(*pos)++] = '\\'; dst[(*pos)++] = '\\'; }
        else if (c == '"') { dst[(*pos)++] = '\\'; dst[(*pos)++] = '"'; }
        else if (c == '\n') { dst[(*pos)++] = '\\'; dst[(*pos)++] = 'n'; }
        else if (c == '\r') { dst[(*pos)++] = '\\'; dst[(*pos)++] = 'r'; }
        else if (c == '\t') { dst[(*pos)++] = '\\'; dst[(*pos)++] = 't'; }
        else if (c >= 0x20) { dst[(*pos)++] = (char)c; }
    }
    dst[*pos] = '\0';
}

static int url_is_allowed_for_post(const char *u) {
    if (!u) return 0;
    if (strncmp(u, "https://", 8) == 0) return 1;
    if (strncmp(u, "http://127.0.0.1", 16) == 0) return 1;
    if (strncmp(u, "http://localhost", 16) == 0) return 1;
    return 0;
}

typedef struct PostJob {
    pthread_mutex_t mu;
    int active;
    VoxbluPostStatus st;
    char endpoint[512];
    char api_key[256];
    char model[128];
    char prompt[2048];
    char raw[16384];
    char result[16384];
} PostJob;

static PostJob g_post = { .mu = PTHREAD_MUTEX_INITIALIZER };

static void *post_thread(void *arg) {
    (void)arg;
    char endpoint[512], api_key[256], model[128];
    char *prompt_buf = (char *)calloc(1, 20000u);
    char *payload = (char *)calloc(1, 40000u);
    char *resp = (char *)calloc(1, 65536u);
    if (!prompt_buf || !payload || !resp) {
        free(prompt_buf); free(payload); free(resp);
        pthread_mutex_lock(&g_post.mu);
        g_post.st.state = 3;
        snprintf(g_post.st.error, sizeof(g_post.st.error), "out of memory");
        g_post.active = 0;
        pthread_mutex_unlock(&g_post.mu);
        return NULL;
    }

    pthread_mutex_lock(&g_post.mu);
    snprintf(endpoint, sizeof(endpoint), "%s", g_post.endpoint);
    snprintf(api_key, sizeof(api_key), "%s", g_post.api_key);
    snprintf(model, sizeof(model), "%s", g_post.model);
    const char *hit = strstr(g_post.prompt, "${output}");
    if (hit) {
        size_t pre = (size_t)(hit - g_post.prompt);
        if (pre > 2000u) pre = 2000u;
        memcpy(prompt_buf, g_post.prompt, pre);
        snprintf(prompt_buf + pre, 20000u - pre, "%s%s", g_post.raw, hit + 9);
    } else {
        snprintf(prompt_buf, 20000u, "%s\n\n%s", g_post.prompt, g_post.raw);
    }
    pthread_mutex_unlock(&g_post.mu);

    size_t pos = 0;
    pos += (size_t)snprintf(payload + pos, 40000u - pos, "{\"model\":\"");
    json_escape_append(model, payload, 40000u, &pos);
    pos += (size_t)snprintf(payload + pos, 40000u - pos, "\",\"temperature\":0.1,\"messages\":[{\"role\":\"user\",\"content\":\"");
    json_escape_append(prompt_buf, payload, 40000u, &pos);
    pos += (size_t)snprintf(payload + pos, 40000u - pos, "\"}]}");

    MemBuf mb = { .data = resp, .len = 0, .cap = 65536u };
    curl_global_init(CURL_GLOBAL_DEFAULT);
    CURL *curl = curl_easy_init();
    struct curl_slist *hdrs = NULL;
    long code = 0;
    CURLcode res = CURLE_FAILED_INIT;
    if (curl) {
        hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
        if (api_key[0]) {
            char auth[320];
            snprintf(auth, sizeof(auth), "Authorization: Bearer %s", api_key);
            hdrs = curl_slist_append(hdrs, auth);
        }
        curl_easy_setopt(curl, CURLOPT_URL, endpoint);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 4L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "VoxBlu/1.0");
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &mb);
        res = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        curl_slist_free_all(hdrs);
        curl_easy_cleanup(curl);
    }

    pthread_mutex_lock(&g_post.mu);
    if (res == CURLE_OK && code >= 200 && code < 300) {
        char cleaned[16384];
        const char *msg = strstr(resp, "\"content\"");
        if (msg && extract_json_str(msg, "content", cleaned, sizeof(cleaned)) == 0 && cleaned[0]) {
            snprintf(g_post.result, sizeof(g_post.result), "%s", cleaned);
            g_post.st.state = 2;
        } else {
            g_post.st.state = 3;
            snprintf(g_post.st.error, sizeof(g_post.st.error), "LLM response missing text");
        }
    } else {
        g_post.st.state = 3;
        snprintf(g_post.st.error, sizeof(g_post.st.error), "Post-process failed (HTTP %ld)", code);
    }
    g_post.active = 0;
    pthread_mutex_unlock(&g_post.mu);

    free(prompt_buf); free(payload); free(resp);
    return NULL;
}

int voxblu_post_process_start(const char *endpoint,
                              const char *api_key,
                              const char *model,
                              const char *prompt_template,
                              const char *raw_text) {
    if (!url_is_allowed_for_post(endpoint) || !raw_text || !raw_text[0]) return -1;
    pthread_mutex_lock(&g_post.mu);
    if (g_post.active) { pthread_mutex_unlock(&g_post.mu); return -2; }
    memset(&g_post.st, 0, sizeof(g_post.st));
    g_post.st.state = 1;
    snprintf(g_post.endpoint, sizeof(g_post.endpoint), "%s", endpoint);
    snprintf(g_post.api_key, sizeof(g_post.api_key), "%s", api_key ? api_key : "");
    snprintf(g_post.model, sizeof(g_post.model), "%s", model && model[0] ? model : "llama3.2:3b");
    snprintf(g_post.prompt, sizeof(g_post.prompt), "%s", prompt_template ? prompt_template : "${output}");
    snprintf(g_post.raw, sizeof(g_post.raw), "%s", raw_text);
    g_post.result[0] = '\0';
    g_post.active = 1;
    pthread_t th;
    if (pthread_create(&th, NULL, post_thread, NULL) != 0) {
        g_post.active = 0;
        g_post.st.state = 3;
        snprintf(g_post.st.error, sizeof(g_post.st.error), "failed to start post-process thread");
        pthread_mutex_unlock(&g_post.mu);
        return -1;
    }
    pthread_detach(th);
    pthread_mutex_unlock(&g_post.mu);
    return 0;
}

int voxblu_post_process_poll(VoxbluPostStatus *out, char *text_out, size_t text_cap) {
    if (!out) return -1;
    pthread_mutex_lock(&g_post.mu);
    *out = g_post.st;
    if (g_post.st.state == 2 && text_out && text_cap > 0) {
        snprintf(text_out, text_cap, "%s", g_post.result);
    }
    pthread_mutex_unlock(&g_post.mu);
    return 0;
}
