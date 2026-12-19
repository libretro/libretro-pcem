#ifndef LIBRETRO_STATE_H
#define LIBRETRO_STATE_H
/* Save states of the libretro core: the parts of a structure a state does
 * not carry, as they are the running core's own (pointers, functions, the
 * timers' links): a load keeps them as they are. Timers are saved apart, by
 * timer_state_*(), in the order they were added. */
#include <stddef.h>
#include <stdint.h>

typedef struct lr_keep_t {
        size_t off, len;
} lr_keep_t;

#define LR_KEEP(type, member) {offsetof(type, member), sizeof(((type *)0)->member)}
#define LR_KEEP_END {0, 0}

/* the parts of an svga_t (as member m of a card's structure) a state keeps:
 * its mapping and timer, the video memory's buffers and the card's hooks */
#define LR_KEEP_SVGA(type, m)                                                                                                  \
        LR_KEEP(type, m.mapping), LR_KEEP(type, m.timer), LR_KEEP(type, m.vram), LR_KEEP(type, m.changedvram),              \
                LR_KEEP(type, m.render), LR_KEEP(type, m.recalctimings_ex), LR_KEEP(type, m.video_out),                       \
                LR_KEEP(type, m.video_in), LR_KEEP(type, m.hwcursor_draw), LR_KEEP(type, m.overlay_draw),                     \
                LR_KEEP(type, m.vblank_start), LR_KEEP(type, m.line_compare), LR_KEEP(type, m.vsync_callback),               \
                LR_KEEP(type, m.p), LR_KEEP(type, m.remap_func)

/* A device's state, as its file gives it (<device>_state()): the structure
 * without its kept parts, then its own buffers (the video memory). idle()
 * waits for the device's threads to stop touching it, before a save or a
 * load; preload() takes away, before a load, what the live registers set up
 * where the loaded ones may not (I/O handlers at a moved base); loaded() makes again what the registers stand for (mappings,
 * I/O handlers, timings). */
typedef struct lr_dev_state_t {
        void *p;
        size_t size;
        const lr_keep_t *keep;
        void *buf[4];
        size_t buf_len[4];
        void (*idle)(void *p);
        void (*preload)(void *p);
        void (*loaded)(void *p);
        /* a second structure of the device, saved after this one (its
         * hooks are this one's) */
        struct lr_dev_state_t *next;
        /* the OPL chips the device has (opl_nr[] of opl_state_save()) */
        int opl_n, opl_nr[2];
        /* parts of a size of their own (the PGC's command lists), written
         * or read last through f; load tells which */
        void (*raw)(void *p, void (*f)(void *ctx, void *v, size_t n), void *ctx, int load);
} lr_dev_state_t;

/* the state's writer and reader of a variable, for parts made of many */
typedef void (*lr_raw_fn)(void *ctx, void *p, size_t n);

#endif
