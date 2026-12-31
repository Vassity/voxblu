#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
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
#define VB_RING_CAP (VB_SAMPLE_RATE * 30u)
#define VB_WAVE_COLS 300u
#define VB_NUM_BUFFERS 3
#define VB_BUF_FRAMES 320u

typedef struct MacAudio {
    pthread_mutex_t mu;
    AudioQueueRef queue;
    AudioQueueBufferRef bufs[VB_NUM_BUFFERS];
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
} MacAudio;

static MacAudio g_audio = {
    .mu = PTHREAD_MUTEX_INITIALIZER,
    .gain = 1.0f,
    .peak_dbfs = -120.0f,
    .held_dbfs = -120.0f,
};

/* ---- macOS paths & FS helpers ---- */

static int join_lib(const char *rel, char *buf, size_t cap) {
    if (!buf || cap == 0) return -1;
    const char *home = getenv("HOME");
    if (!home || !home[0]) return -1;
    int n = snprintf(buf, cap, "%s/%s", home, rel);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_xdg_config_dir(char *buf, size_t cap) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        int n = snprintf(buf, cap, "%s/voxblu", xdg);
        return (n > 0 && (size_t)n < cap) ? 0 : -1;
    }
    return join_lib("Library/Application Support/voxblu", buf, cap);
}

int voxblu_xdg_data_dir(char *buf, size_t cap) {
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0]) {
        int n = snprintf(buf, cap, "%s/voxblu", xdg);
        return (n > 0 && (size_t)n < cap) ? 0 : -1;
    }
    return join_lib("Library/Application Support/voxblu", buf, cap);
}

int voxblu_xdg_runtime_dir(char *buf, size_t cap) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && rt[0]) {
        int n = snprintf(buf, cap, "%s/voxblu", rt);
        return (n > 0 && (size_t)n < cap) ? 0 : -1;
    }
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = "/tmp";
    int n = snprintf(buf, cap, "%s/voxblu-%lu", tmp, (unsigned long)getuid());
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_mkdir_p(const char *path) {
    if (!path || !path[0]) return -1;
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
    return (mkdir(tmp, 0700) == 0 || errno == EEXIST) ? 0 : -1;
}

int voxblu_file_exists(const char *path) {
    if (!path || !path[0]) return 0;
    struct stat st;
    return (stat(path, &st) == 0 && S_ISREG(st.st_mode)) ? 1 : 0;
}

int64_t voxblu_file_size(const char *path) {
    if (!path || !path[0]) return -1;
    struct stat st;
    return (stat(path, &st) == 0 && S_ISREG(st.st_mode)) ? (int64_t)st.st_size : -1;
}

int voxblu_remove_file(const char *path) {
    if (!path || !path[0]) return -1;
    return (unlink(path) == 0 || errno == ENOENT) ? 0 : -1;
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
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (voxblu_mkdir_p(dir) != 0) return -1;
    }
    char tmp[1060];
    snprintf(tmp, sizeof(tmp), "%s.tmp.%ld", path, (long)getpid());
    FILE *fp = fopen(tmp, "wb");
    if (!fp) return -1;
    size_t len = strlen(text);
    int ok = (len == 0 || fwrite(text, 1, len, fp) == len);
    if (fclose(fp) != 0) ok = 0;
    if (!ok || rename(tmp, path) != 0) {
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
    struct timespec ts = { .tv_sec = ms / 1000u, .tv_nsec = (long)(ms % 1000u) * 1000000L };
    nanosleep(&ts, NULL);
}

/* ---- CoreAudio AudioQueue 16 kHz mono capture ---- */

static float linear_to_dbfs(float v) {
    if (v <= 1e-6f) return -120.0f;
    float d = 20.0f * log10f(v);
    return d < -120.0f ? -120.0f : (d > 0.0f ? 0.0f : d);
}

static void aq_callback(void *inUserData,
                        AudioQueueRef inAQ,
                        AudioQueueBufferRef inBuffer,
                        const AudioTimeStamp *inStartTime,
                        UInt32 inNumPackets,
                        const AudioStreamPacketDescription *inPacketDesc) {
    (void)inUserData;
    (void)inStartTime;
    (void)inNumPackets;
    (void)inPacketDesc;
    const int16_t *samples = (const int16_t *)inBuffer->mAudioData;
    size_t count = inBuffer->mAudioDataByteSize / sizeof(int16_t);

    pthread_mutex_lock(&g_audio.mu);
    int running = g_audio.running;
    if (running && count > 0) {
        float gain = g_audio.gain < 0.25f ? 0.25f : (g_audio.gain > 4.0f ? 4.0f : g_audio.gain);
        float peak = 0.0f;
        double sum_sq = 0.0;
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
                g_audio.acc_peak = 0.0f;
                g_audio.acc_count = 0;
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
    pthread_mutex_unlock(&g_audio.mu);

    if (running) AudioQueueEnqueueBuffer(inAQ, inBuffer, 0, NULL);
}

int voxblu_audio_start(const char *device) {
    voxblu_audio_stop();
    AudioStreamBasicDescription fmt = {0};
    fmt.mSampleRate = (Float64)VB_SAMPLE_RATE;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    fmt.mBytesPerPacket = 2;
    fmt.mFramesPerPacket = 1;
    fmt.mBytesPerFrame = 2;
    fmt.mChannelsPerFrame = 1;
    fmt.mBitsPerChannel = 16;

    pthread_mutex_lock(&g_audio.mu);
    g_audio.r_head = g_audio.r_tail = g_audio.r_count = 0;
    g_audio.w_head = g_audio.w_count = 0;
    g_audio.acc_peak = 0.0f;
    g_audio.acc_count = 0;
    g_audio.peak = g_audio.rms = 0.0f;
    g_audio.peak_dbfs = g_audio.held_dbfs = -120.0f;
    g_audio.last_meter_ms = voxblu_now_ms();
    g_audio.last_err[0] = '\0';
    pthread_mutex_unlock(&g_audio.mu);

    AudioQueueRef q = NULL;
    OSStatus st = AudioQueueNewInput(&fmt, aq_callback, NULL, NULL, kCFRunLoopCommonModes, 0, &q);
    if (st != noErr || !q) {
        pthread_mutex_lock(&g_audio.mu);
        snprintf(g_audio.last_err, sizeof(g_audio.last_err), "CoreAudio input failed (%d) — check Mic permission", (int)st);
        pthread_mutex_unlock(&g_audio.mu);
        return -1;
    }

    if (device && device[0] && strcmp(device, "default") != 0) {
        CFStringRef uid = CFStringCreateWithCString(NULL, device, kCFStringEncodingUTF8);
        if (uid) {
            (void)AudioQueueSetProperty(q, kAudioQueueProperty_CurrentDevice, &uid, sizeof(uid));
            CFRelease(uid);
        }
    }

    pthread_mutex_lock(&g_audio.mu);
    g_audio.queue = q;
    g_audio.running = 1;
    for (int i = 0; i < VB_NUM_BUFFERS; i++) {
        AudioQueueAllocateBuffer(q, VB_BUF_FRAMES * 2, &g_audio.bufs[i]);
        AudioQueueEnqueueBuffer(q, g_audio.bufs[i], 0, NULL);
    }
    pthread_mutex_unlock(&g_audio.mu);

    st = AudioQueueStart(q, NULL);
    if (st != noErr) {
        voxblu_audio_stop();
        pthread_mutex_lock(&g_audio.mu);
        snprintf(g_audio.last_err, sizeof(g_audio.last_err), "CoreAudio start failed (%d)", (int)st);
        pthread_mutex_unlock(&g_audio.mu);
        return -1;
    }
    return 0;
}

void voxblu_audio_stop(void) {
    pthread_mutex_lock(&g_audio.mu);
    g_audio.running = 0;
    AudioQueueRef q = g_audio.queue;
    g_audio.queue = NULL;
    g_audio.peak = 0.0f;
    g_audio.rms = 0.0f;
    pthread_mutex_unlock(&g_audio.mu);
    if (q) {
        AudioQueueStop(q, true);
        AudioQueueDispose(q, true);
    }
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
    size_t count = g_audio.w_count < max_cols ? g_audio.w_count : max_cols;
    size_t start = (g_audio.w_head + VB_WAVE_COLS - count) % VB_WAVE_COLS;
    for (size_t i = 0; i < count; i++) out[i] = g_audio.wave[(start + i) % VB_WAVE_COLS];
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

static int list_coreaudio_devices(int is_output, char *out, size_t cap) {
    if (!out || cap < 32) return -1;
    size_t pos = 0;
    int w = snprintf(out + pos, cap - pos, "default\tSystem Default\n");
    if (w < 0 || (size_t)w >= cap - pos) return -1;
    pos += (size_t)w;

    AudioObjectPropertyAddress devs_addr = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    UInt32 data_sz = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &devs_addr, 0, NULL, &data_sz) != noErr || data_sz == 0) {
        out[pos] = '\0';
        return (int)pos;
    }
    UInt32 count = data_sz / (UInt32)sizeof(AudioDeviceID);
    AudioDeviceID *devs = (AudioDeviceID *)malloc(data_sz);
    if (!devs) return (int)pos;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &devs_addr, 0, NULL, &data_sz, devs) != noErr) {
        free(devs);
        return (int)pos;
    }

    AudioObjectPropertyScope scope = is_output ? kAudioDevicePropertyScopeOutput : kAudioDevicePropertyScopeInput;
    for (UInt32 i = 0; i < count; i++) {
        AudioObjectPropertyAddress cfg_addr = { kAudioDevicePropertyStreamConfiguration, scope, kAudioObjectPropertyElementMain };
        UInt32 cfg_sz = 0;
        if (AudioObjectGetPropertyDataSize(devs[i], &cfg_addr, 0, NULL, &cfg_sz) != noErr || cfg_sz == 0) continue;
        AudioBufferList *abl = (AudioBufferList *)malloc(cfg_sz);
        if (!abl) continue;
        UInt32 chans = 0;
        if (AudioObjectGetPropertyData(devs[i], &cfg_addr, 0, NULL, &cfg_sz, abl) == noErr) {
            for (UInt32 b = 0; b < abl->mNumberBuffers; b++) chans += abl->mBuffers[b].mNumberChannels;
        }
        free(abl);
        if (chans == 0) continue;

        CFStringRef uid_ref = NULL, name_ref = NULL;
        UInt32 ref_sz = sizeof(CFStringRef);
        AudioObjectPropertyAddress uid_addr = { kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        AudioObjectPropertyAddress name_addr = { kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
        char uid_buf[256] = "", name_buf[256] = "";
        if (AudioObjectGetPropertyData(devs[i], &uid_addr, 0, NULL, &ref_sz, &uid_ref) == noErr && uid_ref) {
            CFStringGetCString(uid_ref, uid_buf, (CFIndex)sizeof(uid_buf), kCFStringEncodingUTF8);
            CFRelease(uid_ref);
        }
        ref_sz = sizeof(CFStringRef);
        if (AudioObjectGetPropertyData(devs[i], &name_addr, 0, NULL, &ref_sz, &name_ref) == noErr && name_ref) {
            CFStringGetCString(name_ref, name_buf, (CFIndex)sizeof(name_buf), kCFStringEncodingUTF8);
            CFRelease(name_ref);
        }
        if (uid_buf[0]) {
            const char *lbl = name_buf[0] ? name_buf : uid_buf;
            int n = snprintf(out + pos, cap - pos, "%s\t%s\n", uid_buf, lbl);
            if (n > 0 && (size_t)n < cap - pos) pos += (size_t)n;
        }
    }
    free(devs);
    out[pos] = '\0';
    return (int)pos;
}

int voxblu_audio_list_devices(char *out, size_t cap) {
    return list_coreaudio_devices(0, out, cap);
}

int voxblu_audio_list_outputs(char *out, size_t cap) {
    return list_coreaudio_devices(1, out, cap);
}

int voxblu_audio_last_error(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    pthread_mutex_lock(&g_audio.mu);
    int n = snprintf(out, cap, "%s", g_audio.last_err);
    pthread_mutex_unlock(&g_audio.mu);
    return n;
}

/* ---- WAV loader (shared logic) ---- */
static uint16_t rd_u16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int voxblu_read_wav_16k(const char *path, float **out_pcm, size_t *out_len, char *err, size_t err_cap) {
    if (!path || !out_pcm || !out_len) return -1;
    *out_pcm = NULL; *out_len = 0;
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
        free(data);
        if (err && err_cap) snprintf(err, err_cap, "unsupported WAV format");
        return -1;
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
