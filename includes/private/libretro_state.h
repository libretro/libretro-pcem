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

#endif
