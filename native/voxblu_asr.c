#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"
#include "tinyasr.h"
#include "tinylid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct VoxbluAsr {
    tinyasr_models *models;
    TinylidModel *lid;
    tinyasr_session *session;
};
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static double mono_clock_sec(void) {
    LARGE_INTEGER freq, counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return freq.QuadPart > 0 ? (double)counter.QuadPart / (double)freq.QuadPart : 0.0;
}
#else
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
static double mono_clock_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}
#endif

static uint32_t auto_asr_threads(uint32_t requested) {
    if (requested > 0u) {
        return requested > 16u ? 16u : requested;
    }
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    long n = (long)si.dwNumberOfProcessors;
#elif defined(__APPLE__)
    int ncpu = 0;
    size_t sz = sizeof(ncpu);
    long n = (sysctlbyname("hw.ncpu", &ncpu, &sz, NULL, 0) == 0 && ncpu > 0) ? (long)ncpu : 4L;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    uint32_t tuned = (n > 0) ? (uint32_t)(n / 2) : 4u;
    if (tuned < 4u) tuned = 4u;
    if (tuned > 8u) tuned = 8u;
    return tuned;
}

VoxbluAsr *voxblu_asr_new(void) {
    return (VoxbluAsr *)calloc(1, sizeof(VoxbluAsr));
}

void voxblu_asr_free(VoxbluAsr *a) {
    if (!a) return;
    if (a->session) tinyasr_session_free(a->session);
    if (a->models) tinyasr_free(a->models);
    if (a->lid) tinylid_free(a->lid);
    free(a);
}

int voxblu_asr_load_model(VoxbluAsr *a,
                          const char *tzf_path,
                          const char *vad_path,
                          const char *para_path,
                          uint32_t threads,
                          char *err,
                          size_t err_cap) {
    if (!a || !tzf_path || !vad_path) {
        if (err && err_cap) snprintf(err, err_cap, "missing model or VAD path");
        return -1;
    }
    voxblu_asr_session_end(a);
    if (a->models) {
        tinyasr_free(a->models);
        a->models = NULL;
    }
    char lerr[512];
    lerr[0] = '\0';
    tinyasr_models *m = tinyasr_load_file(tzf_path, vad_path, lerr, sizeof(lerr));
    if (!m) {
        if (err && err_cap) snprintf(err, err_cap, "%s", lerr[0] ? lerr : "tinyasr_load_file failed");
        return -1;
    }
    tinyasr_set_threads(m, auto_asr_threads(threads));
    if (para_path && para_path[0] && voxblu_file_exists(para_path)) {
        char perr[256];
        perr[0] = '\0';
        tinyasr_set_para_file(m, para_path, perr, sizeof(perr));
    }
    a->models = m;
    return 0;
}

int voxblu_asr_load_lid(VoxbluAsr *a, const char *lid_path, char *err, size_t err_cap) {
    if (!a || !lid_path) return -1;
    if (a->lid) {
        tinylid_free(a->lid);
        a->lid = NULL;
    }
    FILE *fp = fopen(lid_path, "rb");
    if (!fp) {
        if (err && err_cap) snprintf(err, err_cap, "cannot open tinylid model");
        return -1;
    }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0 || sz > 32 * 1024 * 1024) {
        fclose(fp);
        if (err && err_cap) snprintf(err, err_cap, "invalid tinylid file size");
        return -1;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(fp);
        return -1;
    }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz) {
        free(buf);
        return -1;
    }
    TinylidModel *lid = tinylid_load(buf, (size_t)sz);
    free(buf);
    if (!lid) {
        if (err && err_cap) snprintf(err, err_cap, "tinylid_load failed");
        return -1;
    }
    tinylid_set_threads(lid, 2);
    a->lid = lid;
    return 0;
}

int voxblu_asr_langs(const VoxbluAsr *a, char *out, size_t cap) {
    if (!a || !a->models || !out || cap == 0) return -1;
    uint32_t n = tinyasr_lang_count(a->models);
    size_t pos = 0;
    out[0] = '\0';
    for (uint32_t i = 0; i < n; i++) {
        const char *l = tinyasr_lang(a->models, i);
        if (!l) continue;
        int w = snprintf(out + pos, cap - pos, "%s%s", pos ? "," : "", l);
        if (w < 0 || (size_t)w >= cap - pos) break;
        pos += (size_t)w;
    }
    return (int)pos;
}

int voxblu_asr_detect_lang(VoxbluAsr *a,
                           const float *pcm,
                           size_t n,
                           const char *candidates_csv,
                           char *lang_out,
                           size_t lang_cap,
                           float *prob_out) {
    if (!a || !a->lid || !pcm || n == 0 || !lang_out || lang_cap < 8) return -1;
    float p = 0.0f;
    int rc = tinylid_detect(a->lid, pcm, n, candidates_csv, lang_out, lang_cap, &p);
    if (prob_out) *prob_out = p;
    return rc;
}

int voxblu_asr_session_begin(VoxbluAsr *a,
                             const char *lang,
                             uint32_t beam,
                             int32_t low_cpu,
                             const char *context_terms,
                             char *err,
                             size_t err_cap) {
    if (!a || !a->models || !lang || !lang[0]) {
        if (err && err_cap) snprintf(err, err_cap, "model or language not ready");
        return -1;
    }
    voxblu_asr_session_end(a);
    char lerr[512];
    lerr[0] = '\0';
    tinyasr_session *s = tinyasr_session_new(a->models, lang, mono_clock_sec, beam, low_cpu, lerr, sizeof(lerr));
    if (!s) {
        if (err && err_cap) snprintf(err, err_cap, "%s", lerr[0] ? lerr : "tinyasr_session_new failed");
        return -1;
    }
    if (context_terms && context_terms[0]) {
        tinyasr_session_set_context(s, context_terms, NULL, NULL, 1.5f);
    }
    a->session = s;
    return 0;
}

int voxblu_asr_session_push(VoxbluAsr *a,
                            const float *pcm,
                            size_t n,
                            char *json_out,
                            size_t json_cap) {
    if (!a || !a->session || !pcm || n == 0) return -1;
    const char *j = tinyasr_session_push(a->session, pcm, n);
    if (!j) {
        if (json_out && json_cap) snprintf(json_out, json_cap, "[]");
        return 0;
    }
    if (json_out && json_cap) snprintf(json_out, json_cap, "%s", j);
    return 0;
}

int voxblu_asr_session_finish(VoxbluAsr *a, char *json_out, size_t json_cap) {
    if (!a || !a->session) return -1;
    const char *j = tinyasr_session_finish(a->session);
    if (json_out && json_cap) snprintf(json_out, json_cap, "%s", j ? j : "[]");
    tinyasr_session_free(a->session);
    a->session = NULL;
    return 0;
}

void voxblu_asr_session_end(VoxbluAsr *a) {
    if (!a || !a->session) return;
    tinyasr_session_free(a->session);
    a->session = NULL;
}

/* Extracts concatenated "text" fields from tinyasr_file_next JSON array. */
static void append_file_json_text(const char *json, char *out, size_t cap, size_t *pos) {
    if (!json || !out || !pos) return;
    const char *p = json;
    while ((p = strstr(p, "\"text\":\"")) != NULL) {
        p += 8;
        if (*pos > 0 && *pos + 1 < cap && out[*pos - 1] != ' ' && out[*pos - 1] != '\n') {
            out[(*pos)++] = ' ';
        }
        while (*p && *p != '"' && *pos + 1 < cap) {
            if (*p == '\\' && p[1]) {
                p++;
                if (*p == 'n') out[(*pos)++] = '\n';
                else if (*p == 't') out[(*pos)++] = '\t';
                else out[(*pos)++] = *p;
                p++;
            } else {
                out[(*pos)++] = *p++;
            }
        }
    }
    out[*pos] = '\0';
}

int voxblu_asr_transcribe_wav(VoxbluAsr *a,
                              const char *wav_path,
                              const char *lang,
                              uint32_t beam,
                              char *lang_used_out,
                              size_t lang_used_cap,
                              char *text_out,
                              size_t text_cap,
                              char *err,
                              size_t err_cap) {
    if (!a || !a->models || !wav_path || !text_out || text_cap == 0) {
        if (err && err_cap) snprintf(err, err_cap, "ASR model not loaded");
        return -1;
    }
    text_out[0] = '\0';

    float *pcm = NULL;
    size_t n = 0;
    if (voxblu_read_wav_16k(wav_path, &pcm, &n, err, err_cap) != 0) return -1;

    char chosen[32];
    chosen[0] = '\0';
    if (!lang || !lang[0] || strcmp(lang, "auto") == 0) {
        char cands[512];
        voxblu_asr_langs(a, cands, sizeof(cands));
        float prob = 0.0f;
        if (a->lid && voxblu_asr_detect_lang(a, pcm, n, cands, chosen, sizeof(chosen), &prob) == 1 && chosen[0]) {
            /* detected */
        } else {
            const char *first = tinyasr_lang(a->models, 0);
            snprintf(chosen, sizeof(chosen), "%s", first ? first : "en");
        }
    } else {
        snprintf(chosen, sizeof(chosen), "%s", lang);
    }
    if (lang_used_out && lang_used_cap) snprintf(lang_used_out, lang_used_cap, "%s", chosen);

    char lerr[512];
    lerr[0] = '\0';
    tinyasr_file *f = tinyasr_file_new(a->models, chosen, beam, lerr, sizeof(lerr));
    if (!f) {
        voxblu_free_pcm(pcm);
        if (err && err_cap) snprintf(err, err_cap, "%s", lerr[0] ? lerr : "tinyasr_file_new failed");
        return -1;
    }

    size_t pos = 0;
    const size_t step = 16000;
    for (size_t off = 0; off < n; off += step) {
        size_t chunk = (n - off < step) ? (n - off) : step;
        tinyasr_file_push(f, pcm + off, chunk);
        const char *j;
        while ((j = tinyasr_file_next(f)) != NULL) {
            append_file_json_text(j, text_out, text_cap, &pos);
        }
    }
    tinyasr_file_finish(f);
    const char *j;
    while ((j = tinyasr_file_next(f)) != NULL) {
        append_file_json_text(j, text_out, text_cap, &pos);
    }
    tinyasr_file_free(f);
    voxblu_free_pcm(pcm);
    return 0;
}
