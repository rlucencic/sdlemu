#pragma once

/*
 * What the desktop asks of its system (Linux, macOS, Windows): the runtime's
 * and the machines' glue. Paths are UTF-8; '/' works on Windows too.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The home folder, with '/' between its names (Windows' too), no '/' at
 * its end: SDL's
 */
const char *emu_home_dir(void);

/* A path from the root (or a drive: C:/..., C:\..., \\server\...) */
bool emu_path_absolute(const char *path);

/* The file system's size and the space a user may still write, in bytes */
bool emu_disk_space(const char *path, uint64_t *total, uint64_t *avail);

/* rename(), replacing `to` if it's there (as POSIX's; Windows' rename()
 * doesn't)
 */
bool emu_rename(const char *from, const char *to);
