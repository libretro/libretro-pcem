/* Content at paths only the frontend can open ("saf://..." from Android's
 * storage access), through its VFS: libretro_vfs.c. A file that opens disk
 * images includes this after its other headers, and its fopen becomes
 * pcem_fopen, which is fopen for every other path. */
#ifndef PCEM_LIBRETRO_VFS_H
#define PCEM_LIBRETRO_VFS_H
#ifdef __LIBRETRO__
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif
FILE *pcem_fopen(const char *path, const char *mode);
/* Whether the path starts with a scheme and "://" (RFC 3986), and VFS is there */
int pcem_path_has_scheme(const char *path);
int pcem_path_exists(const char *path);
#ifdef RETRO_API_VERSION
void pcem_vfs_init(retro_environment_t environ_cb);
#endif
#ifdef __cplusplus
}
#endif

#if !defined(PCEM_VFS_IMPL) && !defined(__cplusplus)
#undef fopen
#define fopen(path, mode) pcem_fopen(path, mode)
#endif
#endif
#endif
