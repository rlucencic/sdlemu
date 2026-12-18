#pragma once

/* Between the runtime's own files */
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "emu/host.h"
#include "emu/thread.h"

/* The window's own keys: Ctrl+Alt+<key>, on macOS Ctrl+Cmd+<key> (Option,
 * SDL's Alt, is a key the machines want there). HOST_KEYS names them in the
 * window's title, the setup screen and --help. Ctrl+Cmd+Q is macOS's Lock
 * Screen and never reaches the window: there Cmd+Q quits (SDL's menu, its
 * SDL_EVENT_QUIT), and HOST_QUIT says so.
 */
#ifdef __APPLE__
#define HOST_MOD SDL_KMOD_GUI
#define HOST_KEYS "Ctrl+Cmd"
#define HOST_QUIT "Cmd+Q"
#define HOST_KEYS_HELD(mod) (((mod) & SDL_KMOD_CTRL) && ((mod) & SDL_KMOD_GUI))
#elif defined(_WIN32)
/* Windows' AltGr is Ctrl and the right Alt (the Croatian keyboard's \ [ ]
 * and others): only the left Alt makes the window's keys
 */
#define HOST_MOD SDL_KMOD_LALT
#define HOST_KEYS "Ctrl+Alt"
#define HOST_QUIT "Ctrl+Alt+Q"
#define HOST_KEYS_HELD(mod) (((mod) & SDL_KMOD_CTRL) && ((mod) & SDL_KMOD_LALT) && !((mod) & SDL_KMOD_RALT))
#else
#define HOST_MOD SDL_KMOD_ALT
#define HOST_KEYS "Ctrl+Alt"
#define HOST_QUIT "Ctrl+Alt+Q"
#define HOST_KEYS_HELD(mod) (((mod) & SDL_KMOD_CTRL) && ((mod) & SDL_KMOD_ALT))
#endif

/* A thread's own variable */
#ifdef _MSC_VER
#define EMU_THREAD_LOCAL __declspec(thread)
#else
#define EMU_THREAD_LOCAL __thread
#endif

/* The colon to print after a drive's name, none when the name ends in one
 * (DF0:, C:, D1:)
 */
static inline const char *emu_drive_colon(const char *drive_name)
{
    size_t n = strlen(drive_name);
    return n > 0 && drive_name[n - 1] == ':' ? "" : ":";
}

/* emu.c */
bool emu_started(void);
void emu_quit(void);
/* Warp: frames as fast as they go, no sound (HOST_KEYS+W, the console's warp) */
bool emu_warp(void);
void emu_set_warp(bool on);
const char *emu_message(void);
const char *emu_drive_info(void);
/* The picture as last drawn, as a PNG (path NULL: the next free
 * <data>/screenshots/<machine>-<n>.png); the file's path in `made`
 */
bool emu_screenshot(const char *path, char *made, size_t len);
/* A choice row set as the setup screen would: a running machine restarts
 * unless it's live (and with the old choices if it can't)
 */
bool emu_choose(int row, int index);
int emu_volume(void);
bool emu_muted(void);
/* The sound stream (false: none): the queue between frames, the rate's
 * correction (0.01 a percent faster), the times it ran dry while playing,
 * and whether the card plays (else the queue is filling first)
 */
bool emu_audio_stats(float *queued_ms, float *correction, unsigned *dry, bool *playing);
void emu_set_volume(int volume);
void emu_set_muted(bool muted);
/* The status as the boards' /api/status has it (the machine's rows and drives) */
void emu_status_json(char *buf, size_t len);
/* Hold the emulation between frames (as emu_paused(), for as long as the
 * setup screen is open), and let it go on
 */
void emu_hold(void);
void emu_release(void);
/* Start again with the current settings, or with `before` (the choice rows'
 * values) if it can't
 */
bool emu_restart_or_revert(const int *before);
void emu_toggle_fullscreen(void);
/* The gamepads plugged in: "0 <name>, 1 <name>" ("" none) */
void emu_pads_text(char *buf, size_t len);
/* The console's pad: "<n> [a b x y start back up down left right lx=<-1..1>
 * ly=<-1..1>] | <n> off": a virtual gamepad of its own plugged in (as the
 * next free pad), with what's named held and the rest let go; off unplugs
 * it. False: not so.
 */
bool emu_pad_command(const char *args);

/* The window's commands: the menus' (the Mac's menu bar, menu.c's drawn
 * one on Linux) and the host keys' (2026-12-17, the user's request: a menu
 * bar for every machine). A drive's commands take its number.
 */
typedef enum {
    CMD_NONE,                   /* a separator */
    CMD_OPEN_FOLDER, CMD_EXIT,
    CMD_SCALE_1, CMD_SCALE_2, CMD_SCALE_4, CMD_SCALE_8, CMD_FULLSCREEN, CMD_SMOOTH,
    CMD_SETUP, CMD_WEB, CMD_RESET, CMD_WARP, CMD_SCREENSHOT, CMD_FREE_MOUSE,
    CMD_INSERT, CMD_EJECT, CMD_NEW_DISK,
} emu_cmd_t;

typedef struct {
    emu_cmd_t cmd;
    const char *label;
    char key;                   /* HOST_KEYS+key does it too; 0 none */
} emu_menu_item_t;

typedef struct {
    const char *title;
    const emu_menu_item_t *items;
    int count;
} emu_menu_t;

/* menu.c: File, View and Command (the Disks menu after them is made from
 * the drives: emu_drive_menu_label())
 */
extern const emu_menu_t emu_menus[];
extern const int emu_menu_count;
extern const emu_menu_item_t emu_drive_items[];         /* Insert..., Eject, New Blank Disk */
extern const int emu_drive_item_count;
/* "A: GAME.ST" ("A: empty"): a drive's line in the Disks menu */
void emu_drive_menu_label(int drive, char *buf, size_t len);

/* emu.c: the commands on the main thread; from any thread (the Mac's menu
 * items) through its events
 */
void emu_command(emu_cmd_t cmd, int drive);
void emu_command_async(emu_cmd_t cmd, int drive);
bool emu_command_enabled(emu_cmd_t cmd, int drive);
/* A command by its console name (scale2, smooth, insert, ...): CMD_NONE if none */
emu_cmd_t emu_command_named(const char *name);
/* A left click at window point (x, y) (the console's click) */
void emu_window_click(int x, int y);
bool emu_command_checked(emu_cmd_t cmd, int drive);
int emu_drive_count(void);              /* 0: no drives (no Disks menu) */

/* menu.c: the menu bar drawn at the window's top where the system has none
 * (Linux; on macOS with SDLEMU_DRAWN_MENU=1, for testing it), on the main
 * thread
 */
void menubar_init(SDL_Window *window, SDL_Renderer *renderer);
bool menubar_on(void);
int menubar_height(void);               /* render pixels; 0 when off */
int menubar_points(void);               /* the same in window points */
void menubar_draw(int ww);              /* the bar and an open menu, over what's drawn */
bool menubar_event(const SDL_Event *e); /* mouse and keys, render coordinates: true when the bar's */
bool menubar_dirty(void);
bool menubar_open(void);                /* a menu is down */

/* menu_mac.m: the Mac's menu bar (File, View, Command, Disks) */
void menu_mac_install(void);

/* ui.c: the setup screen (main thread) */
void ui_init(SDL_Renderer *renderer);
bool ui_is_open(void);
void ui_open(void);
bool ui_event(const SDL_Event *e);      /* while open: every event (renderer coordinates) */
bool ui_dirty(void);
void ui_touch(void);                    /* draw it again */
void ui_click(float x, float y);        /* canvas coordinates (1024 x 600) */
void ui_close_to_machine(void);         /* as Esc: back to a running machine */
/* From other threads: through the main thread (console's t and setup) */
void emu_ui_click(int x, int y);
void emu_ui_toggle(void);
void ui_draw(int width, int height);
/* The setup screen open at a drive's list of images (the Insert... command
 * where there's no file dialog)
 */
void ui_open_drive(int drive);
/* Text for the drawn menu bar at window pixels (x, y), px high; its width
 * (drawn only when draw)
 */
float ui_bar_text(float x, float y, float px, Uint8 r, Uint8 g, Uint8 b, const char *s, bool draw);

/* web.c: the boards' web page and API on <port> (0: none) */
void emu_web_start(int port);

/* A path as shown to people: the home folder as "~" (screenshots and the
 * web page without the user's name)
 */
const char *emu_short_path(const char *path, char *buf, size_t len);
/* The window as it's drawn now (the setup screen too), as a PNG: through
 * the main thread; false if it couldn't
 */
bool emu_window_shot(const char *path, char *made, size_t len);

/* console.c */
void emu_console_start(int port, bool use_stdin);

/* png.c: RGB565 pixels as an 8-bit RGB PNG; 8-bit RGB rows as one */
bool emu_write_png(const char *path, const uint16_t *pixels, int width, int height);
bool emu_write_png_rgb(const char *path, const void *rgb, int width, int height, int pitch);

/* host.c: the system's facts for the status (the boards' /api/status) */
typedef struct {
    char model[96], hostname[96], address[160];
    long uptime;
    uint64_t mem_total, mem_free, data_total, data_free;
} emu_host_info_t;

void sys_info(emu_host_info_t *h, const char *data_dir);
void sys_hostname(char *buf, size_t len);
/* The calling thread's CPU time */
uint64_t sys_thread_cpu_ns(void);
/* At the start: Ctrl+C and the like call on_signal; sockets ready */
void sys_init(void (*on_signal)(int));
/* A lock on a folder, between processes (-1: none) */
intptr_t sys_lock_dir(const char *dir);
void sys_unlock_dir(intptr_t lock);
/* A new file of this process's own beside base (its path in path) */
FILE *sys_temp_file(const char *base, char *path, size_t len);
