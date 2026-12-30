#define WIN32_LEAN_AND_MEAN
#include "voxblu_host.h"

#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct WinDl {
    CRITICAL_SECTION cs;
    int cs_init;
    HANDLE thread;
    volatile LONG cancel;
    int32_t state; /* 0=idle, 1=downloading, 2=decompressing(needs blood gzip), 3=done, 4=error */
    uint64_t bytes_done;
    uint64_t bytes_total;
    char url[1024];
    char dest[512];
    char error[256];
} WinDl;

static WinDl g_dl = {0};

static void ensure_cs(void) {
    if (!g_dl.cs_init) { InitializeCriticalSection(&g_dl.cs); g_dl.cs_init = 1; }
}

int voxblu_gunzip_file(const char *src_gz, const char *dst_path, char *err, size_t err_cap) {
    (void)src_gz; (void)dst_path;
    if (err && err_cap) snprintf(err, err_cap, "Windows uses in-process Blood gzip extraction");
    return -1;
}

static DWORD WINAPI dl_win_thread(LPVOID arg) {
    (void)arg;
    wchar_t wurl[1024];
    char dest[512];
    EnterCriticalSection(&g_dl.cs);
    MultiByteToWideChar(CP_UTF8, 0, g_dl.url, -1, wurl, 1024);
    snprintf(dest, sizeof(dest), "%s", g_dl.dest);
    LeaveCriticalSection(&g_dl.cs);

    URL_COMPONENTSW uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {0}, path[768] = {0};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 768;

    if (!WinHttpCrackUrl(wurl, 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        EnterCriticalSection(&g_dl.cs);
        g_dl.state = 4; snprintf(g_dl.error, sizeof(g_dl.error), "HTTPS URL required");
        LeaveCriticalSection(&g_dl.cs);
        return 0;
    }

    HINTERNET hSess = WinHttpOpen(L"VoxBlu/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    HINTERNET hConn = hSess ? WinHttpConnect(hSess, host, uc.nPort, 0) : NULL;
    HINTERNET hReq = hConn ? WinHttpOpenRequest(hConn, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : NULL;
    BOOL ok = hReq && WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, NULL, 0, 0, 0)
                   && WinHttpReceiveResponse(hReq, NULL);

    if (!ok) {
        if (hReq) WinHttpCloseHandle(hReq);
        if (hConn) WinHttpCloseHandle(hConn);
        if (hSess) WinHttpCloseHandle(hSess);
        EnterCriticalSection(&g_dl.cs);
        g_dl.state = 4; snprintf(g_dl.error, sizeof(g_dl.error), "HTTPS download failed");
        LeaveCriticalSection(&g_dl.cs);
        return 0;
    }

    DWORD status_code = 0, sz = sizeof(status_code);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status_code, &sz, NULL);
    DWORD content_len = 0; sz = sizeof(content_len);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, NULL, &content_len, &sz, NULL);

    char tmp[600];
    snprintf(tmp, sizeof(tmp), "%s.dl.tmp", dest);
    FILE *fp = fopen(tmp, "wb");
    if (!fp || status_code < 200 || status_code >= 300) {
        if (fp) fclose(fp);
        DeleteFileA(tmp);
        WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
        EnterCriticalSection(&g_dl.cs);
        g_dl.state = 4; snprintf(g_dl.error, sizeof(g_dl.error), "HTTP %lu", (unsigned long)status_code);
        LeaveCriticalSection(&g_dl.cs);
        return 0;
    }

    EnterCriticalSection(&g_dl.cs);
    g_dl.bytes_total = content_len;
    LeaveCriticalSection(&g_dl.cs);

    uint8_t buf[65536];
    uint64_t total = 0;
    for (;;) {
        if (InterlockedCompareExchange(&g_dl.cancel, 0, 0)) { ok = FALSE; break; }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail) || avail == 0) break;
        DWORD to_read = avail < sizeof(buf) ? avail : (DWORD)sizeof(buf);
        DWORD got = 0;
        if (!WinHttpReadData(hReq, buf, to_read, &got) || got == 0) break;
        if (fwrite(buf, 1, got, fp) != got) { ok = FALSE; break; }
        total += got;
        EnterCriticalSection(&g_dl.cs);
        g_dl.bytes_done = total;
        LeaveCriticalSection(&g_dl.cs);
    }
    fclose(fp);
    WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);

    if (!ok || total == 0) {
        DeleteFileA(tmp);
        EnterCriticalSection(&g_dl.cs);
        g_dl.state = 4; snprintf(g_dl.error, sizeof(g_dl.error), g_dl.cancel ? "Cancelled" : "Download interrupted");
        LeaveCriticalSection(&g_dl.cs);
        return 0;
    }

    /* Check if downloaded file is gzip (magic 1f 8b) -> hand off via state=5 for pure-Blood gzip extract. */
    FILE *chk = fopen(tmp, "rb");
    unsigned char m[2] = {0, 0};
    if (chk) { size_t r = fread(m, 1, 2, chk); (void)r; fclose(chk); }
    if (m[0] == 0x1f && m[1] == 0x8b) {
        EnterCriticalSection(&g_dl.cs);
        g_dl.state = 5; /* ready for Blood std.compress.gzip extraction */
        LeaveCriticalSection(&g_dl.cs);
        return 0;
    }

    if (!MoveFileExA(tmp, dest, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(tmp);
        EnterCriticalSection(&g_dl.cs);
        g_dl.state = 4; snprintf(g_dl.error, sizeof(g_dl.error), "rename failed");
        LeaveCriticalSection(&g_dl.cs);
        return 0;
    }
    EnterCriticalSection(&g_dl.cs);
    g_dl.state = 3;
    LeaveCriticalSection(&g_dl.cs);
    return 0;
}

int voxblu_dl_start(const char *url, const char *dest_path) {
    ensure_cs();
    if (!url || !dest_path || strncmp(url, "https://", 8) != 0) return -1;
    EnterCriticalSection(&g_dl.cs);
    if (g_dl.state == 1 || g_dl.state == 2 || g_dl.state == 5) { LeaveCriticalSection(&g_dl.cs); return -2; }
    InterlockedExchange(&g_dl.cancel, 0);
    g_dl.state = 1; g_dl.bytes_done = 0; g_dl.bytes_total = 0; g_dl.error[0] = '\0';
    snprintf(g_dl.url, sizeof(g_dl.url), "%s", url);
    snprintf(g_dl.dest, sizeof(g_dl.dest), "%s", dest_path);
    g_dl.thread = CreateThread(NULL, 0, dl_win_thread, NULL, 0, NULL);
    LeaveCriticalSection(&g_dl.cs);
    return g_dl.thread ? 0 : -1;
}

void voxblu_dl_status(VoxbluDlStatus *out) {
    ensure_cs();
    if (!out) return;
    EnterCriticalSection(&g_dl.cs);
    out->state = g_dl.state;
    out->bytes_done = g_dl.bytes_done;
    out->bytes_total = g_dl.bytes_total;
    snprintf(out->error, sizeof(out->error), "%s", g_dl.error);
    snprintf(out->dest, sizeof(out->dest), "%s", g_dl.dest);
    LeaveCriticalSection(&g_dl.cs);
}

void voxblu_dl_cancel(void) {
    ensure_cs();
    InterlockedExchange(&g_dl.cancel, 1);
}

void voxblu_dl_reset(void) {
    ensure_cs();
    EnterCriticalSection(&g_dl.cs);
    if (g_dl.state == 3 || g_dl.state == 4 || g_dl.state == 5) g_dl.state = 0;
    LeaveCriticalSection(&g_dl.cs);
}
