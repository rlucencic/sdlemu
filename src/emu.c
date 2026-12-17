/*
 * The runtime on the Pi: options, the window and its picture (the main
 * thread: SDL wants its video there), the emulation thread, sound, input,
 * the stats thread. See emu/emu.h.
 */
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/statvfs.h>
#include <math.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "emu/console.h"
#include "emu/emu.h"
#include "emu/log.h"
#include "emu/settings.h"
#include "emu_internal.h"
#include "emudbg.h"

static const char *TAG = "emu";

static const emu_machine_t *M;

/* ---- Options ---- */

#define MAX_LIST    16

static struct {
    const char *data_dir;
    double scale;               /* the window: view_width x 600 times this */
    bool fullscreen;
    bool no_sound;
    bool no_stdin;
    bool start;                 /* straight in, no setup screen first */
    int console_port;           /* 0: none */
    int debug_port;             /* 0: none */
    int web_port;               /* 0: none */
    const char *choices[MAX_LIST];
    int choice_count;
    const char *images[MAX_LIST];
    int image_count;
} opt = { .scale = 1.0, .console_port = 6400, .web_port = 8080 };

/* ---- Log ---- */

bool emu_log_verbose;

void emu_log(char level, const char *tag, const char *fmt, ...)
{
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    fprintf(stderr, "%c (%s) %s\n", level, tag, text);
}

/* ---- Time ---- */

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static void sleep_until(uint64_t ns)
{
#ifdef __APPLE__
    uint64_t now = now_ns();
    if (now < ns) {
        SDL_DelayPrecise(ns - now);
    }
#else
    struct timespec ts = { (time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull) };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
#endif
}

static double thread_cpu_s(pthread_t thread)
{
#ifdef __APPLE__
    thread_basic_info_data_t info;
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(pthread_mach_thread_np(thread), THREAD_BASIC_INFO,
                    (thread_info_t)&info, &count) != KERN_SUCCESS) {
        return 0;
    }
    return info.user_time.seconds + info.system_time.seconds +
           (info.user_time.microseconds + info.system_time.microseconds) / 1e6;
#else
    clockid_t cid;
    struct timespec ts;
    if (pthread_getcpuclockid(thread, &cid) != 0 || clock_gettime(cid, &ts) != 0) {
        return 0;
    }
    return ts.tv_sec + ts.tv_nsec / 1e9;
#endif
}

/* ---- State ---- */

static char s_data_dir[1024];
static char s_rom_dir[1100];
static atomic_bool s_started;           /* start() succeeded */
static atomic_bool s_quit;
static atomic_bool s_reset_requested;
static atomic_bool s_warp;              /* run as fast as it goes (HOST_KEYS+W) */
static atomic_uint s_frames;            /* frames emulated */
static uint64_t s_session_start;

/* The emulation thread and its pauses */
static pthread_t s_emu_thread;
static bool s_thread_running;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_cond = PTHREAD_COND_INITIALIZER;
static bool s_pause_request, s_paused;
static pthread_mutex_t s_pause_lock;    /* recursive: one emu_paused() at a time */
static int s_pause_depth;
static __thread bool t_emulation_thread;

/* The presenter: render_line() only while this says so (not during a start) */
static pthread_mutex_t s_present_lock = PTHREAD_MUTEX_INITIALIZER;
static bool s_present_on;

static pthread_mutex_t s_info_lock = PTHREAD_MUTEX_INITIALIZER;
static emu_info_t s_info = { .state = EMU_SETUP, .temperature = NAN, .sd_card = true };
static char s_message[512], s_drive_info[256];
static atomic_uint s_stats_seq;         /* s_info renewed */

const emu_machine_t *emu_machine(void)
{
    return M;
}

const char *emu_data_dir(void)
{
    return s_data_dir;
}

const char *emu_rom_dir(void)
{
    return s_rom_dir;
}

long emu_rom_read(const char *name, void *buf, size_t max)
{
    char path[1400];
    snprintf(path, sizeof(path), "%s/%s", s_rom_dir, name);
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        for (char *p = path + strlen(path) - strlen(name); *p; p++) {
            *p = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
        }
        f = fopen(path, "rb");
    }
    if (f == NULL) {
        return -1;
    }
    long n = (long)fread(buf, 1, max, f);
    fclose(f);
    if (n > 0) {
        EMU_LOGI(TAG, "ROM %s", path);
    }
    return n;
}

bool emu_started(void)
{
    return s_started;
}

void emu_quit(void)
{
    s_quit = true;
    SDL_Event e = { .type = SDL_EVENT_QUIT };
    SDL_PushEvent(&e);
}

bool emu_warp(void)
{
    return s_warp;
}

void emu_set_warp(bool on)
{
    if (atomic_exchange(&s_warp, on) != on) {
        EMU_LOGI(TAG, "%s", on ? "warp: as fast as it goes, no sound" : "real speed");
    }
}

void emu_set_drive_info(const char *text)
{
    pthread_mutex_lock(&s_info_lock);
    snprintf(s_drive_info, sizeof(s_drive_info), "%s", text ? text : "");
    pthread_mutex_unlock(&s_info_lock);
}

const char *emu_drive_info(void)
{
    return s_drive_info;
}

static atomic_bool s_redraw;            /* the window needs drawing again */

void emu_set_message(const char *text)
{
    pthread_mutex_lock(&s_info_lock);
    snprintf(s_message, sizeof(s_message), "%s", text ? text : "");
    pthread_mutex_unlock(&s_info_lock);
    if (text && text[0]) {
        EMU_LOGW(TAG, "%s", text);
    }
    s_redraw = true;
}

const char *emu_message(void)
{
    return s_message;
}

void emu_request_reset(void)
{
    s_reset_requested = true;
}

void emu_measure_temperature(void)
{
}

void emu_info(emu_info_t *info)
{
    pthread_mutex_lock(&s_info_lock);
    *info = s_info;
    pthread_mutex_unlock(&s_info_lock);
    pthread_mutex_lock(&s_lock);
    bool paused = s_paused && s_pause_request;
    pthread_mutex_unlock(&s_lock);
    info->state = !s_started ? EMU_SETUP : paused ? EMU_PAUSED : EMU_RUNNING;
    if (info->state == EMU_RUNNING && M->halted && M->halted()) {
        info->state = EMU_HALTED;
    }
    if (info->state == EMU_RUNNING && emudbg_stopped()) {
        info->state = EMU_STOPPED;
    }
    info->session_s = s_started ? (uint32_t)((now_ns() - s_session_start) / 1000000000ull) : 0;
}

/* ---- Sound ----
 *
 * The machine's samples go into an SDL audio stream after each frame. The
 * clock paces the frames at the machine's whole number of frames a second,
 * while its own frame rate differs a little (the C64's 50.125, the Macs'
 * 60.15: up to a third of a percent more or fewer samples a second than
 * audio_hz), and the sound card's clock drifts from ours: the stream's rate
 * is corrected to keep a target queued (audio_hz / 16: ~60 ms). The
 * correction has a part that follows the queue's error and one that adds
 * the error up, which settles on the machine's own offset and leaves the
 * queue at its target. (With the first part alone a slow machine's queue sat
 * at half the target, and the card's pulls emptied it every few seconds: a
 * hole of silence each time.)
 * The card waits until the target is queued: at the start, after a pause
 * (the setup screen, warp) and whenever the queue ran dry, so a sound isn't
 * chopped by pulls that find too little.
 */

#define AUDIO_KP    0.02f               /* the correction for an error of a whole target */
#define AUDIO_KI    0.0016f             /* ... that much more a second it lasts (no overshoot) */
#define AUDIO_MAX   0.01f               /* the correction at most, either way */

static SDL_AudioStream *s_audio;
static int s_volume = 77;               /* 0-100; the samples scaled by its square (0.6 by default, as the boards) */
static bool s_muted;
static bool s_audio_playing;            /* the card taking samples (else the queue filling first) */
static float s_queue_avg;               /* the queue between frames, smoothed (samples) */
static float s_rate_sum;                /* the correction's added-up part */
static float s_rate = 1.0f;             /* the stream's frequency ratio, as last set */
static unsigned s_audio_dry;            /* times the queue ran dry while playing (not pauses) */
static uint64_t s_audio_last_ns;

bool emu_audio_stats(float *queued_ms, float *correction, unsigned *dry, bool *playing)
{
    if (s_audio == NULL) {
        return false;
    }
    *queued_ms = s_queue_avg * 1000.0f / M->audio_hz;
    *correction = s_rate - 1.0f;
    *dry = s_audio_dry;
    *playing = s_audio_playing;
    return true;
}

static void audio_gain(void)
{
    if (s_audio != NULL) {
        float v = s_volume / 100.0f;
        SDL_SetAudioStreamGain(s_audio, s_muted ? 0.0f : v * v);
    }
}

int emu_volume(void)
{
    return s_volume;
}

bool emu_muted(void)
{
    return s_muted;
}

void emu_set_volume(int volume)
{
    s_volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
    s_muted = false;
    audio_gain();
    emu_setting_set_int("speaker", "volume", s_volume);
    emu_setting_set_int("speaker", "muted", 0);
}

void emu_set_muted(bool muted)
{
    s_muted = muted;
    audio_gain();
    emu_setting_set_int("speaker", "muted", muted);
}

static void audio_open(void)
{
    int32_t v;
    if (emu_setting_get_int("speaker", "volume", &v)) {
        s_volume = v < 0 ? 0 : v > 100 ? 100 : v;
    }
    if (emu_setting_get_int("speaker", "muted", &v)) {
        s_muted = v != 0;
    }
    if (M->audio_render == NULL || M->audio_hz <= 0 || opt.no_sound) {
        return;
    }
    SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, M->audio_hz };
    s_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (s_audio == NULL) {
        EMU_LOGW(TAG, "no sound: %s", SDL_GetError());
        return;
    }
    audio_gain();                       /* (the card paused till the queue fills: audio_pump()) */
    if (M->audio_enable) {
        M->audio_enable(true);
    }
    EMU_LOGI(TAG, "sound: %d Hz through %s", M->audio_hz, SDL_GetCurrentAudioDriver());
}

static void audio_pump(void)
{
    if (M->audio_render == NULL || s_audio == NULL) {
        return;
    }
    int before = SDL_GetAudioStreamQueued(s_audio) / 4;    /* what the card left since the last frame */
    static int16_t buf[2 * 2048];
    for (int i = 0; i < 64; i++) {
        int n = M->audio_render(buf, 2048);
        if (n <= 0) {
            break;
        }
        if (!s_warp) {
            SDL_PutAudioStreamData(s_audio, buf, n * 4);
        }
        if (n < 2048) {
            break;
        }
    }
    int queued = SDL_GetAudioStreamQueued(s_audio) / 4;
    int target = M->audio_hz / 16;      /* ~60 ms */
    uint64_t now = now_ns();
    float dt = s_audio_last_ns ? (float)(now - s_audio_last_ns) / 1e9f : 0.0f;
    s_audio_last_ns = now;
    bool steady = dt > 0.0f && dt < 0.1f && !s_warp;    /* a frame after a frame (not after a pause) */
    if (queued > target * 8) {
        /* The card isn't taking it (none there, or held): start over */
        SDL_ClearAudioStream(s_audio);
        queued = before = 0;
        steady = false;
    }
    if (s_audio_playing && before < target / 8) {
        /* The card emptied the queue (a pause, warp, a stall; SDL's resampler
         * keeps a few samples back, so not to 0): fill it again first
         */
        SDL_PauseAudioStreamDevice(s_audio);
        s_audio_playing = false;
        if (steady) {
            s_audio_dry++;
        }
    }
    if (!s_audio_playing) {
        if (queued >= target) {
            s_queue_avg = (float)target;    /* (the card takes its first pull at once: the level settles there) */
            SDL_ResumeAudioStreamDevice(s_audio);
            s_audio_playing = true;
        }
        return;
    }
    s_queue_avg += ((before + queued) / 2.0f - s_queue_avg) * 0.05f;    /* the level between frames */
    float err = (s_queue_avg - target) / target;
    if (steady) {
        s_rate_sum += AUDIO_KI * err * dt;
        s_rate_sum = s_rate_sum < -AUDIO_MAX ? -AUDIO_MAX : s_rate_sum > AUDIO_MAX ? AUDIO_MAX : s_rate_sum;
    }
    float ratio = 1.0f + s_rate_sum + AUDIO_KP * err;
    ratio = ratio < 1.0f - AUDIO_MAX ? 1.0f - AUDIO_MAX : ratio > 1.0f + AUDIO_MAX ? 1.0f + AUDIO_MAX : ratio;
    if (ratio != s_rate) {
        SDL_SetAudioStreamFrequencyRatio(s_audio, ratio);
        s_rate = ratio;
    }
}

/* ---- The emulation thread ---- */

static Uint32 s_frame_event;            /* wakes the main thread */
static atomic_bool s_frame_event_pending;

static void frame_done(void)
{
    if (!atomic_exchange(&s_frame_event_pending, true)) {
        SDL_Event e = { .type = s_frame_event };
        SDL_PushEvent(&e);
    }
}

static void *emulation_thread(void *arg)
{
    t_emulation_thread = true;
    uint64_t next = now_ns();
    while (!s_quit) {
        pthread_mutex_lock(&s_lock);
        if (s_pause_request || !s_started) {
            s_paused = true;
            pthread_cond_broadcast(&s_cond);
            while ((s_pause_request || !s_started) && !s_quit) {
                pthread_cond_wait(&s_cond, &s_lock);
            }
            s_paused = false;
            next = now_ns();
        }
        pthread_mutex_unlock(&s_lock);
        if (s_quit) {
            break;
        }
        if (atomic_exchange(&s_reset_requested, false)) {
            M->reset();
            emudbg_rearm();
        }
        M->run_frame();
        s_frames++;
        emudbg_frame_end();
        audio_pump();
        frame_done();

        emu_screen_t mode = { 0 };
        M->screen_mode(&mode);
        int hz = mode.hz > 0 ? mode.hz : 50;
        next += 1000000000ull / hz;
        uint64_t now = now_ns();
        if (s_warp) {
            next = now;
        } else if (next > now) {
            sleep_until(next);
        } else if (now - next > 100000000ull) {
            next = now;                 /* too far behind: don't try to catch up */
        }
    }
    pthread_mutex_lock(&s_lock);
    s_paused = true;
    pthread_cond_broadcast(&s_cond);
    pthread_mutex_unlock(&s_lock);
    return NULL;
}

static void launch_emulation(void)
{
    if (s_thread_running) {
        return;
    }
    if (pthread_create(&s_emu_thread, NULL, emulation_thread, NULL) != 0) {
        EMU_LOGE(TAG, "can't start the emulation thread");
        return;
    }
    s_thread_running = true;
}

/* Holds on the emulation (emu_paused(), the setup screen): the first stops
 * it between frames, and the presenter's drawing; the last lets it go on
 */
static pthread_mutex_t s_hold_lock = PTHREAD_MUTEX_INITIALIZER;
static int s_holds;

static void hold_emulation(void)
{
    pthread_mutex_lock(&s_hold_lock);
    if (s_holds++ == 0) {
        pthread_mutex_lock(&s_present_lock);
        s_present_on = false;
        pthread_mutex_unlock(&s_present_lock);
        pthread_mutex_lock(&s_lock);
        s_pause_request = true;
        pthread_mutex_unlock(&s_lock);
        emudbg_suspend();       /* out of a debugger stop: on to the frame's end */
        pthread_mutex_lock(&s_lock);
        while (s_thread_running && !s_paused) {
            pthread_cond_wait(&s_cond, &s_lock);
        }
        pthread_mutex_unlock(&s_lock);
    }
    pthread_mutex_unlock(&s_hold_lock);
}

static void release_emulation(void)
{
    pthread_mutex_lock(&s_hold_lock);
    if (s_holds > 0 && --s_holds == 0) {
        pthread_mutex_lock(&s_lock);
        s_pause_request = false;
        pthread_cond_broadcast(&s_cond);
        pthread_mutex_unlock(&s_lock);
        pthread_mutex_lock(&s_present_lock);
        s_present_on = s_started;
        pthread_mutex_unlock(&s_present_lock);
        emudbg_resume();
        s_redraw = true;
    }
    pthread_mutex_unlock(&s_hold_lock);
}

bool emu_paused(void (*fn)(void *arg), void *arg)
{
    if (t_emulation_thread) {
        fn(arg);
        return true;
    }
    /* one at a time (recursive: a fn may call it again) */
    pthread_mutex_lock(&s_pause_lock);
    s_pause_depth++;
    hold_emulation();
    fn(arg);
    release_emulation();
    s_pause_depth--;
    pthread_mutex_unlock(&s_pause_lock);
    return true;
}

/* (inside emu_paused()) */
static void start_fn(void *arg)
{
    bool *ok = arg;
    *ok = M->start();
    s_started = *ok;
    if (*ok) {
        s_session_start = now_ns();
        emu_set_message(NULL);
    }
}

bool emu_restart(void)
{
    bool ok = false;
    if (!emu_paused(start_fn, &ok)) {
        return false;
    }
    if (ok) {
        launch_emulation();
    }
    return ok;
}

void emu_hold(void)
{
    hold_emulation();
}

void emu_release(void)
{
    release_emulation();
}

typedef struct {
    const int *before;
    bool ok;
} revert_t;

static void revert_fn(void *arg)
{
    revert_t *r = arg;
    start_fn(&r->ok);
    if (!r->ok) {
        EMU_LOGW(TAG, "can't start so: the choices as they were");
        for (int i = 0; i < M->choice_count && i < MAX_LIST; i++) {
            M->choices[i].set(r->before[i]);
        }
        start_fn(&r->ok);
    }
}

bool emu_restart_or_revert(const int *before)
{
    revert_t r = { before, false };
    emu_paused(revert_fn, &r);
    if (s_started) {
        launch_emulation();
    }
    return r.ok;
}

typedef struct {
    int row, index;             /* emu_choose() */
    int drive;                  /* emu_take_offer() */
    bool done;
} change_t;

/* Settings changed by fn, then a restart; the old choices back if it
 * can't start (as the boards' setup screen)
 */
static void change_and_restart(void (*change)(change_t *c), change_t *c)
{
    int before[MAX_LIST];
    for (int i = 0; i < M->choice_count && i < MAX_LIST; i++) {
        before[i] = M->choices[i].get();
    }
    change(c);
    if (!c->done || !s_started) {
        return;
    }
    bool ok = false;
    start_fn(&ok);
    if (!ok) {
        EMU_LOGW(TAG, "can't start so: the choices as they were");
        for (int i = 0; i < M->choice_count && i < MAX_LIST; i++) {
            M->choices[i].set(before[i]);
        }
        start_fn(&ok);
    }
}

static void choose(change_t *c)
{
    M->choices[c->row].set(c->index);
    c->done = true;
}

static void choose_fn(void *arg)
{
    change_and_restart(choose, arg);
}

bool emu_choose(int row, int index)
{
    if (row < 0 || row >= M->choice_count || index < 0) {
        return false;
    }
    const emu_choice_t *ch = &M->choices[row];
    const char *const *names = M->choice_names ? M->choice_names(row) : NULL;
    names = names ? names : ch->names;
    int n = 0;
    while (names[n] && names[n][0]) {
        n++;
    }
    if (index >= n) {
        return false;
    }
    if (ch->live) {
        ch->set(index);
        return true;
    }
    if (!s_started) {
        /* not running (it couldn't start): try with the new choice */
        ch->set(index);
        emu_restart();
        return true;
    }
    change_t c = { .row = row, .index = index };
    emu_paused(choose_fn, &c);
    return s_started;
}

static void take_offer(change_t *c)
{
    if (disks_offer(c->drive) != NULL) {
        disks_config()->take_offer(c->drive);
        c->done = true;
    }
}

static void offer_fn(void *arg)
{
    change_and_restart(take_offer, arg);
}

bool emu_take_offer(int drive)
{
    change_t c = { .drive = drive };
    return emu_paused(offer_fn, &c) && c.done;
}

/* ---- The picture ---- */

static SDL_Window *s_window;
static SDL_Renderer *s_renderer;
static SDL_Texture *s_texture;
static emu_screen_t s_mode;
static uint16_t *s_pixels;              /* the picture as last drawn */
static pthread_mutex_t s_pixels_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t s_signature;
static bool s_have_picture;
static atomic_uint s_pictures;          /* drawn into the window */

/* The View menu's scale (2026-12-17, the user's request): 1, 2, 4 or 8
 * window points a pixel of the machine's picture, exact (square pixels,
 * not the monitor's aspect), the window following the machine's modes; 0
 * the window's own size (dragged, or never chosen), the picture fitted in
 * the machine's aspect as before. Kept for each program (settings
 * "window", "<program>_scale"), as Smooth Picture.
 */
static int s_scale;
static bool s_smooth;                   /* filtered whatever the machine says */
static char s_prog[64] = "sdlemu";
static int s_asked_w, s_asked_h;        /* the size last set (points): another one is the user's */
static int s_scaled_w, s_scaled_h;      /* the picture it was set for */
static bool s_rescale;                  /* the window's size to set again (main thread) */
static uint64_t s_resize_ours_until;    /* resizes before this are ours (or full screen's) */

static void texture_scale_mode(const emu_screen_t *mode)
{
    if (s_texture == NULL) {
        return;
    }
    bool sharp = !s_smooth && M->scale == EMU_SCALE_NEAREST && !mode->smooth;
#if SDL_VERSION_ATLEAST(3, 4, 0)
    if (!sharp || !SDL_SetTextureScaleMode(s_texture, SDL_SCALEMODE_PIXELART))
#endif
        SDL_SetTextureScaleMode(s_texture, sharp ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
}

static void make_texture(const emu_screen_t *mode)
{
    if (s_texture) {
        SDL_DestroyTexture(s_texture);
    }
    s_texture = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, mode->width,
                                  mode->height);
    if (s_texture == NULL) {
        EMU_LOGE(TAG, "no texture: %s", SDL_GetError());
        return;
    }
    texture_scale_mode(mode);
}

static int shown_width(int *sx);

/* A new picture into the texture if the machine's changed; true if so */
static bool update_picture(void)
{
    bool changed = false;
    pthread_mutex_lock(&s_present_lock);
    if (s_present_on) {
        /* The signature first, as the boards' presenter: it can choose the
         * frame that screen_mode() and render_line() then describe (the
         * Archimedes pins its latest): a mode read before it was the last
         * frame's, and a frame of another width overran the pixels
         */
        uint32_t sig = M->screen_signature();
        emu_screen_t mode = { 0 };
        M->screen_mode(&mode);
        if (mode.width > 0 && mode.height > 0) {
            if (mode.width != s_mode.width || mode.height != s_mode.height || mode.smooth != s_mode.smooth ||
                s_texture == NULL) {
                pthread_mutex_lock(&s_pixels_lock);
                free(s_pixels);
                s_pixels = calloc((size_t)mode.width * mode.height, sizeof(uint16_t));
                pthread_mutex_unlock(&s_pixels_lock);
                make_texture(&mode);
                s_have_picture = false;
            }
            s_mode = mode;
            int sx, sw = shown_width(&sx);
            if (sw != s_scaled_w || mode.height != s_scaled_h) {
                s_rescale = true;
            }
            if ((!s_have_picture || sig != s_signature) && s_pixels && s_texture) {
                pthread_mutex_lock(&s_pixels_lock);
                for (int y = 0; y < mode.height; y++) {
                    M->render_line(y, s_pixels + (size_t)y * mode.width);
                }
                pthread_mutex_unlock(&s_pixels_lock);
                SDL_UpdateTexture(s_texture, NULL, s_pixels, mode.width * 2);
                s_signature = sig;
                s_have_picture = true;
                changed = true;
            }
        }
    }
    pthread_mutex_unlock(&s_present_lock);
    return changed;
}

/* The columns of the picture shown (src_x, src_w) */
static int shown_width(int *sx)
{
    if (s_mode.src_w > 0 && s_mode.src_x + s_mode.src_w <= s_mode.width) {
        *sx = s_mode.src_x;
        return s_mode.src_w;
    }
    *sx = 0;
    return s_mode.width;
}

/* Where the picture goes in ww x wh pixels: with a scale, its own pixels
 * square, a whole number of window pixels each where it fits; else the
 * machine's aspect (view_width at 600 lines, or view_w x view_h), as large
 * as fits
 */
static void picture_rect(int ww, int wh, SDL_FRect *src, SDL_FRect *dst)
{
    int sx;
    int sw = shown_width(&sx);
    double aspect = (s_mode.view_w > 0 && s_mode.view_h > 0) ? (double)s_mode.view_w / s_mode.view_h
                                                              : M->view_width / 600.0 * sw / s_mode.width;
    if (s_scale > 0 && sw > 0 && s_mode.height > 0) {
        aspect = (double)sw / s_mode.height;
        int n = (int)fmin((double)ww / sw, (double)wh / s_mode.height);
        if (n >= 1) {
            double w = (double)sw * n, h = (double)s_mode.height * n;
            *src = (SDL_FRect){ (float)sx, 0, (float)sw, (float)s_mode.height };
            *dst = (SDL_FRect){ floorf((ww - (float)w) / 2), floorf((wh - (float)h) / 2), (float)w, (float)h };
            return;
        }
    }
    double w = wh * aspect, h = wh;
    if (w > ww) {
        w = ww;
        h = ww / aspect;
    }
    *src = (SDL_FRect){ (float)sx, 0, (float)sw, (float)s_mode.height };
    *dst = (SDL_FRect){ floorf((ww - (float)w) / 2), floorf((wh - (float)h) / 2), floorf((float)w), floorf((float)h) };
}

/* Text in SDL's 8 x 8 font, wrapped, at twice its size */
static void draw_text(const char *text, int ww, int wh)
{
    const int scale = 2, cols = ww / (8 * scale) - 4;
    if (cols < 10) {
        return;
    }
    char lines[16][256];
    int n = 0;
    const char *p = text;
    while (*p && n < 16) {
        int len = (int)strlen(p);
        if (len > cols) {
            len = cols;
            while (len > 0 && p[len] != ' ') {
                len--;
            }
            if (len == 0) {
                len = cols;
            }
        }
        snprintf(lines[n++], sizeof(lines[0]), "%.*s", len, p);
        p += len;
        while (*p == ' ') {
            p++;
        }
    }
    SDL_SetRenderScale(s_renderer, scale, scale);
    SDL_SetRenderDrawColor(s_renderer, 255, 255, 255, 255);
    float y = (wh / scale - n * 12) / 2.0f;
    for (int i = 0; i < n; i++, y += 12) {
        float x = (ww / scale - (float)strlen(lines[i]) * 8) / 2.0f;
        SDL_RenderDebugText(s_renderer, x, y, lines[i]);
    }
    SDL_SetRenderScale(s_renderer, 1, 1);
}

/* The picture (or the message) into the renderer, not shown yet */
static void draw_contents(void)
{
    int ww, wh;
    SDL_GetRenderOutputSize(s_renderer, &ww, &wh);
    SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
    SDL_RenderClear(s_renderer);
    int bar = menubar_height();         /* (the drawn menu bar's strip at the top) */
    wh -= bar;
    if (s_have_picture && s_texture && s_started) {
        SDL_FRect src, dst;
        picture_rect(ww, wh, &src, &dst);
        dst.y += bar;
        SDL_RenderTexture(s_renderer, s_texture, &src, &dst);
        s_pictures++;
    }
    char message[sizeof(s_message)];
    pthread_mutex_lock(&s_info_lock);
    snprintf(message, sizeof(message), "%s", s_message);
    pthread_mutex_unlock(&s_info_lock);
    if (message[0] && !s_started) {
        draw_text(message, ww, wh);
    }
    menubar_draw(ww);
}

static void draw(void)
{
    s_redraw = false;
    draw_contents();
    SDL_RenderPresent(s_renderer);
}

/* The setup screen below the drawn menu bar (all of the window without it) */
static void draw_ui(void)
{
    int ww, wh, bar = menubar_height();
    SDL_GetRenderOutputSize(s_renderer, &ww, &wh);
    if (bar > 0) {
        SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
        SDL_RenderClear(s_renderer);
        SDL_Rect below = { 0, bar, ww, wh - bar };
        SDL_SetRenderViewport(s_renderer, &below);
    }
    ui_draw(ww, wh - bar);
    if (bar > 0) {
        SDL_SetRenderViewport(s_renderer, NULL);
        menubar_draw(ww);
    }
}

/* The window's first size, and the setup screen's: view_width x 600 times
 * -s (and the drawn menu bar), within the display
 */
static void default_size(SDL_DisplayID display, int *w, int *h)
{
    double aspect = M->view_width / 600.0;
    *h = (int)lround(600 * opt.scale);
    *w = (int)lround(*h * aspect);
    SDL_Rect usable;
    if (display && SDL_GetDisplayUsableBounds(display, &usable) && (*w > usable.w || *h > usable.h) &&
        usable.w > 0 && usable.h > 0) {
        double f = fmin((double)usable.w / *w, (double)usable.h / *h) * 0.95;
        *w = (int)(*w * f);
        *h = (int)(*h * f);
    }
    *h += menubar_points();
}

static bool window_free(void)
{
    return (SDL_GetWindowFlags(s_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED)) == 0;
}

/* The window to w x h points (the scale's or the setup screen's): kept on
 * the display, the resizes that follow taken as ours
 */
static void set_window_size(int w, int h)
{
    s_asked_w = w;
    s_asked_h = h;
    int cw, ch;
    SDL_GetWindowSize(s_window, &cw, &ch);
    if (cw == w && ch == h) {
        return;
    }
    s_resize_ours_until = now_ns() + 1500000000ull;
    SDL_SetWindowSize(s_window, w, h);
    SDL_Rect usable;
    int x, y, top = 0, left = 0, bottom = 0, right = 0;
    SDL_DisplayID display = SDL_GetDisplayForWindow(s_window);
    if (display && SDL_GetDisplayUsableBounds(display, &usable) && SDL_GetWindowPosition(s_window, &x, &y)) {
        SDL_GetWindowBordersSize(s_window, &top, &left, &bottom, &right);
        int nx = x, ny = y;
        if (nx + w + right > usable.x + usable.w) {
            nx = usable.x + usable.w - w - right;
        }
        if (ny + h + bottom > usable.y + usable.h) {
            ny = usable.y + usable.h - h - bottom;
        }
        nx = nx < usable.x + left ? usable.x + left : nx;
        ny = ny < usable.y + top ? usable.y + top : ny;
        if (nx != x || ny != y) {
            SDL_SetWindowPosition(s_window, nx, ny);
        }
    }
}

/* The window at the scale for the picture shown (main thread): its pixels
 * times the scale in window points, plus the drawn bar; shrunk in its
 * shape to what the display has room for
 */
static void apply_scale(void)
{
    int sx, sw = shown_width(&sx), sh = s_mode.height;
    if (!s_have_picture || sw <= 0 || sh <= 0) {
        return;
    }
    s_scaled_w = sw;
    s_scaled_h = sh;
    if (s_scale <= 0 || ui_is_open() || !window_free()) {
        return;
    }
    int bar = menubar_points();
    double w = (double)sw * s_scale, h = (double)sh * s_scale;
    SDL_Rect usable;
    SDL_DisplayID display = SDL_GetDisplayForWindow(s_window);
    if (display && SDL_GetDisplayUsableBounds(display, &usable) && usable.w > 0 && usable.h > bar) {
        int top = 0, left = 0, bottom = 0, right = 0;
        SDL_GetWindowBordersSize(s_window, &top, &left, &bottom, &right);
        double room_w = usable.w - left - right, room_h = usable.h - top - bottom - bar;
        if (w > room_w || h > room_h) {
            double f = fmin(room_w / w, room_h / h);
            w *= f;
            h *= f;
        }
    }
    set_window_size((int)w, (int)h + bar);
}

static void save_window_settings(void)
{
    char key[96];
    snprintf(key, sizeof(key), "%s_scale", s_prog);
    emu_setting_set_int("window", key, s_scale);
    snprintf(key, sizeof(key), "%s_smooth", s_prog);
    emu_setting_set_int("window", key, s_smooth);
}

static void set_scale(int n)
{
    s_scale = n;
    save_window_settings();
    s_redraw = true;
    if (n <= 0) {
        return;
    }
    if (SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN) {
        SDL_SetWindowFullscreen(s_window, false);       /* (the scale once it's left) */
    } else if (SDL_GetWindowFlags(s_window) & SDL_WINDOW_MAXIMIZED) {
        SDL_RestoreWindow(s_window);
    }
    s_rescale = true;
}

/* The setup screen gets at least the window's first size (its 1024 x 600
 * canvas unreadable in a 1x window of 320 x 200); the scale's again after it
 */
static void size_for_setup(void)
{
    if (s_scale <= 0 || !window_free()) {
        return;
    }
    int dw, dh, cw, ch;
    default_size(SDL_GetDisplayForWindow(s_window), &dw, &dh);
    SDL_GetWindowSize(s_window, &cw, &ch);
    if (cw < dw || ch < dh) {
        set_window_size(cw > dw ? cw : dw, ch > dh ? ch : dh);
    } else {
        s_asked_w = cw;
        s_asked_h = ch;
    }
}

typedef struct {
    uint16_t *pixels;
    int width, height;
} shot_t;

/* (inside emu_paused()) */
static void shot_fn(void *arg)
{
    shot_t *shot = arg;
    emu_screen_t mode = { 0 };
    if (!s_started) {
        return;
    }
    /* the presenter's lock: its screen_signature() can choose another
     * frame (of another width) between the mode and the lines
     */
    pthread_mutex_lock(&s_present_lock);
    M->screen_mode(&mode);
    if (mode.width > 0 && mode.height > 0) {
        shot->pixels = malloc((size_t)mode.width * mode.height * sizeof(uint16_t));
    }
    if (shot->pixels) {
        shot->width = mode.width;
        shot->height = mode.height;
        for (int y = 0; y < mode.height; y++) {
            M->render_line(y, shot->pixels + (size_t)y * mode.width);
        }
    }
    pthread_mutex_unlock(&s_present_lock);
}

/* <data>/screenshots/<machine><kind>-<n>.png, the next free n */
static void shot_name(const char *kind, char *name, size_t len)
{
    char dir[1100];
    snprintf(dir, sizeof(dir), "%s/screenshots", s_data_dir);
    mkdir(dir, 0755);
    char machine[64];
    snprintf(machine, sizeof(machine), "%s", M->short_name ? M->short_name : "machine");
    for (char *p = machine; *p; p++) {
        *p = (*p >= 'A' && *p <= 'Z') ? *p + 32 : (*p == ' ' || *p == '/') ? '-' : *p;
    }
    struct stat st;
    for (int n = 1; n < 100000; n++) {
        snprintf(name, len, "%s/%s%s-%04d.png", dir, machine, kind, n);
        if (stat(name, &st) != 0) {
            break;
        }
    }
}

const char *emu_short_path(const char *path, char *buf, size_t len)
{
    const char *home = getenv("HOME");
    size_t n = home ? strlen(home) : 0;
    if (n > 1 && strncmp(path, home, n) == 0 && (path[n] == '/' || path[n] == 0)) {
        snprintf(buf, len, "~%s", path + n);
    } else {
        snprintf(buf, len, "%s", path);
    }
    return buf;
}

/* ---- The window as a picture (the console's "window") ---- */

typedef struct {
    const char *path;
    bool ok, done;
} window_shot_t;

static pthread_mutex_t s_wshot_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_wshot_cond = PTHREAD_COND_INITIALIZER;

/* (the main thread) */
static void window_shot(window_shot_t *w)
{
    if (ui_is_open()) {
        draw_ui();
    } else {
        draw_contents();
    }
    SDL_Surface *s = SDL_RenderReadPixels(s_renderer, NULL);
    SDL_Surface *rgb = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGB24) : NULL;
    bool ok = rgb && emu_write_png_rgb(w->path, rgb->pixels, rgb->w, rgb->h, rgb->pitch);
    SDL_DestroySurface(rgb);
    SDL_DestroySurface(s);
    SDL_RenderPresent(s_renderer);
    pthread_mutex_lock(&s_wshot_lock);
    w->ok = ok;
    w->done = true;
    pthread_cond_broadcast(&s_wshot_cond);
    pthread_mutex_unlock(&s_wshot_lock);
}

static Uint32 s_ui_event;

bool emu_window_shot(const char *path, char *made, size_t len)
{
    char name[1200];
    if (path == NULL || path[0] == 0) {
        shot_name("-window", name, sizeof(name));
        path = name;
    }
    window_shot_t w = { path, false, false };
    SDL_Event e = { .type = s_ui_event };
    e.user.code = 3;
    e.user.data1 = &w;
    if (!SDL_PushEvent(&e)) {
        return false;
    }
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 5;
    pthread_mutex_lock(&s_wshot_lock);
    while (!w.done) {
        if (pthread_cond_timedwait(&s_wshot_cond, &s_wshot_lock, &until) != 0) {
            break;
        }
    }
    bool done = w.done, ok = w.ok;
    pthread_mutex_unlock(&s_wshot_lock);
    if (!done) {
        /* the main thread still has it: it mustn't write into this frame */
        EMU_LOGE(TAG, "the window didn't answer: quitting would be safest");
        return false;
    }
    if (made) {
        snprintf(made, len, "%s", ok ? path : "");
    }
    return ok;
}

bool emu_screenshot(const char *path, char *made, size_t len)
{
    char name[1200];
    if (path == NULL || path[0] == 0) {
        shot_name("", name, sizeof(name));
        path = name;
    }
    /* From the machine itself, held between frames: the picture as it is now
     * (the window's may be behind: over X forwarding each one is a trip)
     */
    shot_t shot = { 0 };
    emu_paused(shot_fn, &shot);
    bool ok = shot.pixels && emu_write_png(path, shot.pixels, shot.width, shot.height);
    free(shot.pixels);
    if (made) {
        snprintf(made, len, "%s", ok ? path : "");
    }
    return ok;
}

/* ---- Input ---- */

static bool s_held[256];                /* HID usages down in the machine */
static bool s_kbd[256];                 /* ... held on the keyboard */
static uint8_t s_pad_keys[256];         /* ... by how many gamepads (gamepads below) */
static bool s_swallow[256];             /* a host key's release */
static bool s_grabbed;
static uint8_t s_buttons;
static float s_mouse_x, s_mouse_y;
/* Without SDL's relative mode (XQuartz: pi.sh turns XInput2 off, SDL's
 * read axes the server never sends; macOS: see RELATIVE_MODE): the
 * pointer hidden, held in the window and put back in its middle, the
 * motion from where it went.
 * Hidden by a cursor of one pixel at 1/255 opacity, not SDL_HideCursor():
 * MobaXterm's X server shows its arrow for a blank cursor (SDL's, XFixes's
 * too), beside the machine's own pointer; this one it takes, and draws
 * nothing
 */
static bool s_warping;
static bool s_warp_pending;             /* until motion from the middle */
static uint64_t s_warp_ns;
static float s_last_x, s_last_y;        /* the motion is measured from here */
static float s_from_x, s_from_y;        /* where the pointer was warped from */
static SDL_Cursor *s_faint_cursor;

/* Set again each time (from the default): a change, which XQuartz takes
 * when it has become the active application
 */
static void hide_pointer(void)
{
    if (s_faint_cursor == NULL) {
        SDL_Surface *s = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_ARGB8888);
        if (s != NULL) {
            SDL_FillSurfaceRect(s, NULL, 0);
            ((Uint32 *)s->pixels)[0] = 0x01000000;
            s_faint_cursor = SDL_CreateColorCursor(s, 0, 0);
            SDL_DestroySurface(s);
        }
    }
    if (s_faint_cursor != NULL) {
        SDL_SetCursor(SDL_GetDefaultCursor());
        SDL_SetCursor(s_faint_cursor);
    } else {
        SDL_ShowCursor();
        SDL_HideCursor();
    }
}

static void show_pointer(void)
{
    SDL_SetCursor(SDL_GetDefaultCursor());
    SDL_ShowCursor();
}

static void centre_pointer(float from_x, float from_y)
{
    int w, h;
    SDL_GetWindowSize(s_window, &w, &h);
    s_from_x = from_x;
    s_from_y = from_y;
    s_last_x = (float)(w / 2);
    s_last_y = (float)(h / 2);
    SDL_WarpMouseInWindow(s_window, s_last_x, s_last_y);
    s_warp_pending = true;
    s_warp_ns = now_ns();
}

/* SDL's relative mode on macOS (SDL 3.4.22, macOS 27.3, a Magic Mouse)
 * sent the first motion and then none while the mouse moved: 1 event in
 * 8 s, against 825 by warps (the machines' pointers stood still). macOS
 * grabs by warps always
 */
#ifdef __APPLE__
#define RELATIVE_MODE 0
#else
#define RELATIVE_MODE 1
#endif

static void grab(bool on)
{
    if (on == s_grabbed || (on && M->hid_mouse == NULL)) {
        return;
    }
    s_grabbed = on;
    if (on && (!RELATIVE_MODE || !SDL_SetWindowRelativeMouseMode(s_window, true))) {
        if (RELATIVE_MODE) {
            EMU_LOGI(TAG, "no relative mouse mode (%s): by warps", SDL_GetError());
        }
        s_warping = true;
        hide_pointer();
        SDL_SetWindowMouseGrab(s_window, true);
        float x, y;
        SDL_GetMouseState(&x, &y);
        centre_pointer(x, y);
    } else if (!on && s_warping) {
        s_warping = false;
        SDL_SetWindowMouseGrab(s_window, false);
        show_pointer();
    } else if (!on) {
        SDL_SetWindowRelativeMouseMode(s_window, false);
    }
    if (!on && s_buttons) {
        s_buttons = 0;
        M->hid_mouse(0, 0, 0);
    }
    s_redraw = true;
    EMU_LOGI(TAG, on ? "the mouse is the machine's (" HOST_KEYS "+G lets go)" : "the mouse is free");
}

/* A key down in the machine while the keyboard or a gamepad holds it */
static void key_sync(uint8_t u)
{
    bool down = s_kbd[u] || s_pad_keys[u] > 0;
    if (down != s_held[u]) {
        s_held[u] = down;
        if (M->hid_key) {
            M->hid_key(u, down);
        }
    }
}

/* The keyboard's keys up (the window lost the focus, the setup screen
 * opens), the mouse let go
 */
static void release_all(void)
{
    for (int u = 0; u < 256; u++) {
        if (s_kbd[u]) {
            s_kbd[u] = false;
            key_sync((uint8_t)u);
        }
    }
    grab(false);
}

static void insert_fn(void *arg)
{
    const char *path = arg;
    int drive = disks_drive_for(path);
    if (drive < 0) {
        EMU_LOGW(TAG, "no drive takes %s", path);
    } else if (!disks_insert(drive, path)) {
        EMU_LOGW(TAG, "%s didn't go into %s", path, disks_config()->drive_names[drive]);
    }
}

static void insert_file(const char *path)
{
    char full[DISKS_NAME_LEN];
    if (path[0] != '/') {
        char cwd[DISKS_NAME_LEN / 2];
        snprintf(full, sizeof(full), "%s/%s", getcwd(cwd, sizeof(cwd)) ? cwd : ".", path);
    } else {
        snprintf(full, sizeof(full), "%s", path);
    }
    if (M->disks == NULL || !disks_ready()) {
        EMU_LOGW(TAG, "the %s has no drives", M->short_name);
        return;
    }
    emu_paused(insert_fn, full);
}

void emu_toggle_fullscreen(void)
{
    bool on = (SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN) == 0;
    SDL_SetWindowFullscreen(s_window, on);
}

/* The setup screen open, or back to the machine */
static void ui_toggle(void)
{
    if (!ui_is_open()) {
        release_all();
        ui_open();
    } else {
        ui_close_to_machine();
    }
}


void emu_ui_click(int x, int y)
{
    SDL_Event e = { .type = s_ui_event };
    e.user.code = 1;
    e.user.data1 = (void *)(intptr_t)x;
    e.user.data2 = (void *)(intptr_t)y;
    SDL_PushEvent(&e);
}

void emu_ui_toggle(void)
{
    SDL_Event e = { .type = s_ui_event };
    e.user.code = 2;
    SDL_PushEvent(&e);
}

/* ---- The window's commands (the menus', the host keys') ---- */

int emu_drive_count(void)
{
    return M->disks && disks_ready() && disks_config() ? disks_config()->drives : 0;
}

static bool drive_ok(int drive)
{
    return drive >= 0 && drive < emu_drive_count();
}

/* A folder as a file: URL (spaces and the like escaped) */
static void open_folder(const char *path)
{
    char url[2400] = "file://";
    size_t n = strlen(url);
    for (const unsigned char *p = (const unsigned char *)path; *p && n + 4 < sizeof(url); p++) {
        if (*p <= ' ' || *p == '%' || *p == '#' || *p == '?' || *p >= 0x7F) {
            n += (size_t)snprintf(url + n, sizeof(url) - n, "%%%02X", *p);
        } else {
            url[n++] = (char)*p;
        }
    }
    url[n] = 0;
    if (!SDL_OpenURL(url)) {
        EMU_LOGW(TAG, "can't show %s: %s", path, SDL_GetError());
    }
}

typedef struct {
    int drive;
    emu_cmd_t cmd;
    const char *path;           /* CMD_INSERT's */
} disk_op_t;

/* (inside emu_paused()) */
static void disk_op(void *arg)
{
    disk_op_t *op = arg;
    char made[DISKS_NAME_LEN];
    const char *drive_name = disks_config()->drive_names[op->drive];
    if (op->cmd == CMD_EJECT) {
        disks_eject(op->drive);
    } else if (op->cmd == CMD_NEW_DISK) {
        if (disks_create(op->drive, disks_default_size(op->drive), made, sizeof(made))) {
            EMU_LOGI(TAG, "%s%s a new blank disk, %s", drive_name, emu_drive_colon(drive_name), made);
        }
    } else if (!disks_insert(op->drive, op->path)) {
        EMU_LOGW(TAG, "%s didn't go into %s", op->path, drive_name);
        emu_set_message("That image didn't go into the drive: see the log.");
    }
}

/* The file dialog's answer (any thread): through the main thread's events */
static void insert_chosen(void *userdata, const char *const *files, int filter)
{
    if (files != NULL && files[0] == NULL) {
        return;                         /* cancelled */
    }
    if (files == NULL) {
        EMU_LOGI(TAG, "no file dialog (%s): the setup screen's list", SDL_GetError());
    }
    SDL_Event e = { .type = s_ui_event };
    e.user.code = 6;
    e.user.data1 = files ? strdup(files[0]) : NULL;
    e.user.data2 = userdata;
    SDL_PushEvent(&e);
}

static void insert_dialog(int drive)
{
    grab(false);
    char folder[DISKS_NAME_LEN];
    snprintf(folder, sizeof(folder), disks_cart_drive(drive) ? "%s/roms/" : "%s/", disks_folder());
    SDL_ShowOpenFileDialog(insert_chosen, (void *)(intptr_t)drive, s_window, NULL, 0, folder, false);
}

bool emu_command_enabled(emu_cmd_t cmd, int drive)
{
    switch (cmd) {
    case CMD_RESET:
    case CMD_SCREENSHOT:
    case CMD_WARP:
        return s_started;
    case CMD_FREE_MOUSE:
        return s_grabbed;
    case CMD_WEB:
        return opt.web_port > 0;
    case CMD_INSERT:
        return drive_ok(drive);
    case CMD_EJECT:
        return drive_ok(drive) && disks_name(drive) != NULL;
    case CMD_NEW_DISK: {
        const disks_config_t *d = disks_config();
        return drive_ok(drive) && d->create && (d->takes_blank == NULL || d->takes_blank(drive));
    }
    case CMD_NONE:
        return false;
    default:
        return true;
    }
}

bool emu_command_checked(emu_cmd_t cmd, int drive)
{
    switch (cmd) {
    case CMD_SCALE_1: return s_scale == 1;
    case CMD_SCALE_2: return s_scale == 2;
    case CMD_SCALE_4: return s_scale == 4;
    case CMD_SCALE_8: return s_scale == 8;
    case CMD_FULLSCREEN: return s_window && (SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN) != 0;
    case CMD_SMOOTH: return s_smooth;
    case CMD_SETUP: return ui_is_open();
    case CMD_WARP: return s_warp;
    default: return false;
    }
}

/* (main thread) */
void emu_command(emu_cmd_t cmd, int drive)
{
    char made[1200];
    if (!emu_command_enabled(cmd, drive)) {
        return;
    }
    switch (cmd) {
    case CMD_OPEN_FOLDER:
        open_folder(M->disks && disks_ready() ? disks_folder() : s_data_dir);
        break;
    case CMD_EXIT:
        emu_quit();
        break;
    case CMD_SCALE_1: set_scale(1); break;
    case CMD_SCALE_2: set_scale(2); break;
    case CMD_SCALE_4: set_scale(4); break;
    case CMD_SCALE_8: set_scale(8); break;
    case CMD_FULLSCREEN:
        emu_toggle_fullscreen();
        break;
    case CMD_SMOOTH:
        s_smooth = !s_smooth;
        save_window_settings();
        texture_scale_mode(&s_mode);
        s_redraw = true;
        break;
    case CMD_SETUP:
        ui_toggle();
        break;
    case CMD_WEB: {
        char url[64];
        snprintf(url, sizeof(url), "http://localhost:%d/", opt.web_port);
        if (!SDL_OpenURL(url)) {
            EMU_LOGW(TAG, "can't open %s: %s", url, SDL_GetError());
        }
        break;
    }
    case CMD_RESET:
        emu_request_reset();
        break;
    case CMD_WARP:
        emu_set_warp(!s_warp);
        break;
    case CMD_SCREENSHOT:
        if (emu_screenshot(NULL, made, sizeof(made))) {
            EMU_LOGI(TAG, "screenshot %s", made);
        }
        break;
    case CMD_FREE_MOUSE:
        grab(false);
        break;
    case CMD_INSERT:
        insert_dialog(drive);
        break;
    case CMD_EJECT:
    case CMD_NEW_DISK: {
        disk_op_t op = { drive, cmd, NULL };
        emu_paused(disk_op, &op);
        ui_touch();
        break;
    }
    default:
        break;
    }
}

/* A left click at window point (x, y), through the main thread's events
 * as the mouse's would come (the console's click: the drawn menu bar)
 */
void emu_window_click(int x, int y)
{
    SDL_Event e = { .type = s_ui_event };
    e.user.code = 7;
    e.user.data1 = (void *)(intptr_t)x;
    e.user.data2 = (void *)(intptr_t)y;
    SDL_PushEvent(&e);
}

void emu_command_async(emu_cmd_t cmd, int drive)
{
    SDL_Event e = { .type = s_ui_event };
    e.user.code = 5;
    e.user.data1 = (void *)(intptr_t)cmd;
    e.user.data2 = (void *)(intptr_t)drive;
    SDL_PushEvent(&e);
}

/* HOST_KEYS+<key> (Ctrl+Alt, Ctrl+Cmd on macOS): the window's own keys, not
 * the machine's (the menus' items with keys too)
 */
static bool host_key(SDL_Scancode sc)
{
    switch (sc) {
    case SDL_SCANCODE_F:
    case SDL_SCANCODE_RETURN:
        emu_toggle_fullscreen();
        return true;
    case SDL_SCANCODE_M:
        ui_toggle();
        return true;
    case SDL_SCANCODE_G:
        grab(false);
        return true;
    case SDL_SCANCODE_W:
        emu_set_warp(!s_warp);
        return true;
    case SDL_SCANCODE_S:
        emu_command(CMD_SCREENSHOT, 0);
        return true;
    case SDL_SCANCODE_R:
        emu_request_reset();
        return true;
    case SDL_SCANCODE_Q:
        emu_quit();
        return true;
    case SDL_SCANCODE_1: set_scale(1); return true;
    case SDL_SCANCODE_2: set_scale(2); return true;
    case SDL_SCANCODE_4: set_scale(4); return true;
    case SDL_SCANCODE_8: set_scale(8); return true;
    default:
        return false;
    }
}

/* HOST_KEYS+<key> is the window's, else the setup screen's while it's open,
 * else the machine's
 */
static void key_event(const SDL_Event *e)
{
    const SDL_KeyboardEvent *k = &e->key;
    SDL_Scancode sc = k->scancode;
    if (sc <= 0 || sc >= 256) {
        return;
    }
    if (!k->down && s_swallow[sc]) {
        s_swallow[sc] = false;
        return;
    }
    if (k->down && !k->repeat && (k->mod & SDL_KMOD_CTRL) && (k->mod & HOST_MOD) && host_key(sc)) {
        s_swallow[sc] = true;
        return;
    }
    if (ui_is_open()) {
        ui_event(e);
        return;
    }
    if (k->repeat || M->hid_key == NULL || s_kbd[sc] == k->down) {
        return;
    }
    s_kbd[sc] = k->down;
    key_sync((uint8_t)sc);
}

static void mouse_button(const SDL_MouseButtonEvent *b)
{
    if (M->hid_mouse == NULL) {
        return;
    }
    if (!s_grabbed) {
        if (b->down && b->button == SDL_BUTTON_LEFT && s_started) {
            grab(true);
        }
        return;
    }
    uint8_t bit = b->button == SDL_BUTTON_LEFT ? 1 : b->button == SDL_BUTTON_RIGHT ? 2
                : b->button == SDL_BUTTON_MIDDLE ? 4 : 0;
    s_buttons = b->down ? s_buttons | bit : s_buttons & ~bit;
    M->hid_mouse(0, 0, s_buttons);
}

static void mouse_motion(const SDL_MouseMotionEvent *m)
{
    if (!s_grabbed || M->hid_mouse == NULL) {
        return;
    }
    float xrel = m->xrel, yrel = m->yrel;
    if (s_warping) {
        if (s_warp_pending) {
            if (fabsf(m->x - s_last_x) <= 1 && fabsf(m->y - s_last_y) <= 1) {
                return;                 /* the warp's own: in the X server, on the screen? */
            }
            if (hypotf(m->x - s_from_x, m->y - s_from_y) < hypotf(m->x - s_last_x, m->y - s_last_y)) {
                /* Motion from where the pointer was: from before the warp
                 * (over the network it comes even after the warp's own),
                 * or the pointer on the screen stayed there (XQuartz moves
                 * and hides it only as the active application, and the
                 * click that made it that came first): then again
                 */
                if (now_ns() - s_warp_ns > 200000000ull) {
                    hide_pointer();
                    centre_pointer(m->x, m->y);
                }
                return;
            }
            s_warp_pending = false;
        }
        xrel = m->x - s_last_x;
        yrel = m->y - s_last_y;
        s_last_x = m->x;
        s_last_y = m->y;
        int w, h;
        SDL_GetWindowSize(s_window, &w, &h);
        if (m->x < w / 4 || m->x > w * 3 / 4 || m->y < h / 4 || m->y > h * 3 / 4) {
            centre_pointer(m->x, m->y);
        }
    }
    s_mouse_x += xrel;
    s_mouse_y += yrel;
    int dx = (int)s_mouse_x, dy = (int)s_mouse_y;
    s_mouse_x -= dx;
    s_mouse_y -= dy;
    if (dx || dy) {
        M->hid_mouse(dx, dy, s_buttons);
    }
}

/* ---- Gamepads ----
 *
 * SDL's gamepads (its database names the buttons of most): the first
 * plugged in is pad 0, the next pad 1 (an unplugged pad's number goes to
 * the next one plugged in). The d-pad or the left stick are the directions,
 * A and X fire, B and Y the second fire, for the machine's gamepad(); Start
 * and Back are Return and Space. A machine without joysticks gets keys
 * instead (gamepad() NULL; emu.h), or the keys its gamepad_keys name.
 * Keys a pad holds count with the keyboard's (key_sync()): up when neither
 * holds them. Released while the setup screen is open.
 * SDL sends a pad's events only while the window has the focus (and the
 * pad's buttons go up when it loses it); headless always.
 */
#define PAD_HALF        16384           /* the stick's directions: past half way */
#define PAD_DEAD        4096            /* x and y: 0 inside this */
enum { PAD_START = 0x40, PAD_BACK = 0x80 };

static struct {
    SDL_Gamepad *g;                     /* NULL: a free number */
    SDL_JoystickID id;
    char name[64];
    emu_pad_t state;                    /* as read: EMU_PAD_*, PAD_START, PAD_BACK */
    emu_pad_t sent;                     /* as the machine has it */
    uint8_t keys;                       /* state.buttons whose keys it holds */
} s_pads[EMU_PADS];
static pthread_mutex_t s_pads_lock = PTHREAD_MUTEX_INITIALIZER;     /* names for the console's i */
/* The console's pads (`pad`): SDL's virtual gamepads, plugged in as SDL's own */
static SDL_Joystick *s_vpads[EMU_PADS];

/* HID usages for EMU_PAD_* bits, PAD_START, PAD_BACK: [0] a machine with
 * joysticks, [1] without
 */
static const uint8_t pad_usages[2][8] = {
    { 0, 0, 0, 0, 0, 0, 0x28, 0x2C },                   /* Start Return, Back Space */
    { 0x52, 0x51, 0x50, 0x4F, 0x2C, 0x28, 0x28, 0x29 }, /* cursor keys, Space, Return, Return, Escape */
};

static int16_t pad_axis(SDL_Gamepad *g, SDL_GamepadAxis axis)
{
    int v = SDL_GetGamepadAxis(g, axis);
    int a = v < 0 ? -v : v;
    if (a < PAD_DEAD) {
        return 0;
    }
    a = (a > 32767 ? 32767 : a) - PAD_DEAD;
    a = a * 32767 / (32767 - PAD_DEAD);
    return (int16_t)(v < 0 ? -a : a);
}

static void pad_read(int i)
{
    SDL_Gamepad *g = s_pads[i].g;
    emu_pad_t p = { 0 };
    int x = pad_axis(g, SDL_GAMEPAD_AXIS_LEFTX), y = pad_axis(g, SDL_GAMEPAD_AXIS_LEFTY);
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) {
        x = -32767;
    } else if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) {
        x = 32767;
    }
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP)) {
        y = -32767;
    } else if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) {
        y = 32767;
    }
    p.x = (int16_t)x;
    p.y = (int16_t)y;
    p.buttons = (y <= -PAD_HALF ? EMU_PAD_UP : 0) | (y >= PAD_HALF ? EMU_PAD_DOWN : 0) |
                (x <= -PAD_HALF ? EMU_PAD_LEFT : 0) | (x >= PAD_HALF ? EMU_PAD_RIGHT : 0);
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_WEST)) {
        p.buttons |= EMU_PAD_FIRE;
    }
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_NORTH)) {
        p.buttons |= EMU_PAD_FIRE2;
    }
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_START)) {
        p.buttons |= PAD_START;
    }
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_BACK)) {
        p.buttons |= PAD_BACK;
    }
    s_pads[i].state = p;
}

/* Pad i to the machine as it is now (released: unplugged, or the setup
 * screen open)
 */
static void pad_send(int i)
{
    emu_pad_t p = { 0 };
    if (s_pads[i].g != NULL && !ui_is_open()) {
        p = s_pads[i].state;
    }
    const uint8_t *usages = M->gamepad_keys ? M->gamepad_keys : pad_usages[M->gamepad == NULL];
    uint8_t keys = 0;
    for (int b = 0; b < 8; b++) {
        if ((p.buttons >> b & 1) && usages[b]) {
            keys |= (uint8_t)(1u << b);
        }
    }
    uint8_t changed = keys ^ s_pads[i].keys;
    s_pads[i].keys = keys;
    for (int b = 0; b < 8; b++) {
        if (changed >> b & 1) {
            uint8_t u = usages[b];
            if (keys >> b & 1) {
                s_pad_keys[u]++;
            } else {
                s_pad_keys[u]--;
            }
            key_sync(u);
        }
    }
    if (M->gamepad != NULL) {
        p.buttons &= EMU_PAD_UP | EMU_PAD_DOWN | EMU_PAD_LEFT | EMU_PAD_RIGHT | EMU_PAD_FIRE | EMU_PAD_FIRE2;
        emu_pad_t *s = &s_pads[i].sent;
        if (p.buttons != s->buttons || p.x != s->x || p.y != s->y) {
            *s = p;
            M->gamepad(i, &p);
        }
    }
}

/* Every pad again (the setup screen opened or closed) */
static void pads_send(void)
{
    for (int i = 0; i < EMU_PADS; i++) {
        pad_send(i);
    }
}

static int pad_find(SDL_JoystickID id)
{
    for (int i = 0; i < EMU_PADS; i++) {
        if (s_pads[i].g != NULL && s_pads[i].id == id) {
            return i;
        }
    }
    return -1;
}

static void pad_added(SDL_JoystickID id)
{
    if (pad_find(id) >= 0) {
        return;
    }
    int i = 0;
    while (i < EMU_PADS && s_pads[i].g != NULL) {
        i++;
    }
    const char *name = SDL_GetGamepadNameForID(id);
    if (i == EMU_PADS) {
        EMU_LOGW(TAG, "gamepad %s: there are %d already", name ? name : "?", EMU_PADS);
        return;
    }
    SDL_Gamepad *g = SDL_OpenGamepad(id);
    if (g == NULL) {
        EMU_LOGW(TAG, "gamepad %s: %s", name ? name : "?", SDL_GetError());
        return;
    }
    SDL_SetGamepadPlayerIndex(g, i);
    pthread_mutex_lock(&s_pads_lock);
    s_pads[i].g = g;
    s_pads[i].id = id;
    /* the joystick's name: the gamepad's is its mapping's, one for pads alike */
    const char *jname = SDL_GetJoystickName(SDL_GetGamepadJoystick(g));
    snprintf(s_pads[i].name, sizeof(s_pads[i].name), "%s", jname ? jname : name ? name : "?");
    pthread_mutex_unlock(&s_pads_lock);
    EMU_LOGI(TAG, "pad %d: %s (%s)", i, s_pads[i].name, M->gamepad ? "a joystick" : "keys");
    pad_read(i);
    s_pads[i].sent.buttons = 0xFF;      /* the machine told once, at rest too (the IIGS: a joystick there) */
    pad_send(i);
}

static void pad_removed(SDL_JoystickID id)
{
    int i = pad_find(id);
    if (i < 0) {
        return;
    }
    SDL_Gamepad *g = s_pads[i].g;
    pthread_mutex_lock(&s_pads_lock);
    s_pads[i].g = NULL;
    pthread_mutex_unlock(&s_pads_lock);
    pad_send(i);
    SDL_CloseGamepad(g);
    EMU_LOGI(TAG, "pad %d unplugged (%s)", i, s_pads[i].name);
}

static void pad_changed(SDL_JoystickID id)
{
    int i = pad_find(id);
    if (i >= 0) {
        pad_read(i);
        pad_send(i);
    }
}

void emu_pads_text(char *buf, size_t len)
{
    size_t n = 0;
    buf[0] = 0;
    pthread_mutex_lock(&s_pads_lock);
    for (int i = 0; i < EMU_PADS && n < len; i++) {
        if (s_pads[i].g != NULL) {
            n += (size_t)snprintf(buf + n, len - n, "%s%d %s", n ? ", " : "", i, s_pads[i].name);
        }
    }
    pthread_mutex_unlock(&s_pads_lock);
}

/* The console's pad: through the main thread (vpad_apply()) */
typedef struct {
    int n;
    bool off;
    uint32_t buttons;                   /* 1 << SDL_GamepadButton */
    int16_t lx, ly;
} vpad_cmd_t;

static void vpad_apply(const vpad_cmd_t *c)
{
    SDL_Joystick **j = &s_vpads[c->n];
    if (c->off) {
        if (*j != NULL) {
            SDL_JoystickID id = SDL_GetJoystickID(*j);
            SDL_CloseJoystick(*j);
            SDL_DetachVirtualJoystick(id);
            *j = NULL;
        }
        return;
    }
    if (*j == NULL) {
        char name[32];
        snprintf(name, sizeof(name), "console pad %d", c->n);
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
        d.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
        d.button_mask = (1u << d.nbuttons) - 1;
        d.name = name;
        SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
        *j = id ? SDL_OpenJoystick(id) : NULL;
        if (*j == NULL) {
            EMU_LOGW(TAG, "no virtual gamepad: %s", SDL_GetError());
            return;
        }
    }
    for (int b = 0; b <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT; b++) {
        SDL_SetJoystickVirtualButton(*j, b, (c->buttons >> b) & 1);
    }
    SDL_SetJoystickVirtualAxis(*j, SDL_GAMEPAD_AXIS_LEFTX, c->lx);
    SDL_SetJoystickVirtualAxis(*j, SDL_GAMEPAD_AXIS_LEFTY, c->ly);
}

bool emu_pad_command(const char *args)
{
    static const char *const names[] = {
        [SDL_GAMEPAD_BUTTON_SOUTH] = "a", [SDL_GAMEPAD_BUTTON_EAST] = "b", [SDL_GAMEPAD_BUTTON_WEST] = "x",
        [SDL_GAMEPAD_BUTTON_NORTH] = "y", [SDL_GAMEPAD_BUTTON_BACK] = "back",
        [SDL_GAMEPAD_BUTTON_START] = "start", [SDL_GAMEPAD_BUTTON_DPAD_UP] = "up",
        [SDL_GAMEPAD_BUTTON_DPAD_DOWN] = "down", [SDL_GAMEPAD_BUTTON_DPAD_LEFT] = "left",
        [SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = "right",
    };
    vpad_cmd_t c = { 0 };
    int at = 0;
    if (sscanf(args, "%d %n", &c.n, &at) < 1 || c.n < 0 || c.n >= EMU_PADS) {
        return false;
    }
    char word[32];
    int used;
    for (const char *p = args + at; sscanf(p, "%31s%n", word, &used) == 1; p += used) {
        float v;
        if (strcmp(word, "off") == 0) {
            c.off = true;
        } else if (sscanf(word, "lx=%f", &v) == 1 || sscanf(word, "ly=%f", &v) == 1) {
            v = v < -1 ? -1 : v > 1 ? 1 : v;
            *(word[1] == 'x' ? &c.lx : &c.ly) = (int16_t)lroundf(v * 32767);
        } else {
            int b = 0;
            while (b < (int)(sizeof(names) / sizeof(names[0])) && (names[b] == NULL || strcmp(word, names[b]) != 0)) {
                b++;
            }
            if (b == (int)(sizeof(names) / sizeof(names[0]))) {
                return false;
            }
            c.buttons |= 1u << b;
        }
    }
    vpad_cmd_t *copy = malloc(sizeof(c));
    if (copy == NULL) {
        return false;
    }
    *copy = c;
    SDL_Event e = { .type = s_ui_event };
    e.user.code = 4;
    e.user.data1 = copy;
    SDL_PushEvent(&e);
    return true;
}

/* ---- Once a second ---- */

static float read_temperature(void)
{
    FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    long milli = 0;
    bool ok = f && fscanf(f, "%ld", &milli) == 1;
    if (f) {
        fclose(f);
    }
    return ok ? milli / 1000.0f : NAN;
}

static pthread_t s_main_thread;

static void *stats_thread(void *arg)
{
    unsigned last_frames = s_frames, last_pictures = s_pictures;
    uint64_t last = now_ns();
    double last_main = thread_cpu_s(s_main_thread), last_emu = 0;
    int tick = 0;
    while (!s_quit) {
        for (int i = 0; i < 10 && !s_quit; i++) {
            usleep(100000);
        }
        if (s_quit) {
            break;
        }
        uint64_t now = now_ns();
        double dt = (now - last) / 1e9;
        unsigned frames = s_frames, pictures = s_pictures;
        double cpu_main = thread_cpu_s(s_main_thread);
        double cpu_emu = s_thread_running ? thread_cpu_s(s_emu_thread) : 0;
        emu_info_t info;
        pthread_mutex_lock(&s_info_lock);
        info = s_info;
        info.fps = (float)((frames - last_frames) / dt);
        info.pictures = (float)((pictures - last_pictures) / dt);
        int hz = 50;
        if (s_started) {
            emu_screen_t mode = { 0 };
            M->screen_mode(&mode);
            hz = mode.hz > 0 ? mode.hz : 50;
        }
        info.speed = (int)lround(info.fps * 100.0 / hz);
        info.load[0] = (float)((cpu_main - last_main) / dt * 100.0);
        info.load[1] = (float)((cpu_emu - last_emu) / dt * 100.0);
        if (tick++ % 5 == 0) {
            info.temperature = read_temperature();
        }
        s_info = info;
        pthread_mutex_unlock(&s_info_lock);
        s_stats_seq++;
        last = now;
        last_frames = frames;
        last_pictures = pictures;
        last_main = cpu_main;
        last_emu = cpu_emu;

        disks_poll();
        if (s_started && M->every_second) {
            M->every_second();
        }
    }
    return NULL;
}

static void update_title(void)
{
    emu_info_t info;
    emu_info(&info);
    char title[256];
    /* (the setup screen's key named in the title, both ways: the user's
     * request, 2026-12-17)
     */
    if (ui_is_open()) {
        snprintf(title, sizeof(title), "%s - setup%s", M->name, s_started ? " - " HOST_KEYS "+M back" : "");
    } else if (!s_started) {
        snprintf(title, sizeof(title), "%s", M->name);
    } else if (info.state == EMU_STOPPED) {
        snprintf(title, sizeof(title), "%s - stopped in the debugger", M->name);
    } else {
        snprintf(title, sizeof(title), "%s - %d%%%s - " HOST_KEYS "+M setup%s", M->name, info.speed,
                 s_warp ? " (warp)" : "", s_grabbed ? ", " HOST_KEYS "+G frees the mouse" : "");
    }
    SDL_SetWindowTitle(s_window, title);
}

/* ---- Status ---- */

typedef struct {
    char model[96], hostname[96], address[160];
    long uptime;
    uint64_t mem_total, mem_free, data_total, data_free;
} emu_host_info_t;

static void emu_host_info(emu_host_info_t *h)
{
    memset(h, 0, sizeof(*h));
    FILE *f = fopen("/proc/device-tree/model", "r");
    if (f == NULL || fgets(h->model, sizeof(h->model), f) == NULL) {
#ifdef __APPLE__
        snprintf(h->model, sizeof(h->model), "macOS");
#else
        snprintf(h->model, sizeof(h->model), "Linux");
#endif
    }
    if (f) {
        fclose(f);
    }
    h->model[strcspn(h->model, "\n")] = 0;
    for (size_t n = strlen(h->model); n > 0 && h->model[n - 1] == ' '; n--) {
        h->model[n - 1] = 0;
    }
    gethostname(h->hostname, sizeof(h->hostname) - 1);
    struct ifaddrs *ifs;
    if (getifaddrs(&ifs) == 0) {
        for (struct ifaddrs *i = ifs; i; i = i->ifa_next) {
            if (i->ifa_addr == NULL || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) ||
                strncmp(i->ifa_name, "docker", 6) == 0 || strncmp(i->ifa_name, "br-", 3) == 0 ||
                strncmp(i->ifa_name, "veth", 4) == 0 || strncmp(i->ifa_name, "virbr", 5) == 0) {
                continue;               /* containers' and VMs' bridges: not where the page is */
            }
            char ip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, ip, sizeof(ip));
            size_t n = strlen(h->address);
            snprintf(h->address + n, sizeof(h->address) - n, "%s%s", n ? ", " : "", ip);
        }
        freeifaddrs(ifs);
    }
#ifdef __APPLE__
    /* No /proc: the boot time, the memory's size and the VM's page counts
       (available: free and inactive pages, as psutil counts them) */
    struct timeval boot;
    size_t size = sizeof(boot);
    if (sysctlbyname("kern.boottime", &boot, &size, NULL, 0) == 0 && boot.tv_sec > 0) {
        h->uptime = (long)(time(NULL) - boot.tv_sec);
    }
    uint64_t memsize = 0;
    size = sizeof(memsize);
    if (sysctlbyname("hw.memsize", &memsize, &size, NULL, 0) == 0) {
        h->mem_total = memsize;
    }
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t page = 0;
    if (h->mem_total && host_page_size(mach_host_self(), &page) == KERN_SUCCESS &&
        host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
        h->mem_free = ((uint64_t)vm.free_count + vm.inactive_count) * page;
    }
    f = NULL;
#else
    double up = 0;
    f = fopen("/proc/uptime", "r");
    if (f) {
        if (fscanf(f, "%lf", &up) != 1) {
            up = 0;
        }
        fclose(f);
    }
    h->uptime = (long)up;
    f = fopen("/proc/meminfo", "r");
#endif
    char line[128];
    while (f && fgets(line, sizeof(line), f)) {
        unsigned long long kb;
        if (sscanf(line, "MemTotal: %llu kB", &kb) == 1) {
            h->mem_total = kb * 1024;
        } else if (sscanf(line, "MemAvailable: %llu kB", &kb) == 1) {
            h->mem_free = kb * 1024;
        }
    }
    if (f) {
        fclose(f);
    }
    struct statvfs vfs;
    if (statvfs(s_data_dir, &vfs) == 0) {
        h->data_total = (uint64_t)vfs.f_blocks * vfs.f_frsize;
        h->data_free = (uint64_t)vfs.f_bavail * vfs.f_frsize;
    }
}

static void duration_text(long s, char *buf, size_t len)
{
    if (s >= 86400) {
        snprintf(buf, len, "%ld d %ld h", s / 86400, s % 86400 / 3600);
    } else if (s >= 3600) {
        snprintf(buf, len, "%ld h %ld min", s / 3600, s % 3600 / 60);
    } else {
        snprintf(buf, len, "%ld min %ld s", s / 60, s % 60);
    }
}

static void html_escape(const char *s, char *out, size_t len)
{
    size_t n = 0;
    for (; *s && n + 6 < len; s++) {
        const char *e = *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '"' ? "&quot;" : NULL;
        if (e) {
            n += snprintf(out + n, len - n, "%s", e);
        } else {
            out[n++] = *s;
        }
    }
    out[n] = 0;
}

void emu_status_json(char *buf, size_t len)
{
    emu_json_t j;
    emu_json_begin(&j, buf, len);
    emu_info_t info;
    emu_info(&info);
    static const char *const states[] = { "setup", "running", "paused", "halted", "stopped" };

    /* The machine */
    emu_json_object(&j, "machine");
    emu_json_str(&j, "name", M->name);
    emu_json_str(&j, "state", ui_is_open() && info.state == EMU_RUNNING ? "paused" : states[info.state]);
    if (s_started) {
        emu_screen_t mode = { 0 };
        M->screen_mode(&mode);
        emu_json_int(&j, "hz", mode.hz);
        emu_json_num(&j, "fps", info.fps);
        emu_json_int(&j, "speed", info.speed);
        emu_json_int(&j, "session", info.session_s);
        emu_json_array(&j, "rows");
        if (M->status) {
            M->status(&j, EMU_STATUS_ROWS);
        }
        emu_json_end_array(&j);
    }
    emu_json_str(&j, "message", s_message[0] ? s_message : NULL);
    time_t now = time(NULL);
    struct tm tm;
    char clock[32];
    localtime_r(&now, &tm);
    strftime(clock, sizeof(clock), "%Y-%m-%d %H:%M:%S", &tm);
    emu_json_str(&j, "clock", clock);
    struct stat st;
    bool synced = stat("/run/systemd/timesync/synchronized", &st) == 0;
    emu_json_bool(&j, "clock_set", true);
    emu_json_str(&j, "clock_from", synced ? "internet" : "board");
    emu_json_end_object(&j);

    /* Drives, and what the machine offers for their disks */
    emu_json_array(&j, "drives");
    if (M->status && s_started) {
        M->status(&j, EMU_STATUS_DRIVES);
    }
    emu_json_end_array(&j);
    emu_json_array(&j, "offers");
    for (int d = 0; M->disks && disks_ready() && d < disks_config()->drives; d++) {
        const char *text = disks_offer(d);
        if (text) {
            emu_json_object(&j, NULL);
            emu_json_int(&j, "drive", d + 1);
            emu_json_str(&j, "text", text);
            emu_json_end_object(&j);
        }
    }
    emu_json_end_array(&j);

    /* The computer: the boards' fields the page reads, and rows of its own */
    emu_host_info_t h;
    emu_host_info(&h);
    emu_json_object(&j, "board");
    emu_json_str(&j, "name", h.model);
    emu_json_str(&j, "title", "Desktop");
    emu_json_int(&j, "uptime", h.uptime);
    emu_json_object(&j, "wifi");
    emu_json_str(&j, "ssid", NULL);
    emu_json_str(&j, "ip", h.address[0] ? h.address : NULL);
    emu_json_int(&j, "rssi", 0);
    emu_json_end_object(&j);
    emu_json_array(&j, "load");
    emu_json_int(&j, NULL, lroundf(info.load[0]));
    emu_json_int(&j, NULL, lroundf(info.load[1]));
    emu_json_end_array(&j);
    emu_json_num(&j, "temperature", info.temperature);
    emu_json_int(&j, "sd_total", (long long)h.data_total);
    emu_json_int(&j, "sd_free", (long long)h.data_free);
    emu_json_array(&j, "rows");
    char row[1400];
    snprintf(row, sizeof(row), "%s <span class=\"dim\">(%s)</span>", h.model, h.hostname);
    emu_json_row(&j, "Computer", row);
    if (h.address[0]) {
        emu_json_row(&j, "Address", h.address);
    }
    duration_text(h.uptime, row, sizeof(row));
    emu_json_row(&j, "Up for", row);
    snprintf(row, sizeof(row), "%ld%% of a core <span class=\"dim\">(the window)</span>", lroundf(info.load[0]));
    emu_json_row_bar(&j, "Window", row, (int)lroundf(info.load[0]));
    snprintf(row, sizeof(row), "%ld%% of a core <span class=\"dim\">(%s emulation)</span>", lroundf(info.load[1]),
             M->short_name);
    emu_json_row_bar(&j, "Emulation", row, (int)lroundf(info.load[1]));
    if (!isnan(info.temperature)) {
        snprintf(row, sizeof(row), "%.0f °C", info.temperature);
        emu_json_row(&j, "CPU", row);
    }
    if (h.mem_total) {
        snprintf(row, sizeof(row), "%.1f GB free of %.1f GB", h.mem_free / 1073741824.0, h.mem_total / 1073741824.0);
        emu_json_row_bar(&j, "Memory", row, (int)(100 - h.mem_free * 100 / h.mem_total));
    }
    if (h.data_total) {
        char path[1100];
        html_escape(s_data_dir, path, sizeof(path));
        snprintf(row, sizeof(row), "%s: %.1f GB free of %.1f GB", path, h.data_free / 1073741824.0,
                 h.data_total / 1073741824.0);
        emu_json_row_bar(&j, "Data folder", row, (int)(100 - h.data_free * 100 / h.data_total));
    }
    emu_json_end_array(&j);
    emu_json_end_object(&j);
    emu_json_end_object(&j);
}

/* ---- Options ---- */

/* A button's name on one line: "80286\n6 MHz" as "80286 6 MHz" */
static void one_line(const char *name, char *out, size_t len)
{
    snprintf(out, len, "%s", name);
    for (char *p = out; *p; p++) {
        *p = *p == '\n' ? ' ' : *p;
    }
}

static void choice_list(FILE *f)
{
    for (int i = 0; i < M->choice_count; i++) {
        const emu_choice_t *ch = &M->choices[i];
        const char *const *names = M->choice_names ? M->choice_names(i) : NULL;
        names = names ? names : ch->names;
        fprintf(f, "  %-12s", ch->label);
        for (int n = 0; names[n] && names[n][0]; n++) {
            char name[128];
            one_line(names[n], name, sizeof(name));
            fprintf(f, "%s%s", n ? ", " : "", name);
        }
        fprintf(f, "\n");
    }
}

static void usage(const char *prog, FILE *f)
{
    fprintf(f,
            "%s: %s (sdlemu desktop emulator)\n\n"
            "Usage: %s [options] [images ...]\n\n"
            "  images               disks, tapes, snapshots ...: each into the first drive\n"
            "                       that takes it\n"
            "  -S, --start          start the machine at once (else the setup screen first)\n"
            "  -d, --data DIR       the data folder: a folder for each machine, its disks\n"
            "                       and its roms/\n"
            "                       (default $SDLEMU_HOME, else ~/sdlemu)\n"
            "  -f, --fullscreen     start full screen (" HOST_KEYS "+F switches)\n"
            "  -s, --scale N        the window's size: N times the machine's own (default 1)\n"
            "  -c, --choice L=NAME  a setup choice, e.g. --choice %s=%s (kept, as the\n"
            "                       boards' setup screen)\n"
            "      --no-sound\n"
            "  -p, --console PORT   line commands on 127.0.0.1:PORT (default 6400, 0: none);\n"
            "                       also from the terminal (`h` lists them)\n"
            "      --no-stdin       not from the terminal\n"
            "  -w, --web PORT       the web page (disk images, status) on PORT of every\n"
            "                       network address (default 8080, 0: none)\n"
            "      --debug PORT     the debugger (esp32emu's docs/debugger.md) on\n"
            "                       127.0.0.1:PORT\n"
            "  -v, --verbose\n"
            "  -h, --help\n\n"
            "Keys: " HOST_KEYS "+M the setup screen, " HOST_KEYS "+F full screen, " HOST_KEYS "+G frees\n"
            "the mouse (a click in the window gives it to the machine), " HOST_KEYS "+W warp\n"
            "speed, " HOST_KEYS "+S screenshot, " HOST_KEYS "+R reset, " HOST_KEYS "+1, 2, 4 or 8 the\n"
            "picture's scale, " HOST_QUIT " quit; the menus (File, View, Command, Disks) have them\n"
            "too. Images can be dropped on the window.\n",
            prog, M->name, prog, M->choice_count ? M->choices[0].label : "Model",
            M->choice_count ? M->choices[0].names[0] : "1");
    if (M->choice_count) {
        fprintf(f, "\nChoices:\n");
        choice_list(f);
    }
    fprintf(f, "\nSettings: %s\n", emu_settings_path());
}

static void parse_options(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "data", required_argument, NULL, 'd' },
        { "fullscreen", no_argument, NULL, 'f' },
        { "scale", required_argument, NULL, 's' },
        { "choice", required_argument, NULL, 'c' },
        { "no-sound", no_argument, NULL, 'n' },
        { "console", required_argument, NULL, 'p' },
        { "no-stdin", no_argument, NULL, 'i' },
        { "debug", required_argument, NULL, 'g' },
        { "start", no_argument, NULL, 'S' },
        { "web", required_argument, NULL, 'w' },
        { "verbose", no_argument, NULL, 'v' },
        { "help", no_argument, NULL, 'h' },
        { 0 },
    };
    const char *prog = strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 : argv[0];
    int c;
    while ((c = getopt_long(argc, argv, "d:fs:c:p:w:Svh", longopts, NULL)) != -1) {
        switch (c) {
        case 'S': opt.start = true; break;
        case 'w': opt.web_port = atoi(optarg); break;
        case 'd': opt.data_dir = optarg; break;
        case 'f': opt.fullscreen = true; break;
        case 's': opt.scale = atof(optarg); break;
        case 'c':
            if (opt.choice_count < MAX_LIST) {
                opt.choices[opt.choice_count++] = optarg;
            }
            break;
        case 'n': opt.no_sound = true; break;
        case 'p': opt.console_port = atoi(optarg); break;
        case 'i': opt.no_stdin = true; break;
        case 'g': opt.debug_port = atoi(optarg); break;
        case 'v': emu_log_verbose = true; break;
        case 'h': usage(prog, stdout); exit(0);
        default: usage(prog, stderr); exit(2);
        }
    }
    for (int i = optind; i < argc && opt.image_count < MAX_LIST; i++) {
        opt.images[opt.image_count++] = argv[i];
    }
    if (opt.scale < 0.25 || opt.scale > 8) {
        opt.scale = 1;
    }
}

static void make_dirs(const char *path)
{
    char dir[sizeof(s_rom_dir) + 1];        /* (the longest path given, and its '/') */
    snprintf(dir, sizeof(dir), "%s/", path);
    for (char *p = dir + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(dir, 0755);
            *p = '/';
        }
    }
}

static void set_data_dir(void)
{
    const char *d = opt.data_dir ? opt.data_dir : getenv("SDLEMU_HOME");
    if (opt.data_dir == NULL && (d == NULL || !d[0])) {
        d = getenv("RPI5EMU_HOME");
    }
    struct stat st;
    if (d != NULL && d[0]) {
        snprintf(s_data_dir, sizeof(s_data_dir), "%s", d);
    } else {
        const char *home = getenv("HOME");
        home = home ? home : ".";
        snprintf(s_data_dir, sizeof(s_data_dir), "%s/sdlemu", home);
        if (stat(s_data_dir, &st) != 0 && errno == ENOENT) {
            char legacy[sizeof(s_data_dir)];
            int len = snprintf(legacy, sizeof(legacy), "%s/rpi5emu", home);
            if (len >= 0 && (size_t)len < sizeof(legacy) &&
                stat(legacy, &st) == 0 && S_ISDIR(st.st_mode)) {
                memcpy(s_data_dir, legacy, (size_t)len + 1);
            }
        }
    }
    size_t n = strlen(s_data_dir);
    while (n > 1 && s_data_dir[n - 1] == '/') {
        s_data_dir[--n] = 0;
    }
    make_dirs(s_data_dir);
    s_info.sd_card = stat(s_data_dir, &st) == 0 && S_ISDIR(st.st_mode);
    /* Each machine's ROMs in its own folder, none shared but the Macs' */
    if (M->disks != NULL && M->disks->folder != NULL && M->disks->folder[0]) {
        snprintf(s_rom_dir, sizeof(s_rom_dir), "%s/%s/roms", s_data_dir, M->disks->folder);
    } else {
        snprintf(s_rom_dir, sizeof(s_rom_dir), "%s/roms", s_data_dir);
    }
    make_dirs(s_rom_dir);
}

/* "--choice Model=+3": by the button's name (its first line, any case) or number */
static void apply_choice(const char *text)
{
    const char *eq = strchr(text, '=');
    if (eq == NULL) {
        EMU_LOGW(TAG, "--choice %s: LABEL=NAME", text);
        return;
    }
    for (int i = 0; i < M->choice_count; i++) {
        const emu_choice_t *ch = &M->choices[i];
        if (strlen(ch->label) != (size_t)(eq - text) || strncasecmp(ch->label, text, eq - text) != 0) {
            continue;
        }
        const char *const *names = M->choice_names ? M->choice_names(i) : NULL;
        names = names ? names : ch->names;
        for (int n = 0; names[n] && names[n][0]; n++) {
            /* its first line, or both ("80286 8 MHz") */
            size_t len = strcspn(names[n], "\n");
            char whole[128];
            one_line(names[n], whole, sizeof(whole));
            if ((strlen(eq + 1) == len && strncasecmp(names[n], eq + 1, len) == 0) ||
                strcasecmp(whole, eq + 1) == 0) {
                ch->set(n);
                return;
            }
        }
        char *end;
        long n = strtol(eq + 1, &end, 10), count = 0;
        while (names[count] && names[count][0]) {
            count++;
        }
        if (*end == 0 && end != eq + 1 && n >= 0 && n < count) {
            ch->set((int)n);
            return;
        }
        EMU_LOGW(TAG, "--choice %s: no such button", text);
        return;
    }
    EMU_LOGW(TAG, "--choice %s: no such choice", text);
}

/* ---- The window ---- */

/* The window again when SDL couldn't make the one asked for: on macOS SDL
 * gives a window OpenGL unless it's told otherwise, and its offscreen
 * driver's OpenGL there is EGL's, which macOS hasn't got ("Could not
 * initialize OpenGL / GLES library": headless, the build check's runs).
 * One with no graphics library of its own (an "external" context, which
 * only Android's windows heed beyond that), drawn by the software renderer
 * into SDL's surface, not into a texture (that would try OpenGL again)
 */
static bool open_software_window(int w, int h, SDL_WindowFlags flags)
{
    EMU_LOGW(TAG, "no window as asked (%s): one drawn in software", SDL_GetError());
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, M->name);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, flags | SDL_WINDOW_HIDDEN);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_EXTERNAL_GRAPHICS_CONTEXT_BOOLEAN, true);
    s_window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!s_window) {
        return false;
    }
    s_renderer = SDL_CreateRenderer(s_window, SDL_SOFTWARE_RENDERER);
    if (!s_renderer) {
        SDL_DestroyWindow(s_window);
        s_window = NULL;
        return false;
    }
    SDL_ShowWindow(s_window);
    return true;
}

static bool open_window(void)
{
    int w, h;
    default_size(SDL_GetPrimaryDisplay(), &w, &h);
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (opt.fullscreen) {
        flags |= SDL_WINDOW_FULLSCREEN;
    }
    if (!SDL_CreateWindowAndRenderer(M->name, w, h, flags, &s_window, &s_renderer) && !open_software_window(w, h, flags)) {
        EMU_LOGE(TAG, "no window: %s", SDL_GetError());
        return false;
    }
    /* vsync, unless the display's rate isn't one: XQuartz numbers its
     * modes 1, 2 ... Hz, and the software renderer's vsync (a wait of one
     * refresh) then held each picture, and the input, for a second
     */
    const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(s_window));
    bool no_rate = dm && dm->refresh_rate > 0 && dm->refresh_rate < 20;
    SDL_SetRenderVSync(s_renderer, no_rate ? 0 : 1);
    SDL_SetWindowMinimumSize(s_window, 160, 120);
    EMU_LOGI(TAG, "window %d x %d through %s, drawn by %s%s", w, h, SDL_GetCurrentVideoDriver(),
             SDL_GetRendererName(s_renderer), no_rate ? ", no vsync (the display's rate is no rate)" : "");
    return true;
}

static void handle_event(SDL_Event *e)
{
    bool ui = ui_is_open();
    if (e->type == s_ui_event) {
        if (e->user.code == 1) {
            ui_click((float)(intptr_t)e->user.data1, (float)(intptr_t)e->user.data2);
        } else if (e->user.code == 3) {
            window_shot(e->user.data1);
        } else if (e->user.code == 4) {
            vpad_apply(e->user.data1);
            free(e->user.data1);
        } else if (e->user.code == 7) {
            float x = (float)(intptr_t)e->user.data1, y = (float)(intptr_t)e->user.data2;
            SDL_WindowID id = SDL_GetWindowID(s_window);
            SDL_Event m = { .type = SDL_EVENT_MOUSE_MOTION };
            m.motion.windowID = id;
            m.motion.x = x;
            m.motion.y = y;
            handle_event(&m);
            SDL_Event b = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN };
            b.button.windowID = id;
            b.button.button = SDL_BUTTON_LEFT;
            b.button.down = true;
            b.button.clicks = 1;
            b.button.x = x;
            b.button.y = y;
            handle_event(&b);
            b.type = SDL_EVENT_MOUSE_BUTTON_UP;
            b.button.down = false;
            handle_event(&b);
        } else if (e->user.code == 5) {
            emu_command((emu_cmd_t)(intptr_t)e->user.data1, (int)(intptr_t)e->user.data2);
        } else if (e->user.code == 6) {
            /* Insert...'s file, or no dialog: the setup screen's list */
            int drive = (int)(intptr_t)e->user.data2;
            if (e->user.data1 == NULL) {
                if (drive_ok(drive)) {
                    release_all();
                    ui_open_drive(drive);
                }
            } else {
                if (drive_ok(drive)) {
                    disk_op_t op = { drive, CMD_INSERT, e->user.data1 };
                    emu_paused(disk_op, &op);
                    ui_touch();
                }
                free(e->user.data1);
            }
        } else {
            ui_toggle();
        }
        return;
    }
    /* The drawn menu bar first, while the mouse is the window's */
    if (menubar_on() && !s_grabbed) {
        bool for_bar = false;
        switch (e->type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_WHEEL: {
            SDL_Event c = *e;
            SDL_ConvertEventToRenderCoordinates(s_renderer, &c);
            for_bar = menubar_event(&c);
            if (!for_bar && ui) {
                /* the setup screen's coordinates below the bar */
                float bar = (float)menubar_height();
                if (c.type == SDL_EVENT_MOUSE_MOTION) {
                    c.motion.y -= bar;
                } else if (c.type != SDL_EVENT_MOUSE_WHEEL) {
                    c.button.y -= bar;
                }
                ui_event(&c);
                return;
            }
            break;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            for_bar = menubar_event(e);
            break;
        default:
            break;
        }
        if (for_bar) {
            return;
        }
    }
    switch (e->type) {
    case SDL_EVENT_QUIT:
        s_quit = true;
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        key_event(e);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_WHEEL:
        if (ui) {
            SDL_ConvertEventToRenderCoordinates(s_renderer, e);
            ui_event(e);
        } else if (e->type == SDL_EVENT_MOUSE_MOTION) {
            mouse_motion(&e->motion);
        } else if (e->type != SDL_EVENT_MOUSE_WHEEL) {
            mouse_button(&e->button);
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        release_all();
        break;
    case SDL_EVENT_JOYSTICK_ADDED:
        if (!SDL_IsGamepad(e->jdevice.which)) {
            const char *name = SDL_GetJoystickNameForID(e->jdevice.which);
            EMU_LOGW(TAG, "joystick %s: SDL doesn't know its buttons (a line for it in "
                     "SDL_GAMECONTROLLERCONFIG would)", name ? name : "?");
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        pad_added(e->gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        pad_removed(e->gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        pad_changed(e->gaxis.which);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        pad_changed(e->gbutton.which);
        break;
    case SDL_EVENT_WINDOW_RESIZED:
        /* dragged (not ours, full screen's or the setup screen's): the
         * window's own size from now on, the scale off
         */
        if (s_scale > 0 && !ui && window_free() && now_ns() > s_resize_ours_until &&
            (abs(e->window.data1 - s_asked_w) > 2 || abs(e->window.data2 - s_asked_h) > 2)) {
            EMU_LOGI(TAG, "the window's own size: the scale off");
            set_scale(0);
        }
        s_redraw = true;
        ui_touch();
        break;
    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        s_resize_ours_until = now_ns() + 1500000000ull;
        s_rescale = true;
        s_redraw = true;
        ui_touch();
        break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        s_redraw = true;
        ui_touch();
        break;
    case SDL_EVENT_DROP_FILE:
        if (e->drop.data) {
            insert_file(e->drop.data);
            ui_touch();
        }
        break;
    default:
        break;
    }
}

static void main_loop(void)
{
    unsigned presented = s_frames - 1, title_seq = s_stats_seq - 1;
    bool ui_was_open = false;
    uint64_t ui_drawn = 0;
    while (!s_quit) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 20)) {
            do {
                if (e.type == s_frame_event) {
                    s_frame_event_pending = false;
                    continue;
                }
                handle_event(&e);
            } while (SDL_PollEvent(&e));
        }
        if (ui_is_open()) {
            /* the setup screen: on any change, and twice a second (the
             * drives, a message)
             */
            uint64_t now = now_ns();
            if (!ui_was_open || ui_dirty() || menubar_dirty() || now - ui_drawn > 500000000ull) {
                draw_ui();
                SDL_RenderPresent(s_renderer);
                ui_drawn = now;
            }
            if (!ui_was_open) {
                ui_was_open = true;
                size_for_setup();
                update_title();
                pads_send();
            }
            continue;
        }
        if (ui_was_open) {
            ui_was_open = false;
            s_redraw = true;
            s_rescale = true;
            update_title();
            pads_send();
        }
        unsigned frames = s_frames;
        bool changed = false;
        if (frames != presented) {
            presented = frames;
            changed = update_picture();
        }
        if (s_rescale) {
            s_rescale = false;
            apply_scale();
        }
        if (changed || s_redraw || menubar_dirty()) {
            draw();
        }
        if (s_stats_seq != title_seq) {
            title_seq = s_stats_seq;
            update_title();
        }
    }
}

static void on_signal(int sig)
{
    s_quit = true;
}

int emu_main(const emu_machine_t *machine, int argc, char **argv)
{
    M = machine;
    s_main_thread = pthread_self();
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s_pause_lock, &attr);
    parse_options(argc, argv);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);           /* a console read in the background fails instead of stopping us */
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    set_data_dir();
    EMU_LOGI(TAG, "%s: data in %s, settings in %s", M->name, s_data_dir, emu_settings_path());
    if (M->reserve_memory) {
        M->reserve_memory();
    }
    if (M->storage) {
        M->storage(s_info.sd_card);
    }
    for (int i = 0; i < opt.choice_count; i++) {
        apply_choice(opt.choices[i]);
    }
    if (M->disks && s_info.sd_card) {
        disks_init(M->disks);
        disks_restore();        /* before the machine starts: a disk in the first drive boots */
    }
    for (int i = 0; i < opt.image_count; i++) {
        insert_file(opt.images[i]);
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        EMU_LOGE(TAG, "SDL: %s", SDL_GetError());
        return 1;
    }
    s_frame_event = SDL_RegisterEvents(2);
    s_ui_event = s_frame_event + 1;
    /* The View menu's scale and smoothing, this program's */
    const char *base = strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 : argv[0];
    size_t n = 0;
    for (; base[n] && n + 1 < sizeof(s_prog); n++) {
        s_prog[n] = isalnum((unsigned char)base[n]) ? base[n] : '_';
    }
    s_prog[n] = 0;
    char key[96];
    int32_t v;
    snprintf(key, sizeof(key), "%s_scale", s_prog);
    if (emu_setting_get_int("window", key, &v) && (v == 1 || v == 2 || v == 4 || v == 8)) {
        s_scale = v;
    }
    snprintf(key, sizeof(key), "%s_smooth", s_prog);
    if (emu_setting_get_int("window", key, &v)) {
        s_smooth = v != 0;
    }
    menubar_init(NULL, NULL);           /* (whether there's a drawn bar: the window's height) */
    if (!open_window()) {
        SDL_Quit();
        return 1;
    }
    menubar_init(s_window, s_renderer);
#ifdef __APPLE__
    if (strcmp(SDL_GetCurrentVideoDriver(), "cocoa") == 0) {
        menu_mac_install();
    }
#endif
    audio_open();
    /* Gamepads: their events while the window has the focus; headless
     * (SDL's offscreen video, no focus) always
     */
    if (strcmp(SDL_GetCurrentVideoDriver(), "offscreen") == 0) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    }
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        EMU_LOGW(TAG, "no gamepads: %s", SDL_GetError());
    }
    ui_init(s_renderer);
    if (opt.debug_port > 0) {
        emudbg_serve(opt.debug_port);
    }

    /* The setup screen first, as on the boards (--start: straight in); again
     * when the machine can't start
     */
    if (opt.start) {
        bool ok = false;
        start_fn(&ok);
        pthread_mutex_lock(&s_present_lock);
        s_present_on = ok;
        pthread_mutex_unlock(&s_present_lock);
        if (ok) {
            launch_emulation();
        } else if (!s_message[0]) {
            emu_set_message("The machine could not be started: see the log.");
        }
    }
    if (!s_started) {
        ui_open();
    }
    s_redraw = true;

    pthread_t stats;
    pthread_create(&stats, NULL, stats_thread, NULL);
    emu_console_start(opt.console_port, !opt.no_stdin);
    emu_web_start(opt.web_port);

    main_loop();

    /* Out: the emulation stopped between frames (a debugger stop let go) */
    s_quit = true;
    emudbg_suspend();
    pthread_mutex_lock(&s_lock);
    pthread_cond_broadcast(&s_cond);
    pthread_mutex_unlock(&s_lock);
    if (s_thread_running) {
        pthread_join(s_emu_thread, NULL);
    }
    pthread_join(stats, NULL);
    if (s_started && M->shutdown) {
        M->shutdown();
    }
    disks_poll();
    if (s_audio) {
        SDL_DestroyAudioStream(s_audio);
    }
    SDL_DestroyTexture(s_texture);
    SDL_DestroyRenderer(s_renderer);
    SDL_DestroyWindow(s_window);
    SDL_Quit();
    EMU_LOGI(TAG, "bye");
    return 0;
}
