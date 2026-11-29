/*
 * A sampling profiler without perf's privileges, preloaded into a program:
 *
 *   LD_PRELOAD=sampler.so SAMPLE_OUT=out.txt program ...
 *   kill -USR1 <pid>    start: SIGPROF at 1 kHz of the process's CPU time
 *   kill -USR2 <pid>    stop, and write the samples (thread id, PC) and
 *                       /proc/self/maps into SAMPLE_OUT
 *
 * A thread that sleeps gets no samples; one that runs gets them in
 * proportion to its CPU time (the kernel signals the running thread).
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>

#define MAX_SAMPLES (1 << 21)

static uintptr_t s_pc[MAX_SAMPLES];
static uint32_t s_tid[MAX_SAMPLES];
static atomic_uint s_count;
static volatile sig_atomic_t s_on, s_start, s_stop;

static void on_prof(int sig, siginfo_t *si, void *context)
{
    (void)sig;
    (void)si;
    if (!s_on) {
        return;
    }
    unsigned i = atomic_fetch_add_explicit(&s_count, 1, memory_order_relaxed);
    if (i >= MAX_SAMPLES) {
        return;
    }
    const ucontext_t *uc = context;
#if defined(__aarch64__)
    s_pc[i] = uc->uc_mcontext.pc;
#elif defined(__x86_64__)
    s_pc[i] = uc->uc_mcontext.gregs[REG_RIP];
#endif
    s_tid[i] = (uint32_t)syscall(SYS_gettid);
}

static void on_usr(int sig)
{
    if (sig == SIGUSR1) {
        s_start = 1;
    } else {
        s_stop = 1;
    }
}

static void dump(const char *path)
{
    FILE *f = fopen(path, "w");
    if (f == NULL) {
        return;
    }
    char line[1024];
    FILE *m = fopen("/proc/self/maps", "r");
    while (m && fgets(line, sizeof(line), m)) {
        fprintf(f, "M %s", line);
    }
    if (m) {
        fclose(m);
    }
    unsigned n = atomic_load(&s_count);
    n = n < MAX_SAMPLES ? n : MAX_SAMPLES;
    for (unsigned i = 0; i < n; i++) {
        fprintf(f, "S %u %lx\n", s_tid[i], (unsigned long)s_pc[i]);
    }
    fclose(f);
}

static void *control(void *arg)
{
    const char *out = arg;
    for (;;) {
        usleep(20000);
        if (s_start && !s_on) {
            s_start = 0;
            atomic_store(&s_count, 0);
            s_on = 1;
            struct itimerval it = { { 0, 1000 }, { 0, 1000 } };
            setitimer(ITIMER_PROF, &it, NULL);
        }
        if (s_stop) {
            s_stop = 0;
            struct itimerval off = { { 0, 0 }, { 0, 0 } };
            setitimer(ITIMER_PROF, &off, NULL);
            s_on = 0;
            dump(out);
        }
    }
    return NULL;
}

__attribute__((constructor)) static void sampler_init(void)
{
    const char *out = getenv("SAMPLE_OUT");
    if (out == NULL) {
        return;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, NULL);
    signal(SIGUSR1, on_usr);
    signal(SIGUSR2, on_usr);
    pthread_t t;
    if (pthread_create(&t, NULL, control, strdup(out)) == 0) {
        pthread_detach(t);
    }
}
