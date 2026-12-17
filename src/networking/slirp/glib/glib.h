/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * The part of GLib that libslirp uses, for the libretro core, which does not
 * link GLib: allocation, strings, logging, assertions, GString and GRand.
 * Running programs for guest forwards (fork_exec, g_spawn_*) is not offered:
 * those calls fail, as they do in libslirp on a host without fork.
 */
#ifndef PCEM_SLIRP_GLIB_SHIM_H
#define PCEM_SLIRP_GLIB_SHIM_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#ifndef _WIN32
/* GLib's headers bring in <signal.h>, which libslirp's fork_exec relies on */
#include <signal.h>
#else
/* and on Windows the CRT's open, read, lseek and close, for the TFTP server.
 * <io.h> would be PCem's own (includes/private/io.h), which also hides the
 * CRT's from <unistd.h>, and GCC 14 and later stop at an implicit
 * declaration: they are declared here */
#include <fcntl.h>
int __cdecl _open(const char *name, int flags, ...);
int __cdecl _read(int fd, void *buf, unsigned int count);
long __cdecl _lseek(int fd, long offset, int origin);
int __cdecl _close(int fd);
#define open(...) _open(__VA_ARGS__)
#define read(f, b, n) _read(f, b, n)
#define lseek(f, o, w) _lseek(f, o, w)
#define close(f) _close(f)
#endif

#ifdef _WIN32
#define G_OS_WIN32 1
#endif

/* Types */
typedef char gchar;
typedef unsigned char guchar;
typedef int gint;
typedef unsigned int guint;
typedef short gshort;
typedef unsigned short gushort;
typedef long glong;
typedef unsigned long gulong;
typedef int8_t gint8;
typedef uint8_t guint8;
typedef int16_t gint16;
typedef uint16_t guint16;
typedef int32_t gint32;
typedef uint32_t guint32;
typedef int64_t gint64;
typedef uint64_t guint64;
typedef size_t gsize;
typedef ptrdiff_t gssize;
typedef int gboolean;
typedef void *gpointer;
typedef const void *gconstpointer;
typedef double gdouble;
typedef char **GStrv;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#define GLIB_CHECK_VERSION(major, minor, micro) 1

/* Byte order */
#define G_LITTLE_ENDIAN 1234
#define G_BIG_ENDIAN 4321
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define G_BYTE_ORDER G_BIG_ENDIAN
#else
#define G_BYTE_ORDER G_LITTLE_ENDIAN
#endif

#if UINTPTR_MAX == 0xffffffffu
#define GLIB_SIZEOF_VOID_P 4
#else
#define GLIB_SIZEOF_VOID_P 8
#endif

#ifndef MIN
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif

/* Big-endian conversions (the stream helpers) */
static inline guint16 g_shim_bswap16(guint16 v) { return (guint16)((v >> 8) | (v << 8)); }
static inline guint32 g_shim_bswap32(guint32 v) {
        return (v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24);
}
#if G_BYTE_ORDER == G_BIG_ENDIAN
#define GUINT16_TO_BE(v) ((guint16)(v))
#define GUINT32_TO_BE(v) ((guint32)(v))
#else
#define GUINT16_TO_BE(v) g_shim_bswap16((guint16)(v))
#define GUINT32_TO_BE(v) g_shim_bswap32((guint32)(v))
#endif
#define GUINT16_FROM_BE(v) GUINT16_TO_BE(v)
#define GUINT32_FROM_BE(v) GUINT32_TO_BE(v)
#define GINT16_TO_BE(v) ((gint16)GUINT16_TO_BE((guint16)(v)))
#define GINT32_TO_BE(v) ((gint32)GUINT32_TO_BE((guint32)(v)))
#define GINT16_FROM_BE(v) GINT16_TO_BE(v)
#define GINT32_FROM_BE(v) GINT32_TO_BE(v)

/* Compiler helpers */
#if defined(__GNUC__) || defined(__clang__)
#define G_LIKELY(x) __builtin_expect(!!(x), 1)
#define G_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define G_GNUC_PRINTF(f, a) __attribute__((format(printf, f, a)))
#define G_GNUC_UNUSED __attribute__((unused))
#define G_GNUC_NORETURN __attribute__((noreturn))
#else
#define G_LIKELY(x) (x)
#define G_UNLIKELY(x) (x)
#define G_GNUC_PRINTF(f, a)
#define G_GNUC_UNUSED
#define G_GNUC_NORETURN
#endif
#define G_N_ELEMENTS(arr) (sizeof(arr) / sizeof((arr)[0]))
#define G_SIZEOF_MEMBER(type, member) (sizeof(((type *)0)->member))
#define G_STATIC_ASSERT(expr) typedef char G_STATIC_ASSERT_PASTE(g_static_assert_, __LINE__)[(expr) ? 1 : -1] G_GNUC_UNUSED
#define G_STATIC_ASSERT_PASTE(a, b) G_STATIC_ASSERT_PASTE2(a, b)
#define G_STATIC_ASSERT_PASTE2(a, b) a##b
#define G_STRFUNC __func__

/* Logging: to stderr, as GLib's default handler; g_error ends the program
 * as GLib's does, which libslirp calls only on a broken invariant */
#ifndef G_LOG_DOMAIN
#define G_LOG_DOMAIN "Slirp"
#endif
static inline void g_shim_log(const char *level, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static inline void g_shim_log(const char *level, const char *fmt, ...) {
        va_list ap;
        fprintf(stderr, "%s-%s: ", G_LOG_DOMAIN, level);
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);
        fputc('\n', stderr);
}
#define g_debug(...) ((void)0)
#define g_info(...) ((void)0)
#define g_message(...) g_shim_log("MESSAGE", __VA_ARGS__)
#define g_warning(...) g_shim_log("WARNING", __VA_ARGS__)
#define g_critical(...) g_shim_log("CRITICAL", __VA_ARGS__)
#define g_error(...)                                                                                                         \
        do {                                                                                                                 \
                g_shim_log("ERROR", __VA_ARGS__);                                                                            \
                abort();                                                                                                     \
        } while (0)

/* Assertions */
#define g_assert(expr)                                                                                                       \
        do {                                                                                                                 \
                if (G_UNLIKELY(!(expr)))                                                                                     \
                        g_error("%s:%d: assertion failed: %s", __FILE__, __LINE__, #expr);                                   \
        } while (0)
#define g_assert_not_reached() g_error("%s:%d: should not be reached", __FILE__, __LINE__)
#define g_return_if_fail(expr)                                                                                               \
        do {                                                                                                                 \
                if (G_UNLIKELY(!(expr))) {                                                                                   \
                        g_critical("%s: assertion '%s' failed", G_STRFUNC, #expr);                                           \
                        return;                                                                                              \
                }                                                                                                            \
        } while (0)
#define g_return_val_if_fail(expr, val)                                                                                      \
        do {                                                                                                                 \
                if (G_UNLIKELY(!(expr))) {                                                                                   \
                        g_critical("%s: assertion '%s' failed", G_STRFUNC, #expr);                                           \
                        return (val);                                                                                        \
                }                                                                                                            \
        } while (0)
#define g_warn_if_reached() g_warning("%s:%d: code should not be reached", __FILE__, __LINE__)
#define g_warn_if_fail(expr)                                                                                                 \
        do {                                                                                                                 \
                if (G_UNLIKELY(!(expr)))                                                                                     \
                        g_warning("%s:%d: '%s' failed", __FILE__, __LINE__, #expr);                                          \
        } while (0)

/* Memory: GLib aborts when out of memory, so callers never check */
static inline gpointer g_malloc(gsize n) {
        void *p;
        if (!n)
                return NULL;
        p = malloc(n);
        if (!p)
                abort();
        return p;
}
static inline gpointer g_malloc0(gsize n) {
        void *p;
        if (!n)
                return NULL;
        p = calloc(1, n);
        if (!p)
                abort();
        return p;
}
static inline gpointer g_realloc(gpointer mem, gsize n) {
        void *p;
        if (!n) {
                free(mem);
                return NULL;
        }
        p = realloc(mem, n);
        if (!p)
                abort();
        return p;
}
static inline void g_free(gpointer mem) { free(mem); }
#define g_new(type, n) ((type *)g_malloc(sizeof(type) * (gsize)(n)))
#define g_new0(type, n) ((type *)g_malloc0(sizeof(type) * (gsize)(n)))

/* Strings */
static inline gchar *g_strdup(const gchar *s) {
        gchar *d;
        size_t n;
        if (!s)
                return NULL;
        n = strlen(s) + 1;
        d = (gchar *)g_malloc(n);
        memcpy(d, s, n);
        return d;
}
static inline gint g_vsnprintf(gchar *buf, gulong n, const gchar *fmt, va_list ap) { return vsnprintf(buf, n, fmt, ap); }
static inline gint g_snprintf(gchar *buf, gulong n, const gchar *fmt, ...) G_GNUC_PRINTF(3, 4);
static inline gint g_snprintf(gchar *buf, gulong n, const gchar *fmt, ...) {
        va_list ap;
        int r;
        va_start(ap, fmt);
        r = vsnprintf(buf, n, fmt, ap);
        va_end(ap);
        return r;
}
static inline gchar *g_strdup_vprintf(const gchar *fmt, va_list ap) {
        va_list ap2;
        int n;
        gchar *s;
        va_copy(ap2, ap);
        n = vsnprintf(NULL, 0, fmt, ap2);
        va_end(ap2);
        if (n < 0)
                return NULL;
        s = (gchar *)g_malloc(n + 1);
        vsnprintf(s, n + 1, fmt, ap);
        return s;
}
static inline gchar *g_strdup_printf(const gchar *fmt, ...) G_GNUC_PRINTF(1, 2);
static inline gchar *g_strdup_printf(const gchar *fmt, ...) {
        va_list ap;
        gchar *s;
        va_start(ap, fmt);
        s = g_strdup_vprintf(fmt, ap);
        va_end(ap);
        return s;
}
static inline gsize g_strlcpy(gchar *dest, const gchar *src, gsize n) {
        size_t len = strlen(src);
        if (n) {
                size_t c = len < n - 1 ? len : n - 1;
                memcpy(dest, src, c);
                dest[c] = 0;
        }
        return len;
}
static inline gchar *g_strstr_len(const gchar *haystack, gssize len, const gchar *needle) {
        size_t nl, i;
        if (len < 0)
                return (gchar *)strstr(haystack, needle);
        nl = strlen(needle);
        if (!nl)
                return (gchar *)haystack;
        for (i = 0; i + nl <= (size_t)len && haystack[i]; i++)
                if (!memcmp(haystack + i, needle, nl))
                        return (gchar *)haystack + i;
        return NULL;
}
static inline gboolean g_str_has_prefix(const gchar *str, const gchar *prefix) {
        return strncmp(str, prefix, strlen(prefix)) == 0;
}
static inline const gchar *g_strerror(gint errnum) { return strerror(errnum); }
static inline guint g_strv_length(gchar **v) {
        guint n = 0;
        while (v && v[n])
                n++;
        return n;
}
static inline void g_strfreev(gchar **v) {
        guint i;
        if (!v)
                return;
        for (i = 0; v[i]; i++)
                free(v[i]);
        free(v);
}
static inline const gchar *g_getenv(const gchar *name) { return getenv(name); }

/* SLIRP_DEBUG: not parsed, no debug output in the core */
typedef struct {
        const gchar *key;
        guint value;
} GDebugKey;
static inline guint g_parse_debug_string(const gchar *s, const GDebugKey *keys, guint n) {
        (void)s;
        (void)keys;
        (void)n;
        return 0;
}

/* GString: what libslirp's connection_info and neighbor_info build */
typedef struct {
        gchar *str;
        gsize len;
        gsize allocated_len;
} GString;
static inline GString *g_string_new(const gchar *init) {
        GString *s = g_new0(GString, 1);
        s->allocated_len = 64 + (init ? strlen(init) : 0);
        s->str = (gchar *)g_malloc0(s->allocated_len);
        if (init) {
                s->len = strlen(init);
                memcpy(s->str, init, s->len + 1);
        }
        return s;
}
static inline void g_string_append_vprintf(GString *s, const gchar *fmt, va_list ap) {
        va_list ap2;
        int n;
        va_copy(ap2, ap);
        n = vsnprintf(NULL, 0, fmt, ap2);
        va_end(ap2);
        if (n < 0)
                return;
        if (s->len + n + 1 > s->allocated_len) {
                s->allocated_len = (s->len + n + 1) * 2;
                s->str = (gchar *)g_realloc(s->str, s->allocated_len);
        }
        vsnprintf(s->str + s->len, n + 1, fmt, ap);
        s->len += n;
}
static inline void g_string_append_printf(GString *s, const gchar *fmt, ...) G_GNUC_PRINTF(2, 3);
static inline void g_string_append_printf(GString *s, const gchar *fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        g_string_append_vprintf(s, fmt, ap);
        va_end(ap);
}
static inline gchar *g_string_free(GString *s, gboolean free_segment) {
        gchar *str = s->str;
        if (free_segment) {
                free(str);
                str = NULL;
        }
        free(s);
        return str;
}

/* GRand: the router advertisement interval and the source ports of
 * forwarded connections; they need no more than a seeded xorshift */
typedef struct {
        guint32 state;
} GRand;
static inline GRand *g_rand_new(void) {
        GRand *r = g_new(GRand, 1);
        r->state = (guint32)time(NULL) ^ (guint32)(uintptr_t)r;
        if (!r->state)
                r->state = 0x2545f491;
        return r;
}
static inline void g_rand_free(GRand *r) { free(r); }
static inline gint32 g_rand_int_range(GRand *r, gint32 begin, gint32 end) {
        guint32 x = r->state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        r->state = x;
        return begin + (gint32)(x % (guint32)(end - begin));
}

/* GError and spawning: guest forwards to a program are not offered */
typedef struct {
        guint32 domain;
        gint code;
        gchar *message;
} GError;
static inline void g_error_free(GError *e) {
        if (e) {
                free(e->message);
                free(e);
        }
}
static inline GError *g_shim_error_new(const gchar *msg) {
        GError *e = g_new0(GError, 1);
        e->message = g_strdup(msg);
        return e;
}
typedef int GPid;
typedef enum { G_SPAWN_DEFAULT = 0, G_SPAWN_SEARCH_PATH = 1 << 2 } GSpawnFlags;
typedef void (*GSpawnChildSetupFunc)(gpointer user_data);
static inline gboolean g_shell_parse_argv(const gchar *cmd, gint *argcp, gchar ***argvp, GError **error) {
        (void)cmd;
        (void)argcp;
        (void)argvp;
        if (error)
                *error = g_shim_error_new("running programs is not supported");
        return FALSE;
}
static inline gboolean g_spawn_async_with_fds(const gchar *wd, gchar **argv, gchar **envp, GSpawnFlags flags,
                                              GSpawnChildSetupFunc setup, gpointer data, GPid *pid, gint in_fd,
                                              gint out_fd, gint err_fd, GError **error) {
        (void)wd, (void)argv, (void)envp, (void)flags, (void)setup, (void)data, (void)pid;
        (void)in_fd, (void)out_fd, (void)err_fd;
        if (error)
                *error = g_shim_error_new("running programs is not supported");
        return FALSE;
}
static inline gboolean g_spawn_async(const gchar *wd, gchar **argv, gchar **envp, GSpawnFlags flags,
                                     GSpawnChildSetupFunc setup, gpointer data, GPid *pid, GError **error) {
        return g_spawn_async_with_fds(wd, argv, envp, flags, setup, data, pid, -1, -1, -1, error);
}

#endif
