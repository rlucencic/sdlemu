#pragma once

/*
 * Forced into every C file of a machine built by MSVC (cl.exe, and clang-cl
 * in its MSVC mode): the GNU C that the cores share with the ESP32 boards
 * (atomic builtins, bit builtins, attributes) in MSVC's terms, and the
 * POSIX names that MSVC's C runtime has under others. GCC and Clang never
 * see it; the cores stay as the boards build them.
 *
 * Only names that can't collide with a core's own go here (no io.h: the
 * cores have statics named dup, send, raise...); <unistd.h>, <strings.h>
 * and <dirent.h> are this folder's stand-ins, posix.c their functions.
 */
#if !defined(_MSC_VER)
#error "sdlemu_msvc.h is for MSVC builds"
#endif

#include <direct.h>
#include <intrin.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
/* (no <time.h> or <stdio.h>: a core may have its own clock() or the like;
 * and not the C runtime's min() and max() macros, which no POSIX code
 * expects: emu8950 defines its own)
 */
#undef min
#undef max

/* ---- GNU keywords and attributes ---- */

#ifndef __clang__
/* (clang-cl knows these; its own headers need them) */
#define __attribute__(x)
#define __extension__
#endif
#define __restrict__ __restrict
#define __inline__ __inline

/* ---- GNU builtins ---- */

#define __builtin_expect(x, v)          (x)
#define __builtin_unreachable()         __assume(0)
#define __builtin_assume_aligned(p, ...) ((void *)(p))
#define __builtin_bswap16(x)            _byteswap_ushort((unsigned short)(x))
#define __builtin_bswap32(x)            _byteswap_ulong((unsigned long)(x))
#define __builtin_bswap64(x)            _byteswap_uint64((unsigned long long)(x))
#define __builtin_popcount(x)           sdlemu_popcount32((uint32_t)(x))
#define __builtin_popcountl(x)          sdlemu_popcount32((uint32_t)(x))
#define __builtin_popcountll(x)         sdlemu_popcount64((uint64_t)(x))
#define __builtin_parity(x)             (sdlemu_popcount32((uint32_t)(x)) & 1)
#define __builtin_ctz(x)                sdlemu_ctz32((uint32_t)(x))
#define __builtin_ctzl(x)               sdlemu_ctz32((uint32_t)(x))
#define __builtin_ctzll(x)              sdlemu_ctz64((uint64_t)(x))
#define __builtin_clz(x)                sdlemu_clz32((uint32_t)(x))
#define __builtin_clzl(x)               sdlemu_clz32((uint32_t)(x))
#define __builtin_clzll(x)              sdlemu_clz64((uint64_t)(x))
#if defined(_M_X64)
#define __builtin_ia32_rdtsc()          __rdtsc()
#endif

static __forceinline int sdlemu_popcount32(uint32_t v)
{
    v = v - ((v >> 1) & 0x55555555u);
    v = (v & 0x33333333u) + ((v >> 2) & 0x33333333u);
    return (int)((((v + (v >> 4)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24);
}

static __forceinline int sdlemu_popcount64(uint64_t v)
{
    return sdlemu_popcount32((uint32_t)v) + sdlemu_popcount32((uint32_t)(v >> 32));
}

/* (as GCC's, undefined for 0) */
static __forceinline int sdlemu_ctz32(uint32_t v)
{
    unsigned long i;
    return _BitScanForward(&i, v) ? (int)i : 32;
}

static __forceinline int sdlemu_ctz64(uint64_t v)
{
    unsigned long i;
    return _BitScanForward64(&i, v) ? (int)i : 64;
}

static __forceinline int sdlemu_clz32(uint32_t v)
{
    unsigned long i;
    return _BitScanReverse(&i, v) ? 31 - (int)i : 32;
}

static __forceinline int sdlemu_clz64(uint64_t v)
{
    unsigned long i;
    return _BitScanReverse64(&i, v) ? 63 - (int)i : 64;
}

/* ---- GNU atomic builtins ----
 *
 * __atomic_*(&object, ...) on integers, booleans and pointers, as GCC's:
 * the cores' rings between the emulation and the other threads. Loads and
 * stores: on x64 a plain access is acquire or release already (the
 * compiler kept from moving others across it); ARM64 needs barriers (its
 * volatile accesses order nothing). Read-modify-writes: the _Interlocked
 * intrinsics, full barriers on both.
 */
#ifndef __ATOMIC_RELAXED
#define __ATOMIC_RELAXED    0
#define __ATOMIC_CONSUME    1
#define __ATOMIC_ACQUIRE    2
#define __ATOMIC_RELEASE    3
#define __ATOMIC_ACQ_REL    4
#define __ATOMIC_SEQ_CST    5
#endif

#if defined(_M_ARM64) || defined(_M_ARM64EC)
#define SDLEMU_DMB()            __dmb(0xB)      /* ISH */
#define SDLEMU_LOAD(bits, p)    ((uint##bits##_t)__iso_volatile_load##bits((const volatile __int##bits *)(p)))
#define SDLEMU_STORE(bits, p, v) __iso_volatile_store##bits((volatile __int##bits *)(p), (__int##bits)(v))
#define SDLEMU_AFTER_LOAD(o)    do { if ((o) != __ATOMIC_RELAXED) SDLEMU_DMB(); } while (0)
#define SDLEMU_BEFORE_STORE(o)  do { if ((o) != __ATOMIC_RELAXED) SDLEMU_DMB(); } while (0)
#define SDLEMU_AFTER_STORE(o)   do { if ((o) == __ATOMIC_SEQ_CST) SDLEMU_DMB(); } while (0)
#define SDLEMU_FULL_FENCE()     SDLEMU_DMB()
#else
#define SDLEMU_LOAD(bits, p)    (*(const volatile uint##bits##_t *)(p))
#define SDLEMU_STORE(bits, p, v) (*(volatile uint##bits##_t *)(p) = (uint##bits##_t)(v))
#define SDLEMU_AFTER_LOAD(o)    _ReadWriteBarrier()
#define SDLEMU_BEFORE_STORE(o)  _ReadWriteBarrier()
#define SDLEMU_AFTER_STORE(o)   do { if ((o) == __ATOMIC_SEQ_CST) _mm_mfence(); else _ReadWriteBarrier(); } while (0)
#define SDLEMU_FULL_FENCE()     _mm_mfence()
#endif

/* The same operations for each size, on unsigned integers */
#define SDLEMU_SIZE_OPS(bits, ib, sfx)                                                                         \
    static __forceinline uint##bits##_t sdlemu_ld##bits(const volatile void *p, int o)                         \
    {                                                                                                          \
        uint##bits##_t v = SDLEMU_LOAD(bits, p);                                                               \
        SDLEMU_AFTER_LOAD(o);                                                                                  \
        return v;                                                                                              \
    }                                                                                                          \
    static __forceinline void sdlemu_st##bits(volatile void *p, uint##bits##_t v, int o)                       \
    {                                                                                                          \
        SDLEMU_BEFORE_STORE(o);                                                                                \
        SDLEMU_STORE(bits, p, v);                                                                              \
        SDLEMU_AFTER_STORE(o);                                                                                 \
    }                                                                                                          \
    static __forceinline uint##bits##_t sdlemu_xchg##bits(volatile void *p, uint##bits##_t v)                  \
    {                                                                                                          \
        return (uint##bits##_t)_InterlockedExchange##sfx((volatile ib *)p, (ib)v);                             \
    }                                                                                                          \
    static __forceinline bool sdlemu_cas##bits(volatile void *p, uint##bits##_t *expected, uint##bits##_t v)   \
    {                                                                                                          \
        uint##bits##_t was = (uint##bits##_t)_InterlockedCompareExchange##sfx((volatile ib *)p, (ib)v,         \
                                                                               (ib)*expected);                 \
        if (was == *expected) {                                                                                \
            return true;                                                                                       \
        }                                                                                                      \
        *expected = was;                                                                                       \
        return false;                                                                                          \
    }                                                                                                          \
    static __forceinline uint##bits##_t sdlemu_add##bits(volatile void *p, uint##bits##_t v)                   \
    {                                                                                                          \
        return (uint##bits##_t)_InterlockedExchangeAdd##sfx((volatile ib *)p, (ib)v);                          \
    }                                                                                                          \
    static __forceinline uint##bits##_t sdlemu_or##bits(volatile void *p, uint##bits##_t v)                    \
    {                                                                                                          \
        return (uint##bits##_t)_InterlockedOr##sfx((volatile ib *)p, (ib)v);                                   \
    }                                                                                                          \
    static __forceinline uint##bits##_t sdlemu_and##bits(volatile void *p, uint##bits##_t v)                   \
    {                                                                                                          \
        return (uint##bits##_t)_InterlockedAnd##sfx((volatile ib *)p, (ib)v);                                  \
    }                                                                                                          \
    static __forceinline uint##bits##_t sdlemu_xor##bits(volatile void *p, uint##bits##_t v)                   \
    {                                                                                                          \
        return (uint##bits##_t)_InterlockedXor##sfx((volatile ib *)p, (ib)v);                                  \
    }

SDLEMU_SIZE_OPS(8, char, 8)
SDLEMU_SIZE_OPS(16, short, 16)
SDLEMU_SIZE_OPS(32, long, )
SDLEMU_SIZE_OPS(64, __int64, 64)

/* Each type's operations on its size's, with its own type for the result */
#define SDLEMU_TYPE_OPS(name, T, bits)                                                                          \
    static __forceinline T sdlemu_load_##name(const volatile void *p, int o)                                   \
    {                                                                                                          \
        return (T)sdlemu_ld##bits(p, o);                                                                       \
    }                                                                                                          \
    static __forceinline void sdlemu_store_##name(volatile void *p, T v, int o)                                \
    {                                                                                                          \
        sdlemu_st##bits(p, (uint##bits##_t)v, o);                                                              \
    }                                                                                                          \
    static __forceinline T sdlemu_exchange_##name(volatile void *p, T v, int o)                                \
    {                                                                                                          \
        (void)o;                                                                                               \
        return (T)sdlemu_xchg##bits(p, (uint##bits##_t)v);                                                     \
    }                                                                                                          \
    static __forceinline bool sdlemu_cas_##name(volatile void *p, void *expected, T v, bool weak, int so, int fo) \
    {                                                                                                          \
        (void)weak, (void)so, (void)fo;                                                                        \
        uint##bits##_t e = (uint##bits##_t) * (T *)expected;                                                   \
        bool ok = sdlemu_cas##bits(p, &e, (uint##bits##_t)v);                                                  \
        *(T *)expected = (T)e;                                                                                 \
        return ok;                                                                                             \
    }                                                                                                          \
    static __forceinline T sdlemu_fetch_add_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        (void)o;                                                                                               \
        return (T)sdlemu_add##bits(p, (uint##bits##_t)v);                                                      \
    }                                                                                                          \
    static __forceinline T sdlemu_fetch_sub_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        (void)o;                                                                                               \
        return (T)sdlemu_add##bits(p, (uint##bits##_t)(0 - (uint##bits##_t)v));                                \
    }                                                                                                          \
    static __forceinline T sdlemu_fetch_or_##name(volatile void *p, T v, int o)                                \
    {                                                                                                          \
        (void)o;                                                                                               \
        return (T)sdlemu_or##bits(p, (uint##bits##_t)v);                                                       \
    }                                                                                                          \
    static __forceinline T sdlemu_fetch_and_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        (void)o;                                                                                               \
        return (T)sdlemu_and##bits(p, (uint##bits##_t)v);                                                      \
    }                                                                                                          \
    static __forceinline T sdlemu_fetch_xor_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        (void)o;                                                                                               \
        return (T)sdlemu_xor##bits(p, (uint##bits##_t)v);                                                      \
    }                                                                                                          \
    static __forceinline T sdlemu_add_fetch_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        return (T)(sdlemu_fetch_add_##name(p, v, o) + v);                                                      \
    }                                                                                                          \
    static __forceinline T sdlemu_sub_fetch_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        return (T)(sdlemu_fetch_sub_##name(p, v, o) - v);                                                      \
    }                                                                                                          \
    static __forceinline T sdlemu_or_fetch_##name(volatile void *p, T v, int o)                                \
    {                                                                                                          \
        return (T)(sdlemu_fetch_or_##name(p, v, o) | v);                                                       \
    }                                                                                                          \
    static __forceinline T sdlemu_and_fetch_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        return (T)(sdlemu_fetch_and_##name(p, v, o) & v);                                                      \
    }                                                                                                          \
    static __forceinline T sdlemu_xor_fetch_##name(volatile void *p, T v, int o)                               \
    {                                                                                                          \
        return (T)(sdlemu_fetch_xor_##name(p, v, o) ^ v);                                                      \
    }

SDLEMU_TYPE_OPS(bool, bool, 8)
SDLEMU_TYPE_OPS(char, char, 8)
SDLEMU_TYPE_OPS(schar, signed char, 8)
SDLEMU_TYPE_OPS(uchar, unsigned char, 8)
SDLEMU_TYPE_OPS(short, short, 16)
SDLEMU_TYPE_OPS(ushort, unsigned short, 16)
SDLEMU_TYPE_OPS(int, int, 32)
SDLEMU_TYPE_OPS(uint, unsigned int, 32)
SDLEMU_TYPE_OPS(long, long, 32)
SDLEMU_TYPE_OPS(ulong, unsigned long, 32)
SDLEMU_TYPE_OPS(llong, long long, 64)
SDLEMU_TYPE_OPS(ullong, unsigned long long, 64)

/* Pointers: the result is a void * (as good as the pointer's type in C) */
static __forceinline void *sdlemu_load_ptr(const volatile void *p, int o)
{
    return (void *)(uintptr_t)sdlemu_ld64(p, o);
}

static __forceinline void sdlemu_store_ptr(volatile void *p, const volatile void *v, int o)
{
    sdlemu_st64(p, (uint64_t)(uintptr_t)v, o);
}

static __forceinline void *sdlemu_exchange_ptr(volatile void *p, const volatile void *v, int o)
{
    (void)o;
    return (void *)(uintptr_t)sdlemu_xchg64(p, (uint64_t)(uintptr_t)v);
}

static __forceinline bool sdlemu_cas_ptr(volatile void *p, void *expected, const volatile void *v, bool weak, int so,
                                         int fo)
{
    (void)weak, (void)so, (void)fo;
    return sdlemu_cas64(p, (uint64_t *)expected, (uint64_t)(uintptr_t)v);
}

/* The object's type, as a value (the comma drops its qualifiers); cl.exe
 * gets the volatile ones too in case it keeps them
 */
#ifdef __clang__
#define SDLEMU_VOLATILE_CASES(op)
#else
#define SDLEMU_VOLATILE_CASES(op)                                                                             \
    volatile bool: sdlemu_##op##_bool, volatile char: sdlemu_##op##_char,                                      \
    volatile signed char: sdlemu_##op##_schar, volatile unsigned char: sdlemu_##op##_uchar,                    \
    volatile short: sdlemu_##op##_short, volatile unsigned short: sdlemu_##op##_ushort,                        \
    volatile int: sdlemu_##op##_int, volatile unsigned int: sdlemu_##op##_uint,                                \
    volatile long: sdlemu_##op##_long, volatile unsigned long: sdlemu_##op##_ulong,                            \
    volatile long long: sdlemu_##op##_llong, volatile unsigned long long: sdlemu_##op##_ullong,
#endif

#define SDLEMU_INT_OP(op, p)                                                                                  \
    _Generic(((void)0, *(p)),                                                                                  \
        bool: sdlemu_##op##_bool, char: sdlemu_##op##_char, signed char: sdlemu_##op##_schar,                  \
        unsigned char: sdlemu_##op##_uchar, short: sdlemu_##op##_short, unsigned short: sdlemu_##op##_ushort, \
        int: sdlemu_##op##_int, unsigned int: sdlemu_##op##_uint, long: sdlemu_##op##_long,                    \
        unsigned long: sdlemu_##op##_ulong, long long: sdlemu_##op##_llong,                                    \
        unsigned long long: sdlemu_##op##_ullong,                                                              \
        SDLEMU_VOLATILE_CASES(op)                                                                              \
        default: sdlemu_##op##_ptr)

/* (no pointer arithmetic or bit operations here: integers only) */
#define SDLEMU_ARITH_OP(op, p)                                                                                \
    _Generic(((void)0, *(p)),                                                                                  \
        bool: sdlemu_##op##_bool, char: sdlemu_##op##_char, signed char: sdlemu_##op##_schar,                  \
        unsigned char: sdlemu_##op##_uchar, short: sdlemu_##op##_short, unsigned short: sdlemu_##op##_ushort, \
        int: sdlemu_##op##_int, unsigned int: sdlemu_##op##_uint, long: sdlemu_##op##_long,                    \
        unsigned long: sdlemu_##op##_ulong, long long: sdlemu_##op##_llong,                                    \
        SDLEMU_VOLATILE_CASES(op)                                                                              \
        unsigned long long: sdlemu_##op##_ullong)

#define __atomic_load_n(p, o)                   SDLEMU_INT_OP(load, p)((p), (o))
#define __atomic_store_n(p, v, o)               SDLEMU_INT_OP(store, p)((p), (v), (o))
#define __atomic_exchange_n(p, v, o)            SDLEMU_INT_OP(exchange, p)((p), (v), (o))
#define __atomic_compare_exchange_n(p, e, v, w, so, fo) SDLEMU_INT_OP(cas, p)((p), (e), (v), (w), (so), (fo))
#define __atomic_fetch_add(p, v, o)             SDLEMU_ARITH_OP(fetch_add, p)((p), (v), (o))
#define __atomic_fetch_sub(p, v, o)             SDLEMU_ARITH_OP(fetch_sub, p)((p), (v), (o))
#define __atomic_fetch_or(p, v, o)              SDLEMU_ARITH_OP(fetch_or, p)((p), (v), (o))
#define __atomic_fetch_and(p, v, o)             SDLEMU_ARITH_OP(fetch_and, p)((p), (v), (o))
#define __atomic_fetch_xor(p, v, o)             SDLEMU_ARITH_OP(fetch_xor, p)((p), (v), (o))
#define __atomic_add_fetch(p, v, o)             SDLEMU_ARITH_OP(add_fetch, p)((p), (v), (o))
#define __atomic_sub_fetch(p, v, o)             SDLEMU_ARITH_OP(sub_fetch, p)((p), (v), (o))
#define __atomic_or_fetch(p, v, o)              SDLEMU_ARITH_OP(or_fetch, p)((p), (v), (o))
#define __atomic_and_fetch(p, v, o)             SDLEMU_ARITH_OP(and_fetch, p)((p), (v), (o))
#define __atomic_xor_fetch(p, v, o)             SDLEMU_ARITH_OP(xor_fetch, p)((p), (v), (o))
#define __atomic_test_and_set(p, o)             (sdlemu_xchg8((p), 1) != 0)
#define __atomic_clear(p, o)                    sdlemu_st8((p), 0, (o))
#define __atomic_signal_fence(o)                _ReadWriteBarrier()
#define __atomic_thread_fence(o)                SDLEMU_FULL_FENCE()
#define __sync_synchronize()                    SDLEMU_FULL_FENCE()

/* ---- POSIX names ---- */

typedef intptr_t ssize_t;

/* 64-bit file offsets and sizes (MSVC's off_t is a long, 32 bits, and so
 * is struct stat's st_size): off_t a long long before <sys/types.h> takes
 * its own, stat() and fstat() the CRT's 64-bit ones (struct _stat64 and
 * its calls: every file here gets this header, so all agree)
 */
#ifndef _OFF_T_DEFINED
#define _OFF_T_DEFINED
typedef long _off_t;
typedef long long off_t;
#endif
#include <sys/types.h>
#include <sys/stat.h>
#define stat _stat64
#define fstat _fstat64
#define fseeko _fseeki64
#define ftello _ftelli64

#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define strtok_r strtok_s

#define localtime_r(t, tm) (localtime_s((tm), (t)) == 0 ? (tm) : NULL)
#define gmtime_r(t, tm) (gmtime_s((tm), (t)) == 0 ? (tm) : NULL)
#define timegm _mkgmtime

#define mkdir(path, mode) _mkdir(path)

#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#define S_ISREG(m) (((m) & _S_IFMT) == _S_IFREG)
#endif
/* (Windows has the owner's read and write bits alone: a file is read-only
 * or not)
 */
#ifndef S_IRUSR
#define S_IRUSR _S_IREAD
#define S_IWUSR _S_IWRITE
#define S_IXUSR _S_IEXEC
#define S_IRWXU (_S_IREAD | _S_IWRITE | _S_IEXEC)
#endif

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

/* posix.c */
#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#endif
typedef int clockid_t;
struct timespec;
int clock_gettime(clockid_t clock, struct timespec *ts);
int usleep(unsigned int us);
int nanosleep(const struct timespec *req, struct timespec *rem);
size_t strlcpy(char *to, const char *from, size_t size);
