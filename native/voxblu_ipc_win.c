#define WIN32_LEAN_AND_MEAN
#include "voxblu_host.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>

#define VB_PIPE_NAME "\\\\.\\pipe\\voxblu-control"

int voxblu_ipc_listen(void) {
    /* Probe if another instance is already listening. */
    if (WaitNamedPipeA(VB_PIPE_NAME, 50)) return -2;
    HANDLE h = CreateNamedPipeA(
        VB_PIPE_NAME,
        PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT,
        1, 1024, 1024, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    return (int)(intptr_t)h;
}

int voxblu_ipc_wait_cmd(int server_fd, int32_t timeout_ms) {
    (void)server_fd;
    if (timeout_ms > 0) Sleep((DWORD)(timeout_ms < 8 ? timeout_ms : 8));
    return 0;
}

int voxblu_ipc_poll_cmd(int server_fd, char *cmd_out, size_t cap, int *client_fd_out) {
    if (server_fd < 0 || !cmd_out || cap == 0 || !client_fd_out) return 0;
    *client_fd_out = -1;
    cmd_out[0] = '\0';
    HANDLE h = (HANDLE)(intptr_t)server_fd;
    ConnectNamedPipe(h, NULL);
    DWORD avail = 0;
    if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL) || avail == 0) return 0;
    DWORD got = 0;
    if (!ReadFile(h, cmd_out, (DWORD)(cap - 1), &got, NULL) || got == 0) return 0;
    cmd_out[got] = '\0';
    while (got > 0 && (cmd_out[got - 1] == '\n' || cmd_out[got - 1] == '\r')) cmd_out[--got] = '\0';
    *client_fd_out = server_fd;
    return 1;
}

int voxblu_ipc_reply_and_close(int client_fd, const char *reply) {
    if (client_fd < 0) return -1;
    HANDLE h = (HANDLE)(intptr_t)client_fd;
    if (reply) {
        DWORD written = 0;
        WriteFile(h, reply, (DWORD)strlen(reply), &written, NULL);
        WriteFile(h, "\n", 1, &written, NULL);
    }
    FlushFileBuffers(h);
    DisconnectNamedPipe(h);
    return 0;
}

int voxblu_ipc_send_cmd(const char *cmd, char *reply_out, size_t cap, int32_t timeout_ms) {
    if (!cmd || !reply_out || cap == 0) return -1;
    reply_out[0] = '\0';
    if (!WaitNamedPipeA(VB_PIPE_NAME, (DWORD)(timeout_ms > 0 ? timeout_ms : 2000))) return -1;
    HANDLE h = CreateFileA(VB_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    DWORD written = 0;
    WriteFile(h, cmd, (DWORD)strlen(cmd), &written, NULL);
    WriteFile(h, "\n", 1, &written, NULL);
    DWORD got = 0;
    ReadFile(h, reply_out, (DWORD)(cap - 1), &got, NULL);
    reply_out[got] = '\0';
    while (got > 0 && (reply_out[got - 1] == '\n' || reply_out[got - 1] == '\r')) reply_out[--got] = '\0';
    CloseHandle(h);
    return 0;
}

void voxblu_ipc_cleanup(int server_fd) {
    if (server_fd >= 0) CloseHandle((HANDLE)(intptr_t)server_fd);
}

int voxblu_state_write(const char *state) {
    char dir[512], path[640];
    if (voxblu_xdg_runtime_dir(dir, sizeof(dir)) != 0) return -1;
    voxblu_mkdir_p(dir);
    snprintf(path, sizeof(path), "%s/state", dir);
    char line[128];
    snprintf(line, sizeof(line), "%s\n", state ? state : "idle");
    return voxblu_write_text_atomic(path, line);
}
