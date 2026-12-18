#include "ibm.h"
#include "cpu.h"
#include "io.h"
#include "mem.h"
#include "ps1.h"
#include "rom.h"
#include "lpt.h"
#include "serial.h"
#include "x86.h"

static rom_t ps1_high_rom;
static uint8_t ps1_92, ps1_94, ps1_102, ps1_103, ps1_104, ps1_105, ps1_190;
static int ps1_e0_addr;
#ifdef __LIBRETRO__
/* for save states: whether port 102h was written */
static int ps1_state_102_written;
#endif
static uint8_t ps1_e0_regs[256];

static struct {
        uint8_t status, int_status;
        uint8_t attention, ctrl;
} ps1_hd;

uint8_t ps1_read(uint16_t port, void *p) {
        uint8_t temp;

        switch (port) {
        case 0x91:
                return 0;
        case 0x92:
                return ps1_92;
        case 0x94:
                return ps1_94;
        case 0x102:
                return ps1_102 | 8;
        case 0x103:
                return ps1_103;
        case 0x104:
                return ps1_104;
        case 0x105:
                return ps1_105;
        case 0x190:
                return ps1_190;

        case 0x322:
                temp = ps1_hd.status;
                break;
        case 0x324:
                temp = ps1_hd.int_status;
                ps1_hd.int_status &= ~0x02;
                break;

        default:
                temp = 0xff;
                break;
        }

        return temp;
}

void ps1_write(uint16_t port, uint8_t val, void *p) {
        switch (port) {
        case 0x0092:
                ps1_92 = val;
                mem_a20_alt = val & 2;
                mem_a20_recalc();
                break;
        case 0x94:
                ps1_94 = val;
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
                ps1_102 = val;
#ifdef __LIBRETRO__
                ps1_state_102_written = 1;
#endif
                break;
        case 0x103:
                ps1_103 = val;
                break;
        case 0x104:
                ps1_104 = val;
                break;
        case 0x105:
                ps1_105 = val;
                break;
        case 0x190:
                ps1_190 = val;
                break;

        case 0x322:
                ps1_hd.ctrl = val;
                if (val & 0x80)
                        ps1_hd.status |= 0x02;
                break;
        case 0x324:
                ps1_hd.attention = val & 0xf0;
                if (ps1_hd.attention)
                        ps1_hd.status = 0x14;
                break;
        }
}

void ps1mb_init() {
        io_sethandler(0x0091, 0x0001, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);
        io_sethandler(0x0092, 0x0001, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);
        io_sethandler(0x0094, 0x0001, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);
        io_sethandler(0x0102, 0x0004, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);
        io_sethandler(0x0190, 0x0001, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);
        io_sethandler(0x0320, 0x0001, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);
        io_sethandler(0x0322, 0x0001, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);
        io_sethandler(0x0324, 0x0001, ps1_read, NULL, NULL, ps1_write, NULL, NULL, NULL);

        rom_init(&ps1_high_rom, "ibmps1es/f80000.bin", 0xf80000, 0x80000, 0x7ffff, 0, MEM_MAPPING_EXTERNAL);
        /*        rom_init_interleaved(&ps1_high_rom,
                                        "ibmps1es/ibm_1057757_24-05-90.bin",
                                        "ibmps1es/ibm_1057757_29-15-90.bin",
                                        0xfc0000,
                                        0x40000,
                                        0x3ffff,
                                        0,
                                        MEM_MAPPING_EXTERNAL);*/
        ps1_190 = 0;

        lpt1_remove();
        lpt2_remove();
        lpt1_init(0x3bc);

        serial1_remove();
        serial2_remove();

        memset(&ps1_hd, 0, sizeof(ps1_hd));
}

/*PS/1 Model 2121.

  This is similar to the model 2011 but some of the functionality has moved to a
  chip at ports 0xe0 (index)/0xe1 (data). The only functions I have identified
  are enables for the first 512kb and next 128kb of RAM, in bits 0 of registers
  0 and 1 respectively.

  Port 0x105 has bit 7 forced high. Without this 128kb of memory will be missed
  by the BIOS on cold boots.

  The reserved 384kb is remapped to the top of extended memory. If this is not
  done then you get an error on startup.
*/
static uint8_t ps1_m2121_read(uint16_t port, void *p) {
        uint8_t temp;

        switch (port) {
        case 0x91:
                return 0;
        case 0x92:
                return ps1_92;
        case 0x94:
                return ps1_94;
        case 0xe1:
                return ps1_e0_regs[ps1_e0_addr];
        case 0x102:
                return ps1_102;
        case 0x103:
                return ps1_103;
        case 0x104:
                return ps1_104;
        case 0x105:
                return ps1_105 | 0x80;
        case 0x190:
                return ps1_190;

        default:
                temp = 0xff;
                break;
        }

        return temp;
}

static void ps1_m2121_recalc_memory() {
        /*Enable first 512kb*/
        mem_set_mem_state(0x00000, 0x80000,
                          (ps1_e0_regs[0] & 0x01) ? (MEM_READ_INTERNAL | MEM_WRITE_INTERNAL)
                                                  : (MEM_READ_EXTERNAL | MEM_WRITE_EXTERNAL));
        /*Enable 512-640kb*/
        mem_set_mem_state(0x80000, 0x20000,
                          (ps1_e0_regs[1] & 0x01) ? (MEM_READ_INTERNAL | MEM_WRITE_INTERNAL)
                                                  : (MEM_READ_EXTERNAL | MEM_WRITE_EXTERNAL));
}

void ps1_m2121_write(uint16_t port, uint8_t val, void *p) {
        switch (port) {
        case 0x0092:
                if (val & 1) {
                        softresetx86();
                        cpu_set_edx();
                }
                ps1_92 = val & ~1;
                mem_a20_alt = val & 2;
                mem_a20_recalc();
                break;
        case 0x94:
                ps1_94 = val;
                break;
        case 0xe0:
                ps1_e0_addr = val;
                break;
        case 0xe1:
                ps1_e0_regs[ps1_e0_addr] = val;
                ps1_m2121_recalc_memory();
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
                ps1_102 = val;
#ifdef __LIBRETRO__
                ps1_state_102_written = 1;
#endif
                break;
        case 0x103:
                ps1_103 = val;
                break;
        case 0x104:
                ps1_104 = val;
                break;
        case 0x105:
                ps1_105 = val;
                break;
        case 0x190:
                ps1_190 = val;
                break;
        }
}

void ps1mb_m2121_init() {
        io_sethandler(0x0091, 0x0001, ps1_m2121_read, NULL, NULL, ps1_m2121_write, NULL, NULL, NULL);
        io_sethandler(0x0092, 0x0001, ps1_m2121_read, NULL, NULL, ps1_m2121_write, NULL, NULL, NULL);
        io_sethandler(0x0094, 0x0001, ps1_m2121_read, NULL, NULL, ps1_m2121_write, NULL, NULL, NULL);
        io_sethandler(0x00e0, 0x0002, ps1_m2121_read, NULL, NULL, ps1_m2121_write, NULL, NULL, NULL);
        io_sethandler(0x0102, 0x0004, ps1_m2121_read, NULL, NULL, ps1_m2121_write, NULL, NULL, NULL);
        io_sethandler(0x0190, 0x0001, ps1_m2121_read, NULL, NULL, ps1_m2121_write, NULL, NULL, NULL);

        rom_init(&ps1_high_rom, "ibmps1_2121/fc0000.bin", 0xfc0000, 0x40000, 0x3ffff, 0, MEM_MAPPING_EXTERNAL);
        ps1_92 = 0;
        ps1_190 = 0;

        lpt1_remove();
        lpt2_remove();
        lpt1_init(0x3bc);

        serial1_remove();
        serial2_remove();

        mem_remap_top_384k();
}

/*Not sure what this SuperIO chip is, so define it here for now*/
static struct {
        int idx;
        uint8_t regs[3];
} ps1_m2133_superio;

static uint16_t ps1_lpt_io[4] = {0x378, 0x3bc, 0x278, 0x378};
static uint16_t ps1_com_io[4] = {0x3f8, 0x2f8, 0x3e8, 0x2e8};

static uint8_t ps1_m2133_read(uint16_t port, void *p) {
        uint8_t ret = 0xff;
        switch (port) {
        case 0x398:
                ret = ps1_m2133_superio.idx;
                break;

        case 0x399:
                if (ps1_m2133_superio.idx < 3)
                        ret = ps1_m2133_superio.regs[ps1_m2133_superio.idx];
                break;
        }
        return ret;
}

static void ps1_m2133_write(uint16_t port, uint8_t val, void *p) {
        //        pclog("ps1_m2133_write: port=%04x val=%02x\n", port, val);
        switch (port) {
        case 0x398:
                ps1_m2133_superio.idx = val;
                break;

        case 0x399:
                if (ps1_m2133_superio.idx < 3) {
                        ps1_m2133_superio.regs[ps1_m2133_superio.idx] = val;

                        lpt1_remove();
                        serial1_remove();
                        serial2_remove();

                        if (ps1_m2133_superio.regs[0] & 1)
                                lpt1_init(ps1_lpt_io[ps1_m2133_superio.regs[1] & 3]);
                        if (ps1_m2133_superio.regs[0] & 2)
                                serial1_set(ps1_com_io[(ps1_m2133_superio.regs[1] >> 2) & 3], 4);
                        if (ps1_m2133_superio.regs[0] & 4)
                                serial2_set(ps1_com_io[(ps1_m2133_superio.regs[1] >> 4) & 3], 3);
                }
                break;
        }
}

void ps1mb_m2133_init(void) { io_sethandler(0x0398, 0x0002, ps1_m2133_read, NULL, NULL, ps1_m2133_write, NULL, NULL, NULL); }

#ifdef __LIBRETRO__
#include "libretro_state.h"
/* Save states: the system board's ports, the 2121's memory enables, the
 * 2011's hard disk status and the 2133's I/O chip; a load sets the serial
 * and parallel ports as port 102h (or the 2133's chip) says, once written
 * (the memory enables are the memory's) */
static void ps1_state_loaded(void *p) {
        if (ps1_state_102_written) {
                if (romset == ROM_IBMPS1_2121)
                        ps1_m2121_write(0x102, ps1_102, NULL);
                else if (romset == ROM_IBMPS1_2011)
                        ps1_write(0x102, ps1_102, NULL);
        }
        if (romset == ROM_IBMPS1_2133_451 && ps1_m2133_superio.regs[0]) {
                int idx = ps1_m2133_superio.idx;
                ps1_m2133_write(0x398, 0, NULL);
                ps1_m2133_write(0x399, ps1_m2133_superio.regs[0], NULL);
                ps1_m2133_superio.idx = idx;
        }
}
static lr_dev_state_t ps1_state_more[2];
void ps1_state(lr_dev_state_t *st) {
        static uint8_t *const ports[] = {&ps1_92, &ps1_94, &ps1_102, &ps1_103};
        static uint8_t *const ports2[] = {&ps1_104, &ps1_105, &ps1_190};
        int c;
        memset(ps1_state_more, 0, sizeof(ps1_state_more));
        for (c = 0; c < 4; c++) {
                st->buf[c] = ports[c];
                st->buf_len[c] = 1;
        }
        for (c = 0; c < 3; c++) {
                ps1_state_more[0].buf[c] = ports2[c];
                ps1_state_more[0].buf_len[c] = 1;
        }
        ps1_state_more[0].buf[3] = &ps1_state_102_written;
        ps1_state_more[0].buf_len[3] = sizeof(ps1_state_102_written);
        ps1_state_more[1].buf[0] = &ps1_e0_addr;
        ps1_state_more[1].buf_len[0] = sizeof(ps1_e0_addr);
        ps1_state_more[1].buf[1] = ps1_e0_regs;
        ps1_state_more[1].buf_len[1] = sizeof(ps1_e0_regs);
        ps1_state_more[1].buf[2] = &ps1_hd;
        ps1_state_more[1].buf_len[2] = sizeof(ps1_hd);
        ps1_state_more[1].buf[3] = &ps1_m2133_superio;
        ps1_state_more[1].buf_len[3] = sizeof(ps1_m2133_superio);
        ps1_state_more[0].next = &ps1_state_more[1];
        st->next = &ps1_state_more[0];
        st->loaded = ps1_state_loaded;
}
#endif
