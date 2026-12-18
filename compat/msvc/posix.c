/*
 * The POSIX calls of the stand-in headers here (sdlemu_msvc.h, dirent.h,
 * getopt.h) on Windows' own: compiled into sdlemu on MSVC builds only.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <io.h>
#include "dirent.h"
#include "getopt.h"
#include "unistd.h"

/* ---- Time ---- */

int clock_gettime(clockid_t clock, struct timespec *ts)
{
    if (clock == CLOCK_REALTIME) {
        return timespec_get(ts, TIME_UTC) == TIME_UTC ? 0 : -1;
    }
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&now);
    ts->tv_sec = (time_t)(now.QuadPart / freq.QuadPart);
    ts->tv_nsec = (long)((now.QuadPart % freq.QuadPart) * 1000000000LL / freq.QuadPart);
    return 0;
}

/* A high-resolution timer (Windows 10 1803 on), else Sleep()'s milliseconds */
static void sleep_ns(long long ns)
{
    if (ns <= 0) {
        return;
    }
    HANDLE t = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (t != NULL) {
        LARGE_INTEGER due;
        due.QuadPart = -(ns / 100 > 0 ? ns / 100 : 1);      /* relative, 100 ns units */
        if (SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE)) {
            WaitForSingleObject(t, INFINITE);
            CloseHandle(t);
            return;
        }
        CloseHandle(t);
    }
    Sleep((DWORD)((ns + 999999) / 1000000));
}

int usleep(unsigned int us)
{
    sleep_ns((long long)us * 1000);
    return 0;
}

int nanosleep(const struct timespec *req, struct timespec *rem)
{
    sleep_ns((long long)req->tv_sec * 1000000000LL + req->tv_nsec);
    if (rem != NULL) {
        rem->tv_sec = 0;
        rem->tv_nsec = 0;
    }
    return 0;
}

size_t strlcpy(char *to, const char *from, size_t size)
{
    size_t n = strlen(from);
    if (size > 0) {
        size_t k = n < size - 1 ? n : size - 1;
        memcpy(to, from, k);
        to[k] = 0;
    }
    return n;
}

/* ---- Reads and writes at an offset ---- */

static ssize_t at_offset(int fd, void *buf, size_t n, off_t offset, bool write)
{
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) {
        return -1;
    }
    OVERLAPPED at = { 0 };
    at.Offset = (DWORD)((uint64_t)offset & 0xFFFFFFFFu);
    at.OffsetHigh = (DWORD)((uint64_t)offset >> 32);
    DWORD done = 0;
    DWORD len = n > 0x7FFFFFFF ? 0x7FFFFFFF : (DWORD)n;
    BOOL ok = write ? WriteFile(h, buf, len, &done, &at) : ReadFile(h, buf, len, &done, &at);
    if (!ok) {
        return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    }
    return (ssize_t)done;
}

ssize_t pread(int fd, void *buf, size_t n, off_t offset)
{
    return at_offset(fd, buf, n, offset, false);
}

ssize_t pwrite(int fd, const void *buf, size_t n, off_t offset)
{
    return at_offset(fd, (void *)buf, n, offset, true);
}

/* ---- Folders ---- */

struct sdlemu_dir {
    HANDLE find;
    bool first;                 /* find's first entry not yet given */
    wchar_t pattern[1100];
    WIN32_FIND_DATAW data;
    struct dirent entry;
};

DIR *opendir(const char *path)
{
    DIR *d = calloc(1, sizeof(*d));
    if (d == NULL) {
        return NULL;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, d->pattern, 1090);
    if (n <= 0) {
        free(d);
        return NULL;
    }
    n--;                                /* (the 0) */
    if (n > 0 && d->pattern[n - 1] != L'/' && d->pattern[n - 1] != L'\\') {
        d->pattern[n++] = L'\\';
    }
    d->pattern[n++] = L'*';
    d->pattern[n] = 0;
    d->find = FindFirstFileW(d->pattern, &d->data);
    if (d->find == INVALID_HANDLE_VALUE) {
        free(d);
        return NULL;
    }
    d->first = true;
    return d;
}

struct dirent *readdir(DIR *d)
{
    if (d == NULL || d->find == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    if (!d->first && !FindNextFileW(d->find, &d->data)) {
        return NULL;
    }
    d->first = false;
    if (WideCharToMultiByte(CP_UTF8, 0, d->data.cFileName, -1, d->entry.d_name, sizeof(d->entry.d_name), NULL,
                            NULL) <= 0) {
        d->entry.d_name[0] = '?';
        d->entry.d_name[1] = 0;
    }
    DWORD a = d->data.dwFileAttributes;
    d->entry.d_type = (a & FILE_ATTRIBUTE_DIRECTORY) ? DT_DIR : (a & FILE_ATTRIBUTE_DEVICE) ? DT_UNKNOWN : DT_REG;
    return &d->entry;
}

void rewinddir(DIR *d)
{
    if (d == NULL) {
        return;
    }
    if (d->find != INVALID_HANDLE_VALUE) {
        FindClose(d->find);
    }
    d->find = FindFirstFileW(d->pattern, &d->data);
    d->first = d->find != INVALID_HANDLE_VALUE;
}

int closedir(DIR *d)
{
    if (d == NULL) {
        return -1;
    }
    if (d->find != INVALID_HANDLE_VALUE) {
        FindClose(d->find);
    }
    free(d);
    return 0;
}

/* ---- getopt_long ----
 *
 * As GNU's: the operands (arguments that aren't options) moved after the
 * options before the first one is read, so optind ends at them.
 */
char *optarg;
int optind = 1, opterr = 1, optopt;
static int s_next;                      /* within a cluster of short options ("-fS") */
static bool s_permuted;

static const struct option *long_named(const struct option *longopts, const char *name, size_t len, int *index)
{
    for (int i = 0; longopts != NULL && longopts[i].name != NULL; i++) {
        if (strlen(longopts[i].name) == len && strncmp(longopts[i].name, name, len) == 0) {
            *index = i;
            return &longopts[i];
        }
    }
    return NULL;
}

/* Does argument a (an option) take the next as its value? */
static bool takes_next(const char *a, const char *optstring, const struct option *longopts)
{
    if (a[1] == '-') {
        const char *eq = strchr(a + 2, '=');
        int i;
        const struct option *o = long_named(longopts, a + 2, eq ? (size_t)(eq - a - 2) : strlen(a + 2), &i);
        return o != NULL && eq == NULL && o->has_arg == required_argument;
    }
    for (const char *p = a + 1; *p; p++) {
        const char *s = strchr(optstring, *p);
        if (s != NULL && s[1] == ':') {
            return p[1] == 0 && s[2] != ':';      /* "-d" "dir"; "-ddir" has it */
        }
    }
    return false;
}

static void permute(int argc, char **argv, const char *optstring, const struct option *longopts)
{
    char **ops = malloc(sizeof(char *) * (size_t)argc);
    char **rest = malloc(sizeof(char *) * (size_t)argc);
    if (ops == NULL || rest == NULL) {
        free(ops);
        free(rest);
        return;
    }
    int no = 0, nr = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) {
            ops[no++] = argv[i];
            while (++i < argc) {
                rest[nr++] = argv[i];
            }
            break;
        }
        if (a[0] == '-' && a[1] != 0) {
            ops[no++] = argv[i];
            if (takes_next(a, optstring, longopts) && i + 1 < argc) {
                ops[no++] = argv[++i];
            }
        } else {
            rest[nr++] = argv[i];
        }
    }
    memcpy(argv + 1, ops, sizeof(char *) * (size_t)no);
    memcpy(argv + 1 + no, rest, sizeof(char *) * (size_t)nr);
    free(ops);
    free(rest);
}

int getopt_long(int argc, char *const argv_in[], const char *optstring, const struct option *longopts,
                int *longindex)
{
    char **argv = (char **)argv_in;
    if (!s_permuted) {
        s_permuted = true;
        permute(argc, argv, optstring, longopts);
    }
    optarg = NULL;
    if (s_next == 0) {
        if (optind >= argc) {
            return -1;
        }
        const char *a = argv[optind];
        if (strcmp(a, "--") == 0) {
            optind++;
            return -1;
        }
        if (a[0] != '-' || a[1] == 0) {
            return -1;
        }
        if (a[1] == '-') {
            const char *name = a + 2, *eq = strchr(name, '=');
            int index = 0;
            const struct option *o = long_named(longopts, name, eq ? (size_t)(eq - name) : strlen(name), &index);
            optind++;
            if (o == NULL) {
                if (opterr) {
                    fprintf(stderr, "%s: unknown option --%s\n", argv[0], name);
                }
                optopt = 0;
                return '?';
            }
            if (o->has_arg == no_argument && eq != NULL) {
                if (opterr) {
                    fprintf(stderr, "%s: --%s takes no value\n", argv[0], o->name);
                }
                optopt = o->val;
                return '?';
            }
            if (o->has_arg != no_argument) {
                if (eq != NULL) {
                    optarg = (char *)eq + 1;
                } else if (o->has_arg == required_argument) {
                    if (optind >= argc) {
                        if (opterr) {
                            fprintf(stderr, "%s: --%s wants a value\n", argv[0], o->name);
                        }
                        optopt = o->val;
                        return optstring[0] == ':' ? ':' : '?';
                    }
                    optarg = argv[optind++];
                }
            }
            if (longindex != NULL) {
                *longindex = index;
            }
            if (o->flag != NULL) {
                *o->flag = o->val;
                return 0;
            }
            return o->val;
        }
        s_next = 1;
    }
    const char *a = argv[optind];
    char c = a[s_next++];
    const char *s = c != ':' ? strchr(optstring, c) : NULL;
    bool last = a[s_next] == 0;
    if (s == NULL) {
        if (last) {
            s_next = 0;
            optind++;
        }
        if (opterr) {
            fprintf(stderr, "%s: unknown option -%c\n", argv[0], c);
        }
        optopt = c;
        return '?';
    }
    if (s[1] == ':') {
        if (!last) {
            optarg = (char *)a + s_next;            /* -ddir */
        } else if (s[2] != ':') {
            if (optind + 1 >= argc) {
                s_next = 0;
                optind++;
                if (opterr) {
                    fprintf(stderr, "%s: -%c wants a value\n", argv[0], c);
                }
                optopt = c;
                return optstring[0] == ':' ? ':' : '?';
            }
            optarg = argv[optind + 1];
            optind++;
        }
        s_next = 0;
        optind++;
        return c;
    }
    if (last) {
        s_next = 0;
        optind++;
    }
    return c;
}
