/*
 * emu/net.h: BSD sockets, or Winsock on Windows
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "emu/net.h"

#ifdef _WIN32

typedef SOCKET sock_t;
#define S(s) ((SOCKET)(s))
#define WOULD_BLOCK(e) ((e) == WSAEWOULDBLOCK)
#define INTERRUPTED(e) ((e) == WSAEINTR)
static int last_error(void) { return WSAGetLastError(); }

bool emu_net_init(void)
{
    static volatile LONG s_state;       /* 0 not yet, 1 starting, 2 started, 3 failed */
    if (InterlockedCompareExchange(&s_state, 1, 0) == 0) {
        WSADATA wsa;
        InterlockedExchange(&s_state, WSAStartup(MAKEWORD(2, 2), &wsa) == 0 ? 2 : 3);
    }
    while (s_state == 1) {
        Sleep(1);
    }
    return s_state == 2;
}

const char *emu_net_error(void)
{
    static __declspec(thread) char text[256];
    int e = WSAGetLastError();
    if (FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, (DWORD)e, 0, text,
                       sizeof(text), NULL) == 0) {
        snprintf(text, sizeof(text), "Winsock error %d", e);
    }
    for (char *p = text + strlen(text); p > text && (p[-1] == '\n' || p[-1] == '\r' || p[-1] == '.'); p--) {
        p[-1] = 0;
    }
    return text;
}

void emu_net_close(emu_socket_t s)
{
    if (s != EMU_NO_SOCKET) {
        closesocket(S(s));
    }
}

void emu_net_nonblocking(emu_socket_t s)
{
    u_long on = 1;
    ioctlsocket(S(s), FIONBIO, &on);
}

#else

typedef int sock_t;
#define S(s) ((int)(s))
#define WOULD_BLOCK(e) ((e) == EAGAIN || (e) == EWOULDBLOCK)
#define INTERRUPTED(e) ((e) == EINTR)
static int last_error(void) { return errno; }

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0                  /* (macOS: SO_NOSIGPIPE on each socket) */
#endif

bool emu_net_init(void)
{
    return true;
}

const char *emu_net_error(void)
{
    return strerror(errno);
}

void emu_net_close(emu_socket_t s)
{
    if (s != EMU_NO_SOCKET) {
        close(S(s));
    }
}

void emu_net_nonblocking(emu_socket_t s)
{
    int flags = fcntl(S(s), F_GETFL, 0);
    fcntl(S(s), F_SETFL, (flags < 0 ? 0 : flags) | O_NONBLOCK);
}

#endif

static void no_sigpipe(emu_socket_t s)
{
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(S(s), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)s;
#endif
}

static emu_socket_t bound_socket(int family, bool any, int port, int backlog)
{
    sock_t fd = socket(family, SOCK_STREAM, IPPROTO_TCP);
#ifdef _WIN32
    if (fd == INVALID_SOCKET) {
        return EMU_NO_SOCKET;
    }
    /* (Windows' SO_REUSEADDR lets another program take the port too: a
     * listener needs none to bind again at once)
     */
#else
    if (fd < 0) {
        return EMU_NO_SOCKET;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
#endif
    int bound;
    if (family == AF_INET6) {
        int zero = 0;
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&zero, sizeof(zero));     /* IPv4 too */
        struct sockaddr_in6 addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin6_family = AF_INET6;
        addr.sin6_port = htons((uint16_t)port);
        addr.sin6_addr = in6addr_any;
        bound = bind(fd, (struct sockaddr *)&addr, sizeof(addr));
    } else {
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons((uint16_t)port);
        addr.sin_addr.s_addr = htonl(any ? INADDR_ANY : INADDR_LOOPBACK);
        bound = bind(fd, (struct sockaddr *)&addr, sizeof(addr));
    }
    if (bound != 0 || listen(fd, backlog) != 0) {
        int e = last_error();
        emu_net_close((emu_socket_t)fd);
#ifdef _WIN32
        WSASetLastError(e);
#else
        errno = e;
#endif
        return EMU_NO_SOCKET;
    }
    return (emu_socket_t)fd;
}

emu_socket_t emu_net_listen(bool any, int port, int backlog)
{
    if (!emu_net_init()) {
        return EMU_NO_SOCKET;
    }
    emu_socket_t s = any ? bound_socket(AF_INET6, true, port, backlog) : EMU_NO_SOCKET;
    return s != EMU_NO_SOCKET ? s : bound_socket(AF_INET, any, port, backlog);
}

emu_socket_t emu_net_accept(emu_socket_t listener)
{
    for (;;) {
        sock_t fd = accept(S(listener), NULL, NULL);
#ifdef _WIN32
        if (fd != INVALID_SOCKET) {
#else
        if (fd >= 0) {
#endif
            no_sigpipe((emu_socket_t)fd);
            return (emu_socket_t)fd;
        }
        int e = last_error();
#ifdef _WIN32
        bool again = e == WSAEINTR || e == WSAECONNRESET;
#else
        bool again = e == EINTR || e == ECONNABORTED;
#endif
        if (!again) {
            return EMU_NO_SOCKET;
        }
    }
}

void emu_net_recv_timeout(emu_socket_t s, int seconds)
{
#ifdef _WIN32
    DWORD ms = (DWORD)seconds * 1000;
    setsockopt(S(s), SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
#else
    struct timeval tv = { seconds, 0 };
    setsockopt(S(s), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
}

void emu_net_shutdown_send(emu_socket_t s)
{
#ifdef _WIN32
    shutdown(S(s), SD_SEND);
#else
    shutdown(S(s), SHUT_WR);
#endif
}

void emu_net_nodelay(emu_socket_t s)
{
    int one = 1;
    setsockopt(S(s), IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));
}

int emu_net_send(emu_socket_t s, const void *data, size_t len)
{
    int max = len > 0x40000000 ? 0x40000000 : (int)len;
    for (;;) {
#ifdef _WIN32
        int n = send(S(s), (const char *)data, max, 0);
#else
        int n = (int)send(S(s), data, (size_t)max, MSG_NOSIGNAL);
#endif
        if (n >= 0) {
            return n;
        }
        int e = last_error();
        if (INTERRUPTED(e)) {
            continue;
        }
        return WOULD_BLOCK(e) ? -2 : -1;
    }
}

int emu_net_recv(emu_socket_t s, void *data, size_t len)
{
    int max = len > 0x40000000 ? 0x40000000 : (int)len;
    for (;;) {
#ifdef _WIN32
        int n = recv(S(s), (char *)data, max, 0);
#else
        int n = (int)recv(S(s), data, (size_t)max, 0);
#endif
        if (n >= 0) {
            return n;
        }
        int e = last_error();
        if (INTERRUPTED(e)) {
            continue;
        }
        return WOULD_BLOCK(e) ? -2 : -1;
    }
}

bool emu_net_send_all(emu_socket_t s, const void *data, size_t len)
{
    const char *p = data;
    while (len > 0) {
        int n = emu_net_send(s, p, len);
        if (n <= 0) {
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}

int emu_net_poll(const emu_socket_t *s, bool *ready, int n, int ms)
{
#ifdef _WIN32
    WSAPOLLFD fds[16];
#else
    struct pollfd fds[16];
#endif
    int map[16], k = 0;
    for (int i = 0; i < n; i++) {
        ready[i] = false;
        if (s[i] != EMU_NO_SOCKET && k < 16) {
            fds[k].fd = S(s[i]);
            fds[k].events = POLLIN;
            fds[k].revents = 0;
            map[k++] = i;
        }
    }
    if (k == 0) {
        if (ms > 0) {
#ifdef _WIN32
            Sleep((DWORD)ms);
#else
            usleep((useconds_t)ms * 1000);
#endif
        }
        return 0;
    }
#ifdef _WIN32
    int got = WSAPoll(fds, (ULONG)k, ms);
#else
    int got;
    do {
        got = poll(fds, (nfds_t)k, ms);
    } while (got < 0 && errno == EINTR);
#endif
    if (got <= 0) {
        return got < 0 ? -1 : 0;
    }
    int count = 0;
    for (int j = 0; j < k; j++) {
        if (fds[j].revents & (POLLIN | POLLHUP | POLLERR)) {
            ready[map[j]] = true;
            count++;
        }
    }
    return count;
}
