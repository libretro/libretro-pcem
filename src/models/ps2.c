#include "ibm.h"
#include "io.h"
#include "lpt.h"
#include "mem.h"
#include "ps2.h"
#include "rom.h"
#include "serial.h"

static uint8_t ps2_92, ps2_94, ps2_102, ps2_103, ps2_104, ps2_105, ps2_190;
#ifdef __LIBRETRO__
/* for save states: whether port 102h was written */
static int ps2_state_102_written;
#endif

static struct {
        uint8_t status, int_status;
        uint8_t attention, ctrl;
} ps2_hd;

uint8_t ps2_read(uint16_t port, void *p) {
        uint8_t temp;

        switch (port) {
        case 0x91:
                return 0;
        case 0x92:
                return ps2_92;
        case 0x94:
                return ps2_94;
        case 0x102:
                return ps2_102 | 8;
        case 0x103:
                return ps2_103;
        case 0x104:
                return ps2_104;
        case 0x105:
                return ps2_105;
        case 0x190:
                return ps2_190;

        case 0x322:
                temp = ps2_hd.status;
                break;
        case 0x324:
                temp = ps2_hd.int_status;
                ps2_hd.int_status &= ~0x02;
                break;

        default:
                temp = 0xff;
                break;
        }

        return temp;
}

void ps2_write(uint16_t port, uint8_t val, void *p) {
        switch (port) {
        case 0x0092:
                ps2_92 = val;
                mem_a20_alt = val & 2;
                mem_a20_recalc();
                break;
        case 0x94:
                ps2_94 = val;
                break;
        case 0x102:
                lpt1_remove();
                if (val & 0x04)
                        serial1_init(0x3f8, 4, 1);
                else
                        serial1_remove();
                if (val & 0x10) {
                        switch ((val >> 5) & 3) {
                        case 0:
                                lpt1_init(0x3bc);
                                break;
                        case 1:
                                lpt1_init(0x378);
                                break;
                        case 2:
                                lpt1_init(0x278);
                                break;
                        }
                }
                ps2_102 = val;
#ifdef __LIBRETRO__
                ps2_state_102_written = 1;
#endif
                break;
        case 0x103:
                ps2_103 = val;
                break;
        case 0x104:
                ps2_104 = val;
                break;
        case 0x105:
                ps2_105 = val;
                break;
        case 0x190:
                ps2_190 = val;
                break;

        case 0x322:
                ps2_hd.ctrl = val;
                if (val & 0x80)
                        ps2_hd.status |= 0x02;
                break;
        case 0x324:
                ps2_hd.attention = val & 0xf0;
                if (ps2_hd.attention)
                        ps2_hd.status = 0x14;
                break;
        }
}

void ps2board_init() {
        io_sethandler(0x0091, 0x0001, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);
        io_sethandler(0x0092, 0x0001, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);
        io_sethandler(0x0094, 0x0001, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);
        io_sethandler(0x0102, 0x0004, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);
        io_sethandler(0x0190, 0x0001, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);
        io_sethandler(0x0320, 0x0001, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);
        io_sethandler(0x0322, 0x0001, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);
        io_sethandler(0x0324, 0x0001, ps2_read, NULL, NULL, ps2_write, NULL, NULL, NULL);

        ps2_92 = 0;
        ps2_190 = 0;

        lpt1_remove();
        lpt2_remove();
        lpt1_init(0x3bc);

        serial1_remove();
        serial2_remove();

        memset(&ps2_hd, 0, sizeof(ps2_hd));
}

#ifdef __LIBRETRO__
#include "libretro_state.h"
/* Save states: the Model 30-286's system board ports and hard disk status;
 * a load sets the serial and parallel ports as port 102h says, once
 * written */
static void ps2_state_loaded(void *p) {
        if (ps2_state_102_written)
                ps2_write(0x102, ps2_102, NULL);
}
static lr_dev_state_t ps2_state_more[2];
void ps2_state(lr_dev_state_t *st) {
        static uint8_t *const ports[] = {&ps2_92, &ps2_94, &ps2_102, &ps2_103};
        static uint8_t *const ports2[] = {&ps2_104, &ps2_105, &ps2_190};
        int c;
        memset(ps2_state_more, 0, sizeof(ps2_state_more));
        for (c = 0; c < 4; c++) {
                st->buf[c] = ports[c];
                st->buf_len[c] = 1;
        }
        for (c = 0; c < 3; c++) {
                ps2_state_more[0].buf[c] = ports2[c];
                ps2_state_more[0].buf_len[c] = 1;
        }
        ps2_state_more[0].buf[3] = &ps2_state_102_written;
        ps2_state_more[0].buf_len[3] = sizeof(ps2_state_102_written);
        ps2_state_more[1].buf[0] = &ps2_hd;
        ps2_state_more[1].buf_len[0] = sizeof(ps2_hd);
        ps2_state_more[0].next = &ps2_state_more[1];
        st->next = &ps2_state_more[0];
        st->loaded = ps2_state_loaded;
}
#endif
