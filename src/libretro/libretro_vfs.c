/* The frontend's files as stdio streams: content at a path only the frontend
 * can open (Android's storage access hands over "saf://..." paths) is opened
 * through its VFS and wrapped in a FILE, which the floppy, hard disk and CD
 * code then read and write as any other (libretro_vfs.h turns their fopen
 * into pcem_fopen). fopencookie on glibc, funopen on Android (bionic has it
 * at every API level; funopen64 only from 24) and Apple's libc. Windows has
 * neither, and no such paths: there pcem_fopen is fopen. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* fopencookie */
#endif
#define PCEM_VFS_IMPL
#include "libretro.h"
#include "libretro_vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

static struct retro_vfs_interface *vfs;

#if !defined(_WIN32)
static unsigned vfs_mode(const char *mode) {
    const int plus = strchr(mode, '+') != NULL;
    if (mode[0] == 'r') return plus ? RETRO_VFS_FILE_ACCESS_READ_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING : RETRO_VFS_FILE_ACCESS_READ;
    if (mode[0] == 'a') return RETRO_VFS_FILE_ACCESS_READ_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING;
    return plus ? RETRO_VFS_FILE_ACCESS_READ_WRITE : RETRO_VFS_FILE_ACCESS_WRITE;
}
/* RetroArch's seek returns 0, not the new position (libretro.h says the
 * position): the position is taken from tell, or stdio's own goes wrong
 * by the read-ahead and ftell gives -1. */
static int64_t vfs_seek_to(struct retro_vfs_file_handle *h, int64_t offset, int whence) {
    const int how = whence == SEEK_CUR ? RETRO_VFS_SEEK_POSITION_CURRENT :
                    whence == SEEK_END ? RETRO_VFS_SEEK_POSITION_END : RETRO_VFS_SEEK_POSITION_START;
    if (vfs->seek(h, offset, how) < 0) return -1;
    return vfs->tell(h);
}
#endif

#if defined(__ANDROID__) || defined(__APPLE__) || defined(__FreeBSD__)
static int cookie_read(void *c, char *buffer, int size) {
    const int64_t n = vfs->read(c, buffer, (uint64_t)size);
    return n < 0 ? -1 : (int)n;
}
static int cookie_write(void *c, const char *buffer, int size) {
    const int64_t n = vfs->write(c, buffer, (uint64_t)size);
    return n < 0 ? -1 : (int)n;
}
static fpos_t cookie_seek(void *c, fpos_t offset, int whence) {
    return (fpos_t)vfs_seek_to(c, (int64_t)offset, whence);
}
static int cookie_close(void *c) { return vfs->close(c); }
#elif !defined(_WIN32)
static ssize_t cookie_read(void *c, char *buffer, size_t size) {
    const int64_t n = vfs->read(c, buffer, size);
    return n < 0 ? -1 : (ssize_t)n;
}
static ssize_t cookie_write(void *c, const char *buffer, size_t size) {
    const int64_t n = vfs->write(c, buffer, size);
    return n < 0 ? 0 : (ssize_t)n;
}
#ifdef __GLIBC__
typedef off64_t cookie_off;
#else
typedef off_t cookie_off;      /* musl */
#endif
static int cookie_seek(void *c, cookie_off *offset, int whence) {
    const int64_t at = vfs_seek_to(c, (int64_t)*offset, whence);
    if (at < 0) return -1;
    *offset = (cookie_off)at;
    return 0;
}
static int cookie_close(void *c) { return vfs->close(c); }
#endif

#if !defined(_WIN32)
static FILE *vfs_open(const char *path, const char *mode) {
    struct retro_vfs_file_handle *h = vfs->open(path, vfs_mode(mode), RETRO_VFS_FILE_ACCESS_HINT_NONE);
    if (!h) return NULL;
#if defined(__ANDROID__) || defined(__APPLE__) || defined(__FreeBSD__)
    FILE *f = funopen(h, cookie_read, cookie_write, cookie_seek, cookie_close);
#else
    cookie_io_functions_t io = {cookie_read, cookie_write, cookie_seek, cookie_close};
    FILE *f = fopencookie(h, mode, io);
#endif
    if (!f) vfs->close(h);
    return f;
}
#endif


int pcem_path_has_scheme(const char *path)
{
   const char *p = path;
   if (!vfs || !p || !((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) return 0;
   for (++p; (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
             *p == '+' || *p == '-' || *p == '.'; ++p) {}
   return p[0] == ':' && p[1] == '/' && p[2] == '/';
}

FILE *pcem_fopen(const char *path, const char *mode)
{
#if !defined(_WIN32)
   if (pcem_path_has_scheme(path)) return vfs_open(path, mode);
#endif
   return fopen(path, mode);
}

int pcem_path_exists(const char *path)
{
   FILE *f = pcem_fopen(path, "rb");
   if (!f) return 0;
   fclose(f);
   return 1;
}

void pcem_vfs_init(retro_environment_t environ_cb)
{
   struct retro_vfs_interface_info info = {3, NULL};
   if (!environ_cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &info) || !info.iface) return;
   vfs = info.iface;
}
