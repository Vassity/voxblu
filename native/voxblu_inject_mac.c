#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <ApplicationServices/ApplicationServices.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int voxblu_env_session_kind(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    int n = snprintf(out, cap, "macos");
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_env_has_tool(const char *name) {
    if (!name || !name[0]) return 0;
    if (strcmp(name, "pbcopy") == 0 || strcmp(name, "pbpaste") == 0) return 1;
    if (strcmp(name, "cgevent") == 0) return AXIsProcessTrusted() ? 1 : 0;
    return 0;
}

static int run_pipe_in(char *const argv[], const char *input) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        dup2(pfd[0], STDIN_FILENO);
        close(pfd[0]); close(pfd[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[0]);
    if (input && input[0]) {
        size_t left = strlen(input);
        const char *cur = input;
        while (left > 0) {
            ssize_t w = write(pfd[1], cur, left);
            if (w < 0) { if (errno == EINTR) continue; break; }
            cur += w; left -= (size_t)w;
        }
    }
    close(pfd[1]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

static int run_pipe_out(char *const argv[], char *out, size_t cap) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]); close(pfd[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t pos = 0;
    while (pos + 1 < cap) {
        ssize_t r = read(pfd[0], out + pos, cap - 1 - pos);
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) break;
        pos += (size_t)r;
    }
    out[pos] = '\0';
    close(pfd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? (int)pos : -1;
}

int voxblu_clipboard_set(const char *text) {
    char *argv[] = { "/usr/bin/pbcopy", NULL };
    return run_pipe_in(argv, text ? text : "");
}

int voxblu_clipboard_get(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    char *argv[] = { "/usr/bin/pbpaste", NULL };
    return run_pipe_out(argv, out, cap);
}

static int send_cmd_v(int32_t mode) {
    if (!AXIsProcessTrusted()) return -1;
    CGEventSourceRef src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (!src) return -1;
    CGEventRef down = CGEventCreateKeyboardEvent(src, (CGKeyCode)9, true);  /* kVK_ANSI_V = 9 */
    CGEventRef up = CGEventCreateKeyboardEvent(src, (CGKeyCode)9, false);
    if (!down || !up) {
        if (down) CFRelease(down);
        if (up) CFRelease(up);
        CFRelease(src);
        return -1;
    }
    CGEventFlags flags = kCGEventFlagMaskCommand;
    if (mode == 4) flags |= kCGEventFlagMaskShift;
    CGEventSetFlags(down, flags);
    CGEventSetFlags(up, flags);
    CGEventPost(kCGAnnotatedSessionEventTap, down);
    CGEventPost(kCGAnnotatedSessionEventTap, up);
    CFRelease(down);
    CFRelease(up);
    CFRelease(src);
    return 0;
}

static int send_enter_mac(void) {
    if (!AXIsProcessTrusted()) return -1;
    CGEventSourceRef src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (!src) return -1;
    CGEventRef down = CGEventCreateKeyboardEvent(src, (CGKeyCode)36, true); /* kVK_Return = 36 */
    CGEventRef up = CGEventCreateKeyboardEvent(src, (CGKeyCode)36, false);
    if (down && up) {
        CGEventPost(kCGAnnotatedSessionEventTap, down);
        CGEventPost(kCGAnnotatedSessionEventTap, up);
    }
    if (down) CFRelease(down);
    if (up) CFRelease(up);
    CFRelease(src);
    return 0;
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
    if (paste_delay_ms < 0) paste_delay_ms = 0;
    if (paste_delay_ms > 1000) paste_delay_ms = 1000;
    if (restore_delay_ms <= 0) restore_delay_ms = 850;
    if (restore_delay_ms < 150) restore_delay_ms = 150;
    if (restore_delay_ms > 5000) restore_delay_ms = 5000;

    char *saved = NULL;
    int had_saved = 0;
    if (mode != 3 && restore_clipboard) {
        saved = (char *)malloc(65536);
        if (saved && voxblu_clipboard_get(saved, 65536) >= 0) had_saved = 1;
    }

    if (voxblu_clipboard_set(text) != 0) {
        free(saved);
        if (status_out && status_cap) snprintf(status_out, status_cap, "Clipboard copy failed");
        return -1;
    }

    if (mode == 3) {
        free(saved);
        if (status_out && status_cap) snprintf(status_out, status_cap, "Copied");
        return 0;
    }

    voxblu_sleep_ms((uint32_t)paste_delay_ms);
    if (send_cmd_v(mode) == 0) {
        if (auto_enter) { voxblu_sleep_ms(35); send_enter_mac(); }
        if (restore_clipboard && had_saved && saved) {
            voxblu_sleep_ms((uint32_t)restore_delay_ms);
            voxblu_clipboard_set(saved);
        }
        free(saved);
        const char *lbl = (mode == 4) ? "Pasted (Cmd+Shift+V)" : "Pasted (Cmd+V)";
        if (status_out && status_cap) snprintf(status_out, status_cap, auto_enter ? "%s + Enter" : "%s", lbl);
        return 0;
    }

    free(saved);
    if (status_out && status_cap) {
        snprintf(status_out, status_cap, "Copied (grant Accessibility permission to auto-paste)");
    }
    return 0;
}

int voxblu_live_diff_type(int32_t backspaces, const char *text_to_type) {
    if (!AXIsProcessTrusted()) return -1;
    if (backspaces < 0) backspaces = 0;
    if (backspaces > 256) backspaces = 256;
    int has_txt = (text_to_type && text_to_type[0] != '\0');
    if (backspaces == 0 && !has_txt) return 0;
    if (backspaces == 0 && has_txt && strcmp(text_to_type, "\n") == 0) {
        return send_enter_mac();
    }

    CGEventSourceRef src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (!src) return -1;
    for (int32_t i = 0; i < backspaces; i++) {
        CGEventRef down = CGEventCreateKeyboardEvent(src, (CGKeyCode)51, true);  /* kVK_Delete = 51 */
        CGEventRef up = CGEventCreateKeyboardEvent(src, (CGKeyCode)51, false);
        if (down && up) {
            CGEventPost(kCGAnnotatedSessionEventTap, down);
            CGEventPost(kCGAnnotatedSessionEventTap, up);
        }
        if (down) CFRelease(down);
        if (up) CFRelease(up);
    }
    if (has_txt) {
        CFStringRef cf = CFStringCreateWithCString(NULL, text_to_type, kCFStringEncodingUTF8);
        if (cf) {
            CFIndex total = CFStringGetLength(cf);
            const CFIndex chunk = 16;
            UniChar buf[16];
            for (CFIndex off = 0; off < total; off += chunk) {
                CFIndex n = (total - off < chunk) ? (total - off) : chunk;
                CFStringGetCharacters(cf, CFRangeMake(off, n), buf);
                CGEventRef down = CGEventCreateKeyboardEvent(src, (CGKeyCode)0, true);
                CGEventRef up = CGEventCreateKeyboardEvent(src, (CGKeyCode)0, false);
                if (down && up) {
                    CGEventKeyboardSetUnicodeString(down, (UniCharCount)n, buf);
                    CGEventKeyboardSetUnicodeString(up, (UniCharCount)n, buf);
                    CGEventPost(kCGAnnotatedSessionEventTap, down);
                    CGEventPost(kCGAnnotatedSessionEventTap, up);
                }
                if (down) CFRelease(down);
                if (up) CFRelease(up);
            }
            CFRelease(cf);
        }
    }
    CFRelease(src);
    return 0;
}

int voxblu_hypr_bind_summary(char *out, size_t cap) {
    if (out && cap > 0) out[0] = '\0';
    return 0;
}
