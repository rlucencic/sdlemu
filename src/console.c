/*
 * The console: line commands from stdin and from clients of
 * 127.0.0.1:<port>, each line run by the thread that read it (see
 * emu/console.h).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include "emu/console.h"
#include "emu/emu.h"
#include "emu/log.h"
#include "emu/net.h"
#include "emu_internal.h"

static const char *TAG = "console";

/* Where this thread's command answers: a client, or (EMU_NO_SOCKET) stdout */
static EMU_THREAD_LOCAL emu_socket_t t_out = EMU_NO_SOCKET;
static EMU_THREAD_LOCAL bool t_said;            /* the command answered something */

/* stdout and stdin as file descriptors (never through stdio: see
 * read_line())
 */
static long fd_write(int fd, const char *s, size_t n)
{
#ifdef _WIN32
    return _write(fd, s, (unsigned)n);
#else
    return (long)write(fd, s, n);
#endif
}

static long fd_read(int fd, char *s, size_t n)
{
#ifdef _WIN32
    return _read(fd, s, (unsigned)n);
#else
    return (long)read(fd, s, n);
#endif
}

static void write_all(emu_socket_t to, const char *s, size_t n)
{
    if (to != EMU_NO_SOCKET) {
        emu_net_send_all(to, s, n);
        return;
    }
    while (n > 0) {
        long w = fd_write(1, s, n);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) {
                continue;
            }
            return;
        }
        s += w;
        n -= (size_t)w;
    }
}

void emu_console_printf(const char *fmt, ...)
{
    char buf[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t)n >= sizeof(buf)) {
        n = sizeof(buf) - 1;
    }
    write_all(t_out, buf, n);
    t_said = true;
}

static const char *const s_help =
    "i                  state, speed, the machine's info\n"
    "r                  cold reset\n"
    "F <drive> [name]   insert (a name in the disk folder, or a path), eject\n"
    "                   without a name, + for a new blank disk\n"
    "d                  the drives\n"
    "s [file.png]       screenshot (the machine's picture)\n"
    "window [file.png]  the window as it's drawn (the setup screen too)\n"
    "c [<row> <n>]      the setup choices, or choose one\n"
    "status             the status as JSON\n"
    "v [0-100|m]        volume, or mute / unmute\n"
    "setup              the setup screen open, or back to the machine\n"
    "t <x> <y>          a click on the setup screen (laid out 1024 x 600)\n"
    "click <x> <y>      a left click at the window's point (x, y): the drawn menu bar\n"
    "menu <cmd> [drive] a menu's command: folder exit scale1 scale2 scale4 scale8\n"
    "                   fullscreen smooth setup web reset warp screenshot freemouse,\n"
    "                   insert eject newdisk (with a drive's number)\n"
    "warp [on|off]      as fast as it goes, no sound (" HOST_KEYS "+W), or real speed\n"
    "u [seconds]        until the machine has typed what T gave it (at most 60 s)\n"
    "pad <n> [buttons]  the console's gamepad n (plugged in as the next free pad):\n"
    "                   a b x y lb rb start back up down left right lx=<-1..1> ly=<-1..1>\n"
    "                   held, the rest let go; pad <n> off unplugs it\n"
    "q                  quit\n"
    "(anything else goes to the machine)\n";

typedef struct {
    int drive;
    const char *name;
} disk_cmd_t;

/* Insert `name`, "" ejects, "+" makes a new blank disk */
static void disk_command(void *arg)
{
    const disk_cmd_t *c = arg;
    const char *drive = disks_config()->drive_names[c->drive];
    char made[DISKS_NAME_LEN];
    if (c->name[0] == 0) {
        disks_eject(c->drive);
        emu_console_printf("%s empty\n", drive);
    } else if (strcmp(c->name, "+") == 0) {
        if (disks_create(c->drive, disks_default_size(c->drive), made, sizeof(made))) {
            emu_console_printf("%s%s new %s\n", drive, emu_drive_colon(drive), made);
        } else {
            emu_console_printf("can't make a blank disk\n");
        }
    } else if (disks_insert(c->drive, c->name)) {
        emu_console_printf("%s%s %s\n", drive, emu_drive_colon(drive), c->name);
    } else {
        emu_console_printf("%s doesn't go into %s\n", c->name, drive);
    }
}

static void print_info(void)
{
    static const char *const states[] = { "not started", "running", "paused", "halted", "stopped (debugger)" };
    emu_info_t info;
    emu_info(&info);
    emu_console_printf("%s: %s, %.1f fps, %d%%, %.1f pictures/s, window %.0f%% emulation %.0f%% of a core, "
                       "%.1f C, %lu s\n",
                       emu_machine()->name, states[info.state], info.fps, info.speed, info.pictures, info.load[0],
                       info.load[1], info.temperature, (unsigned long)info.session_s);
    float queued_ms, correction;
    unsigned dry;
    bool playing;
    if (emu_audio_stats(&queued_ms, &correction, &dry, &playing)) {
        emu_console_printf("sound: %s, %.0f ms queued, rate %+.3f%%, ran dry %u time%s\n",
                           playing ? "playing" : "filling the queue", queued_ms, 100.0f * correction, dry,
                           dry == 1 ? "" : "s");
    }
    char pads[300];
    emu_pads_text(pads, sizeof(pads));
    if (pads[0]) {
        emu_console_printf("pads: %s (%s)\n", pads, emu_machine()->gamepad ? "joysticks" : "keys");
    }
    if (emu_message()[0]) {
        emu_console_printf("message: %s\n", emu_message());
    }
    if (emu_started() && emu_machine()->console_info) {
        char buf[512];
        buf[0] = 0;
        emu_machine()->console_info(buf, sizeof(buf));
        emu_console_printf("%s\n", buf);
    }
}

static void print_drives(void)
{
    const disks_config_t *cfg = emu_machine()->disks ? disks_config() : NULL;
    if (cfg == NULL || !disks_ready()) {
        emu_console_printf("no drives\n");
        return;
    }
    emu_console_printf("folder %s\n", disks_folder());
    for (int d = 0; d < cfg->drives; d++) {
        const char *name = disks_name(d);
        emu_console_printf("%d %-10s %s\n", d, cfg->drive_names[d], name ? name : "-");
    }
}

static void print_choices(void)
{
    const emu_machine_t *m = emu_machine();
    for (int i = 0; i < m->choice_count; i++) {
        const emu_choice_t *ch = &m->choices[i];
        const char *const *names = m->choice_names ? m->choice_names(i) : NULL;
        names = names ? names : ch->names;
        int now = ch->get();
        emu_console_printf("%d %-12s", i, ch->label);
        for (int n = 0; names[n] && names[n][0]; n++) {
            /* a button's two lines ("80286\n6 MHz") as one */
            char name[128];
            snprintf(name, sizeof(name), "%s", names[n]);
            for (char *p = name; *p; p++) {
                *p = *p == '\n' ? ' ' : *p;
            }
            emu_console_printf(" %s%d %s%s", n == now ? "[" : "", n, name, n == now ? "]" : "");
        }
        emu_console_printf("%s\n", ch->live ? " (live)" : "");
    }
}

static void run_command(char *line)
{
    line[strcspn(line, "\r\n")] = 0;
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    if (line[0] == 0) {
        return;
    }
    t_said = false;
    const emu_machine_t *m = emu_machine();
    const char *arg = line + 1 + strspn(line + 1, " ");
    if (strcmp(line, "status") == 0) {
        static char buf[32768];
        emu_status_json(buf, sizeof(buf));
        emu_console_printf("%s\n", buf);
    } else if (strncmp(line, "window", 6) == 0 && (line[6] == 0 || line[6] == ' ')) {
        char made[1200];
        const char *file = line + 6 + strspn(line + 6, " ");
        if (emu_window_shot(file, made, sizeof(made))) {
            emu_console_printf("window %s\n", made);
        } else {
            emu_console_printf("no picture of the window\n");
        }
    } else if (strcmp(line, "setup") == 0) {
        emu_ui_toggle();
    } else if (strncmp(line, "warp", 4) == 0 && (line[4] == 0 || line[4] == ' ')) {
        const char *how = line + 4 + strspn(line + 4, " ");
        emu_set_warp(strcmp(how, "on") == 0 ? true : strcmp(how, "off") == 0 ? false : !emu_warp());
        emu_console_printf("warp %s\n", emu_warp() ? "on: as fast as it goes, no sound" : "off: real speed");
    } else if (strncmp(line, "pad", 3) == 0 && (line[3] == 0 || line[3] == ' ')) {
        if (!emu_pad_command(line + 3)) {
            emu_console_printf("pad <0-%d> [a b x y lb rb start back up down left right lx=<-1..1> ly=<-1..1> | off]\n",
                               EMU_PADS - 1);
        }
    } else if (strncmp(line, "click ", 6) == 0) {
        int x, y;
        if (sscanf(line + 6, "%d %d", &x, &y) == 2) {
            emu_window_click(x, y);
        } else {
            emu_console_printf("click <x> <y>: window points\n");
        }
    } else if (strncmp(line, "menu", 4) == 0 && (line[4] == 0 || line[4] == ' ')) {
        char name[32] = "";
        int drive = 0;
        sscanf(line + 4, "%31s %d", name, &drive);
        emu_cmd_t cmd = emu_command_named(name);
        if (cmd == CMD_NONE) {
            emu_console_printf("menu <cmd> [drive]: folder exit scale1 scale2 scale4 scale8 fullscreen smooth "
                               "setup web reset warp screenshot freemouse insert eject newdisk\n");
        } else {
            emu_command_async(cmd, drive);
        }
    } else if (line[0] == 't' && line[1] == ' ') {
        int x, y;
        if (sscanf(line + 1, "%d %d", &x, &y) == 2) {
            emu_ui_click(x, y);
        } else {
            emu_console_printf("t <x> <y>: a click on the setup screen (1024 x 600)\n");
        }
    } else if (strcmp(line, "help") == 0 || (line[0] == 'h' && line[1] == 0)) {
        emu_console_printf("%s", s_help);
    } else if (line[1] != 0 && line[1] != ' ') {
        /* a word the runtime doesn't know: the machine's */
        if (m->console_command == NULL || !m->console_command(line)) {
            emu_console_printf("? %s\n", line);
        }
    } else {
        switch (line[0]) {
        case 'i':
            print_info();
            break;
        case 'r':
            emu_request_reset();
            break;
        case 'q':
            emu_console_printf("bye\n");
            emu_quit();
            break;
        case 'd':
            print_drives();
            break;
        case 'F': {
            int drive = -1, at = 0;
            if (m->disks && sscanf(line + 1, " %d %n", &drive, &at) >= 1 && drive >= 0 &&
                drive < disks_config()->drives) {
                disk_cmd_t c = { drive, line + 1 + at };
                emu_paused(disk_command, &c);
            } else {
                emu_console_printf("F <drive> [name | + | nothing: eject]\n");
            }
            break;
        }
        case 's': {
            char made[1200];
            if (emu_screenshot(arg, made, sizeof(made))) {
                emu_console_printf("screenshot %s\n", made);
            } else {
                emu_console_printf("no screenshot (no picture yet, or can't write it)\n");
            }
            break;
        }
        case 'c': {
            int row, n;
            if (sscanf(arg, "%d %d", &row, &n) == 2) {
                if (!emu_choose(row, n)) {
                    emu_console_printf("no such choice, or the machine doesn't start so\n");
                }
            }
            print_choices();
            break;
        }
        case 'v':
            if (*arg == 'm') {
                emu_set_muted(!emu_muted());
            } else if (*arg) {
                emu_set_volume(atoi(arg));
            }
            emu_console_printf("volume %d%s\n", emu_volume(), emu_muted() ? ", muted" : "");
            break;
        default:
            if (m->console_command == NULL || !m->console_command(line)) {
                emu_console_printf("? %s\n", line);
            }
            break;
        }
    }
    if (!t_said) {
        emu_console_printf("ok\n");
    }
}

/* u [seconds]: wait till the machine has typed what it was given (at most
 * 60 s, or as said): "typed", "still typing after <n> s", or "no typing"
 * (a machine without). The commands after it on this connection wait too.
 */
static void until_typed(const char *arg)
{
    const emu_machine_t *m = emu_machine();
    double limit = 60;
    sscanf(arg, "%lf", &limit);
    if (m->typing == NULL) {
        emu_console_printf("no typing\n");
        return;
    }
    uint64_t start = SDL_GetTicksNS();
    while (m->typing()) {
        if ((SDL_GetTicksNS() - start) / 1e9 >= limit) {
            emu_console_printf("still typing after %g s\n", limit);
            return;
        }
        SDL_Delay(20);
    }
    emu_console_printf("typed\n");
}

/* One command at a time, from stdin's thread and each client's: the
 * machines' commands are made for the boards' one console task (two T
 * commands at once added to one machine's typing together). A u waits
 * outside: the others' commands go on meanwhile.
 */
static void execute(char *line)
{
    static emu_mutex_t lock = EMU_MUTEX_INIT;
    line[strcspn(line, "\r\n")] = 0;
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    if (line[0] == 'u' && (line[1] == 0 || line[1] == ' ')) {
        until_typed(line + 1);
        return;
    }
    emu_mutex_lock(&lock);
    run_command(line);
    emu_mutex_unlock(&lock);
}

/* Lines read from a file descriptor, not through stdio: a thread blocked in
 * fgets() holds its FILE's lock, and glibc's exit() takes every FILE's lock
 * (2.43 does): the program said "bye" and hung until stdin closed (pi.sh
 * run: until its ssh ended), or until an idle console client went
 */
typedef struct {
    emu_socket_t sock;          /* a client's, or EMU_NO_SOCKET: stdin */
    size_t len;
    char buf[4096];
} line_reader_t;

/* The next line, its '\n' kept (as fgets: a longer one comes in parts);
 * false at the end or on an error
 */
static bool read_line(line_reader_t *r, char *line, size_t size)
{
    for (;;) {
        char *nl = memchr(r->buf, '\n', r->len);
        size_t n = nl ? (size_t)(nl - r->buf) + 1 : r->len;
        if (nl || r->len == sizeof(r->buf)) {
            if (n > size - 1) {
                n = size - 1;
            }
            memcpy(line, r->buf, n);
            line[n] = 0;
            r->len -= n;
            memmove(r->buf, r->buf + n, r->len);
            return true;
        }
        long got = r->sock != EMU_NO_SOCKET ? emu_net_recv(r->sock, r->buf + r->len, sizeof(r->buf) - r->len)
                                            : fd_read(0, r->buf + r->len, sizeof(r->buf) - r->len);
        if (got < 0 && r->sock == EMU_NO_SOCKET && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            if (r->len == 0) {
                return false;
            }
            n = r->len < size - 1 ? r->len : size - 1;      /* the last line, no '\n' */
            memcpy(line, r->buf, n);
            line[n] = 0;
            r->len -= n;
            memmove(r->buf, r->buf + n, r->len);
            return true;
        }
        r->len += (size_t)got;
    }
}

static int stdin_thread(void *arg)
{
    static line_reader_t in = { .sock = EMU_NO_SOCKET };
    char line[4096];
    t_out = EMU_NO_SOCKET;
    while (read_line(&in, line, sizeof(line))) {
        execute(line);
    }
    return 0;
}

static int client_thread(void *arg)
{
    emu_socket_t fd = (emu_socket_t)(intptr_t)arg;
    line_reader_t *in = malloc(sizeof(*in));
    char line[4096];
    t_out = fd;
    if (in != NULL) {
        in->sock = fd;
        in->len = 0;
        while (read_line(in, line, sizeof(line))) {
            execute(line);
        }
        free(in);
    }
    emu_net_close(fd);
    return 0;
}

static int listen_thread(void *arg)
{
    emu_socket_t listener = (emu_socket_t)(intptr_t)arg;
    for (;;) {
        emu_socket_t fd = emu_net_accept(listener);
        if (fd == EMU_NO_SOCKET) {
            break;
        }
        if (!emu_thread_start("console client", client_thread, (void *)(intptr_t)fd)) {
            emu_net_close(fd);
        }
    }
    return 0;
}

void emu_console_start(int port, bool use_stdin)
{
    if (use_stdin) {
        emu_thread_start("console stdin", stdin_thread, NULL);
    }
    if (port <= 0) {
        return;
    }
    emu_socket_t listener = emu_net_listen(false, port, 4);
    if (listener == EMU_NO_SOCKET) {
        EMU_LOGW(TAG, "no console on 127.0.0.1:%d: %s", port, emu_net_error());
        return;
    }
    if (emu_thread_start("console", listen_thread, (void *)(intptr_t)listener)) {
        EMU_LOGI(TAG, "console on 127.0.0.1:%d", port);
    }
}
