#define _POSIX_C_SOURCE 200809L
#include "voxblu_host.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int sock_path(char *out, size_t cap) {
    char dir[512];
    if (voxblu_xdg_runtime_dir(dir, sizeof(dir)) != 0) return -1;
    if (voxblu_mkdir_p(dir) != 0) return -1;
    int n = snprintf(out, cap, "%s/control.sock", dir);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

static int try_connect(const char *path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    strcpy(addr.sun_path, path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int voxblu_ipc_listen(void) {
    char path[640];
    if (sock_path(path, sizeof(path)) != 0) return -1;

    /* If another live instance responds, refuse to clobber it. */
    int probe = try_connect(path);
    if (probe >= 0) {
        close(probe);
        return -2;
    }
    unlink(path);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    strcpy(addr.sun_path, path);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    chmod(path, 0600);
    if (listen(fd, 8) != 0) {
        close(fd);
        unlink(path);
        return -1;
    }
    return fd;
}

int voxblu_ipc_wait_cmd(int server_fd, int32_t timeout_ms) {
    if (server_fd < 0) {
        if (timeout_ms > 0) voxblu_sleep_ms((uint32_t)timeout_ms);
        return 0;
    }
    struct pollfd pfd = { .fd = server_fd, .events = POLLIN };
    int rc = poll(&pfd, 1, timeout_ms >= 0 ? timeout_ms : 0);
    return (rc > 0 && (pfd.revents & POLLIN)) ? 1 : 0;
}

int voxblu_ipc_poll_cmd(int server_fd, char *cmd_out, size_t cap, int *client_fd_out) {
    if (server_fd < 0 || !cmd_out || cap == 0 || !client_fd_out) return 0;
    *client_fd_out = -1;
    cmd_out[0] = '\0';

    int cfd = accept(server_fd, NULL, NULL);
    if (cfd < 0) return 0;

    struct pollfd pfd = { .fd = cfd, .events = POLLIN };
    if (poll(&pfd, 1, 200) <= 0) {
        close(cfd);
        return 0;
    }
    ssize_t n = read(cfd, cmd_out, cap - 1);
    if (n <= 0) {
        close(cfd);
        return 0;
    }
    cmd_out[n] = '\0';
    while (n > 0 && (cmd_out[n - 1] == '\n' || cmd_out[n - 1] == '\r')) {
        cmd_out[--n] = '\0';
    }
    *client_fd_out = cfd;
    return 1;
}

int voxblu_ipc_reply_and_close(int client_fd, const char *reply) {
    if (client_fd < 0) return -1;
    if (reply) {
        size_t len = strlen(reply);
        if (len > 0) {
            ssize_t ignored = write(client_fd, reply, len);
            (void)ignored;
        }
        if (len == 0 || reply[len - 1] != '\n') {
            ssize_t ignored = write(client_fd, "\n", 1);
            (void)ignored;
        }
    }
    close(client_fd);
    return 0;
}

int voxblu_ipc_send_cmd(const char *cmd, char *reply_out, size_t cap, int32_t timeout_ms) {
    if (!cmd || !reply_out || cap == 0) return -1;
    reply_out[0] = '\0';
    char path[640];
    if (sock_path(path, sizeof(path)) != 0) return -1;

    int fd = try_connect(path);
    if (fd < 0) return -1;

    size_t len = strlen(cmd);
    if (write(fd, cmd, len) != (ssize_t)len || write(fd, "\n", 1) != 1) {
        close(fd);
        return -1;
    }

    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    if (poll(&pfd, 1, timeout_ms > 0 ? timeout_ms : 2000) <= 0) {
        close(fd);
        return -1;
    }
    size_t pos = 0;
    while (pos + 1 < cap) {
        ssize_t r = read(fd, reply_out + pos, cap - 1 - pos);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        pos += (size_t)r;
    }
    reply_out[pos] = '\0';
    while (pos > 0 && (reply_out[pos - 1] == '\n' || reply_out[pos - 1] == '\r')) {
        reply_out[--pos] = '\0';
    }
    close(fd);
    return 0;
}

void voxblu_ipc_cleanup(int server_fd) {
    if (server_fd >= 0) close(server_fd);
    char path[640];
    if (sock_path(path, sizeof(path)) == 0) {
        unlink(path);
    }
}

int voxblu_state_write(const char *state) {
    char dir[512];
    char path[640];
    if (voxblu_xdg_runtime_dir(dir, sizeof(dir)) != 0) return -1;
    if (voxblu_mkdir_p(dir) != 0) return -1;
    int n = snprintf(path, sizeof(path), "%s/state", dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) return -1;
    char line[128];
    snprintf(line, sizeof(line), "%s\n", state ? state : "idle");
    return voxblu_write_text_atomic(path, line);
}
