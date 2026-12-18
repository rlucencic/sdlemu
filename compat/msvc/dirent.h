#pragma once

/*
 * <dirent.h> for MSVC builds: a folder's entries through FindFirstFileW
 * (posix.c), their names in UTF-8. d_type is DT_DIR, DT_REG or DT_UNKNOWN.
 */
#define DT_UNKNOWN  0
#define DT_DIR      4
#define DT_REG      8
#define DT_LNK      10

struct dirent {
    unsigned char d_type;
    char d_name[1024];
};

typedef struct sdlemu_dir DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);
void rewinddir(DIR *dir);
