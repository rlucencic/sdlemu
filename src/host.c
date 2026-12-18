/*
 * The system's side of the runtime on Linux, macOS and Windows: emu/host.h,
 * and emu_internal.h's sys_*() (the status page's facts, threads' CPU
 * time, signals, the settings folder's lock)
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#else
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
#endif
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "emu/host.h"
#include "emu/net.h"
#include "emu_internal.h"

const char *emu_home_dir(void)
{
    static char s_home[1024];
    if (s_home[0] == 0) {
        const char *home = SDL_GetUserFolder(SDL_FOLDER_HOME);
        snprintf(s_home, sizeof(s_home), "%s", home && home[0] ? home : ".");
#ifdef _WIN32
        for (char *p = s_home; *p; p++) {
            *p = *p == '\\' ? '/' : *p;
        }
#endif
        size_t n = strlen(s_home);
        while (n > 1 && s_home[n - 1] == '/' && !(n == 3 && s_home[1] == ':')) {
            s_home[--n] = 0;
        }
    }
    return s_home;
}

bool emu_path_absolute(const char *path)
{
    if (path == NULL || path[0] == 0) {
        return false;
    }
#ifdef _WIN32
    if (path[0] == '/' || path[0] == '\\') {
        return true;
    }
    return ((path[0] | 32) >= 'a' && (path[0] | 32) <= 'z') && path[1] == ':';
#else
    return path[0] == '/';
#endif
}

#ifdef _WIN32

/* UTF-8 to UTF-16 (NULL when it won't fit) */
static wchar_t *wide(const char *s, wchar_t *buf, int len)
{
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, buf, len) > 0 ? buf : NULL;
}

bool emu_disk_space(const char *path, uint64_t *total, uint64_t *avail)
{
    wchar_t w[1100];
    ULARGE_INTEGER free_to_user, size, free_all;
    if (wide(path, w, 1100) == NULL || !GetDiskFreeSpaceExW(w, &free_to_user, &size, &free_all)) {
        return false;
    }
    *total = size.QuadPart;
    *avail = free_to_user.QuadPart;
    return true;
}

bool emu_rename(const char *from, const char *to)
{
    wchar_t a[1100], b[1100];
    return wide(from, a, 1100) && wide(to, b, 1100) &&
           MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH);
}

void sys_hostname(char *buf, size_t len)
{
    wchar_t w[256];
    DWORD n = 256;
    buf[0] = 0;
    if (GetComputerNameExW(ComputerNameDnsHostname, w, &n)) {
        WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, (int)len, NULL, NULL);
    }
}

void sys_info(emu_host_info_t *h, const char *data_dir)
{
    memset(h, 0, sizeof(*h));
#if defined(_M_ARM64)
    snprintf(h->model, sizeof(h->model), "Windows ARM64");
#else
    snprintf(h->model, sizeof(h->model), "Windows x64");
#endif
    sys_hostname(h->hostname, sizeof(h->hostname));
    ULONG size = 16384;
    IP_ADAPTER_ADDRESSES *list = malloc(size);
    if (list != NULL && GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                             GAA_FLAG_SKIP_DNS_SERVER, NULL, list, &size) == NO_ERROR) {
        for (IP_ADAPTER_ADDRESSES *a = list; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
                (a->FriendlyName && wcsncmp(a->FriendlyName, L"vEthernet", 9) == 0)) {
                continue;               /* (Hyper-V's and WSL's switches: not where the page is) */
            }
            for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr->sa_family != AF_INET) {
                    continue;
                }
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &((struct sockaddr_in *)u->Address.lpSockaddr)->sin_addr, ip, sizeof(ip));
                size_t n = strlen(h->address);
                snprintf(h->address + n, sizeof(h->address) - n, "%s%s", n ? ", " : "", ip);
            }
        }
    }
    free(list);
    h->uptime = (long)(GetTickCount64() / 1000);
    MEMORYSTATUSEX mem = { .dwLength = sizeof(mem) };
    if (GlobalMemoryStatusEx(&mem)) {
        h->mem_total = mem.ullTotalPhys;
        h->mem_free = mem.ullAvailPhys;
    }
    emu_disk_space(data_dir, &h->data_total, &h->data_free);
}

uint64_t sys_thread_cpu_ns(void)
{
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
        return 0;
    }
    uint64_t k = ((uint64_t)kernel.dwHighDateTime << 32) | kernel.dwLowDateTime;
    uint64_t u = ((uint64_t)user.dwHighDateTime << 32) | user.dwLowDateTime;
    return (k + u) * 100;
}

void sys_init(void (*on_signal)(int))
{
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGBREAK, on_signal);
    _set_fmode(_O_BINARY);              /* open() and fopen() as on the others: no CR LF */
    emu_net_init();
}

/* A lock file of the folder's own (Windows locks files, not folders) */
intptr_t sys_lock_dir(const char *dir)
{
    char path[1100];
    wchar_t w[1100];
    snprintf(path, sizeof(path), "%s/.lock", dir);
    if (wide(path, w, 1100) == NULL) {
        return -1;
    }
    HANDLE f = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        return -1;
    }
    OVERLAPPED at = { 0 };
    if (!LockFileEx(f, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &at)) {
        CloseHandle(f);
        return -1;
    }
    return (intptr_t)f;
}

void sys_unlock_dir(intptr_t lock)
{
    if (lock != -1) {
        CloseHandle((HANDLE)lock);      /* the lock goes with it */
    }
}

FILE *sys_temp_file(const char *base, char *path, size_t len)
{
    static volatile LONG s_n;
    snprintf(path, len, "%s.%d-%ld.tmp", base, _getpid(), (long)InterlockedIncrement(&s_n));
    return fopen(path, "wb");
}

#else /* Linux, macOS */

bool emu_disk_space(const char *path, uint64_t *total, uint64_t *avail)
{
    struct statvfs vfs;
    if (statvfs(path, &vfs) != 0) {
        return false;
    }
    *total = (uint64_t)vfs.f_blocks * vfs.f_frsize;
    *avail = (uint64_t)vfs.f_bavail * vfs.f_frsize;
    return true;
}

bool emu_rename(const char *from, const char *to)
{
    return rename(from, to) == 0;
}

void sys_hostname(char *buf, size_t len)
{
    buf[0] = 0;
    gethostname(buf, len - 1);
    buf[len - 1] = 0;
}

void sys_info(emu_host_info_t *h, const char *data_dir)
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
    sys_hostname(h->hostname, sizeof(h->hostname));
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
    emu_disk_space(data_dir, &h->data_total, &h->data_free);
}

uint64_t sys_thread_cpu_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void sys_init(void (*on_signal)(int))
{
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);           /* (a console read in the background: EIO, not a stop) */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

intptr_t sys_lock_dir(const char *dir)
{
#ifndef O_DIRECTORY
#define O_DIRECTORY 0
#endif
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    while (fd >= 0 && flock(fd, LOCK_EX) != 0) {
        if (errno != EINTR) {
            close(fd);
            fd = -1;
        }
    }
    return fd;
}

void sys_unlock_dir(intptr_t lock)
{
    if (lock >= 0) {
        close((int)lock);               /* the lock goes with it */
    }
}

FILE *sys_temp_file(const char *base, char *path, size_t len)
{
    snprintf(path, len, "%s.XXXXXX", base);
    int fd = mkstemp(path);
    if (fd < 0) {
        return NULL;
    }
    fchmod(fd, 0644);
    FILE *f = fdopen(fd, "w");
    if (f == NULL) {
        close(fd);
        unlink(path);
    }
    return f;
}

#endif
