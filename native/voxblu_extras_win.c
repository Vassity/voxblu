#define WIN32_LEAN_AND_MEAN
#include "voxblu_host.h"

#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

/* Minimal Windows implementations matching native/voxblu_extras.c for cross-platform CI builds. */

int voxblu_write_wav_16k(const char *path, const float *pcm, size_t n) {
    if (!path || !path[0]) return -1;
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    uint32_t data_bytes = (uint32_t)(n * 2u);
    uint32_t riff_size = 36u + data_bytes;
    uint32_t sr = 16000u, br = 32000u, fmt_sz = 16u;
    uint16_t audio_fmt = 1u, chans = 1u, align = 2u, bps = 16u;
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

int voxblu_remove_dir_r(const char *path) { (void)path; return 0; }
int voxblu_play_chime(int32_t kind, int32_t volume_pct, int32_t style, const char *output_device) {
    (void)kind; (void)volume_pct; (void)style; (void)output_device;
    return 0;
}
int voxblu_set_system_mute(int32_t mute, const char *output_device) { (void)mute; (void)output_device; return 0; }
int voxblu_autostart_get(void) { return 0; }
int voxblu_autostart_set(int32_t enable) { (void)enable; return 0; }

int voxblu_open_url(const char *url) {
    if (!url || strncmp(url, "https://", 8) != 0) return -1;
    ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
    return 0;
}

int voxblu_open_path(const char *path) {
    if (!path || !path[0] || strstr(path, "..") != NULL) return -1;
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return -1;
    ShellExecuteA(NULL, "explore", path, NULL, NULL, SW_SHOWNORMAL);
    return 0;
}

int voxblu_ext_engine_ready(const char *runtime_dir) { (void)runtime_dir; return 0; }
int voxblu_ext_model_ready(const char *engine_id, const char *model_dir) { (void)engine_id; (void)model_dir; return 0; }
int voxblu_ext_transcribe(const char *runtime_dir, const char *engine_id, const char *model_dir,
                          const float *pcm, size_t n, const char *lang, int32_t use_gpu, int32_t num_threads,
                          char *text_out, size_t text_cap, int64_t *elapsed_ms_out, char *err, size_t err_cap) {
    (void)runtime_dir; (void)engine_id; (void)model_dir; (void)pcm; (void)n; (void)lang; (void)use_gpu; (void)num_threads;
    if (text_out && text_cap) text_out[0] = '\0';
    if (elapsed_ms_out) *elapsed_ms_out = 0;
    if (err && err_cap) snprintf(err, err_cap, "External sherpa-onnx runner currently available on Linux/macOS");
    return -1;
}
int voxblu_extract_tar_bz2(const char *archive_path, const char *dest_dir, char *err, size_t err_cap) {
    (void)archive_path; (void)dest_dir;
    if (err && err_cap) snprintf(err, err_cap, "tar.bz2 extraction requires Linux/macOS");
    return -1;
}

int voxblu_update_check_start(const char *repo, const char *current_version) {
    (void)repo; (void)current_version;
    return -1;
}
void voxblu_update_poll(VoxbluUpdateStatus *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->state = 2;
    snprintf(out->notes, sizeof(out->notes), "Check GitHub Releases for updates");
}
int voxblu_post_process_start(const char *endpoint, const char *api_key, const char *model,
                              const char *prompt_template, const char *raw_text) {
    (void)endpoint; (void)api_key; (void)model; (void)prompt_template; (void)raw_text;
    return -1;
}
int voxblu_post_process_poll(VoxbluPostStatus *out, char *text_out, size_t text_cap) {
    (void)text_out; (void)text_cap;
    if (out) { memset(out, 0, sizeof(*out)); out->state = 3; }
    return -1;
}
