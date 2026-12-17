/*
 * The window's menus (2026-12-17, the user's request: a menu bar for every
 * machine): File, View, Command and Disks, the same items on the Mac's
 * own menu bar (menu_mac.m) and on the bar drawn here at the window's top
 * where the system has none (Linux and the Pi; on macOS with
 * SDLEMU_DRAWN_MENU=1, to try it). The commands themselves are emu.c's
 * (emu_command()).
 *
 * The drawn bar: a strip of menubar_points() at the top (the picture and
 * the setup screen below it), a title's menu down on a click, an item's
 * click runs it; Esc or a click elsewhere puts it away. While the machine
 * has the mouse (grabbed) the bar can't be reached: HOST_KEYS+G first, as
 * the window's title says.
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "emu/disks.h"
#include "emu/emu.h"
#include "emu_internal.h"

/* ---- The menus ---- */

static const emu_menu_item_t file_items[] = {
    { CMD_OPEN_FOLDER, "Open Data Folder", 0 },
    { CMD_NONE, NULL, 0 },
    { CMD_EXIT, "Exit", 'Q' },
};

static const emu_menu_item_t view_items[] = {
    { CMD_SCALE_1, "Scale 1x", '1' },
    { CMD_SCALE_2, "Scale 2x", '2' },
    { CMD_SCALE_4, "Scale 4x", '4' },
    { CMD_SCALE_8, "Scale 8x", '8' },
    { CMD_NONE, NULL, 0 },
    { CMD_FULLSCREEN, "Full Screen", 'F' },
    { CMD_SMOOTH, "Smooth Picture", 0 },
};

static const emu_menu_item_t command_items[] = {
    { CMD_SETUP, "Show Setup Page", 'M' },
    { CMD_WEB, "Show Web Page", 0 },
    { CMD_NONE, NULL, 0 },
    { CMD_RESET, "Reset", 'R' },
    { CMD_WARP, "Warp Speed", 'W' },
    { CMD_SCREENSHOT, "Screenshot", 'S' },
    { CMD_FREE_MOUSE, "Free the Mouse", 'G' },
};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

const emu_menu_t emu_menus[] = {
    { "File", file_items, COUNT(file_items) },
    { "View", view_items, COUNT(view_items) },
    { "Command", command_items, COUNT(command_items) },
};
const int emu_menu_count = COUNT(emu_menus);

const emu_menu_item_t emu_drive_items[] = {
    { CMD_INSERT, "Insert...", 0 },
    { CMD_EJECT, "Eject", 0 },
    { CMD_NEW_DISK, "New Blank Disk", 0 },
};
const int emu_drive_item_count = COUNT(emu_drive_items);

/* The console's names for the commands (its menu command) */
static const struct {
    const char *name;
    emu_cmd_t cmd;
} command_names[] = {
    { "folder", CMD_OPEN_FOLDER }, { "exit", CMD_EXIT }, { "scale1", CMD_SCALE_1 }, { "scale2", CMD_SCALE_2 },
    { "scale4", CMD_SCALE_4 }, { "scale8", CMD_SCALE_8 }, { "fullscreen", CMD_FULLSCREEN },
    { "smooth", CMD_SMOOTH }, { "setup", CMD_SETUP }, { "web", CMD_WEB }, { "reset", CMD_RESET },
    { "warp", CMD_WARP }, { "screenshot", CMD_SCREENSHOT }, { "freemouse", CMD_FREE_MOUSE },
    { "insert", CMD_INSERT }, { "eject", CMD_EJECT }, { "newdisk", CMD_NEW_DISK },
};

emu_cmd_t emu_command_named(const char *name)
{
    for (int i = 0; i < COUNT(command_names); i++) {
        if (strcmp(name, command_names[i].name) == 0) {
            return command_names[i].cmd;
        }
    }
    return CMD_NONE;
}

void emu_drive_menu_label(int drive, char *buf, size_t len)
{
    const disks_config_t *d = disks_config();
    const char *drive_name = d && drive < d->drives ? d->drive_names[drive] : "?";
    const char *name = disks_name(drive);
    const char *shown = name ? (strrchr(name, '/') ? strrchr(name, '/') + 1 : name) : "empty";
    snprintf(buf, len, "%s%s %s", drive_name, emu_drive_colon(drive_name), shown);
}

/* ---- The drawn bar ---- */

#define BAR_POINTS      24      /* its height in window points */
#define MENU_LABEL_MAX  160

/* One line of an open menu: an item, a separator, or (Disks) a drive's line */
typedef struct {
    emu_cmd_t cmd;
    int drive;
    char label[MENU_LABEL_MAX];
    char key;
    bool heading;               /* a drive's name and image, not an item */
    bool separator;
} line_t;

#define MAX_LINES       64

static struct {
    bool on;
    SDL_Window *window;
    SDL_Renderer *renderer;
    int open;                   /* the menu down, -1 none (emu_menu_count: Disks) */
    int hover;                  /* its line under the mouse, -1 none */
    float mx, my;
    bool dirty;
    /* as last drawn (render pixels) */
    float title_x[8], title_w[8];
    int titles;
    SDL_FRect box;
    float line_h;
    line_t lines[MAX_LINES];
    float line_y[MAX_LINES];
    int line_count;
} bar = { .open = -1, .hover = -1 };

bool menubar_on(void)
{
    return bar.on;
}

void menubar_init(SDL_Window *window, SDL_Renderer *renderer)
{
    bar.window = window;
    bar.renderer = renderer;
#ifdef __APPLE__
    const char *drawn = getenv("SDLEMU_DRAWN_MENU");
    bar.on = drawn && drawn[0] && strcmp(drawn, "0") != 0;
#else
    bar.on = true;
#endif
    bar.dirty = true;
}

static float density(void)
{
    float d = bar.window ? SDL_GetWindowPixelDensity(bar.window) : 1.0f;
    return d > 0 ? d : 1.0f;
}

int menubar_points(void)
{
    return bar.on ? BAR_POINTS : 0;
}

int menubar_height(void)
{
    return bar.on ? (int)SDL_roundf(BAR_POINTS * density()) : 0;
}

bool menubar_dirty(void)
{
    return bar.on && bar.dirty;
}

bool menubar_open(void)
{
    return bar.on && bar.open >= 0;
}

static int titles(void)
{
    return emu_menu_count + (emu_drive_count() > 0 ? 1 : 0);
}

static const char *title(int i)
{
    return i < emu_menu_count ? emu_menus[i].title : "Disks";
}

/* The open menu's lines, as they are now */
static void make_lines(void)
{
    bar.line_count = 0;
    if (bar.open < 0) {
        return;
    }
    if (bar.open < emu_menu_count) {
        const emu_menu_t *m = &emu_menus[bar.open];
        for (int i = 0; i < m->count && bar.line_count < MAX_LINES; i++) {
            line_t *l = &bar.lines[bar.line_count++];
            *l = (line_t){ .cmd = m->items[i].cmd, .key = m->items[i].key, .separator = m->items[i].cmd == CMD_NONE };
            snprintf(l->label, sizeof(l->label), "%s", m->items[i].label ? m->items[i].label : "");
        }
        return;
    }
    int drives = emu_drive_count();
    for (int d = 0; d < drives && bar.line_count + emu_drive_item_count + 2 <= MAX_LINES; d++) {
        if (d > 0) {
            bar.lines[bar.line_count++] = (line_t){ .separator = true };
        }
        line_t *h = &bar.lines[bar.line_count++];
        *h = (line_t){ .heading = true, .drive = d };
        emu_drive_menu_label(d, h->label, sizeof(h->label));
        for (int i = 0; i < emu_drive_item_count; i++) {
            if (!emu_command_enabled(emu_drive_items[i].cmd, d) && emu_drive_items[i].cmd == CMD_NEW_DISK) {
                continue;               /* (a drive that takes no blank disk: none offered) */
            }
            line_t *l = &bar.lines[bar.line_count++];
            *l = (line_t){ .cmd = emu_drive_items[i].cmd, .drive = d };
            snprintf(l->label, sizeof(l->label), "    %s", emu_drive_items[i].label);
        }
    }
}

static void fill(float x, float y, float w, float h, Uint8 r, Uint8 g, Uint8 b)
{
    SDL_SetRenderDrawColor(bar.renderer, r, g, b, 255);
    SDL_FRect rect = { x, y, w, h };
    SDL_RenderFillRect(bar.renderer, &rect);
}

void menubar_draw(int ww)
{
    if (!bar.on) {
        return;
    }
    bar.dirty = false;
    float k = density(), h = (float)menubar_height(), px = 15 * k;
    /* the bar (the setup screen's colours) */
    fill(0, 0, (float)ww, h, 0x26, 0x2d, 0x3a);
    fill(0, h - 1, (float)ww, 1, 0x38, 0x41, 0x54);
    bar.titles = titles();
    float x = 6 * k;
    for (int i = 0; i < bar.titles && i < 8; i++) {
        float w = ui_bar_text(0, 0, px, 0, 0, 0, title(i), false) + 20 * k;
        bar.title_x[i] = x;
        bar.title_w[i] = w;
        bool lit = i == bar.open || (bar.open < 0 && bar.my >= 0 && bar.my < h && bar.mx >= x && bar.mx < x + w);
        if (lit) {
            fill(x, 1, w, h - 2, i == bar.open ? 0x2f : 0x47, i == bar.open ? 0x7d : 0x52, i == bar.open ? 0xe1 : 0x6a);
        }
        ui_bar_text(x + 10 * k, (h - px) / 2, px, 0xf2, 0xf4, 0xf8, title(i), true);
        x += w;
    }
    if (bar.open < 0) {
        return;
    }
    /* the menu down from its title */
    make_lines();
    float line_h = 24 * k, sep_h = 9 * k, label_w = 0, key_w = 0;
    char key[32];
    for (int i = 0; i < bar.line_count; i++) {
        const line_t *l = &bar.lines[i];
        if (l->separator) {
            continue;
        }
        float w = ui_bar_text(0, 0, px, 0, 0, 0, l->label, false);
        label_w = w > label_w ? w : label_w;
        if (l->key) {
            snprintf(key, sizeof(key), "%s+%c", HOST_KEYS, l->key);
            float kw = ui_bar_text(0, 0, px, 0, 0, 0, key, false);
            key_w = kw > key_w ? kw : key_w;
        }
    }
    float check_w = 22 * k, box_w = check_w + label_w + (key_w > 0 ? key_w + 30 * k : 0) + 18 * k;
    float box_h = 6 * k;
    for (int i = 0; i < bar.line_count; i++) {
        box_h += bar.lines[i].separator ? sep_h : line_h;
    }
    float bx = bar.title_x[bar.open < 8 ? bar.open : 0], by = h;
    if (bx + box_w > ww) {
        bx = ww - box_w > 0 ? ww - box_w : 0;
    }
    bar.box = (SDL_FRect){ bx, by, box_w, box_h };
    bar.line_h = line_h;
    fill(bx, by, box_w, box_h, 0x38, 0x41, 0x54);
    fill(bx + 1, by, box_w - 2, box_h - 1, 0x26, 0x2d, 0x3a);
    float y = by + 3 * k;
    bar.hover = -1;
    for (int i = 0; i < bar.line_count; i++) {
        const line_t *l = &bar.lines[i];
        bar.line_y[i] = y;
        if (l->separator) {
            fill(bx + 8 * k, y + sep_h / 2, box_w - 16 * k, 1, 0x38, 0x41, 0x54);
            y += sep_h;
            continue;
        }
        bool enabled = !l->heading && emu_command_enabled(l->cmd, l->drive);
        bool inside = bar.mx >= bx && bar.mx < bx + box_w && bar.my >= y && bar.my < y + line_h;
        if (inside && enabled) {
            bar.hover = i;
            fill(bx + 3 * k, y, box_w - 6 * k, line_h, 0x2f, 0x7d, 0xe1);
        }
        Uint8 c = l->heading ? 0xc0 : enabled ? 0xf2 : 0x70;
        if (!l->heading && emu_command_checked(l->cmd, l->drive)) {
            /* a tick, drawn (the 8 x 8 font has none) */
            float cx = bx + 7 * k, cy = y + line_h / 2;
            SDL_SetRenderDrawColor(bar.renderer, c, c, c, 255);
            for (float t = 0; t < 1.6f * k; t += 0.5f) {
                SDL_RenderLine(bar.renderer, cx, cy + t, cx + 3.5f * k, cy + 3.5f * k + t);
                SDL_RenderLine(bar.renderer, cx + 3.5f * k, cy + 3.5f * k + t, cx + 10 * k, cy - 4.5f * k + t);
            }
        }
        ui_bar_text(bx + check_w, y + (line_h - px) / 2, px, c, c, c, l->label, true);
        if (l->key) {
            snprintf(key, sizeof(key), "%s+%c", HOST_KEYS, l->key);
            float kw = ui_bar_text(0, 0, px, 0, 0, 0, key, false);
            ui_bar_text(bx + box_w - 12 * k - kw, y + (line_h - px) / 2, px, 0x9a, 0xa4, 0xb5, key, true);
        }
        y += line_h;
    }
}

/* The open menu's item at (x, y) as last drawn, -1 none (a separator, a
 * drive's line, one greyed out)
 */
static int line_at(float x, float y)
{
    if (x < bar.box.x || x >= bar.box.x + bar.box.w) {
        return -1;
    }
    for (int i = 0; i < bar.line_count; i++) {
        const line_t *l = &bar.lines[i];
        if (!l->separator && !l->heading && y >= bar.line_y[i] && y < bar.line_y[i] + bar.line_h) {
            return emu_command_enabled(l->cmd, l->drive) ? i : -1;
        }
    }
    return -1;
}

static int title_at(float x, float y)
{
    if (y < 0 || y >= menubar_height()) {
        return -1;
    }
    for (int i = 0; i < bar.titles; i++) {
        if (x >= bar.title_x[i] && x < bar.title_x[i] + bar.title_w[i]) {
            return i;
        }
    }
    return -1;
}

bool menubar_event(const SDL_Event *e)
{
    if (!bar.on) {
        return false;
    }
    float h = (float)menubar_height();
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION: {
        bool was_in = bar.my >= 0 && bar.my < h;
        bar.mx = e->motion.x;
        bar.my = e->motion.y;
        bool in = bar.my >= 0 && bar.my < h;
        if (bar.open >= 0) {
            int t = title_at(bar.mx, bar.my);
            if (t >= 0 && t != bar.open) {
                bar.open = t;           /* along the bar, menu to menu */
            }
            bar.dirty = true;
            return true;
        }
        if (in || was_in) {
            bar.dirty = true;
        }
        return in;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        float x = e->button.x, y = e->button.y;
        bar.mx = x;
        bar.my = y;
        int t = title_at(x, y);
        if (t >= 0) {
            bar.open = bar.open == t ? -1 : t;
            bar.dirty = true;
            return true;
        }
        if (bar.open >= 0) {
            bool in_box = x >= bar.box.x && x < bar.box.x + bar.box.w && y >= bar.box.y &&
                          y < bar.box.y + bar.box.h;
            if (in_box) {
                return true;            /* (its release runs the item) */
            }
            bar.open = -1;
            bar.dirty = true;
            return true;                /* a click elsewhere only puts it away */
        }
        return y >= 0 && y < h;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (bar.open >= 0) {
            float x = e->button.x, y = e->button.y;
            bool in_box = x >= bar.box.x && x < bar.box.x + bar.box.w && y >= bar.box.y &&
                          y < bar.box.y + bar.box.h;
            int i = in_box ? line_at(x, y) : -1;
            if (i >= 0) {
                line_t l = bar.lines[i];
                bar.open = -1;
                bar.hover = -1;
                bar.dirty = true;
                emu_command(l.cmd, l.drive);
            }
            return true;
        }
        return e->button.y >= 0 && e->button.y < h;
    case SDL_EVENT_MOUSE_WHEEL:
        return bar.open >= 0;
    case SDL_EVENT_KEY_DOWN:
        if (bar.open >= 0) {
            if (e->key.scancode == SDL_SCANCODE_ESCAPE) {
                bar.open = -1;
                bar.dirty = true;
            }
            return true;                /* (keys go nowhere while a menu is down) */
        }
        return false;
    case SDL_EVENT_KEY_UP:
        return bar.open >= 0;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        bar.mx = bar.my = -1;
        if (e->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            bar.open = -1;
        }
        bar.dirty = true;
        return false;
    default:
        return false;
    }
}
