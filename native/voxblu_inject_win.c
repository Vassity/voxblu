#define WIN32_LEAN_AND_MEAN
#include "voxblu_host.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int voxblu_env_session_kind(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    int n = snprintf(out, cap, "windows");
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_env_has_tool(const char *name) {
    (void)name;
    /* Win32 Clipboard & SendInput are built into the OS. */
    return 1;
}

static wchar_t *utf8_to_wide(const char *s, int *out_len) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    if (out_len) *out_len = n;
    return w;
}

int voxblu_clipboard_set(const char *text) {
    int wlen = 0;
    wchar_t *w = utf8_to_wide(text ? text : "", &wlen);
    if (!w) return -1;
    if (!OpenClipboard(NULL)) { free(w); return -1; }
    EmptyClipboard();
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (size_t)wlen * sizeof(wchar_t));
    if (!mem) { CloseClipboard(); free(w); return -1; }
    void *dst = GlobalLock(mem);
    if (dst) { memcpy(dst, w, (size_t)wlen * sizeof(wchar_t)); GlobalUnlock(mem); }
    SetClipboardData(CF_UNICODETEXT, mem);
    CloseClipboard();
    free(w);
    return 0;
}

int voxblu_clipboard_get(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (!OpenClipboard(NULL)) return -1;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (!h) { CloseClipboard(); return -1; }
    const wchar_t *w = (const wchar_t *)GlobalLock(h);
    if (!w) { CloseClipboard(); return -1; }
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
    GlobalUnlock(h);
    CloseClipboard();
    return n > 0 ? n - 1 : -1;
}

static int send_chord(WORD mod_vk, WORD key_vk) {
    INPUT in[4];
    memset(in, 0, sizeof(in));
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = mod_vk;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = key_vk;
    in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = key_vk; in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = mod_vk; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
    return SendInput(4, in, sizeof(INPUT)) == 4 ? 0 : -1;
}

static int send_unicode_text(const char *text) {
    int wlen = 0;
    wchar_t *w = utf8_to_wide(text, &wlen);
    if (!w) return -1;
    for (int i = 0; i < wlen - 1; i++) {
        INPUT in[2];
        memset(in, 0, sizeof(in));
        in[0].type = INPUT_KEYBOARD; in[0].ki.wScan = w[i]; in[0].ki.dwFlags = KEYEVENTF_UNICODE;
        in[1].type = INPUT_KEYBOARD; in[1].ki.wScan = w[i]; in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
    }
    free(w);
    return 0;
}

static void send_enter_win(void) {
    INPUT in[2];
    memset(in, 0, sizeof(in));
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_RETURN;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_RETURN; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

int voxblu_output_text(const char *text,
                       int32_t mode,
                       int32_t paste_delay_ms,
                       int32_t restore_clipboard,
                       int32_t restore_delay_ms,
                       int32_t auto_enter,
                       char *status_out,
                       size_t status_cap) {
    if (!text || !text[0]) {
        if (status_out && status_cap) snprintf(status_out, status_cap, "No speech detected");
        return 0;
    }
    if (restore_delay_ms <= 0) restore_delay_ms = 850;
    if (restore_delay_ms < 150) restore_delay_ms = 150;
    if (restore_delay_ms > 5000) restore_delay_ms = 5000;
    if (mode == 2) {
        if (send_unicode_text(text) == 0) {
            if (auto_enter) { Sleep(30); send_enter_win(); }
            if (status_out && status_cap) snprintf(status_out, status_cap, auto_enter ? "Typed + Enter" : "Typed");
            return 0;
        }
    }
    char *saved = NULL;
    int had_saved = 0;
    if (mode != 3 && restore_clipboard) {
        saved = (char *)malloc(65536);
        if (saved && voxblu_clipboard_get(saved, 65536) >= 0) had_saved = 1;
    }
    if (voxblu_clipboard_set(text) != 0) {
        free(saved);
        if (status_out && status_cap) snprintf(status_out, status_cap, "Clipboard error");
        return -1;
    }
    if (mode == 3) {
        free(saved);
        if (status_out && status_cap) snprintf(status_out, status_cap, "Copied");
        return 0;
    }
    Sleep((DWORD)(paste_delay_ms < 0 ? 0 : (paste_delay_ms > 1000 ? 1000 : paste_delay_ms)));
    int rc = 0;
    if (mode == 1) {
        rc = send_chord(VK_SHIFT, VK_INSERT);
    } else if (mode == 4) {
        INPUT in[6];
        memset(in, 0, sizeof(in));
        in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_CONTROL;
        in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_SHIFT;
        in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = 'V';
        in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = 'V'; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
        in[4].type = INPUT_KEYBOARD; in[4].ki.wVk = VK_SHIFT; in[4].ki.dwFlags = KEYEVENTF_KEYUP;
        in[5].type = INPUT_KEYBOARD; in[5].ki.wVk = VK_CONTROL; in[5].ki.dwFlags = KEYEVENTF_KEYUP;
        rc = SendInput(6, in, sizeof(INPUT)) == 6 ? 0 : -1;
    } else {
        rc = send_chord(VK_CONTROL, 'V');
    }
    if (rc == 0 && auto_enter) { Sleep(35); send_enter_win(); }
    if (restore_clipboard && had_saved && saved) {
        Sleep((DWORD)restore_delay_ms);
        voxblu_clipboard_set(saved);
    }
    free(saved);
    if (status_out && status_cap) {
        const char *lbl = (mode == 1) ? "Pasted (Shift+Ins)" : ((mode == 4) ? "Pasted (Ctrl+Shift+V)" : "Pasted (Ctrl+V)");
        if (rc == 0 && auto_enter) snprintf(status_out, status_cap, "%s + Enter", lbl);
        else snprintf(status_out, status_cap, rc == 0 ? lbl : "Copied");
    }
    return 0;
}

int voxblu_live_diff_type(int32_t backspaces, const char *text_to_type) {
    if (backspaces < 0) backspaces = 0;
    if (backspaces > 256) backspaces = 256;
    int has_txt = (text_to_type && text_to_type[0] != '\0');
    if (backspaces == 0 && !has_txt) return 0;
    if (backspaces == 0 && has_txt && strcmp(text_to_type, "\n") == 0) {
        send_enter_win();
        return 0;
    }
    for (int32_t i = 0; i < backspaces; i++) {
        INPUT in[2];
        memset(in, 0, sizeof(in));
        in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_BACK;
        in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_BACK; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
    }
    if (has_txt) {
        send_unicode_text(text_to_type);
    }
    return 0;
}

int voxblu_hypr_bind_summary(char *out, size_t cap) {
    if (out && cap > 0) out[0] = '\0';
    return 0;
}
