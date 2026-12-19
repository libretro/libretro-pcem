/*
 * Save states of the libretro core. Upstream PCem has none: what a state
 * holds is listed here, part by part, and a machine is only offered states
 * when every device it has is one of those listed (lr_state_supported()).
 * Anything else gets no state rather than a broken one.
 *
 * A state is saved between two runs of the emulation (retro_run), so the CPU
 * is at an instruction boundary. Structures are saved whole, without the
 * parts that are the running core's own (pointers, callbacks, timer links,
 * lr_keep_t), which a load keeps as they are. Timers are saved apart, in the
 * order they were added, which one machine configuration always repeats.
 * After a load, everything that is derived from the state is made again:
 * the memory mappings, the TLB, the recompiler's blocks, the video timings.
 *
 * The layout: a header naming the machine, then tagged sections. Loading a
 * state of another machine, or of another layout version, is refused.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ibm.h"
#include "cpu.h"
#include "x86.h"
#include "codegen.h"
#include "device.h"
#include "fdc.h"
#include "mem.h"
#include "model.h"
#include "nvr.h"
#include "pic.h"
#include "pit.h"
#include "sound.h"
#include "timer.h"
#include "video.h"
#include "vid_svga.h"
#include "hdd.h"
#include "x87.h"
#include "libretro_state.h"
#include "sound_emu8k.h"
#include "sound_mpu401_uart.h"
#include "sound_opl.h"
#include "sound_sb.h"
#include "serial.h"
#include "sound_dbopl.h"

#define LR_STATE_MAGIC 0x31534d4550ULL /* "PEMS1" */
#define LR_STATE_VERSION 12

/* the parts of PCem the state reaches through accessors (their files,
 * under __LIBRETRO__) */
int timer_state_count(void);
pc_timer_t *timer_state_get(int i);
void *cpu_state_msr(size_t *size);
void cpu_state_cyrix(uint8_t **regs, int **addr);
void dma_state_regs(uint8_t **regs, uint8_t **regs16, uint8_t **pages, uint8_t **m, uint8_t **stat, uint8_t **stat_rq);
void *keyboard_at_state(size_t *size, const lr_keep_t **keep);
void keyboard_at_state_queues(uint8_t **ctrl, int **ctrl_start, int **ctrl_end, uint8_t **key, int **key_start,
                              int **key_end);
int *mem_state_a20(void);
void ali1429_state(uint8_t **regs, int **index);
void ali1429_state_loaded(void);
void *fdc_state(size_t *size, const lr_keep_t **keep);
void pic_updatepending(void);
void *ide_state(size_t *size, int *count, const lr_keep_t **keep, int **cur);
extern device_t sb_1_device, sb_15_device, sb_2_device, sb_pro_v1_device, sb_pro_v2_device, sb_16_device;
extern device_t ide_device;
uint8_t *i430fx_state(void);
uint8_t *i430hx_state(void);
uint8_t *i430vx_state(void);
uint8_t *i430lx_state(void);
uint8_t *i440fx_state(void);
uint8_t *mem_state_pages(size_t *size);
void mem_state_loaded(void);
void piix_state(void **p, size_t *size, uint8_t **card, uint8_t **card_ide, void **bm, size_t *bm_size, uint8_t **rc);
void piix_state_loaded(void);
void pci_state(int **routing, int **active, int **irqs, int **regs);
void *w83877tf_state(size_t *size);
void w83877tf_state_loaded(void);
void *mouse_state(void **init);
void *mouse_serial_state_init(void);
size_t mouse_serial_state(const lr_keep_t **keep);
void *mouse_ps2_state_init(int intellimouse);
size_t mouse_ps2_state(void);
void piix_state_preload(void);
uint8_t *i440bx_state(void);
void neat_state(lr_dev_state_t *st);
void opti495_state(lr_dev_state_t *st);
void pc87306_state(lr_dev_state_t *st);
void pc87307_state(lr_dev_state_t *st);
void um8669f_state(lr_dev_state_t *st);
void w83977tf_state(lr_dev_state_t *st);
void fdc37c93x_state(lr_dev_state_t *st);
void sio_state(lr_dev_state_t *st);
void fdc37c665_state(lr_dev_state_t *st);
void aip_82091aa_state(lr_dev_state_t *st);
void cmd640_state(lr_dev_state_t *st);
void intel_batman_state(lr_dev_state_t *st);
void mvp3_state(lr_dev_state_t *st);
void vt82c586b_state(lr_dev_state_t *st);
void sis496_state(void *p, lr_dev_state_t *st);
void scat_state(lr_dev_state_t *st);
void tvga_state(void *p, lr_dev_state_t *st);
void ati28800_state(void *p, lr_dev_state_t *st);
void ati18800_state(void *p, lr_dev_state_t *st);
void tgui_state(void *p, lr_dev_state_t *st);
void mach64_state(void *p, lr_dev_state_t *st);
void mystique_state(void *p, lr_dev_state_t *st);
void banshee_state(void *p, lr_dev_state_t *st);
extern device_t voodoo_banshee_device, creative_voodoo_banshee_device, voodoo_3_2000_device, voodoo_3_3000_device;
extern device_t tvga8900d_device, tvga9000b_device, ati28800_device, ati18800_device, ati_ega_wonder_800_device,
        tgui9400cxi_device, tgui9440_device, mach64gx_device, mach64vt2_device, millennium_device;
void headland_state(lr_dev_state_t *st);
void laserxt_state(lr_dev_state_t *st);
void jim_state(lr_dev_state_t *st);
void xi8088_state(void *p, lr_dev_state_t *st);
void pcjr_video_state(void *p, lr_dev_state_t *st);
void tandy_video_state(void *p, lr_dev_state_t *st);
void tandysl_video_state(void *p, lr_dev_state_t *st);
void sn76489_state(void *p, lr_dev_state_t *st);
void pssj_state(void *p, lr_dev_state_t *st);
void tandy_rom_state(void *p, lr_dev_state_t *st);
void tandy_eeprom_state(void *p, lr_dev_state_t *st);
void keyboard_pcjr_state(lr_dev_state_t *st);
void amstrad_state(lr_dev_state_t *st);
void keyboard_amstrad_state(lr_dev_state_t *st);
void keyboard_olim24_state(lr_dev_state_t *st);
void t1000_sys_state(lr_dev_state_t *st);
void tc8521_state(lr_dev_state_t *st);
void t3100e_state(lr_dev_state_t *st);
void acer386sx_state(lr_dev_state_t *st);
void cbm_io_state(lr_dev_state_t *st);
void dells200_state(lr_dev_state_t *st);
void cs8230_state(lr_dev_state_t *st);
void sl82c460_state(lr_dev_state_t *st);
void acc2036_state(lr_dev_state_t *st);
void wd76c10_state(lr_dev_state_t *st);
void scamp_state(lr_dev_state_t *st);
void ps1_state(lr_dev_state_t *st);
void ps2_state(lr_dev_state_t *st);
void vl82c480_state(lr_dev_state_t *st);
void ps2_mca_state(lr_dev_state_t *st);
void dma_ps2_state(lr_dev_state_t *st);
void mca_state(lr_dev_state_t *st);
void ps2_nvr_state(void *p, lr_dev_state_t *st);
extern device_t ps2_nvr_device;
void acc2168_state(lr_dev_state_t *st);
void acc3221_state(lr_dev_state_t *st);
void superxt_state(lr_dev_state_t *st);
void upc_state(void *p, lr_dev_state_t *st);
void ht216_state(void *p, lr_dev_state_t *st);
extern device_t f82c710_upc_device, ht216_32_pb410a_device;
void xtide_state(void *p, lr_dev_state_t *st);
extern device_t xtide_device, xtide_at_device, xtide_ps1_device;
void ne2000_state(void *p, lr_dev_state_t *st);
extern device_t ne2000_device, rtl8029as_device;
void pas16_state(void *p, lr_dev_state_t *st);
extern device_t pas16_device;
void mfm_at_state(void *p, lr_dev_state_t *st);
void xebec_state(void *p, lr_dev_state_t *st);
void wd1007vse1_state(void *p, lr_dev_state_t *st);
void esdi_mca_state(void *p, lr_dev_state_t *st);
extern device_t mfm_at_device, mfm_xebec_device, dtc_5150x_device, wd1007vse1_device, hdd_esdi_device;
void scsi_53c400_state(void *p, lr_dev_state_t *st);
void aha154x_state(void *p, lr_dev_state_t *st);
void scsi_ibm_state(void *p, lr_dev_state_t *st);
extern device_t scsi_lcs6821n_device, scsi_rt1000b_device, scsi_t130b_device, scsi_aha1542c_device, scsi_bt545s_device,
        scsi_ibm_device;
void et4000k_state(void *p, lr_dev_state_t *st);
void et4000_kasan_state(void *p, lr_dev_state_t *st);
void ibm_gd5428_state(void *p, lr_dev_state_t *st);
extern device_t et4000k_device, et4000_kasan_device, avga2_device, ibm_gd5428_device, ati28800k_device,
        ati28800k_spc4620p_device, mystique_device, paradise_pvga1a_oli_go481_device;
void colorplus_state(void *p, lr_dev_state_t *st);
void compaq_cga_state(void *p, lr_dev_state_t *st);
void quadcolor_state(void *p, lr_dev_state_t *st);
void oti037_state(void *p, lr_dev_state_t *st);
extern device_t colorplus_device, compaq_cga_device, quadcolor_device, oti037_device;
void genius_state(void *p, lr_dev_state_t *st);
void incolor_state(void *p, lr_dev_state_t *st);
void sigma_state(void *p, lr_dev_state_t *st);
void wy700_state(void *p, lr_dev_state_t *st);
void v6355_state(void *p, lr_dev_state_t *st);
extern device_t genius_device, incolor_device, sigma_device, wy700_device, v6355d_device;
void sb_mcv_state(void *p, lr_dev_state_t *st);
void sb_pro_mcv_state(void *p, lr_dev_state_t *st);
extern device_t adlib_mca_device, sb_mcv_device, sb_pro_mcv_device;
void et4000w32p_state(void *p, lr_dev_state_t *st);
extern device_t et4000w32p_device;
void pgc_state(void *p, lr_dev_state_t *st);
extern device_t pgc_device;
void im1024_state(void *p, lr_dev_state_t *st);
extern device_t im1024_device;
extern PIT pit2;
/* the PS/2's second PIT (its watchdog), as the first */
static void pit2_state(lr_dev_state_t *st) {
        static const lr_keep_t keep[] = {LR_KEEP(PIT, timer), LR_KEEP(PIT, pit_nr), LR_KEEP(PIT, set_out_funcs),
                                         LR_KEEP_END};
        st->p = &pit2;
        st->size = sizeof(pit2);
        st->keep = keep;
}
void ps1_m2121_svga_state(void *p, lr_dev_state_t *st);
void ps1_audio_state(void *p, lr_dev_state_t *st);
extern device_t ps1vga_device, ps1_m2121_svga_device, gd5426_ps1_device, ps1_audio_device;
void ati28800k_state(void *p, lr_dev_state_t *st);
extern device_t tgui9400cxi_elx_device, paradise_wd90c11_megapc_device, avga2_cbm_sl386sx_device, ati28800k_spc6033p_device;
void oti067_state(void *p, lr_dev_state_t *st);
extern device_t oti067_device, oti067_acer386_device, oti067_ama932j_device;
void t1000_video_state(void *p, lr_dev_state_t *st);
void t3100e_video_state(void *p, lr_dev_state_t *st);
extern device_t t1000_device, t3100e_device;
void *mouse_amstrad_state_init(void);
size_t mouse_amstrad_state(void);
void *mouse_olim24_state_init(void);
size_t mouse_olim24_state(void);
void pc1512_state(void *p, lr_dev_state_t *st);
void pc1640_state(void *p, lr_dev_state_t *st);
void pc200_state(void *p, lr_dev_state_t *st);
void m24_state(void *p, lr_dev_state_t *st);
void paradise_state(void *p, lr_dev_state_t *st);
extern device_t pc1512_device, pc1640_device, pc200_device, ppc512_device, m24_device, paradise_pvga1a_pc2086_device,
        paradise_pvga1a_pc3086_device, ams1512_device, ams2086_device, ams3086_device;
extern device_t pcjr_video_device, pcjr_device, tandy_device, tandy1000_device, tandy1000hx_device, tandysl_device,
        sn76489_device, ncr8496_device, pssj_device, tandy_rom_device, tandy_eeprom_device;
void zenith_scratchpad_state(void *p, lr_dev_state_t *st);
extern device_t zenith_scratchpad_device, xi8088_device;
void sst_39sf010_state(void *p, lr_dev_state_t *st);
extern device_t sis496_device, sst_39sf010_device;
void serial1_remove(void);
void serial2_remove(void);
/* the devices' own */
void vga_state(void *p, lr_dev_state_t *st);
void et4000_state(void *p, lr_dev_state_t *st);
void s3_state(void *p, lr_dev_state_t *st);
void gd5429_state(void *p, lr_dev_state_t *st);
void s3_virge_state(void *p, lr_dev_state_t *st);
void nvr_state(void *p, lr_dev_state_t *st);
void gus_state(void *p, lr_dev_state_t *st);
void voodoo_state(void *p, lr_dev_state_t *st);
extern device_t gus_device, voodoo_device, sb_awe32_device;
void cpu_808x_state(lr_raw_fn f, void *ctx);
void keyboard_xt_state(lr_dev_state_t *st);
void cga_state(void *p, lr_dev_state_t *st);
void mda_state(void *p, lr_dev_state_t *st);
void hercules_state(void *p, lr_dev_state_t *st);
void ega_state(void *p, lr_dev_state_t *st);
void adlib_state(void *p, lr_dev_state_t *st);
void cms_state(void *p, lr_dev_state_t *st);
void mmb_state(void *p, lr_dev_state_t *st);
void ssi2001_state(void *p, lr_dev_state_t *st);
extern device_t cms_device, mmb_device, ssi2001_device;
void cassette_state(void *p, lr_dev_state_t *st);
extern device_t cga_device, mda_device, hercules_device, ega_device, adlib_device, cassette_device;
extern int nmi_mask;
void wss_state(void *p, lr_dev_state_t *st);
void adgold_state(void *p, lr_dev_state_t *st);
void es1371_state(void *p, lr_dev_state_t *st);
void azt2316a_state(void *p, lr_dev_state_t *st);
extern device_t wss_device, adgold_device, es1371_device, azt2316a_device, azt1605_device;
void intel_flash_state(void *p, lr_dev_state_t *st);
extern device_t et4000_device, s3_bahamas64_device, s3_9fx_device, s3_phoenix_trio32_device, s3_phoenix_trio64_device;
extern device_t gd5428_device, gd5429_device, gd5430_device, gd5430_pb570_device, gd5434_device, gd5434_pb520r_device;
extern device_t intel_flash_bxt_ami_device, intel_flash_bxt_device, intel_flash_bxb_device, intel_flash_28fb200bxt_device,
        intel_flash_28f002bc_device;
extern device_t gameport_device, gameport_201_device;
extern device_t s3_virge_device, s3_virge_375_device;

extern int mem_a20_key, mem_a20_alt;
extern uint8_t mouse_queue[16];
extern int mouse_queue_start, mouse_queue_end;
extern int speaker_enable;
extern uint32_t rammask;
extern int nvraddr;
extern uint64_t tsc_read_offset;
extern int oldcpl;
extern int x86_was_reset;
extern int cpl_override;
extern int intgatesize;
extern uint16_t x87_pc_seg, x87_op_seg;
extern void *device_priv[];
extern device_t *devices[];
extern device_t vga_device;
extern device_t nvr_device;
extern struct {
        int sec, min, hour, mday, mon, year;
} internal_clock;

typedef struct lr_ss_t {
        uint8_t *buf;
        size_t size, pos;
        int load;
        int ok;
} lr_ss_t;

static void ss_raw(lr_ss_t *s, void *p, size_t n) {
        if (!s->ok)
                return;
        if (s->buf) {
                if (s->pos + n > s->size) {
                        s->ok = 0;
                        return;
                }
                if (s->load)
                        memcpy(p, s->buf + s->pos, n);
                else
                        memcpy(s->buf + s->pos, p, n);
        }
        s->pos += n;
}
#define SS(s, v) ss_raw(s, &(v), sizeof(v))

/* a section's tag: a load checks it, so that a state never runs out of step */
static void ss_tag(lr_ss_t *s, const char *tag) {
        uint32_t t = 0, saved;
        memcpy(&t, tag, strlen(tag) < 4 ? strlen(tag) : 4);
        saved = t;
        SS(s, saved);
        if (s->load && s->buf && saved != t)
                s->ok = 0;
}

/* a structure without its kept parts */
static void ss_struct(lr_ss_t *s, void *obj, size_t size, const lr_keep_t *keep) {
        if (s->load && s->buf) {
                uint8_t *live = malloc(size);
                const lr_keep_t *k;
                if (!live) {
                        s->ok = 0;
                        return;
                }
                memcpy(live, obj, size);
                ss_raw(s, obj, size);
                for (k = keep; k && k->len; k++)
                        memcpy((uint8_t *)obj + k->off, live + k->off, k->len);
                free(live);
        } else
                ss_raw(s, obj, size);
}

/* a part's variable, through lr_raw_fn */
static void ss_raw_cb(void *ctx, void *p, size_t n) { ss_raw((lr_ss_t *)ctx, p, n); }

/* a device's or a chip's state: its structure, then its buffers, then its
 * OPL chips from their registers */
static void ss_dev(lr_ss_t *s, lr_dev_state_t *st) {
        for (; st; st = st->next) {
                int c;
                /* a device whose structure is saved elsewhere has hooks only */
                if (st->p && st->size)
                        ss_struct(s, st->p, st->size, st->keep);
                for (c = 0; c < 4; c++)
                        if (st->buf[c])
                                ss_raw(s, st->buf[c], st->buf_len[c]);
                for (c = 0; c < st->opl_n; c++) {
                        opl_state_t opl;
                        if (!s->load)
                                opl_state_save(st->opl_nr[c], &opl);
                        SS(s, opl);
                        if (s->load && s->buf && s->ok)
                                opl_state_load(st->opl_nr[c], &opl);
                }
                if (st->raw)
                        st->raw(st->p, ss_raw_cb, s, s->load && s->buf);
        }
}

static void *lr_device_priv(device_t *d) {
        int c;
        for (c = 0; c < 256; c++)
                if (devices[c] == d)
                        return device_priv[c];
        return NULL;
}

/* ---------------------------------------------------------------- support */

/* The Sound Blasters the state holds (the ISA ones; the AWE32's EMU8000 too) */
static device_t *lr_state_sb_devices[] = {&sb_1_device,      &sb_15_device, &sb_2_device,     &sb_pro_v1_device,
                                          &sb_pro_v2_device, &sb_16_device, &sb_awe32_device, &sb_mcv_device,
                                          &sb_pro_mcv_device};

static sb_t *lr_state_sb(void) {
        unsigned c;
        for (c = 0; c < sizeof(lr_state_sb_devices) / sizeof(lr_state_sb_devices[0]); c++) {
                sb_t *sb = (sb_t *)lr_device_priv(lr_state_sb_devices[c]);
                if (sb)
                        return sb;
        }
        return NULL;
}

/* The machines whose every device the state holds: the boards below, with
 * the devices of lr_state_devices[] (graphics cards: VGA, ET4000AX, S3
 * Vision864, Trio32/64 and ViRGE, ViRGE/DX, Cirrus Logic GD5428 to GD5434; a Sound Blaster up
 * to the 16 or an AWE32, a Gravis UltraSound, a 3dfx Voodoo; IDE or none), a serial Microsoft or PS/2 mouse, no
 * network card */
/* the boards, by what they have besides the AT's devices */
enum {
        LR_BOARD_NONE,
        LR_BOARD_XT,              /*an XT: 8088/8086, its keyboard controller*/
        LR_BOARD_AT,              /*nothing else*/
        LR_BOARD_NEAT,            /*C&T NEAT*/
        LR_BOARD_OPTI495,         /*OPTi 82C495*/
        LR_BOARD_ALI1429,         /*ALi 1429*/
        LR_BOARD_PIIX_PC87306,    /*430FX, PIIX, PC87306*/
        LR_BOARD_PIIX_W83877,     /*430VX/HX, PIIX3, W83877F*/
        LR_BOARD_PIIX_FDC37C932,  /*430VX, PIIX3, FDC37C932FR*/
        LR_BOARD_PIIX_UM8669F,    /*430VX, PIIX3, UM8669F*/
        LR_BOARD_PIIX_PC87307,    /*440FX, PIIX3, PC87307*/
        LR_BOARD_PIIX4_W83977TF,  /*440BX, PIIX4, W83977TF*/
        LR_BOARD_SIS496,          /*SiS 496/497*/
        LR_BOARD_BATMAN,          /*430LX, SIO, FDC37C665*/
        LR_BOARD_PB520R,          /*430LX, SIO, CMD640, 82091AA*/
        LR_BOARD_MVP3,            /*VIA MVP3, VT82C586B, W83877TF*/
        LR_BOARD_SCAT,            /*C&T SCAT or SCATsx*/
        LR_BOARD_HEADLAND,        /*Headland HT18*/
        LR_BOARD_LASERXT,         /*an XT with the Laser XT's EMS*/
        LR_BOARD_T1000,           /*Toshiba T1000 / T1200*/
        LR_BOARD_T3100E,          /*Toshiba T3100e*/
        LR_BOARD_CBM,             /*Commodore PC 30: its I/O port*/
        LR_BOARD_DELL200,         /*Dell System 200*/
        LR_BOARD_ACER386,         /*Acer 386SX*/
        LR_BOARD_ACC2036,         /*ACC 2036*/
        LR_BOARD_WD76C10,         /*WD76C10*/
        LR_BOARD_SCAMP,           /*VLSI SCAMP*/
        LR_BOARD_PS1,             /*IBM PS/1*/
        LR_BOARD_PS2M30,          /*IBM PS/2 Model 30-286*/
        LR_BOARD_PS2MCA,          /*IBM PS/2 Model 70 (MCA)*/
        LR_BOARD_PC5086,          /*Amstrad PC5086: C&T C82100 (its 82C710 is a device)*/
        LR_BOARD_PB410A           /*Packard Bell PB410A: ACC 2168 and ACC 3221*/
};

static int lr_state_board(void) {
        switch (romset) {
        case ROM_IBMPC:
        case ROM_IBMXT:
        case ROM_AMIXT:
        case ROM_ATARIPC3:
        case ROM_CBM_PC10:
        case ROM_DTKXT:
        case ROM_GENXT:
        case ROM_HYUNDAI_SUPER16T:
        case ROM_HYUNDAI_SUPER16TE:
        case ROM_JUKOPC:
        case ROM_LEDGE_MODELM:
        case ROM_NCR_PC4I:
        case ROM_PXXT:
        case ROM_TO16_PC:
        case ROM_COMPAQ_PIP:
        case ROM_DESKPRO:
        case ROM_XI8088:
        case ROM_EUROPC:
        case ROM_ZD_SUPERS:
        case ROM_IBMPCJR:
        case ROM_TANDY:
        case ROM_TANDY1000HX:
        case ROM_TANDY1000SL2:
        case ROM_PC1512:
        case ROM_PC1640:
        case ROM_PC200:
        case ROM_PPC512:
        case ROM_PC2086:
        case ROM_PC3086:
        case ROM_OLIM24:
                return LR_BOARD_XT;
        case ROM_LTXT:
        case ROM_LXT3:
                return LR_BOARD_LASERXT;
        case ROM_T1000:
        case ROM_T1200:
                return LR_BOARD_T1000;
        case ROM_PC5086:
                return LR_BOARD_PC5086;
        case ROM_PB410A:
                return LR_BOARD_PB410A;
        case ROM_T3100E:
                return LR_BOARD_T3100E;
        case ROM_IBMAT:
        case ROM_IBMXT286:
        case ROM_COMPAQ_PII:
        case ROM_BULL_MICRAL_45:
        case ROM_TULIP_TC7:
        case ROM_EPSON_PCAX:
        case ROM_EPSON_PCAX2E:
        case ROM_EPSON_PCAX3:
        case ROM_DESKPRO_386:
        case ROM_ECS_386_32:
        case ROM_SPC6000A:
        case ROM_ELX_PC425X:
                return LR_BOARD_AT;
        case ROM_PB_L300SX:
                return LR_BOARD_ACC2036;
        case ROM_MEGAPC:
                return LR_BOARD_WD76C10;
        case ROM_CBM_SL386SX25:
        case ROM_SPC6033P:
                return LR_BOARD_SCAMP;
        case ROM_IBMPS1_2011:
        case ROM_IBMPS1_2121:
        case ROM_IBMPS1_2133_451:
                return LR_BOARD_PS1;
        case ROM_IBMPS2_M30_286:
                return LR_BOARD_PS2M30;
        case ROM_IBMPS2_M70_TYPE3:
        case ROM_IBMPS2_M70_TYPE4:
                return LR_BOARD_PS2MCA;
        case ROM_CMDPC30:
                return LR_BOARD_CBM;
        case ROM_DELL200:
                return LR_BOARD_DELL200;
        case ROM_ACER386:
                return LR_BOARD_ACER386;
        case ROM_AMI286:
        case ROM_DTK386:
                return LR_BOARD_NEAT;
        case ROM_AMI386DX_OPTI495:
        case ROM_MR386DX_OPTI495:
                return LR_BOARD_OPTI495;
        case ROM_AMI486:
        case ROM_WIN486:
                return LR_BOARD_ALI1429;
        case ROM_ENDEAVOR:
        case ROM_ZAPPA:
        case ROM_ITAUTEC_INFOWAYM:
        case ROM_PB570:
                return LR_BOARD_PIIX_PC87306;
        case ROM_P55TVP4:
        case ROM_P55T2P4:
                return LR_BOARD_PIIX_W83877;
        case ROM_P55VA:
                return LR_BOARD_PIIX_FDC37C932;
        case ROM_430VX:
                return LR_BOARD_PIIX_UM8669F;
        case ROM_VS440FX:
                return LR_BOARD_PIIX_PC87307;
        case ROM_GA686BX:
                return LR_BOARD_PIIX4_W83977TF;
        case ROM_SIS496:
                return LR_BOARD_SIS496;
        case ROM_REVENGE:
                return LR_BOARD_BATMAN;
        case ROM_PB520R:
                return LR_BOARD_PB520R;
        case ROM_FIC_VA503P:
                return LR_BOARD_MVP3;
        case ROM_AWARD286:
        case ROM_GDC212M:
        case ROM_GW286CT:
        case ROM_HYUNDAI_SUPER286TR:
        case ROM_SPC4200P:
        case ROM_SPC4216P:
        case ROM_SPC4620P:
        case ROM_KMXC02:
                return LR_BOARD_SCAT;
        case ROM_TG286M:
        case ROM_AMA932J:
        case ROM_AMI386SX:
                return LR_BOARD_HEADLAND;
        }
        return LR_BOARD_NONE;
}

/* the board's Super I/O chip, which maps the serial ports where it likes */
static int lr_state_board_superio(int board) {
        return board >= LR_BOARD_PIIX_PC87306 && board <= LR_BOARD_MVP3 && board != LR_BOARD_SIS496;
}
/* ... and a PIIX */
static int lr_state_board_piix(int board) { return board >= LR_BOARD_PIIX_PC87306 && board <= LR_BOARD_PIIX4_W83977TF; }

/* The devices a state may hold, each saved in the order it was added
 * (lr_state_dev()); those without a function are saved in a section of
 * their own (the NVR, the IDE drives, the Sound Blasters) or have nothing
 * a state needs (the game port's axes run out by themselves) */
typedef void (*lr_dev_state_fn)(void *p, lr_dev_state_t *st);
static const struct {
        device_t *dev;
        lr_dev_state_fn fn;
} lr_state_devices[] = {
        {&vga_device, vga_state},
        {&cga_device, cga_state},
        {&mda_device, mda_state},
        {&hercules_device, hercules_state},
        {&ega_device, ega_state},
        {&adlib_device, adlib_state},
        {&cms_device, cms_state},
        {&mmb_device, mmb_state},
        {&ssi2001_device, ssi2001_state},
        {&wss_device, wss_state},
        {&adgold_device, adgold_state},
        {&es1371_device, es1371_state},
        {&azt2316a_device, azt2316a_state},
        {&azt1605_device, azt2316a_state},
        {&cassette_device, cassette_state},
        {&et4000_device, et4000_state},
        {&s3_bahamas64_device, s3_state},
        {&s3_9fx_device, s3_state},
        {&s3_phoenix_trio32_device, s3_state},
        {&s3_phoenix_trio64_device, s3_state},
        {&gd5428_device, gd5429_state},
        {&gd5429_device, gd5429_state},
        {&gd5430_device, gd5429_state},
        {&gd5430_pb570_device, gd5429_state},
        {&gd5434_device, gd5429_state},
        {&gd5434_pb520r_device, gd5429_state},
        {&s3_virge_device, s3_virge_state},
        {&tvga8900d_device, tvga_state},
        {&tvga9000b_device, tvga_state},
        {&tgui9400cxi_device, tgui_state},
        {&tgui9440_device, tgui_state},
        {&ati18800_device, ati18800_state},
        {&ati_ega_wonder_800_device, ati18800_state},
        {&ati28800_device, ati28800_state},
        {&mach64gx_device, mach64_state},
        {&mach64vt2_device, mach64_state},
        {&millennium_device, mystique_state},
        {&voodoo_banshee_device, banshee_state},
        {&creative_voodoo_banshee_device, banshee_state},
        {&voodoo_3_2000_device, banshee_state},
        {&voodoo_3_3000_device, banshee_state},
        {&s3_virge_375_device, s3_virge_state},
        {&intel_flash_bxt_ami_device, intel_flash_state},
        {&intel_flash_bxt_device, intel_flash_state},
        {&intel_flash_bxb_device, intel_flash_state},
        {&intel_flash_28fb200bxt_device, intel_flash_state},
        {&intel_flash_28f002bc_device, intel_flash_state},
        {&sst_39sf010_device, sst_39sf010_state},
        {&sis496_device, sis496_state},
        {&nvr_device, nvr_state},
        {&zenith_scratchpad_device, zenith_scratchpad_state},
        {&xi8088_device, xi8088_state},
        {&pcjr_device, NULL},
        {&pcjr_video_device, pcjr_video_state},
        {&tandy1000_device, NULL},
        {&tandy1000hx_device, NULL},
        {&tandy_device, tandy_video_state},
        {&tandysl_device, tandysl_video_state},
        {&sn76489_device, sn76489_state},
        {&ncr8496_device, sn76489_state},
        {&pssj_device, pssj_state},
        {&tandy_rom_device, tandy_rom_state},
        {&tandy_eeprom_device, tandy_eeprom_state},
        {&ams1512_device, NULL},
        {&ams2086_device, NULL},
        {&ams3086_device, NULL},
        {&pc1512_device, pc1512_state},
        {&pc1640_device, pc1640_state},
        {&pc200_device, pc200_state},
        {&ppc512_device, pc200_state},
        {&m24_device, m24_state},
        {&paradise_pvga1a_pc2086_device, paradise_state},
        {&paradise_pvga1a_pc3086_device, paradise_state},
        {&t1000_device, t1000_video_state},
        {&t3100e_device, t3100e_video_state},
        {&oti067_device, oti067_state},
        {&oti067_acer386_device, oti067_state},
        {&oti067_ama932j_device, oti067_state},
        {&tgui9400cxi_elx_device, tgui_state},
        {&paradise_wd90c11_megapc_device, paradise_state},
        {&avga2_cbm_sl386sx_device, gd5429_state},
        {&ati28800k_spc6033p_device, ati28800k_state},
        {&ps1vga_device, vga_state},
        {&ps1_m2121_svga_device, ps1_m2121_svga_state},
        {&gd5426_ps1_device, gd5429_state},
        {&ps1_audio_device, ps1_audio_state},
        {&ps2_nvr_device, ps2_nvr_state},
        {&f82c710_upc_device, upc_state},
        {&ht216_32_pb410a_device, ht216_state},
        {&ide_device, NULL},
        {&xtide_device, xtide_state},
        {&xtide_at_device, xtide_state},
        {&xtide_ps1_device, xtide_state},
#ifdef USE_NETWORKING
        {&ne2000_device, ne2000_state},
        {&rtl8029as_device, ne2000_state},
#endif
        {&pas16_device, pas16_state},
        {&mfm_at_device, mfm_at_state},
        {&mfm_xebec_device, xebec_state},
        {&dtc_5150x_device, xebec_state},
        {&wd1007vse1_device, wd1007vse1_state},
        {&hdd_esdi_device, esdi_mca_state},
        {&scsi_lcs6821n_device, scsi_53c400_state},
        {&scsi_rt1000b_device, scsi_53c400_state},
        {&scsi_t130b_device, scsi_53c400_state},
        {&scsi_aha1542c_device, aha154x_state},
        {&scsi_bt545s_device, aha154x_state},
        {&scsi_ibm_device, scsi_ibm_state},
        {&et4000k_device, et4000k_state},
        {&et4000_kasan_device, et4000_kasan_state},
        {&avga2_device, gd5429_state},
        {&ibm_gd5428_device, ibm_gd5428_state},
        {&ati28800k_device, ati28800k_state},
        {&ati28800k_spc4620p_device, ati28800k_state},
        {&mystique_device, mystique_state},
        {&paradise_pvga1a_oli_go481_device, paradise_state},
        {&colorplus_device, colorplus_state},
        {&compaq_cga_device, compaq_cga_state},
        {&quadcolor_device, quadcolor_state},
        {&oti037_device, oti037_state},
        {&genius_device, genius_state},
        {&incolor_device, incolor_state},
        {&sigma_device, sigma_state},
        {&wy700_device, wy700_state},
        {&v6355d_device, v6355_state},
        {&adlib_mca_device, adlib_state},
        {&sb_mcv_device, sb_mcv_state},
        {&sb_pro_mcv_device, sb_pro_mcv_state},
        {&et4000w32p_device, et4000w32p_state},
        {&pgc_device, pgc_state},
        {&im1024_device, im1024_state},
        {&gameport_device, NULL},
        {&gameport_201_device, NULL},
        {&sb_1_device, NULL},
        {&sb_15_device, NULL},
        {&sb_2_device, NULL},
        {&sb_pro_v1_device, NULL},
        {&sb_pro_v2_device, NULL},
        {&sb_16_device, NULL},
        {&sb_awe32_device, NULL},
        {&gus_device, gus_state},
        {&voodoo_device, voodoo_state},
};

/* a device's entry, -1 when the state does not hold it */
static int lr_state_dev_index(device_t *d) {
        unsigned c;
        for (c = 0; c < sizeof(lr_state_devices) / sizeof(lr_state_devices[0]); c++)
                if (lr_state_devices[c].dev == d)
                        return (int)c;
        return -1;
}

/* the state of the machine's c-th device, 0 when it has none of its own */
static int lr_state_dev(int c, lr_dev_state_t *st) {
        int i;
        memset(st, 0, sizeof(*st));
        if (!devices[c] || (i = lr_state_dev_index(devices[c])) < 0 || !lr_state_devices[i].fn)
                return 0;
        lr_state_devices[i].fn(device_priv[c], st);
        return 1;
}

/* the mice the state holds: serial Microsoft and the PS/2 ones */
static size_t lr_state_mouse(void **p, const lr_keep_t **keep) {
        void *init;
        *p = mouse_state(&init);
        *keep = NULL;
        if (!*p)
                return 0;
        if (init == mouse_serial_state_init())
                return mouse_serial_state(keep);
        if (init == mouse_ps2_state_init(0) || init == mouse_ps2_state_init(1))
                return mouse_ps2_state();
        if (init == mouse_amstrad_state_init())
                return mouse_amstrad_state();
        if (init == mouse_olim24_state_init())
                return mouse_olim24_state();
        return (size_t)-1;
}

int lr_state_supported(void) {
        void *mp;
        const lr_keep_t *mk;
        int c;
        if (!models[model] || lr_state_board() == LR_BOARD_NONE)
                return 0;
        for (c = 0; c < 256; c++)
                if (devices[c] && lr_state_dev_index(devices[c]) < 0)
                        return 0;
        if (lr_state_mouse(&mp, &mk) == (size_t)-1)
                return 0;
        /* empty when the .cfg names none */
        /* every hard disk controller is held now: its device is checked above */
        return 1;
}

/* -------------------------------------------------------------- the parts */

static void ss_header(lr_ss_t *s) {
        uint64_t magic = LR_STATE_MAGIC;
        uint32_t version = LR_STATE_VERSION;
        int32_t id[8];
        id[0] = romset;
        id[1] = mem_size;
        id[2] = gfxcard;
        id[3] = sound_card_current;
        id[4] = cpu_manufacturer;
        id[5] = cpu;
        id[6] = fpu_type;
        id[7] = timer_state_count();
        {
                uint64_t m = magic;
                uint32_t v = version;
                int32_t i[8];
                memcpy(i, id, sizeof(i));
                SS(s, m);
                SS(s, v);
                ss_raw(s, i, sizeof(i));
                if (s->load && s->buf && (m != magic || v != version || memcmp(i, id, sizeof(i))))
                        s->ok = 0;
        }
}

static void ss_cpu(lr_ss_t *s) {
        static const lr_keep_t keep[] = {LR_KEEP(cpu_state_t, ea_seg), LR_KEEP_END};
        size_t msr_size;
        void *msr = cpu_state_msr(&msr_size);
        uint8_t **ccr;
        int *cyrix_addr, c;

        ss_tag(s, "CPU");
        ss_struct(s, &cpu_state, sizeof(cpu_state), keep);
        SS(s, gdt);
        SS(s, ldt);
        SS(s, idt);
        SS(s, tr);
        SS(s, cr2);
        SS(s, cr3);
        SS(s, cr4);
        SS(s, dr);
        SS(s, sysenter_cs);
        SS(s, sysenter_eip);
        SS(s, sysenter_esp);
        SS(s, cpu_cur_status);
        SS(s, use32);
        SS(s, stack32);
        SS(s, optype);
        SS(s, trap);
        SS(s, nmi_enable);
        SS(s, cpl_override);
        SS(s, abrt_error);
        SS(s, cgate16);
        SS(s, cgate32);
        SS(s, intgatesize);
        SS(s, oldcpl);
        SS(s, oldss);
        SS(s, x86_was_reset);
        SS(s, x87_pc_off);
        SS(s, x87_op_off);
        SS(s, x87_pc_seg);
        SS(s, x87_op_seg);
        SS(s, cpu_cache_int_enabled);
        SS(s, cpu_cache_ext_enabled);
        SS(s, cyrix);
        SS(s, tsc);
        SS(s, tsc_read_offset);
        ss_raw(s, msr, msr_size);
        cpu_state_cyrix((uint8_t **)&ccr, &cyrix_addr);
        for (c = 0; c < 7; c++)
                ss_raw(s, ccr[c], 1);
        SS(s, *cyrix_addr);
        /* the 8088/8086 core's own (XT machines; unused on the others) */
        cpu_808x_state(ss_raw_cb, s);
}

static void ss_timers(lr_ss_t *s) {
        int c, n = timer_state_count();
        ss_tag(s, "TMR");
        for (c = 0; c < n; c++) {
                pc_timer_t *t = timer_state_get(c);
                uint32_t ts_integer = t->ts_integer, ts_frac = t->ts_frac;
                int32_t enabled = t->enabled;
                SS(s, ts_integer);
                SS(s, ts_frac);
                SS(s, enabled);
                if (s->load && s->buf && s->ok) {
                        timer_disable(t);
                        t->ts_integer = ts_integer;
                        t->ts_frac = ts_frac;
                        if (enabled)
                                timer_enable(t);
                }
        }
}

static void ss_memory(lr_ss_t *s) {
        size_t n;
        uint8_t *pages = mem_state_pages(&n);
        ss_tag(s, "MEM");
        ss_raw(s, pages, n);
        ss_raw(s, ram, (size_t)mem_size * 1024);
        SS(s, mem_a20_key);
        SS(s, mem_a20_alt);
        ss_raw(s, mem_state_a20(), sizeof(int));
        SS(s, rammask);
}

static void ss_chipset(lr_ss_t *s) {
        static const lr_keep_t pit_keep[] = {LR_KEEP(PIT, timer), LR_KEEP(PIT, pit_nr), LR_KEEP(PIT, set_out_funcs),
                                             LR_KEEP_END};
        uint8_t *regs, *regs16, *pages, *m, *stat, *stat_rq;
        uint8_t *kctrl, *kkey;
        int *kcs, *kce, *kks, *kke;
        size_t size;
        const lr_keep_t *keep;
        void *p;

        ss_tag(s, "PIC");
        SS(s, pic);
        SS(s, pic2);
        SS(s, pic_intpending);

        ss_tag(s, "PIT");
        ss_struct(s, &pit, sizeof(pit), pit_keep);

        ss_tag(s, "DMA");
        SS(s, dma);
        dma_state_regs(&regs, &regs16, &pages, &m, &stat, &stat_rq);
        ss_raw(s, regs, 16);
        ss_raw(s, regs16, 16);
        ss_raw(s, pages, 16);
        ss_raw(s, m, 1);
        ss_raw(s, stat, 1);
        ss_raw(s, stat_rq, 1);

        ss_tag(s, "KBD");
        {
                lr_dev_state_t xst;
                memset(&xst, 0, sizeof(xst));
                keyboard_xt_state(&xst);
                ss_dev(s, &xst);
        }
        SS(s, nmi_mask);
        p = keyboard_at_state(&size, &keep);
        ss_struct(s, p, size, keep);
        keyboard_at_state_queues(&kctrl, &kcs, &kce, &kkey, &kks, &kke);
        ss_raw(s, kctrl, 16);
        ss_raw(s, kcs, sizeof(int));
        ss_raw(s, kce, sizeof(int));
        ss_raw(s, kkey, 16);
        ss_raw(s, kks, sizeof(int));
        ss_raw(s, kke, sizeof(int));
        ss_raw(s, mouse_queue, sizeof(mouse_queue));
        SS(s, mouse_queue_start);
        SS(s, mouse_queue_end);
        /* port 61h: the speaker's gates and the refresh bit */
        SS(s, ppi);
        SS(s, speakon);
        SS(s, ppispeakon);
        SS(s, speaker_enable);

        ss_tag(s, "NVR");
        SS(s, nvrram);
        SS(s, nvraddr);
        SS(s, internal_clock);

        ss_tag(s, "CHIP");
        {
                uint8_t *aregs;
                int *aindex;
                ali1429_state(&aregs, &aindex);
                ss_raw(s, aregs, 256);
                SS(s, *aindex);
        }
        /* every chipset's registers: only the machine's own ones are used */
        ss_raw(s, i430fx_state(), 256);
        ss_raw(s, i430hx_state(), 256);
        ss_raw(s, i430vx_state(), 256);
        ss_raw(s, i430lx_state(), 256);
        ss_raw(s, i440fx_state(), 256);
        ss_raw(s, i440bx_state(), 256);
        {
                static void (*const parts[])(lr_dev_state_t *) = {
                        neat_state,         opti495_state,     pc87306_state, pc87307_state,      um8669f_state,
                        w83977tf_state,     fdc37c93x_state,   sio_state,     fdc37c665_state,    aip_82091aa_state,
                        cmd640_state,       intel_batman_state, mvp3_state,   vt82c586b_state,    scat_state,
                        headland_state,     laserxt_state,     jim_state,     keyboard_pcjr_state, amstrad_state, keyboard_amstrad_state, keyboard_olim24_state,
                        t1000_sys_state, tc8521_state, t3100e_state, acer386sx_state, cbm_io_state,
                        dells200_state, cs8230_state, sl82c460_state, acc2036_state, wd76c10_state,
                        scamp_state, ps1_state, ps2_state, vl82c480_state, ps2_mca_state, dma_ps2_state,
                        mca_state, pit2_state, acc2168_state, acc3221_state, superxt_state};
                unsigned c;
                for (c = 0; c < sizeof(parts) / sizeof(parts[0]); c++) {
                        lr_dev_state_t st;
                        memset(&st, 0, sizeof(st));
                        parts[c](&st);
                        ss_dev(s, &st);
                }
        }
        {
                void *pp, *bm;
                size_t ps, bms;
                uint8_t *card, *card_ide, *rc;
                int *routing, *active, *irqs, **regs, c;
                piix_state(&pp, &ps, &card, &card_ide, &bm, &bms, &rc);
                ss_raw(s, pp, ps);
                ss_raw(s, card, 256);
                ss_raw(s, card_ide, 256);
                ss_raw(s, bm, bms);
                ss_raw(s, rc, 1);
                pci_state(&routing, &active, &irqs, (int **)&regs);
                ss_raw(s, routing, 32 * sizeof(int));
                ss_raw(s, active, 32 * sizeof(int));
                ss_raw(s, irqs, 4 * sizeof(int));
                for (c = 0; c < 6; c++)
                        ss_raw(s, regs[c], sizeof(int));
        }
        {
                size_t ws;
                void *w = w83877tf_state(&ws);
                ss_raw(s, w, ws);
        }

        ss_tag(s, "SER");
        {
                static const lr_keep_t skeep[] = {LR_KEEP(SERIAL, rcr_callback), LR_KEEP(SERIAL, rcr_callback_p),
                                                  LR_KEEP(SERIAL, receive_timer), LR_KEEP_END};
                void *mp;
                const lr_keep_t *mk;
                size_t ms;
                ss_struct(s, &serial1, sizeof(serial1), skeep);
                ss_struct(s, &serial2, sizeof(serial2), skeep);
                ms = lr_state_mouse(&mp, &mk);
                if (mp && ms && ms != (size_t)-1)
                        ss_struct(s, mp, ms, mk);
        }

        ss_tag(s, "FDC");
        p = fdc_state(&size, &keep);
        ss_struct(s, p, size, keep);
}

/* the devices of lr_state_devices[] with a state of their own, in the
 * order they were added */
static void ss_devices(lr_ss_t *s) {
        int c;
        ss_tag(s, "DEV");
        for (c = 0; c < 256; c++) {
                lr_dev_state_t st;
                if (lr_state_dev(c, &st))
                        ss_dev(s, &st);
        }
}

static void ss_ide(lr_ss_t *s) {
        size_t size;
        int count, c, *cur;
        const lr_keep_t *keep;
        uint8_t *drives = (uint8_t *)ide_state(&size, &count, &keep, &cur);
        ss_tag(s, "IDE");
        for (c = 0; c < count; c++)
                ss_struct(s, drives + c * size, size, keep);
        ss_raw(s, cur, 2 * sizeof(int));
}

static void ss_sound(lr_ss_t *s) {
        static const lr_keep_t keep[] = {LR_KEEP(sb_t, opl.timers),       LR_KEEP(sb_t, dsp.parent),
                                         LR_KEEP(sb_t, dsp.output_timer), LR_KEEP(sb_t, dsp.input_timer),
                                         LR_KEEP(sb_t, dsp.wb_timer),     LR_KEEP(sb_t, emu8k.ram),
                                         LR_KEEP(sb_t, emu8k.rom),        LR_KEEP(sb_t, emu8k.empty),
                                         LR_KEEP(sb_t, emu8k.ram_pointers), LR_KEEP_END};
        sb_t *sb = lr_state_sb();
        opl_state_t opl[2];
        int c;
        ss_tag(s, "SND");
        if (!sb)
                return;
        ss_struct(s, sb, sizeof(*sb), keep);
        /* the AWE32's sample RAM (none on the others) */
        if (sb->emu8k.ram)
                ss_raw(s, sb->emu8k.ram, (size_t)(sb->emu8k.ram_end_addr - EMU8K_RAM_MEM_START) * 2);
        for (c = 0; c < 2; c++) {
                if (!s->load)
                        opl_state_save(c, &opl[c]);
                SS(s, opl[c]);
                if (s->load && s->buf && s->ok)
                        opl_state_load(c, &opl[c]);
        }
}

/* --------------------------------------------------------------- the state */

static int lr_state_run(lr_ss_t *s) {
        ss_header(s);
        ss_cpu(s);
        ss_memory(s);
        ss_chipset(s);
        ss_devices(s);
        ss_ide(s);
        ss_sound(s);
        ss_timers(s);
        ss_tag(s, "END");
        return s->ok;
}

/* the devices' hooks: idle (0), preload (1), loaded (2) */
static void lr_state_dev_hooks(int which) {
        int c;
        for (c = 0; c < 256; c++) {
                lr_dev_state_t st;
                void (*f)(void *);
                if (!lr_state_dev(c, &st))
                        continue;
                f = which == 0 ? st.idle : which == 1 ? st.preload : st.loaded;
                if (f)
                        f(st.p);
        }
}

/* a chip's hook: preload (1), loaded (2) */
static void lr_state_part_hook(void (*part)(lr_dev_state_t *), int which) {
        lr_dev_state_t st;
        void (*f)(void *);
        memset(&st, 0, sizeof(st));
        part(&st);
        f = which == 1 ? st.preload : st.loaded;
        if (f)
                f(st.p);
}

/* before a load: what the live registers set up where the loaded ones may
 * not */
static void lr_state_board_preload(int board) {
        if (lr_state_board_superio(board) || board == LR_BOARD_PB410A) {
                serial1_remove();
                serial2_remove();
        }
        if (lr_state_board_piix(board))
                piix_state_preload();
        if (board == LR_BOARD_PIIX_PC87306)
                lr_state_part_hook(pc87306_state, 1);
        if (board == LR_BOARD_MVP3)
                lr_state_part_hook(vt82c586b_state, 1);
        if (board == LR_BOARD_T1000)
                lr_state_part_hook(t1000_sys_state, 1);
}

/* after a load: what the board's registers stand for */
static void lr_state_board_loaded(int board) {
        if (lr_state_board_piix(board))
                piix_state_loaded();
        switch (board) {
        case LR_BOARD_BATMAN:
                lr_state_part_hook(fdc37c665_state, 2);
                break;
        case LR_BOARD_PB520R:
                lr_state_part_hook(aip_82091aa_state, 2);
                lr_state_part_hook(cmd640_state, 2);
                break;
        case LR_BOARD_MVP3:
                lr_state_part_hook(vt82c586b_state, 2);
                w83877tf_state_loaded();
                break;
        case LR_BOARD_SCAT:
                lr_state_part_hook(scat_state, 2);
                break;
        case LR_BOARD_HEADLAND:
                lr_state_part_hook(headland_state, 2);
                break;
        case LR_BOARD_LASERXT:
                lr_state_part_hook(laserxt_state, 2);
                break;
        case LR_BOARD_T1000:
                lr_state_part_hook(t1000_sys_state, 2);
                break;
        case LR_BOARD_T3100E:
                lr_state_part_hook(t3100e_state, 2);
                break;
        case LR_BOARD_CBM:
                lr_state_part_hook(cbm_io_state, 2);
                break;
        case LR_BOARD_DELL200:
                lr_state_part_hook(dells200_state, 2);
                break;
        case LR_BOARD_ACER386:
                lr_state_part_hook(acer386sx_state, 2);
                break;
        case LR_BOARD_ACC2036:
                lr_state_part_hook(acc2036_state, 2);
                break;
        case LR_BOARD_WD76C10:
                lr_state_part_hook(wd76c10_state, 2);
                break;
        case LR_BOARD_SCAMP:
                lr_state_part_hook(scamp_state, 2);
                break;
        case LR_BOARD_PS1:
                lr_state_part_hook(ps1_state, 2);
                break;
        case LR_BOARD_PS2M30:
                lr_state_part_hook(ps2_state, 2);
                break;
        case LR_BOARD_PS2MCA:
                lr_state_part_hook(ps2_mca_state, 2);
                break;
        case LR_BOARD_PB410A:
                lr_state_part_hook(acc3221_state, 2);
                break;
        case LR_BOARD_ALI1429:
                ali1429_state_loaded();
                break;
        case LR_BOARD_PIIX_PC87306:
                lr_state_part_hook(pc87306_state, 2);
                break;
        case LR_BOARD_PIIX_W83877:
                w83877tf_state_loaded();
                break;
        case LR_BOARD_PIIX_FDC37C932:
                lr_state_part_hook(fdc37c93x_state, 2);
                break;
        case LR_BOARD_PIIX_UM8669F:
                lr_state_part_hook(um8669f_state, 2);
                break;
        case LR_BOARD_PIIX_PC87307:
                lr_state_part_hook(pc87307_state, 2);
                break;
        case LR_BOARD_PIIX4_W83977TF:
                lr_state_part_hook(w83977tf_state, 2);
                break;
        }
}

size_t lr_state_size(void) {
        lr_ss_t s = {NULL, 0, 0, 0, 1};
        if (!lr_state_supported())
                return 0;
        lr_state_run(&s);
        return s.pos;
}

int lr_state_save(void *data, size_t size) {
        lr_ss_t s = {(uint8_t *)data, size, 0, 0, 1};
        if (!lr_state_supported())
                return 0;
        lr_state_dev_hooks(0);
        return lr_state_run(&s);
}

int lr_state_load(const void *data, size_t size) {
        lr_ss_t s = {(uint8_t *)data, size, 0, 1, 1};
        lr_ss_t check = {(uint8_t *)data, size, 0, 1, 1};
        if (!lr_state_supported())
                return 0;
        /* the header first, so that a state of another machine changes nothing */
        check.buf = (uint8_t *)data;
        {
                lr_ss_t h = check;
                ss_header(&h);
                if (!h.ok)
                        return 0;
        }
        /* and its size: past this point a load does not stop half way */
        if (size < lr_state_size())
                return 0;
        lr_state_dev_hooks(0);
        lr_state_board_preload(lr_state_board());
        lr_state_dev_hooks(1);
        if (!lr_state_run(&s))
                return 0;
        /* what the state stands for, made again */
        cpu_state.ea_seg = &cpu_state.seg_ds;
        mem_state_loaded();
        lr_state_board_loaded(lr_state_board());
        lr_state_dev_hooks(2);
        mem_a20_recalc();
        pic_updatepending();
        flushmmucache();
        codegen_reset();
        return 1;
}
