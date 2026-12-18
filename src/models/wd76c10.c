#include "ibm.h"
#include "fdc.h"
#include "io.h"
#include "mem.h"
#include "rom.h"
#include "serial.h"
#include "wd76c10.h"

static uint16_t wd76c10_0092;
static uint16_t wd76c10_2072;
static uint16_t wd76c10_2872;
static uint16_t wd76c10_5872;
static uint16_t wd76c10_6072;

uint16_t wd76c10_read(uint16_t port, void *priv) {
        switch (port) {
        case 0x0092:
                return wd76c10_0092;

        case 0x2072:
                return wd76c10_2072;

        case 0x2872:
                return wd76c10_2872;

        case 0x5872:
                return wd76c10_5872;

        case 0x6072:
                return wd76c10_6072;
        }
        return 0;
}

#ifdef __LIBRETRO__
/* for save states: which of ports 2072h and 2872h were written */
static int wd76c10_state_written;
#endif
void wd76c10_write(uint16_t port, uint16_t val, void *priv) {
#ifdef __LIBRETRO__
        if (port == 0x2072)
                wd76c10_state_written |= 1;
        if (port == 0x2872)
                wd76c10_state_written |= 2;
#endif
        pclog("WD76C10 write %04X %04X\n", port, val);
        switch (port) {
        case 0x0092:
                wd76c10_0092 = val;

                mem_a20_alt = val & 2;
                mem_a20_recalc();
                break;

        case 0x2072:
                wd76c10_2072 = val;

                serial1_remove();
                if (!(val & 0x10)) {
                        switch ((val >> 5) & 7) {
                        case 1:
                                serial1_set(0x3f8, 4);
                                break;
                        case 2:
                                serial1_set(0x2f8, 4);
                                break;
                        case 3:
                                serial1_set(0x3e8, 4);
                                break;
                        case 4:
                                serial1_set(0x2e8, 4);
                                break;
                        default:
                                serial1_remove();
                                break;
                        }
                }
                serial2_remove();
                if (!(val & 0x01)) {
                        switch ((val >> 1) & 7) {
                        case 1:
                                serial2_set(0x3f8, 3);
                                break;
                        case 2:
                                serial2_set(0x2f8, 3);
                                break;
                        case 3:
                                serial2_set(0x3e8, 3);
                                break;
                        case 4:
                                serial2_set(0x2e8, 3);
                                break;
                        default:
                                serial2_remove();
                                break;
                        }
                }
                break;

        case 0x2872:
                wd76c10_2872 = val;

                fdc_remove();
                if (!(val & 1))
                        fdc_add();
                break;

        case 0x5872:
                wd76c10_5872 = val;
                break;

        case 0x6072:
                wd76c10_6072 = val;
                break;
        }
}

uint8_t wd76c10_readb(uint16_t port, void *priv) {
        if (port & 1)
                return wd76c10_read(port & ~1, priv) >> 8;
        return wd76c10_read(port, priv) & 0xff;
}

void wd76c10_writeb(uint16_t port, uint8_t val, void *priv) {
        uint16_t temp = wd76c10_read(port, priv);
        if (port & 1)
                wd76c10_write(port & ~1, (temp & 0x00ff) | (val << 8), priv);
        else
                wd76c10_write(port, (temp & 0xff00) | val, priv);
}

void wd76c10_init() {
        io_sethandler(0x0092, 0x0002, wd76c10_readb, wd76c10_read, NULL, wd76c10_writeb, wd76c10_write, NULL, NULL);
        io_sethandler(0x2072, 0x0002, wd76c10_readb, wd76c10_read, NULL, wd76c10_writeb, wd76c10_write, NULL, NULL);
        io_sethandler(0x2872, 0x0002, wd76c10_readb, wd76c10_read, NULL, wd76c10_writeb, wd76c10_write, NULL, NULL);
        io_sethandler(0x5872, 0x0002, wd76c10_readb, wd76c10_read, NULL, wd76c10_writeb, wd76c10_write, NULL, NULL);
        io_sethandler(0x6072, 0x0002, wd76c10_readb, wd76c10_read, NULL, wd76c10_writeb, wd76c10_write, NULL, NULL);
}

#ifdef __LIBRETRO__
#include "libretro_state.h"
/* Save states: the ports; a load sets the serial ports and the floppy
 * controller as ports 2072h and 2872h say, once written */
static void wd76c10_state_loaded(void *p) {
        if (wd76c10_state_written & 1)
                wd76c10_write(0x2072, wd76c10_2072, NULL);
        if (wd76c10_state_written & 2)
                wd76c10_write(0x2872, wd76c10_2872, NULL);
}
static lr_dev_state_t wd76c10_state_more;
void wd76c10_state(lr_dev_state_t *st) {
        st->buf[0] = &wd76c10_0092;
        st->buf_len[0] = sizeof(wd76c10_0092);
        st->buf[1] = &wd76c10_2072;
        st->buf_len[1] = sizeof(wd76c10_2072);
        st->buf[2] = &wd76c10_2872;
        st->buf_len[2] = sizeof(wd76c10_2872);
        st->buf[3] = &wd76c10_5872;
        st->buf_len[3] = sizeof(wd76c10_5872);
        memset(&wd76c10_state_more, 0, sizeof(wd76c10_state_more));
        wd76c10_state_more.buf[0] = &wd76c10_6072;
        wd76c10_state_more.buf_len[0] = sizeof(wd76c10_6072);
        wd76c10_state_more.buf[1] = &wd76c10_state_written;
        wd76c10_state_more.buf_len[1] = sizeof(wd76c10_state_written);
        st->next = &wd76c10_state_more;
        st->loaded = wd76c10_state_loaded;
}
#endif
