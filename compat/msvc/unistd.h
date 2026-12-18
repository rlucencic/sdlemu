#pragma once

/*
 * <unistd.h> for MSVC builds (sdlemu_msvc.h is forced in before it): the
 * calls the cores and the glue use, on the C runtime's underscored names.
 * Files are opened in binary mode unless O_TEXT is asked (posix.c sets
 * _fmode), and offsets are 64-bit.
 */
#include <direct.h>
#include <io.h>
#include <process.h>
#include <stdlib.h>

#ifndef F_OK
#define F_OK 0
#define W_OK 2
#define R_OK 4
#define X_OK 0                  /* (no such bit: existence) */
#endif

#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#endif

#define lseek _lseeki64
#define ftruncate(fd, size) _chsize_s((fd), (long long)(size))
#define fsync _commit

/* posix.c: at an offset, the file position untouched (Windows' ReadFile
 * and WriteFile with an OVERLAPPED's offset), safe from several threads
 */
ssize_t pread(int fd, void *buf, size_t n, off_t offset);
ssize_t pwrite(int fd, const void *buf, size_t n, off_t offset);
