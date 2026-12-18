#pragma once

/*
 * TCP sockets on Linux and macOS (BSD sockets) and Windows (Winsock), for
 * the runtime's ports (the web page, the console, the debugger) and the
 * machines' (serial lines on TCP). A socket is an opaque handle: no system
 * header comes with this one (windows.h's names stay out of the machines'
 * code). Nothing here raises SIGPIPE.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef intptr_t emu_socket_t;
#define EMU_NO_SOCKET ((emu_socket_t)-1)

/* Winsock started (once; nothing to do elsewhere): every call below does it */
bool emu_net_init(void);

/* A listening TCP socket on 127.0.0.1 (any false) or every interface (IPv6
 * and IPv4 where it can, else IPv4), SO_REUSEADDR: EMU_NO_SOCKET if it
 * can't (emu_net_error() says why)
 */
emu_socket_t emu_net_listen(bool any, int port, int backlog);

/* The next connection (EMU_NO_SOCKET on an error; a non-blocking listener
 * with nobody waiting too)
 */
emu_socket_t emu_net_accept(emu_socket_t listener);

void emu_net_close(emu_socket_t s);
void emu_net_nonblocking(emu_socket_t s);
void emu_net_nodelay(emu_socket_t s);
/* A receive gives up after this long (an error) */
void emu_net_recv_timeout(emu_socket_t s, int seconds);
/* Nothing more to send (the other end sees the end) */
void emu_net_shutdown_send(emu_socket_t s);

/* Bytes sent or received, 0 for a closed connection (recv), -1 on an
 * error, -2 when a non-blocking socket would have to wait
 */
int emu_net_send(emu_socket_t s, const void *data, size_t len);
int emu_net_recv(emu_socket_t s, void *data, size_t len);

/* All of it (blocking): false on an error */
bool emu_net_send_all(emu_socket_t s, const void *data, size_t len);

/* Wait up to ms (-1 for ever) for any of n sockets to be readable (an
 * accept, data, or the other end gone): ready[i] set for each. The number
 * ready, 0 on a timeout, -1 on an error. EMU_NO_SOCKET entries are skipped.
 */
int emu_net_poll(const emu_socket_t *s, bool *ready, int n, int ms);

/* The last call's error as text */
const char *emu_net_error(void);
