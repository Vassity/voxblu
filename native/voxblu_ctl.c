/* Ultra-low-latency (~0.3 ms) zero-dependency Unix socket IPC trigger for VoxBlu.
 * Avoids loading libwgpu_native.so / Vulkan / ALSA / Blood runtime on every hotkey press. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int build_sock_path(char *out, size_t cap) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && rt[0] != '\0') {
        int n = snprintf(out, cap, "%s/voxblu/control.sock", rt);
        return (n > 0 && (size_t)n < cap) ? 0 : -1;
    }
    int n = snprintf(out, cap, "/tmp/voxblu-%lu/control.sock", (unsigned long)getuid());
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

static void exec_voxblu_fallback(int argc, char **argv) {
    (void)argc;
    char bin[1024];
    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        int n = snprintf(bin, sizeof(bin), "%s/.local/bin/voxblu", home);
        if (n > 0 && (size_t)n < sizeof(bin) && access(bin, X_OK) == 0) {
            argv[0] = bin;
            execv(bin, argv);
        }
    }
    argv[0] = "voxblu";
    execvp("voxblu", argv);
    fprintf(stderr, "VoxBlu is not running.\n");
    _exit(1);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        exec_voxblu_fallback(argc, argv);
    }
    const char *cmd = argv[1];
    int is_ipc = (strcmp(cmd, "start") == 0 ||
                  strcmp(cmd, "stop") == 0 ||
                  strcmp(cmd, "toggle") == 0 ||
                  strcmp(cmd, "pause") == 0 ||
                  strcmp(cmd, "cancel") == 0 ||
                  strcmp(cmd, "paste-last") == 0 ||
                  strcmp(cmd, "hud-toggle") == 0 ||
                  strcmp(cmd, "hud-always-on") == 0 ||
                  strcmp(cmd, "hud-auto") == 0 ||
                  strcmp(cmd, "hud-hide") == 0 ||
                  strcmp(cmd, "mode-toggle") == 0 ||
                  strcmp(cmd, "mode-ptt") == 0 ||
                  strcmp(cmd, "mode-hands-free") == 0 ||
                  strcmp(cmd, "mode-always-on") == 0 ||
                  strcmp(cmd, "live-on-stop") == 0 ||
                  strcmp(cmd, "live-words") == 0 ||
                  strcmp(cmd, "live-stream") == 0 ||
                  strcmp(cmd, "live-caption") == 0 ||
                  strcmp(cmd, "profile-precision") == 0 ||
                  strcmp(cmd, "profile-live-flow") == 0 ||
                  strcmp(cmd, "profile-hands-free") == 0 ||
                  strcmp(cmd, "profile-studio") == 0 ||
                  strcmp(cmd, "status") == 0 ||
                  strcmp(cmd, "show") == 0 ||
                  strcmp(cmd, "quit") == 0);
    if (!is_ipc) {
        exec_voxblu_fallback(argc, argv);
    }
    int want_launch = (argc >= 3 && strcmp(argv[2], "--launch") == 0);

    char path[640];
    if (build_sock_path(path, sizeof(path)) != 0 || strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) {
        if (want_launch || strcmp(cmd, "show") == 0) exec_voxblu_fallback(argc, argv);
        fprintf(stderr, "VoxBlu socket path unavailable.\n");
        return 1;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return 1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strcpy(addr.sun_path, path);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        if (want_launch || strcmp(cmd, "show") == 0) exec_voxblu_fallback(argc, argv);
        fprintf(stderr, "VoxBlu is not running.\n");
        return 1;
    }

    size_t len = strlen(cmd);
    if (write(fd, cmd, len) != (ssize_t)len || write(fd, "\n", 1) != 1) {
        close(fd);
        return 1;
    }

    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    if (poll(&pfd, 1, 2500) <= 0) {
        close(fd);
        return 1;
    }
    char buf[512];
    ssize_t pos = 0;
    while ((size_t)pos + 1 < sizeof(buf)) {
        ssize_t r = read(fd, buf + pos, sizeof(buf) - 1 - (size_t)pos);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        pos += r;
    }
    close(fd);
    if (pos > 0 && strcmp(cmd, "show") != 0) {
        ssize_t ignored = write(STDOUT_FILENO, buf, (size_t)pos);
        (void)ignored;
    }
    return 0;
}
