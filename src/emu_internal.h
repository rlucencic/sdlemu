#pragma once

/* Between the runtime's own files */
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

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
#else
#define HOST_MOD SDL_KMOD_ALT
#define HOST_KEYS "Ctrl+Alt"
#define HOST_QUIT "Ctrl+Alt+Q"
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
