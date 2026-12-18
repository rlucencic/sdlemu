#pragma once

/*
 * Threads, mutexes and conditions on SDL 3 (Linux, macOS, Windows): the
 * runtime's and the machines' glue, where they had pthreads. A mutex or a
 * condition is a static that needs no setup (EMU_MUTEX_INIT, EMU_COND_INIT:
 * made on first use, from any thread), as PTHREAD_MUTEX_INITIALIZER was.
 * SDL's mutexes are recursive.
 */
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    void *mutex;                /* SDL_Mutex *, made on first use */
} emu_mutex_t;

typedef struct {
    void *cond;                 /* SDL_Condition *, made on first use */
} emu_cond_t;

#define EMU_MUTEX_INIT  { NULL }
#define EMU_COND_INIT   { NULL }

SDL_Mutex *emu_mutex_get(emu_mutex_t *m);
SDL_Condition *emu_cond_get(emu_cond_t *c);

static inline void emu_mutex_lock(emu_mutex_t *m)
{
    SDL_LockMutex(emu_mutex_get(m));
}

static inline void emu_mutex_unlock(emu_mutex_t *m)
{
    SDL_UnlockMutex(emu_mutex_get(m));
}

static inline void emu_cond_wait(emu_cond_t *c, emu_mutex_t *m)
{
    SDL_WaitCondition(emu_cond_get(c), emu_mutex_get(m));
}

/* False when the time ran out */
static inline bool emu_cond_wait_ms(emu_cond_t *c, emu_mutex_t *m, int32_t ms)
{
    return SDL_WaitConditionTimeout(emu_cond_get(c), emu_mutex_get(m), ms);
}

static inline void emu_cond_signal(emu_cond_t *c)
{
    SDL_SignalCondition(emu_cond_get(c));
}

static inline void emu_cond_broadcast(emu_cond_t *c)
{
    SDL_BroadcastCondition(emu_cond_get(c));
}

/* A thread with an 8 MB stack (Linux's default; Windows' is 1 MB): NULL if
 * it can't start. Join it with SDL_WaitThread().
 */
SDL_Thread *emu_thread_create(const char *name, int (*fn)(void *arg), void *arg);

/* A thread nobody waits for: false if it can't start */
bool emu_thread_start(const char *name, int (*fn)(void *arg), void *arg);

/* Monotonic nanoseconds (any start) and sleeps */
static inline uint64_t emu_now_ns(void)
{
    return SDL_GetTicksNS();
}

static inline void emu_sleep_us(uint32_t us)
{
    SDL_DelayNS((uint64_t)us * 1000u);
}

static inline void emu_sleep_ms(uint32_t ms)
{
    SDL_Delay(ms);
}
