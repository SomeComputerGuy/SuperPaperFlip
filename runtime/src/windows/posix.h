#pragma once
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#include <cstdlib>

#ifndef O_CLOEXEC
#define O_CLOEXEC _O_NOINHERIT
#endif
#ifndef O_DIRECTORY
#define O_DIRECTORY 0x10000000
#endif
#define POSIX_FADV_DONTNEED 4

int setenv(const char* name, const char* value, int overwrite);
int unsetenv(const char* name);
int fsync(int fd);
ssize_t pread(int fd, void* out, size_t n, off_t at);
ssize_t pwrite(int fd, const void* in, size_t n, off_t at);
inline int posix_fadvise(int, off_t, off_t, int) { return 0; }

int mkdir(const char* path, int mode);
