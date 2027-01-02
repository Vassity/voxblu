#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

static void write_gz(const char *path, const char *payload) {
    gzFile gz = gzopen(path, "wb");
    assert(gz != NULL);
    int w = gzwrite(gz, payload, (unsigned int)strlen(payload));
    assert(w == (int)strlen(payload));
    gzclose(gz);
}

static void write_test_wav(const char *path, uint32_t sample_rate, uint16_t channels, size_t frames) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    uint32_t data_bytes = (uint32_t)(frames * channels * 2);
    uint32_t riff_size = 36 + data_bytes;
    uint32_t byte_rate = sample_rate * channels * 2;
    uint16_t align = channels * 2;
    uint16_t pcm_fmt = 1, bits = 16;
    uint32_t fmt_sz = 16;

    fwrite("RIFF", 1, 4, fp); fwrite(&riff_size, 4, 1, fp); fwrite("WAVE", 1, 4, fp);
    fwrite("fmt ", 1, 4, fp); fwrite(&fmt_sz, 4, 1, fp);
    fwrite(&pcm_fmt, 2, 1, fp); fwrite(&channels, 2, 1, fp);
    fwrite(&sample_rate, 4, 1, fp); fwrite(&byte_rate, 4, 1, fp);
    fwrite(&align, 2, 1, fp); fwrite(&bits, 2, 1, fp);
    fwrite("data", 1, 4, fp); fwrite(&data_bytes, 4, 1, fp);
    for (size_t i = 0; i < frames * channels; i++) {
        int16_t s = (int16_t)((i % 32) * 200);
        fwrite(&s, 2, 1, fp);
    }
    fclose(fp);
}

typedef struct IpcArgs {
    int srv;
    int got_toggle;
} IpcArgs;

static void *ipc_server_thread(void *arg) {
    IpcArgs *ia = (IpcArgs *)arg;
    for (int i = 0; i < 40; i++) {
        char cmd[128];
        int cfd = -1;
        if (voxblu_ipc_poll_cmd(ia->srv, cmd, sizeof(cmd), &cfd) == 1) {
            if (strcmp(cmd, "toggle") == 0) {
                ia->got_toggle = 1;
                voxblu_ipc_reply_and_close(cfd, "listening");
                return NULL;
            }
            voxblu_ipc_reply_and_close(cfd, "err");
        }
        voxblu_sleep_ms(10);
    }
    return NULL;
}

int main(void) {
    char tmpdir[] = "/tmp/voxblu-shim-test-XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    setenv("XDG_RUNTIME_DIR", tmpdir, 1);

    /* 1. Atomic gunzip valid */
    char gz_ok[512], dst_ok[512], err[256];
    snprintf(gz_ok, sizeof(gz_ok), "%s/ok.gz", tmpdir);
    snprintf(dst_ok, sizeof(dst_ok), "%s/sub/out.txt", tmpdir);
    write_gz(gz_ok, "hello tinyasr world");
    assert(voxblu_gunzip_file(gz_ok, dst_ok, err, sizeof(err)) == 0);
    char readbuf[128];
    assert(voxblu_read_text_file(dst_ok, readbuf, sizeof(readbuf)) == 19);
    assert(strcmp(readbuf, "hello tinyasr world") == 0);

    /* 2. Truncated gzip leaves existing destination intact */
    char gz_bad[512];
    snprintf(gz_bad, sizeof(gz_bad), "%s/bad.gz", tmpdir);
    FILE *fp = fopen(gz_bad, "wb");
    assert(fp != NULL);
    fwrite("\x1f\x8b\x08\x00trunc", 1, 9, fp);
    fclose(fp);
    assert(voxblu_gunzip_file(gz_bad, dst_ok, err, sizeof(err)) != 0);
    assert(voxblu_read_text_file(dst_ok, readbuf, sizeof(readbuf)) == 19);
    assert(strcmp(readbuf, "hello tinyasr world") == 0);

    /* 3. WAV loader + resample 48 kHz stereo -> 16 kHz mono */
    char wav_path[512];
    snprintf(wav_path, sizeof(wav_path), "%s/t.wav", tmpdir);
    write_test_wav(wav_path, 48000, 2, 4800);
    float *pcm = NULL;
    size_t n = 0;
    assert(voxblu_read_wav_16k(wav_path, &pcm, &n, err, sizeof(err)) == 0);
    assert(n == 1600);
    voxblu_free_pcm(pcm);

    /* 4. IPC round-trip + state write */
    assert(voxblu_state_write("listening") == 0);
    int srv = voxblu_ipc_listen();
    assert(srv >= 0);
    IpcArgs ia = { .srv = srv, .got_toggle = 0 };
    pthread_t th;
    assert(pthread_create(&th, NULL, ipc_server_thread, &ia) == 0);
    char reply[128];
    assert(voxblu_ipc_send_cmd("toggle", reply, sizeof(reply), 2000) == 0);
    assert(strcmp(reply, "listening") == 0);
    pthread_join(th, NULL);
    assert(ia.got_toggle == 1);
    voxblu_ipc_cleanup(srv);

    /* 5. Compositor detection sanity */
    char sess[64];
    assert(voxblu_env_session_kind(sess, sizeof(sess)) == 0);
    assert(sess[0] != '\0');

    /* 6. Reject non-HTTPS download URL */
    assert(voxblu_dl_start("http://example.com/a.gz", dst_ok) == -1);

    /* 7. Input & Output device lists non-empty + gain setter */
    char devs[4096];
    assert(voxblu_audio_list_devices(devs, sizeof(devs)) > 0);
    assert(strstr(devs, "default") != NULL);
    char outs[4096];
    assert(voxblu_audio_list_outputs(outs, sizeof(outs)) > 0);
    assert(strstr(outs, "default") != NULL);
    voxblu_audio_set_gain(150);
    voxblu_audio_set_gain(100);
    /* Ensure chime rejects 0% volume cleanly without playing audio */
    assert(voxblu_play_chime(0, 0, 0, "default") == 0);
    /* Ensure open_path rejects traversal */
    assert(voxblu_open_path("/tmp/../etc") == -1);
    /* Ensure empty live diff is a clean no-op */
    assert(voxblu_live_diff_type(0, "") == 0);
    /* Ensure Hyprland bind summary helper runs safely (read-only) */
    char hsum[8192];
    int hrc = voxblu_hypr_bind_summary(hsum, sizeof(hsum));
    assert(hrc >= 0);

    printf("voxblu C shim tests: ALL PASSED (session=%s)\n", sess);
    return 0;
}
