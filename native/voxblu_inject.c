#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int str_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

int voxblu_env_session_kind(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    const char *st = getenv("XDG_SESSION_TYPE");
    const char *wd = getenv("WAYLAND_DISPLAY");
    const char *desk = getenv("XDG_CURRENT_DESKTOP");
    const char *res = "unknown";

    if ((st && strcmp(st, "wayland") == 0) || (wd && wd[0])) {
        if (str_contains_ci(desk, "hyprland") || str_contains_ci(desk, "sway") ||
            str_contains_ci(desk, "wlroots") || str_contains_ci(desk, "river") ||
            str_contains_ci(desk, "niri") || getenv("HYPRLAND_INSTANCE_SIGNATURE")) {
            res = "wayland-wlroots";
        } else if (str_contains_ci(desk, "kde") || str_contains_ci(desk, "plasma")) {
            res = "wayland-kde";
        } else if (str_contains_ci(desk, "gnome") || str_contains_ci(desk, "ubuntu")) {
            res = "wayland-gnome";
        } else {
            res = "wayland-other";
        }
    } else if ((st && strcmp(st, "x11") == 0) || getenv("DISPLAY")) {
        res = "x11";
    }
    int n = snprintf(out, cap, "%s", res);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

int voxblu_env_has_tool(const char *name) {
    if (!name || !name[0] || strchr(name, '/')) return 0;
    const char *path = getenv("PATH");
    if (!path || !path[0]) return 0;
    char cand[1024];
    const char *p = path;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t dlen = colon ? (size_t)(colon - p) : strlen(p);
        if (dlen > 0 && dlen + 1 + strlen(name) + 1 < sizeof(cand)) {
            memcpy(cand, p, dlen);
            cand[dlen] = '/';
            strcpy(cand + dlen + 1, name);
            if (access(cand, X_OK) == 0) return 1;
        }
        if (!colon) break;
        p = colon + 1;
    }
    return 0;
}

static int run_argv_pipe_in(char *const argv[], const char *input) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(pfd[0], STDIN_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[0]);
    if (input && input[0]) {
        size_t left = strlen(input);
        const char *cur = input;
        while (left > 0) {
            ssize_t w = write(pfd[1], cur, left);
            if (w < 0) {
                if (errno == EINTR) continue;
                break;
            }
            cur += w;
            left -= (size_t)w;
        }
    }
    close(pfd[1]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

static int run_argv_pipe_out(char *const argv[], char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t pos = 0;
    while (pos + 1 < cap) {
        ssize_t r = read(pfd[0], out + pos, cap - 1 - pos);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        pos += (size_t)r;
    }
    out[pos] = '\0';
    close(pfd[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (!(WIFEXITED(status) && WEXITSTATUS(status) == 0)) return -1;
    return (int)pos;
}

static int run_argv_quiet(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

static int is_wayland(void) {
    char kind[64];
    if (voxblu_env_session_kind(kind, sizeof(kind)) != 0) return 0;
    return strncmp(kind, "wayland", 7) == 0;
}

/* Transient in-memory check: detects terminal emulators on Hyprland so Smart Paste sends Ctrl+Shift+V.
 * Never logs, prints, or stores any window metadata. */
static int active_window_is_terminal(void) {
    if (!getenv("HYPRLAND_INSTANCE_SIGNATURE") || !voxblu_env_has_tool("hyprctl")) return 0;
    char buf[4096];
    char *argv[] = { "hyprctl", "activewindow", "-j", NULL };
    if (run_argv_pipe_out(argv, buf, sizeof(buf)) <= 0) return 0;
    const char *cls = strstr(buf, "\"class\"");
    if (!cls) return 0;
    const char *colon = strchr(cls, ':');
    if (!colon) return 0;
    const char *q1 = strchr(colon, '"');
    if (!q1) return 0;
    q1++;
    const char *q2 = strchr(q1, '"');
    if (!q2 || q2 <= q1) return 0;
    char name[128];
    size_t len = (size_t)(q2 - q1);
    if (len >= sizeof(name)) len = sizeof(name) - 1;
    memcpy(name, q1, len);
    name[len] = '\0';

    static const char *const k_terms[] = {
        "alacritty", "kitty", "foot", "ghostty", "wezterm", "konsole",
        "gnome-terminal", "xterm", "urxvt", "terminator", "tilix", "rio",
        "warp", "tabby", "hyper", "st-256color", "tmux", "yakuake", "contour",
        "org.codeberg.dnkl.foot", "com.mitchellh.ghostty", NULL
    };
    for (int i = 0; k_terms[i]; i++) {
        if (str_contains_ci(name, k_terms[i])) return 1;
    }
    return 0;
}

int voxblu_clipboard_set(const char *text) {
    if (!text) text = "";
    if (is_wayland() && voxblu_env_has_tool("wl-copy")) {
        char *argv[] = { "wl-copy", "--type", "text/plain;charset=utf-8", NULL };
        return run_argv_pipe_in(argv, text);
    }
    if (voxblu_env_has_tool("xclip")) {
        char *argv[] = { "xclip", "-selection", "clipboard", "-in", NULL };
        return run_argv_pipe_in(argv, text);
    }
    if (voxblu_env_has_tool("xsel")) {
        char *argv[] = { "xsel", "--clipboard", "--input", NULL };
        return run_argv_pipe_in(argv, text);
    }
    return -1;
}

int voxblu_clipboard_get(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (is_wayland() && voxblu_env_has_tool("wl-paste")) {
        char *argv[] = { "wl-paste", "--no-newline", "--type", "text", NULL };
        return run_argv_pipe_out(argv, out, cap);
    }
    if (voxblu_env_has_tool("xclip")) {
        char *argv[] = { "xclip", "-selection", "clipboard", "-out", NULL };
        return run_argv_pipe_out(argv, out, cap);
    }
    if (voxblu_env_has_tool("xsel")) {
        char *argv[] = { "xsel", "--clipboard", "--output", NULL };
        return run_argv_pipe_out(argv, out, cap);
    }
    return -1;
}

static int send_paste_chord(int32_t chord_kind) {
    /* chord_kind: 0=Ctrl+V, 1=Shift+Insert, 4=Ctrl+Shift+V */
    if (is_wayland()) {
        if (voxblu_env_has_tool("wtype")) {
            /* Explicitly release common modifiers before sending the paste chord so Push-to-Talk
             * chords like Ctrl+Alt+Space never leak Alt into Ctrl+V (turning it into Ctrl+Alt+V). */
            if (chord_kind == 1) {
                char *argv[] = {
                    "wtype", "-m", "alt", "-m", "logo", "-m", "ctrl",
                    "-M", "shift", "-k", "Insert", "-m", "shift", NULL
                };
                return run_argv_quiet(argv);
            } else if (chord_kind == 4) {
                char *argv[] = {
                    "wtype", "-m", "alt", "-m", "logo",
                    "-M", "ctrl", "-M", "shift", "-k", "v", "-m", "shift", "-m", "ctrl", NULL
                };
                return run_argv_quiet(argv);
            } else {
                char *argv[] = {
                    "wtype", "-m", "alt", "-m", "logo", "-m", "shift",
                    "-M", "ctrl", "-k", "v", "-m", "ctrl", NULL
                };
                return run_argv_quiet(argv);
            }
        }
        if (voxblu_env_has_tool("ydotool")) {
            /* evdev keycodes: LCtrl=29, LShift=42, LAlt=56, V=47, Insert=110 */
            if (chord_kind == 1) {
                char *argv[] = { "ydotool", "key", "56:0", "29:0", "42:1", "110:1", "110:0", "42:0", NULL };
                return run_argv_quiet(argv);
            } else if (chord_kind == 4) {
                char *argv[] = { "ydotool", "key", "56:0", "29:1", "42:1", "47:1", "47:0", "42:0", "29:0", NULL };
                return run_argv_quiet(argv);
            } else {
                char *argv[] = { "ydotool", "key", "56:0", "42:0", "29:1", "47:1", "47:0", "29:0", NULL };
                return run_argv_quiet(argv);
            }
        }
        return -1;
    }
    if (voxblu_env_has_tool("xdotool")) {
        if (chord_kind == 1) {
            char *argv[] = { "xdotool", "key", "--clearmodifiers", "Shift+Insert", NULL };
            return run_argv_quiet(argv);
        } else if (chord_kind == 4) {
            char *argv[] = { "xdotool", "key", "--clearmodifiers", "ctrl+shift+v", NULL };
            return run_argv_quiet(argv);
        } else {
            char *argv[] = { "xdotool", "key", "--clearmodifiers", "ctrl+v", NULL };
            return run_argv_quiet(argv);
        }
    }
    return -1;
}

typedef struct RestoreJob {
    char *saved;
    uint64_t gen;
    uint32_t delay_ms;
} RestoreJob;

static _Atomic uint64_t g_clip_gen = 0;

static void *clipboard_restore_thread(void *arg) {
    RestoreJob *job = (RestoreJob *)arg;
    voxblu_sleep_ms(job->delay_ms);
    if (atomic_load(&g_clip_gen) == job->gen && job->saved) {
        voxblu_clipboard_set(job->saved);
    }
    free(job->saved);
    free(job);
    return NULL;
}

static int send_enter_key(void) {
    if (is_wayland()) {
        if (voxblu_env_has_tool("wtype")) {
            char *argv[] = { "wtype", "-k", "Return", NULL };
            return run_argv_quiet(argv);
        }
        if (voxblu_env_has_tool("ydotool")) {
            char *argv[] = { "ydotool", "key", "28:1", "28:0", NULL };
            return run_argv_quiet(argv);
        }
        return -1;
    }
    if (voxblu_env_has_tool("xdotool")) {
        char *argv[] = { "xdotool", "key", "--clearmodifiers", "Return", NULL };
        return run_argv_quiet(argv);
    }
    return -1;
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

    if (mode == 2) {
        /* Direct type mode without modifying clipboard */
        if (paste_delay_ms > 0) voxblu_sleep_ms((uint32_t)paste_delay_ms);
        if (is_wayland() && voxblu_env_has_tool("wtype")) {
            char *argv[] = {
                "wtype", "-m", "alt", "-m", "logo", "-m", "ctrl", "-m", "shift",
                "--", (char *)text, NULL
            };
            if (run_argv_quiet(argv) == 0) {
                if (auto_enter) { voxblu_sleep_ms(30); send_enter_key(); }
                if (status_out && status_cap) snprintf(status_out, status_cap, auto_enter ? "Typed + Enter" : "Typed");
                return 0;
            }
        } else if (is_wayland() && voxblu_env_has_tool("ydotool")) {
            char *argv[] = { "ydotool", "type", "--", (char *)text, NULL };
            if (run_argv_quiet(argv) == 0) {
                if (auto_enter) { voxblu_sleep_ms(30); send_enter_key(); }
                if (status_out && status_cap) snprintf(status_out, status_cap, auto_enter ? "Typed + Enter" : "Typed");
                return 0;
            }
        } else if (!is_wayland() && voxblu_env_has_tool("xdotool")) {
            char *argv[] = { "xdotool", "type", "--clearmodifiers", "--delay", "1", "--", (char *)text, NULL };
            if (run_argv_quiet(argv) == 0) {
                if (auto_enter) { voxblu_sleep_ms(30); send_enter_key(); }
                if (status_out && status_cap) snprintf(status_out, status_cap, auto_enter ? "Typed + Enter" : "Typed");
                return 0;
            }
        }
        /* Fall back to clipboard */
        if (voxblu_clipboard_set(text) == 0) {
            if (status_out && status_cap) {
                snprintf(status_out, status_cap,
                         is_wayland() ? "Copied (install wtype to auto-type)" : "Copied (install xdotool to auto-type)");
            }
            return 0;
        }
        if (status_out && status_cap) snprintf(status_out, status_cap, "No clipboard or typing tool found");
        return -1;
    }

    char *saved = NULL;
    int had_saved = 0;
    if (mode != 3 && restore_clipboard) {
        saved = (char *)malloc(65536);
        if (saved) {
            int n = voxblu_clipboard_get(saved, 65536);
            if (n >= 0) had_saved = 1;
        }
    }

    uint64_t my_gen = atomic_fetch_add(&g_clip_gen, 1) + 1;
    if (voxblu_clipboard_set(text) != 0) {
        free(saved);
        if (status_out && status_cap) {
            snprintf(status_out, status_cap,
                     is_wayland() ? "Install wl-clipboard to copy/paste" : "Install xclip to copy/paste");
        }
        return -1;
    }

    if (mode == 3) {
        free(saved);
        if (status_out && status_cap) snprintf(status_out, status_cap, "Copied");
        return 0;
    }

    int32_t chord_kind = mode;
    const char *label = "Pasted (Ctrl+V)";
    if (mode == 0 && active_window_is_terminal()) {
        chord_kind = 4;
        label = "Pasted (Ctrl+Shift+V)";
    } else if (mode == 1) {
        label = "Pasted (Shift+Ins)";
    } else if (mode == 4) {
        label = "Pasted (Ctrl+Shift+V)";
    }

    voxblu_sleep_ms((uint32_t)paste_delay_ms);
    if (send_paste_chord(chord_kind) == 0) {
        if (auto_enter) {
            voxblu_sleep_ms(35);
            send_enter_key();
        }
        if (restore_clipboard && had_saved && saved) {
            /* Configurable restore delay so Electron/Chromium/chat apps always finish reading the clipboard. */
            RestoreJob *job = (RestoreJob *)malloc(sizeof(RestoreJob));
            if (job) {
                job->saved = saved;
                job->gen = my_gen;
                job->delay_ms = (uint32_t)restore_delay_ms;
                pthread_t th;
                if (pthread_create(&th, NULL, clipboard_restore_thread, job) == 0) {
                    pthread_detach(th);
                    saved = NULL;
                } else {
                    free(job);
                }
            }
        }
        free(saved);
        if (status_out && status_cap) {
            snprintf(status_out, status_cap, auto_enter ? "%s + Enter" : "%s", label);
        }
        return 0;
    }

    free(saved);
    if (status_out && status_cap) {
        snprintf(status_out, status_cap,
                 is_wayland() ? "Copied · Press Ctrl+V (install wtype)" : "Copied · Press Ctrl+V (install xdotool)");
    }
    return 0;
}

/* Incremental real-time typing helper for Live Words / Live Stream dictation.
 * Applies `backspaces` deletions and types `text_to_type` atomically without touching the clipboard. */
int voxblu_live_diff_type(int32_t backspaces, const char *text_to_type) {
    if (backspaces < 0) backspaces = 0;
    if (backspaces > 256) backspaces = 256;
    int has_txt = (text_to_type && text_to_type[0] != '\0');
    if (backspaces == 0 && !has_txt) return 0;
    if (backspaces == 0 && has_txt && strcmp(text_to_type, "\n") == 0) {
        return send_enter_key();
    }

    if (is_wayland()) {
        if (voxblu_env_has_tool("wtype")) {
            /* Max: 1 (wtype) + 8 (-m mods) + 2*256 (-k BackSpace) + 2 (-- text) + 1 (NULL) */
            char *argv[528];
            int ac = 0;
            argv[ac++] = "wtype";
            argv[ac++] = "-m"; argv[ac++] = "alt";
            argv[ac++] = "-m"; argv[ac++] = "logo";
            argv[ac++] = "-m"; argv[ac++] = "ctrl";
            argv[ac++] = "-m"; argv[ac++] = "shift";
            for (int32_t i = 0; i < backspaces; i++) {
                argv[ac++] = "-k";
                argv[ac++] = "BackSpace";
            }
            if (has_txt) {
                argv[ac++] = "--";
                argv[ac++] = (char *)text_to_type;
            }
            argv[ac] = NULL;
            return run_argv_quiet(argv);
        }
        if (voxblu_env_has_tool("ydotool")) {
            int rc = 0;
            if (backspaces > 0) {
                char *argv[520];
                int ac = 0;
                argv[ac++] = "ydotool";
                argv[ac++] = "key";
                for (int32_t i = 0; i < backspaces; i++) {
                    argv[ac++] = "14:1";
                    argv[ac++] = "14:0";
                }
                argv[ac] = NULL;
                rc = run_argv_quiet(argv);
            }
            if (has_txt) {
                char *targv[] = { "ydotool", "type", "--key-delay", "0", "--", (char *)text_to_type, NULL };
                if (run_argv_quiet(targv) != 0) rc = -1;
            }
            return rc;
        }
        return -1;
    }

    if (voxblu_env_has_tool("xdotool")) {
        int rc = 0;
        if (backspaces > 0) {
            char rep[16];
            snprintf(rep, sizeof(rep), "%d", (int)backspaces);
            char *bargv[] = { "xdotool", "key", "--clearmodifiers", "--repeat", rep, "--delay", "0", "BackSpace", NULL };
            rc = run_argv_quiet(bargv);
        }
        if (has_txt) {
            char *targv[] = { "xdotool", "type", "--clearmodifiers", "--delay", "0", "--", (char *)text_to_type, NULL };
            if (run_argv_quiet(targv) != 0) rc = -1;
        }
        return rc;
    }
    return -1;
}

static int json_extract_str_field(const char *obj, const char *obj_end, const char *field, char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    size_t flen = strlen(field);
    const char *p = obj;
    while (p < obj_end) {
        const char *hit = strstr(p, field);
        if (!hit || hit >= obj_end) return 0;
        if (hit > obj && hit[-1] == '"' && hit[flen] == '"') {
            const char *q = hit + flen + 1;
            while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) q++;
            if (q >= obj_end || *q != ':') { p = hit + flen; continue; }
            q++;
            while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) q++;
            if (q >= obj_end || *q != '"') return 0;
            q++;
            size_t wi = 0;
            while (q < obj_end && *q != '"') {
                if (*q == '\\' && q + 1 < obj_end) q++;
                if (wi + 1 < cap) out[wi++] = *q;
                q++;
            }
            out[wi] = '\0';
            return 1;
        }
        p = hit + flen;
    }
    return 0;
}

static int json_extract_int_field(const char *obj, const char *obj_end, const char *field, int *out) {
    size_t flen = strlen(field);
    const char *p = obj;
    while (p < obj_end) {
        const char *hit = strstr(p, field);
        if (!hit || hit >= obj_end) return 0;
        if (hit > obj && hit[-1] == '"' && hit[flen] == '"') {
            const char *q = hit + flen + 1;
            while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) q++;
            if (q >= obj_end || *q != ':') { p = hit + flen; continue; }
            q++;
            while (q < obj_end && (*q == ' ' || *q == '\t')) q++;
            *out = atoi(q);
            return 1;
        }
        p = hit + flen;
    }
    return 0;
}

static int json_extract_bool_field(const char *obj, const char *obj_end, const char *field) {
    size_t flen = strlen(field);
    const char *p = obj;
    while (p < obj_end) {
        const char *hit = strstr(p, field);
        if (!hit || hit >= obj_end) return 0;
        if (hit > obj && hit[-1] == '"' && hit[flen] == '"') {
            const char *q = hit + flen + 1;
            while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) q++;
            if (q >= obj_end || *q != ':') { p = hit + flen; continue; }
            q++;
            while (q < obj_end && (*q == ' ' || *q == '\t')) q++;
            return (strncmp(q, "true", 4) == 0) ? 1 : 0;
        }
        p = hit + flen;
    }
    return 0;
}

static void format_hypr_combo(int modmask, const char *key, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    size_t pos = 0;
    if (modmask & 64) pos += (size_t)snprintf(out + pos, cap - pos, "%sSuper", pos ? "+" : "");
    if (modmask & 4)  pos += (size_t)snprintf(out + pos, cap - pos, "%sCtrl", pos ? "+" : "");
    if (modmask & 8)  pos += (size_t)snprintf(out + pos, cap - pos, "%sAlt", pos ? "+" : "");
    if (modmask & 1)  pos += (size_t)snprintf(out + pos, cap - pos, "%sShift", pos ? "+" : "");
    char kbuf[64];
    if (key && strcasecmp(key, "SPACE") == 0) snprintf(kbuf, sizeof(kbuf), "Space");
    else if (key && (strcasecmp(key, "RETURN") == 0 || strcasecmp(key, "ENTER") == 0)) snprintf(kbuf, sizeof(kbuf), "Enter");
    else if (key && strcasecmp(key, "ESCAPE") == 0) snprintf(kbuf, sizeof(kbuf), "Escape");
    else snprintf(kbuf, sizeof(kbuf), "%s", key ? key : "");
    if (pos + 2 < cap) snprintf(out + pos, cap - pos, "%s%s", pos ? "+" : "", kbuf);
}

/* Read-only inspection of active Hyprland binds so VoxBlu can show the real active system shortcut
 * and warn about conflicting binds (e.g. another tool grabbing F9 / Alt+Space).
 * Emits lines: "<combo>\t<release 0|1>\t<is_voxblu 0|1>\t<description>" */
int voxblu_hypr_bind_summary(char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (!getenv("HYPRLAND_INSTANCE_SIGNATURE") || !voxblu_env_has_tool("hyprctl")) return 0;
    size_t jcap = 131072;
    char *jbuf = (char *)malloc(jcap);
    if (!jbuf) return -1;
    char *argv[] = { "hyprctl", "binds", "-j", NULL };
    int jlen = run_argv_pipe_out(argv, jbuf, jcap);
    if (jlen <= 0) {
        free(jbuf);
        return 0;
    }

    size_t pos = 0;
    const char *p = jbuf;
    const char *end = jbuf + jlen;
    while (p < end) {
        const char *o = strchr(p, '{');
        if (!o || o >= end) break;
        int depth = 0, in_s = 0, esc = 0;
        const char *q = o;
        while (q < end) {
            char c = *q++;
            if (esc) { esc = 0; continue; }
            if (in_s) {
                if (c == '\\') esc = 1;
                else if (c == '"') in_s = 0;
                continue;
            }
            if (c == '"') in_s = 1;
            else if (c == '{') depth++;
            else if (c == '}') {
                depth--;
                if (depth == 0) break;
            }
        }
        if (depth != 0) break;

        char key[64], desc[160], arg[160];
        int modmask = 0;
        json_extract_int_field(o, q, "modmask", &modmask);
        json_extract_str_field(o, q, "key", key, sizeof(key));
        json_extract_str_field(o, q, "description", desc, sizeof(desc));
        json_extract_str_field(o, q, "arg", arg, sizeof(arg));
        int rel = json_extract_bool_field(o, q, "release");
        int is_vb = str_contains_ci(desc, "voxblu") || str_contains_ci(arg, "voxblu");

        if (key[0] != '\0') {
            char combo[128];
            format_hypr_combo(modmask, key, combo, sizeof(combo));
            for (size_t i = 0; desc[i]; i++) {
                if (desc[i] == '\t' || desc[i] == '\n' || desc[i] == '\r') desc[i] = ' ';
            }
            if (pos + 320 < cap) {
                int w = snprintf(out + pos, cap - pos, "%s\t%d\t%d\t%s\n", combo, rel ? 1 : 0, is_vb ? 1 : 0, desc);
                if (w > 0 && (size_t)w < cap - pos) pos += (size_t)w;
            }
        }
        p = q;
    }
    free(jbuf);
    return (int)pos;
}
