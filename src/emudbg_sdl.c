/*
 * emudbg's host side on SDL 3 and emu/net.h (Linux, macOS, Windows): a
 * thread serves one client at a time on a TCP port of 127.0.0.1. The same
 * as esp32emu's emudbg_posix.c, without pthreads and BSD sockets.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "emu/net.h"
#include "emu/thread.h"
#include "emudbg.h"

#define LINE_MAX_BYTES  16384

static emu_mutex_t s_lock = EMU_MUTEX_INIT;            /* (recursive: SDL's are) */
static emu_mutex_t s_send_lock = EMU_MUTEX_INIT;
static emu_mutex_t s_wait_lock = EMU_MUTEX_INIT;
static emu_cond_t s_wait_cond = EMU_COND_INIT;
static bool s_woken;
static emu_socket_t s_fd = EMU_NO_SOCKET;
static int s_port;

void *emudbg_os_alloc(size_t size)
{
    return calloc(1, size);
}

void emudbg_os_lock(void)
{
    emu_mutex_lock(&s_lock);
}

void emudbg_os_unlock(void)
{
    emu_mutex_unlock(&s_lock);
}

void emudbg_os_wait(int ms)
{
    emu_mutex_lock(&s_wait_lock);
    if (!s_woken) {
        emu_cond_wait_ms(&s_wait_cond, &s_wait_lock, ms);
    }
    s_woken = false;
    emu_mutex_unlock(&s_wait_lock);
}

void emudbg_os_wake(void)
{
    emu_mutex_lock(&s_wait_lock);
    s_woken = true;
    emu_cond_broadcast(&s_wait_cond);
    emu_mutex_unlock(&s_wait_lock);
}

void emudbg_os_send(const char *line, size_t len)
{
    emu_mutex_lock(&s_send_lock);
    if (s_fd != EMU_NO_SOCKET) {
        emu_net_send_all(s_fd, line, len);
        emu_net_send_all(s_fd, "\n", 1);
    }
    emu_mutex_unlock(&s_send_lock);
}

static void serve_client(emu_socket_t fd)
{
    char *line = malloc(LINE_MAX_BYTES);
    size_t len = 0;
    bool skipping = false;              /* a line too long: dropped */
    char buf[4096];
    if (line == NULL) {
        return;
    }
    for (;;) {
        int n = emu_net_recv(fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        for (int i = 0; i < n; i++) {
            char ch = buf[i];
            if (ch == '\n') {
                if (!skipping) {
                    if (len > 0 && line[len - 1] == '\r') {
                        len--;
                    }
                    line[len] = '\0';
                    emudbg_command(line);
                }
                len = 0;
                skipping = false;
            } else if (len + 1 < LINE_MAX_BYTES) {
                line[len++] = ch;
            } else {
                skipping = true;
            }
        }
    }
    free(line);
}

static int server_thread(void *arg)
{
    emu_socket_t listener = (emu_socket_t)(intptr_t)arg;
    for (;;) {
        emu_socket_t fd = emu_net_accept(listener);
        if (fd == EMU_NO_SOCKET) {
            SDL_Delay(100);
            continue;
        }
        emu_net_nodelay(fd);
        emu_mutex_lock(&s_send_lock);
        s_fd = fd;
        emu_mutex_unlock(&s_send_lock);
        fprintf(stderr, "emudbg: client connected\n");
        emudbg_client(true);
        serve_client(fd);
        emudbg_client(false);
        emu_mutex_lock(&s_send_lock);
        s_fd = EMU_NO_SOCKET;
        emu_mutex_unlock(&s_send_lock);
        emu_net_close(fd);
        fprintf(stderr, "emudbg: client gone\n");
    }
    return 0;
}

bool emudbg_serve(int port)
{
    emu_socket_t listener = emu_net_listen(false, port, 1);
    if (listener == EMU_NO_SOCKET) {
        fprintf(stderr, "emudbg: no port %d: %s\n", port, emu_net_error());
        return false;
    }
    s_port = port;
    if (!emu_thread_start("emudbg", server_thread, (void *)(intptr_t)listener)) {
        emu_net_close(listener);
        return false;
    }
    fprintf(stderr, "emudbg: debugger on 127.0.0.1:%d\n", s_port);
    return true;
}

void emudbg_host_loop(void (*frame)(void), int hz)
{
    uint64_t period = 1000000000ull / (uint64_t)(hz > 0 ? hz : 50);
    uint64_t next = emu_now_ns();
    for (;;) {
        frame();
        emudbg_frame_end();
        next += period;
        uint64_t now = emu_now_ns();
        if (now > next + 100000000ull) {
            next = now;                 /* stopped in the debugger: don't race to catch up */
        } else if (next > now) {
            SDL_DelayNS(next - now);
        }
    }
}

void emudbg_host_run(const char *env, void (*frame)(void), int hz)
{
    const char *port = getenv(env);
    if (port == NULL) {
        return;
    }
    if (!emudbg_serve(atoi(port))) {
        exit(1);
    }
    emudbg_host_loop(frame, hz);
}
