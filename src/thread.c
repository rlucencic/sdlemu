/*
 * emu/thread.h on SDL 3
 */
#include "emu/thread.h"

#define STACK_BYTES (8u << 20)

/* The object made once: the first thread to put its own there wins, the
 * others destroy theirs
 */
SDL_Mutex *emu_mutex_get(emu_mutex_t *m)
{
    SDL_Mutex *have = SDL_GetAtomicPointer(&m->mutex);
    if (have != NULL) {
        return have;
    }
    SDL_Mutex *made = SDL_CreateMutex();
    if (SDL_CompareAndSwapAtomicPointer(&m->mutex, NULL, made)) {
        return made;
    }
    SDL_DestroyMutex(made);
    return SDL_GetAtomicPointer(&m->mutex);
}

SDL_Condition *emu_cond_get(emu_cond_t *c)
{
    SDL_Condition *have = SDL_GetAtomicPointer(&c->cond);
    if (have != NULL) {
        return have;
    }
    SDL_Condition *made = SDL_CreateCondition();
    if (SDL_CompareAndSwapAtomicPointer(&c->cond, NULL, made)) {
        return made;
    }
    SDL_DestroyCondition(made);
    return SDL_GetAtomicPointer(&c->cond);
}

SDL_Thread *emu_thread_create(const char *name, int (*fn)(void *arg), void *arg)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)fn);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, name);
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, arg);
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, STACK_BYTES);
    SDL_Thread *t = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    return t;
}

bool emu_thread_start(const char *name, int (*fn)(void *arg), void *arg)
{
    SDL_Thread *t = emu_thread_create(name, fn, arg);
    if (t == NULL) {
        return false;
    }
    SDL_DetachThread(t);
    return true;
}
