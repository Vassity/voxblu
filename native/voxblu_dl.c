#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <curl/curl.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

#define GZ_BUF_SIZE 65536

int voxblu_gunzip_file(const char *src_gz, const char *dst_path, char *err, size_t err_cap) {
    if (!src_gz || !dst_path || !dst_path[0]) {
        if (err && err_cap) snprintf(err, err_cap, "invalid gunzip arguments");
        return -1;
    }

    char dir[1024];
    size_t dlen = strlen(dst_path);
    if (dlen + 24 >= sizeof(dir)) {
        if (err && err_cap) snprintf(err, err_cap, "destination path too long");
        return -1;
    }
    memcpy(dir, dst_path, dlen + 1);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (voxblu_mkdir_p(dir) != 0) {
            if (err && err_cap) snprintf(err, err_cap, "cannot create destination directory");
            return -1;
        }
    }

    FILE *fin = fopen(src_gz, "rb");
    if (!fin) {
        if (err && err_cap) snprintf(err, err_cap, "cannot open archive: %s", strerror(errno));
        return -1;
    }

    char tmp_path[1060];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", dst_path, (long)getpid());
    FILE *fout = fopen(tmp_path, "wb");
    if (!fout) {
        fclose(fin);
        if (err && err_cap) snprintf(err, err_cap, "cannot create temp file: %s", strerror(errno));
        return -1;
    }

    uint8_t *inbuf = (uint8_t *)malloc(GZ_BUF_SIZE);
    uint8_t *outbuf = (uint8_t *)malloc(GZ_BUF_SIZE);
    if (!inbuf || !outbuf) {
        free(inbuf);
        free(outbuf);
        fclose(fin);
        fclose(fout);
        unlink(tmp_path);
        if (err && err_cap) snprintf(err, err_cap, "out of memory");
        return -1;
    }

    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        free(inbuf);
        free(outbuf);
        fclose(fin);
        fclose(fout);
        unlink(tmp_path);
        if (err && err_cap) snprintf(err, err_cap, "zlib inflateInit2 failed");
        return -1;
    }

    int zret = Z_OK;
    int io_err = 0;
    size_t total_out = 0;

    while (zret != Z_STREAM_END) {
        if (zs.avail_in == 0) {
            size_t got = fread(inbuf, 1, GZ_BUF_SIZE, fin);
            if (ferror(fin)) {
                io_err = 1;
                break;
            }
            if (got == 0) {
                zret = Z_DATA_ERROR; /* truncated gzip */
                break;
            }
            zs.next_in = inbuf;
            zs.avail_in = (uInt)got;
        }
        zs.next_out = outbuf;
        zs.avail_out = GZ_BUF_SIZE;
        zret = inflate(&zs, Z_NO_FLUSH);
        if (zret != Z_OK && zret != Z_STREAM_END) break;
        size_t have = GZ_BUF_SIZE - zs.avail_out;
        if (have > 0) {
            if (fwrite(outbuf, 1, have, fout) != have) {
                io_err = 1;
                break;
            }
            total_out += have;
        }
    }

    inflateEnd(&zs);
    free(inbuf);
    free(outbuf);
    fclose(fin);
    if (fclose(fout) != 0) io_err = 1;

    if (io_err || zret != Z_STREAM_END || total_out == 0) {
        unlink(tmp_path);
        if (err && err_cap) {
            snprintf(err, err_cap, io_err ? "disk I/O failed during extract" : "invalid or truncated gzip archive");
        }
        return -1;
    }

    if (rename(tmp_path, dst_path) != 0) {
        unlink(tmp_path);
        if (err && err_cap) snprintf(err, err_cap, "atomic rename failed: %s", strerror(errno));
        return -1;
    }
    return 0;
}

/* ---- Background HTTPS download via system libcurl ---- */

typedef struct DlState {
    pthread_mutex_t mu;
    pthread_t thread;
    int thread_active;
    int cancel;
    int32_t state;
    uint64_t bytes_done;
    uint64_t bytes_total;
    char url[1024];
    char dest[512];
    char error[256];
} DlState;

static DlState g_dl = { .mu = PTHREAD_MUTEX_INITIALIZER };

static size_t dl_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    FILE *fp = (FILE *)userdata;
    pthread_mutex_lock(&g_dl.mu);
    int cancel = g_dl.cancel;
    pthread_mutex_unlock(&g_dl.mu);
    if (cancel) return 0;
    return fwrite(ptr, size, nmemb, fp);
}

static int dl_xfer_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    (void)clientp;
    (void)ultotal;
    (void)ulnow;
    pthread_mutex_lock(&g_dl.mu);
    g_dl.bytes_done = dlnow > 0 ? (uint64_t)dlnow : 0;
    g_dl.bytes_total = dltotal > 0 ? (uint64_t)dltotal : 0;
    int cancel = g_dl.cancel;
    pthread_mutex_unlock(&g_dl.mu);
    return cancel ? 1 : 0;
}

static int ends_with_gz(const char *s) {
    size_t n = strlen(s);
    return n > 3 && strcmp(s + n - 3, ".gz") == 0;
}

static int ends_with_tar_bz2(const char *s) {
    size_t n = strlen(s);
    return n > 8 && strcmp(s + n - 8, ".tar.bz2") == 0;
}

static void *dl_thread_main(void *arg) {
    (void)arg;
    char url[1024], dest[512];
    pthread_mutex_lock(&g_dl.mu);
    snprintf(url, sizeof(url), "%s", g_dl.url);
    snprintf(dest, sizeof(dest), "%s", g_dl.dest);
    pthread_mutex_unlock(&g_dl.mu);

    int is_dir_tar = ends_with_tar_bz2(url);
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", dest);
    if (is_dir_tar) {
        voxblu_mkdir_p(dir);
    } else {
        char *slash = strrchr(dir, '/');
        if (slash && slash != dir) {
            *slash = '\0';
            voxblu_mkdir_p(dir);
        }
    }

    char dl_tmp[580];
    snprintf(dl_tmp, sizeof(dl_tmp), "%s.dl.tmp", dest);
    FILE *fp = fopen(dl_tmp, "wb");
    if (!fp) {
        pthread_mutex_lock(&g_dl.mu);
        g_dl.state = 4;
        snprintf(g_dl.error, sizeof(g_dl.error), "cannot write temp file: %s", strerror(errno));
        pthread_mutex_unlock(&g_dl.mu);
        return NULL;
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);
    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        unlink(dl_tmp);
        pthread_mutex_lock(&g_dl.mu);
        g_dl.state = 4;
        snprintf(g_dl.error, sizeof(g_dl.error), "curl_easy_init failed");
        pthread_mutex_unlock(&g_dl.mu);
        return NULL;
    }

    char curl_err[CURL_ERROR_SIZE];
    curl_err[0] = '\0';
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "VoxBlu/1.0");
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curl_err);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, dl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, dl_xfer_cb);

    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    int close_rc = fclose(fp);

    if (res != CURLE_OK || close_rc != 0) {
        unlink(dl_tmp);
        pthread_mutex_lock(&g_dl.mu);
        g_dl.state = 4;
        snprintf(g_dl.error, sizeof(g_dl.error), "%s",
                 g_dl.cancel ? "Cancelled" : (curl_err[0] ? curl_err : curl_easy_strerror(res)));
        pthread_mutex_unlock(&g_dl.mu);
        return NULL;
    }

    if (is_dir_tar) {
        pthread_mutex_lock(&g_dl.mu);
        g_dl.state = 2; /* decompressing */
        pthread_mutex_unlock(&g_dl.mu);
        char gerr[256];
        if (voxblu_extract_tar_bz2(dl_tmp, dest, gerr, sizeof(gerr)) != 0) {
            unlink(dl_tmp);
            pthread_mutex_lock(&g_dl.mu);
            g_dl.state = 4;
            snprintf(g_dl.error, sizeof(g_dl.error), "%s", gerr);
            pthread_mutex_unlock(&g_dl.mu);
            return NULL;
        }
        unlink(dl_tmp);
    } else if (ends_with_gz(url)) {
        pthread_mutex_lock(&g_dl.mu);
        g_dl.state = 2; /* decompressing */
        pthread_mutex_unlock(&g_dl.mu);
        char gerr[256];
        if (voxblu_gunzip_file(dl_tmp, dest, gerr, sizeof(gerr)) != 0) {
            unlink(dl_tmp);
            pthread_mutex_lock(&g_dl.mu);
            g_dl.state = 4;
            snprintf(g_dl.error, sizeof(g_dl.error), "%s", gerr);
            pthread_mutex_unlock(&g_dl.mu);
            return NULL;
        }
        unlink(dl_tmp);
    } else {
        if (rename(dl_tmp, dest) != 0) {
            unlink(dl_tmp);
            pthread_mutex_lock(&g_dl.mu);
            g_dl.state = 4;
            snprintf(g_dl.error, sizeof(g_dl.error), "rename failed: %s", strerror(errno));
            pthread_mutex_unlock(&g_dl.mu);
            return NULL;
        }
    }

    pthread_mutex_lock(&g_dl.mu);
    g_dl.state = 3; /* done */
    pthread_mutex_unlock(&g_dl.mu);
    return NULL;
}

int voxblu_dl_start(const char *url, const char *dest_path) {
    if (!url || !dest_path || strncmp(url, "https://", 8) != 0) return -1;
    pthread_mutex_lock(&g_dl.mu);
    if (g_dl.state == 1 || g_dl.state == 2) {
        pthread_mutex_unlock(&g_dl.mu);
        return -2; /* busy */
    }
    int join_old = g_dl.thread_active;
    pthread_t old = g_dl.thread;
    g_dl.thread_active = 0;
    pthread_mutex_unlock(&g_dl.mu);
    if (join_old) pthread_join(old, NULL);

    pthread_mutex_lock(&g_dl.mu);
    g_dl.cancel = 0;
    g_dl.state = 1;
    g_dl.bytes_done = 0;
    g_dl.bytes_total = 0;
    g_dl.error[0] = '\0';
    snprintf(g_dl.url, sizeof(g_dl.url), "%s", url);
    snprintf(g_dl.dest, sizeof(g_dl.dest), "%s", dest_path);
    int rc = pthread_create(&g_dl.thread, NULL, dl_thread_main, NULL);
    if (rc != 0) {
        g_dl.state = 4;
        snprintf(g_dl.error, sizeof(g_dl.error), "failed to start download thread");
        pthread_mutex_unlock(&g_dl.mu);
        return -1;
    }
    g_dl.thread_active = 1;
    pthread_mutex_unlock(&g_dl.mu);
    return 0;
}

void voxblu_dl_status(VoxbluDlStatus *out) {
    if (!out) return;
    pthread_mutex_lock(&g_dl.mu);
    out->state = g_dl.state;
    out->bytes_done = g_dl.bytes_done;
    out->bytes_total = g_dl.bytes_total;
    snprintf(out->error, sizeof(out->error), "%s", g_dl.error);
    snprintf(out->dest, sizeof(out->dest), "%s", g_dl.dest);
    pthread_mutex_unlock(&g_dl.mu);
}

void voxblu_dl_cancel(void) {
    pthread_mutex_lock(&g_dl.mu);
    g_dl.cancel = 1;
    pthread_mutex_unlock(&g_dl.mu);
}

void voxblu_dl_reset(void) {
    pthread_mutex_lock(&g_dl.mu);
    if (g_dl.state == 3 || g_dl.state == 4 || g_dl.state == 5) g_dl.state = 0;
    pthread_mutex_unlock(&g_dl.mu);
}
