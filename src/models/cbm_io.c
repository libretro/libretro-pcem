#include "ibm.h"

#include "io.h"
#include "lpt.h"
#include "serial.h"

#ifdef __LIBRETRO__
/* for save states: the value last written, bit 8 set once written */
static int cbm_io_state_val;
#endif
static void cbm_io_write(uint16_t port, uint8_t val, void *p) {
#ifdef __LIBRETRO__
        cbm_io_state_val = 0x100 | val;
#endif
        serial1_remove();
        serial2_remove();
        lpt1_remove();
        lpt2_remove();
        switch (val & 3) {
        case 1:
                lpt1_init(0x3bc);
                break;
        case 2:
                lpt1_init(0x378);
                break;
        case 3:
                lpt1_init(0x278);
                break;
        }
        switch (val & 0xc) {
        case 0x4:
                serial1_set(0x2f8, 3);
                break;
        case 0x8:
                serial1_set(0x3f8, 4);
                break;
        }
}

void cbm_io_init() { io_sethandler(0x0230, 0x0001, NULL, NULL, NULL, cbm_io_write, NULL, NULL, NULL); }

#ifdef __LIBRETRO__
#include "libretro_state.h"
/* Save states: the I/O configuration last written; a load sets the serial
 * and parallel ports as it says */
static void cbm_io_state_loaded(void *p) {
        if (cbm_io_state_val & 0x100)
                cbm_io_write(0x230, cbm_io_state_val & 0xff, NULL);
}
void cbm_io_state(lr_dev_state_t *st) {
        st->buf[0] = &cbm_io_state_val;
        st->buf_len[0] = sizeof(cbm_io_state_val);
        st->loaded = cbm_io_state_loaded;
}
#endif
