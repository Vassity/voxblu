#ifndef VOXBLU_HOST_H
#define VOXBLU_HOST_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- XDG / filesystem ---- */
int voxblu_xdg_config_dir(char *buf, size_t cap);
int voxblu_xdg_data_dir(char *buf, size_t cap);
int voxblu_xdg_runtime_dir(char *buf, size_t cap);
int voxblu_mkdir_p(const char *path);
int voxblu_file_exists(const char *path);
int64_t voxblu_file_size(const char *path);
int voxblu_remove_file(const char *path);
int voxblu_read_text_file(const char *path, char *out, size_t cap);
int voxblu_write_text_atomic(const char *path, const char *text);
int voxblu_append_line(const char *path, const char *line);
int64_t voxblu_now_ms(void);
void voxblu_sleep_ms(uint32_t ms);

/* ---- Audio capture & metering (16 kHz mono float32) ---- */
typedef struct VoxbluMeter {
    float peak;
    float rms;
    float peak_dbfs;
    float held_dbfs;
    int32_t recording;
    int32_t vad_hint;
} VoxbluMeter;

int voxblu_audio_start(const char *device);
void voxblu_audio_stop(void);
int voxblu_audio_is_recording(void);
size_t voxblu_audio_read(float *out, size_t max_samples);
void voxblu_audio_get_meter(VoxbluMeter *out);
size_t voxblu_audio_get_wave_ring(float *out, size_t max_cols);
int voxblu_audio_list_devices(char *out, size_t cap);
int voxblu_audio_last_error(char *out, size_t cap);
int voxblu_read_wav_16k(const char *path, float **out_pcm, size_t *out_len, char *err, size_t err_cap);
void voxblu_free_pcm(float *pcm);

/* ---- Compositor detection, clipboard & text injection ---- */
/* Output modes: 0=smart_paste(Ctrl+V), 1=terminal_paste(Shift+Insert), 2=direct_type, 3=copy_only */
int voxblu_env_session_kind(char *out, size_t cap);
int voxblu_env_has_tool(const char *name);
int voxblu_clipboard_set(const char *text);
int voxblu_clipboard_get(char *out, size_t cap);
int voxblu_output_text(const char *text,
                       int32_t mode,
                       int32_t paste_delay_ms,
                       int32_t restore_clipboard,
                       char *status_out,
                       size_t status_cap);

/* ---- IPC control socket & state file ---- */
int voxblu_ipc_listen(void);
int voxblu_ipc_wait_cmd(int server_fd, int32_t timeout_ms);
int voxblu_ipc_poll_cmd(int server_fd, char *cmd_out, size_t cap, int *client_fd_out);
int voxblu_ipc_reply_and_close(int client_fd, const char *reply);
int voxblu_ipc_send_cmd(const char *cmd, char *reply_out, size_t cap, int32_t timeout_ms);
void voxblu_ipc_cleanup(int server_fd);
int voxblu_state_write(const char *state);

/* ---- HTTPS model download (system libcurl) & atomic gunzip ---- */
typedef struct VoxbluDlStatus {
    int32_t state; /* 0=idle, 1=downloading, 2=decompressing, 3=done, 4=error */
    uint64_t bytes_done;
    uint64_t bytes_total;
    char error[256];
    char dest[512];
} VoxbluDlStatus;

int voxblu_gunzip_file(const char *src_gz, const char *dst_path, char *err, size_t err_cap);
int voxblu_dl_start(const char *url, const char *dest_path);
void voxblu_dl_status(VoxbluDlStatus *out);
void voxblu_dl_cancel(void);
void voxblu_dl_reset(void);

/* ---- Safe TinyASR / TinyLID handle bridge ---- */
typedef struct VoxbluAsr VoxbluAsr;

VoxbluAsr *voxblu_asr_new(void);
void voxblu_asr_free(VoxbluAsr *a);
int voxblu_asr_load_model(VoxbluAsr *a,
                          const char *tzf_path,
                          const char *vad_path,
                          const char *para_path,
                          uint32_t threads,
                          char *err,
                          size_t err_cap);
int voxblu_asr_load_lid(VoxbluAsr *a, const char *lid_path, char *err, size_t err_cap);
int voxblu_asr_langs(const VoxbluAsr *a, char *out, size_t cap);
int voxblu_asr_detect_lang(VoxbluAsr *a,
                           const float *pcm,
                           size_t n,
                           const char *candidates_csv,
                           char *lang_out,
                           size_t lang_cap,
                           float *prob_out);
int voxblu_asr_session_begin(VoxbluAsr *a,
                             const char *lang,
                             uint32_t beam,
                             int32_t low_cpu,
                             const char *context_terms,
                             char *err,
                             size_t err_cap);
int voxblu_asr_session_push(VoxbluAsr *a,
                            const float *pcm,
                            size_t n,
                            char *json_out,
                            size_t json_cap);
int voxblu_asr_session_finish(VoxbluAsr *a, char *json_out, size_t json_cap);
void voxblu_asr_session_end(VoxbluAsr *a);
int voxblu_asr_transcribe_wav(VoxbluAsr *a,
                              const char *wav_path,
                              const char *lang,
                              uint32_t beam,
                              char *lang_used_out,
                              size_t lang_used_cap,
                              char *text_out,
                              size_t text_cap,
                              char *err,
                              size_t err_cap);

#ifdef __cplusplus
}
#endif
#endif
