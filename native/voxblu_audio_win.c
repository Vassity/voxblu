#define WIN32_LEAN_AND_MEAN
#include "voxblu_host.h"

#include <windows.h>
#include <mmsystem.h>
#include <direct.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define VB_SAMPLE_RATE 16000u
#define VB_RING_CAP (VB_SAMPLE_RATE * 30u)
#define VB_WAVE_COLS 300u
#define VB_NUM_BUFFERS 4
#define VB_BUF_FRAMES 320u

typedef struct WinAudio {
    CRITICAL_SECTION cs;
    int cs_init;
    HWAVEIN hwi;
    WAVEHDR hdrs[VB_NUM_BUFFERS];
    int16_t raw[VB_NUM_BUFFERS][VB_BUF_FRAMES];
    int running;
    char last_err[256];

    float ring[VB_RING_CAP];
    size_t r_head, r_tail, r_count;
    float wave[VB_WAVE_COLS];
    size_t w_head, w_count;
    float peak, rms, peak_dbfs, held_dbfs;
    float gain;
    int64_t last_meter_ms;
    int acc_count;
    float acc_peak;
} WinAudio;

static WinAudio g_audio = { .gain = 1.0f, .peak_dbfs = -120.0f, .held_dbfs = -120.0f };

static void ensure_cs(void) {
    if (!g_audio.cs_init) {
        InitializeCriticalSection(&g_audio.cs);
        g_audio.cs_init = 1;
    }
}

static int join_env(const char *env_name, const char *fallback_env, char *buf, size_t cap) {
    if (!buf || cap == 0) return -1;
    const char *base = getenv(env_name);
    if (!base || !base[0]) base = getenv(fallback_env);
    if (!base || !base[0]) return -1;
    int n = snprintf(buf, cap, "%s/voxblu", base);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_xdg_config_dir(char *buf, size_t cap) { return join_env("APPDATA", "USERPROFILE", buf, cap); }
int voxblu_xdg_data_dir(char *buf, size_t cap) { return join_env("LOCALAPPDATA", "APPDATA", buf, cap); }
int voxblu_xdg_runtime_dir(char *buf, size_t cap) { return join_env("TEMP", "LOCALAPPDATA", buf, cap); }

int voxblu_mkdir_p(const char *path) {
    if (!path || !path[0]) return -1;
    char tmp[1024];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return -1;
    memcpy(tmp, path, len + 1);
    for (char *p = tmp; *p; p++) {
        if (*p == '\\') *p = '/';
    }
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' && !(p == tmp + 2 && tmp[1] == ':')) {
            *p = '\0';
            if (_mkdir(tmp) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    return (_mkdir(tmp) == 0 || errno == EEXIST) ? 0 : -1;
}

int voxblu_file_exists(const char *path) {
    if (!path || !path[0]) return 0;
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

int64_t voxblu_file_size(const char *path) {
    if (!path || !path[0]) return -1;
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data)) return -1;
    return ((int64_t)data.nFileSizeHigh << 32) | (int64_t)data.nFileSizeLow;
}

int voxblu_remove_file(const char *path) {
    if (!path || !path[0]) return -1;
    return (DeleteFileA(path) || GetLastError() == ERROR_FILE_NOT_FOUND) ? 0 : -1;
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
    if (plen + 24 >= sizeof(dir)) return -1;
    memcpy(dir, path, plen + 1);
    for (char *p = dir; *p; p++) { if (*p == '\\') *p = '/'; }
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        voxblu_mkdir_p(dir);
    }
    char tmp[1060];
    snprintf(tmp, sizeof(tmp), "%s.tmp.%lu", path, (unsigned long)GetCurrentProcessId());
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return -1;
    size_t len = strlen(text);
    int ok = (len == 0 || fwrite(text, 1, len, fp) == len);
    if (fclose(fp) != 0) ok = 0;
    if (!ok || !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(tmp);
        return -1;
    }
    return 0;
}

int voxblu_append_line(const char *path, const char *line) {
    if (!path || !line) return -1;
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    for (char *p = dir; *p; p++) { if (*p == '\\') *p = '/'; }
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) { *slash = '\0'; voxblu_mkdir_p(dir); }
    FILE *fp = fopen(path, "ab");
    if (!fp) return -1;
    size_t len = strlen(line);
    int ok = (len == 0 || fwrite(line, 1, len, fp) == len) && fputc('\n', fp) != EOF;
    if (fclose(fp) != 0) ok = 0;
    return ok ? 0 : -1;
}

int64_t voxblu_now_ms(void) {
    LARGE_INTEGER freq, counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return freq.QuadPart > 0 ? (int64_t)((counter.QuadPart * 1000LL) / freq.QuadPart) : 0;
}

void voxblu_sleep_ms(uint32_t ms) { Sleep(ms); }

static float linear_to_dbfs(float v) {
    if (v <= 1e-6f) return -120.0f;
    float d = 20.0f * log10f(v);
    return d < -120.0f ? -120.0f : (d > 0.0f ? 0.0f : d);
}

static void CALLBACK wave_in_cb(HWAVEIN hwi, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
    (void)inst; (void)p2;
    if (msg != WIM_DATA) return;
    WAVEHDR *hdr = (WAVEHDR *)p1;
    const int16_t *samples = (const int16_t *)hdr->lpData;
    size_t count = hdr->dwBytesRecorded / sizeof(int16_t);

    EnterCriticalSection(&g_audio.cs);
    int running = g_audio.running;
    if (running && count > 0) {
        float gain = g_audio.gain < 0.25f ? 0.25f : (g_audio.gain > 4.0f ? 4.0f : g_audio.gain);
        float peak = 0.0f; double sum_sq = 0.0;
        for (size_t i = 0; i < count; i++) {
            float s = ((float)samples[i] / 32768.0f) * gain;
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
            if (++g_audio.acc_count >= 160) {
                g_audio.wave[g_audio.w_head] = g_audio.acc_peak;
                g_audio.w_head = (g_audio.w_head + 1) % VB_WAVE_COLS;
                if (g_audio.w_count < VB_WAVE_COLS) g_audio.w_count++;
                g_audio.acc_peak = 0.0f; g_audio.acc_count = 0;
            }
        }
        int64_t now = voxblu_now_ms();
        float dt = g_audio.last_meter_ms > 0 ? (float)(now - g_audio.last_meter_ms) / 1000.0f : 0.02f;
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.5f) dt = 0.5f;
        g_audio.last_meter_ms = now;
        g_audio.peak = peak;
        g_audio.rms = (float)sqrt(sum_sq / (double)count);
        float dbfs = linear_to_dbfs(peak);
        g_audio.peak_dbfs = dbfs;
        g_audio.held_dbfs = dbfs >= g_audio.held_dbfs ? dbfs : g_audio.held_dbfs - 6.0f * dt;
        if (g_audio.held_dbfs < -120.0f) g_audio.held_dbfs = -120.0f;
    }
    LeaveCriticalSection(&g_audio.cs);
    if (running) waveInAddBuffer(hwi, hdr, sizeof(WAVEHDR));
}

int voxblu_audio_start(const char *device) {
    ensure_cs();
    voxblu_audio_stop();
    WAVEFORMATEX wf = {0};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 1;
    wf.nSamplesPerSec = VB_SAMPLE_RATE;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 2;
    wf.nAvgBytesPerSec = VB_SAMPLE_RATE * 2;

    UINT dev_id = WAVE_MAPPER;
    if (device && device[0] && strcmp(device, "default") != 0) {
        UINT n = waveInGetNumDevs();
        for (UINT i = 0; i < n; i++) {
            WAVEINCAPSA caps;
            if (waveInGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR && strcmp(caps.szPname, device) == 0) {
                dev_id = i;
                break;
            }
        }
    }

    EnterCriticalSection(&g_audio.cs);
    g_audio.r_head = g_audio.r_tail = g_audio.r_count = 0;
    g_audio.w_head = g_audio.w_count = 0;
    g_audio.acc_peak = 0.0f; g_audio.acc_count = 0;
    g_audio.peak = g_audio.rms = 0.0f;
    g_audio.peak_dbfs = g_audio.held_dbfs = -120.0f;
    g_audio.last_meter_ms = voxblu_now_ms();
    g_audio.last_err[0] = '\0';
    LeaveCriticalSection(&g_audio.cs);

    HWAVEIN hwi = NULL;
    MMRESULT mr = waveInOpen(&hwi, dev_id, &wf, (DWORD_PTR)wave_in_cb, 0, CALLBACK_FUNCTION);
    if (mr != MMSYSERR_NOERROR || !hwi) {
        EnterCriticalSection(&g_audio.cs);
        snprintf(g_audio.last_err, sizeof(g_audio.last_err), "Windows mic open failed (%u)", (unsigned)mr);
        LeaveCriticalSection(&g_audio.cs);
        return -1;
    }
    EnterCriticalSection(&g_audio.cs);
    g_audio.hwi = hwi;
    g_audio.running = 1;
    for (int i = 0; i < VB_NUM_BUFFERS; i++) {
        memset(&g_audio.hdrs[i], 0, sizeof(WAVEHDR));
        g_audio.hdrs[i].lpData = (LPSTR)g_audio.raw[i];
        g_audio.hdrs[i].dwBufferLength = sizeof(g_audio.raw[i]);
        waveInPrepareHeader(hwi, &g_audio.hdrs[i], sizeof(WAVEHDR));
        waveInAddBuffer(hwi, &g_audio.hdrs[i], sizeof(WAVEHDR));
    }
    LeaveCriticalSection(&g_audio.cs);
    waveInStart(hwi);
    return 0;
}

void voxblu_audio_stop(void) {
    ensure_cs();
    EnterCriticalSection(&g_audio.cs);
    g_audio.running = 0;
    HWAVEIN hwi = g_audio.hwi;
    g_audio.hwi = NULL;
    g_audio.peak = g_audio.rms = 0.0f;
    LeaveCriticalSection(&g_audio.cs);
    if (hwi) {
        waveInReset(hwi);
        for (int i = 0; i < VB_NUM_BUFFERS; i++) {
            waveInUnprepareHeader(hwi, &g_audio.hdrs[i], sizeof(WAVEHDR));
        }
        waveInClose(hwi);
    }
}

int voxblu_audio_is_recording(void) {
    ensure_cs();
    EnterCriticalSection(&g_audio.cs);
    int r = g_audio.running;
    LeaveCriticalSection(&g_audio.cs);
    return r;
}

size_t voxblu_audio_read(float *out, size_t max_samples) {
    ensure_cs();
    if (!out || max_samples == 0) return 0;
    EnterCriticalSection(&g_audio.cs);
    size_t n = max_samples < g_audio.r_count ? max_samples : g_audio.r_count;
    for (size_t i = 0; i < n; i++) {
        out[i] = g_audio.ring[g_audio.r_tail];
        g_audio.r_tail = (g_audio.r_tail + 1) % VB_RING_CAP;
    }
    g_audio.r_count -= n;
    LeaveCriticalSection(&g_audio.cs);
    return n;
}

void voxblu_audio_get_meter(VoxbluMeter *out) {
    ensure_cs();
    if (!out) return;
    EnterCriticalSection(&g_audio.cs);
    out->peak = g_audio.peak; out->rms = g_audio.rms;
    out->peak_dbfs = g_audio.peak_dbfs; out->held_dbfs = g_audio.held_dbfs;
    out->recording = g_audio.running;
    out->vad_hint = g_audio.rms > 0.012f ? 1 : 0;
    LeaveCriticalSection(&g_audio.cs);
}

size_t voxblu_audio_get_wave_ring(float *out, size_t max_cols) {
    ensure_cs();
    if (!out || max_cols == 0) return 0;
    EnterCriticalSection(&g_audio.cs);
    size_t count = g_audio.w_count < max_cols ? g_audio.w_count : max_cols;
    size_t start = (g_audio.w_head + VB_WAVE_COLS - count) % VB_WAVE_COLS;
    for (size_t i = 0; i < count; i++) out[i] = g_audio.wave[(start + i) % VB_WAVE_COLS];
    LeaveCriticalSection(&g_audio.cs);
    return count;
}

void voxblu_audio_set_gain(int32_t gain_pct) {
    ensure_cs();
    if (gain_pct < 25) gain_pct = 25;
    if (gain_pct > 400) gain_pct = 400;
    EnterCriticalSection(&g_audio.cs);
    g_audio.gain = (float)gain_pct / 100.0f;
    LeaveCriticalSection(&g_audio.cs);
}

int voxblu_audio_list_devices(char *out, size_t cap) {
    if (!out || cap < 32) return -1;
    size_t pos = 0;
    int w = snprintf(out + pos, cap - pos, "default\tSystem Default\n");
    if (w < 0 || (size_t)w >= cap - pos) return -1;
    pos += (size_t)w;
    UINT n = waveInGetNumDevs();
    for (UINT i = 0; i < n; i++) {
        WAVEINCAPSA caps;
        if (waveInGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR && caps.szPname[0]) {
            int k = snprintf(out + pos, cap - pos, "%s\t%s\n", caps.szPname, caps.szPname);
            if (k > 0 && (size_t)k < cap - pos) pos += (size_t)k;
        }
    }
    out[pos] = '\0';
    return (int)pos;
}

int voxblu_audio_list_outputs(char *out, size_t cap) {
    if (!out || cap < 32) return -1;
    size_t pos = 0;
    int w = snprintf(out + pos, cap - pos, "default\tSystem Default\n");
    if (w < 0 || (size_t)w >= cap - pos) return -1;
    pos += (size_t)w;
    UINT n = waveOutGetNumDevs();
    for (UINT i = 0; i < n; i++) {
        WAVEOUTCAPSA caps;
        if (waveOutGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR && caps.szPname[0]) {
            int k = snprintf(out + pos, cap - pos, "%s\t%s\n", caps.szPname, caps.szPname);
            if (k > 0 && (size_t)k < cap - pos) pos += (size_t)k;
        }
    }
    out[pos] = '\0';
    return (int)pos;
}

int voxblu_audio_last_error(char *out, size_t cap) {
    ensure_cs();
    if (!out || cap == 0) return -1;
    EnterCriticalSection(&g_audio.cs);
    int n = snprintf(out, cap, "%s", g_audio.last_err);
    LeaveCriticalSection(&g_audio.cs);
    return n;
}

static uint16_t rd_u16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int voxblu_read_wav_16k(const char *path, float **out_pcm, size_t *out_len, char *err, size_t err_cap) {
    if (!path || !out_pcm || !out_len) return -1;
    *out_pcm = NULL; *out_len = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) { if (err && err_cap) snprintf(err, err_cap, "cannot open WAV"); return -1; }
    uint8_t hdr[12];
    if (fread(hdr, 1, 12, fp) != 12 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fclose(fp); return -1;
    }
    uint16_t fmt = 0, ch = 0, bits = 0; uint32_t sr = 0, dsz = 0; uint8_t *data = NULL;
    while (!feof(fp)) {
        uint8_t chdr[8];
        if (fread(chdr, 1, 8, fp) != 8) break;
        uint32_t csz = rd_u32(chdr + 4);
        if (memcmp(chdr, "fmt ", 4) == 0 && csz >= 16) {
            uint8_t fb[64]; uint32_t rd = csz < sizeof(fb) ? csz : sizeof(fb);
            if (fread(fb, 1, rd, fp) != rd) break;
            if (csz > rd) fseek(fp, (long)(csz - rd), SEEK_CUR);
            fmt = rd_u16(fb); ch = rd_u16(fb + 2); sr = rd_u32(fb + 4); bits = rd_u16(fb + 14);
        } else if (memcmp(chdr, "data", 4) == 0) {
            data = (uint8_t *)malloc(csz ? csz : 1);
            if (!data || (csz > 0 && fread(data, 1, csz, fp) != csz)) { free(data); fclose(fp); return -1; }
            dsz = csz;
        } else { fseek(fp, (long)csz, SEEK_CUR); }
        if (csz & 1u) fseek(fp, 1, SEEK_CUR);
    }
    fclose(fp);
    if (!data || ch == 0 || sr == 0 || !((fmt == 1 && bits == 16) || (fmt == 3 && bits == 32))) {
        free(data); return -1;
    }
    size_t bps = bits / 8u, fb = (size_t)ch * bps, frames = dsz / fb;
    float *mono = (float *)malloc((frames ? frames : 1) * sizeof(float));
    if (!mono) { free(data); return -1; }
    for (size_t i = 0; i < frames; i++) {
        float acc = 0.0f;
        for (uint16_t c = 0; c < ch; c++) {
            const uint8_t *p = data + i * fb + (size_t)c * bps;
            if (fmt == 1) acc += (float)((int16_t)rd_u16(p)) / 32768.0f;
            else { float f; memcpy(&f, p, 4); acc += f; }
        }
        mono[i] = acc / (float)ch;
    }
    free(data);
    if (sr == VB_SAMPLE_RATE) { *out_pcm = mono; *out_len = frames; return 0; }
    double ratio = (double)VB_SAMPLE_RATE / (double)sr;
    size_t of = (size_t)((double)frames * ratio);
    float *rs = (float *)malloc((of ? of : 1) * sizeof(float));
    if (!rs) { free(mono); return -1; }
    for (size_t i = 0; i < of; i++) {
        double src = (double)i / ratio; size_t idx = (size_t)src; float frac = (float)(src - (double)idx);
        float a = idx < frames ? mono[idx] : 0.0f;
        float b = (idx + 1 < frames) ? mono[idx + 1] : a;
        rs[i] = a + (b - a) * frac;
    }
    free(mono); *out_pcm = rs; *out_len = of;
    return 0;
}

void voxblu_free_pcm(float *pcm) { free(pcm); }
