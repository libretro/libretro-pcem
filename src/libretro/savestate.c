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
#define LR_STATE_VERSION 2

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

extern int mem_a20_key, mem_a20_alt;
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

static void *lr_device_priv(device_t *d) {
        int c;
        for (c = 0; c < 256; c++)
                if (devices[c] == d)
                        return device_priv[c];
        return NULL;
}

/* ---------------------------------------------------------------- support */

/* The Sound Blasters the state holds (ISA, not the AWE32, whose EMU8000 it
 * does not) */
static device_t *lr_state_sb_devices[] = {&sb_1_device,      &sb_15_device,      &sb_2_device,
                                          &sb_pro_v1_device, &sb_pro_v2_device, &sb_16_device};

static sb_t *lr_state_sb(void) {
        unsigned c;
        for (c = 0; c < sizeof(lr_state_sb_devices) / sizeof(lr_state_sb_devices[0]); c++) {
                sb_t *sb = (sb_t *)lr_device_priv(lr_state_sb_devices[c]);
                if (sb)
                        return sb;
        }
        return NULL;
}

/* The machines whose every device the state holds: the AMI 486 (ALi 1429)
 * and the ASUS P/I-P55TVP4 and P/I-P55T2P4 (430VX/HX, PIIX3, W83877F), with
 * standard VGA, their floppies, a Sound Blaster up to the 16 or none, IDE or
 * none, a serial Microsoft or PS/2 mouse, no network card, and the 386 core
 * (not the 8088/8086 one) */
/* the boards the state holds, and what they have besides the AT's devices */
enum { LR_BOARD_NONE, LR_BOARD_ALI1429, LR_BOARD_PIIX_W83877 };

static int lr_state_board(void) {
        switch (romset) {
        case ROM_AMI486:
                return LR_BOARD_ALI1429;
        case ROM_P55TVP4: /*430VX, PIIX3, W83877F*/
        case ROM_P55T2P4: /*430HX, PIIX3, W83877F*/
                return LR_BOARD_PIIX_W83877;
        }
        return LR_BOARD_NONE;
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
        return (size_t)-1;
}

int lr_state_supported(void) {
        void *mp;
        const lr_keep_t *mk;
        if (!models[model] || lr_state_board() == LR_BOARD_NONE)
                return 0;
        if (lr_state_mouse(&mp, &mk) == (size_t)-1)
                return 0;
        if (strcmp(video_get_internal_name(video_old_to_new(gfxcard)), "vga"))
                return 0;
        if (GUS || SSI2001 || GAMEBLASTER || voodoo_enabled)
                return 0;
        if (sound_card_current && !lr_state_sb())
                return 0;
        /* empty when the .cfg names none */
        if (hdd_controller_name[0] && strcmp(hdd_controller_name, "none") && strcmp(hdd_controller_name, "ide"))
                return 0;
        if (!lr_device_priv(&vga_device))
                return 0;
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
        p = keyboard_at_state(&size, &keep);
        ss_struct(s, p, size, keep);
        keyboard_at_state_queues(&kctrl, &kcs, &kce, &kkey, &kks, &kke);
        ss_raw(s, kctrl, 16);
        ss_raw(s, kcs, sizeof(int));
        ss_raw(s, kce, sizeof(int));
        ss_raw(s, kkey, 16);
        ss_raw(s, kks, sizeof(int));
        ss_raw(s, kke, sizeof(int));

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

static const lr_keep_t lr_svga_keep[] = {LR_KEEP(svga_t, mapping),        LR_KEEP(svga_t, timer),
                                         LR_KEEP(svga_t, vram),           LR_KEEP(svga_t, changedvram),
                                         LR_KEEP(svga_t, render),         LR_KEEP(svga_t, recalctimings_ex),
                                         LR_KEEP(svga_t, video_out),      LR_KEEP(svga_t, video_in),
                                         LR_KEEP(svga_t, hwcursor_draw),  LR_KEEP(svga_t, overlay_draw),
                                         LR_KEEP(svga_t, vblank_start),   LR_KEEP(svga_t, line_compare),
                                         LR_KEEP(svga_t, vsync_callback), LR_KEEP(svga_t, p),
                                         LR_KEEP(svga_t, remap_func),     LR_KEEP_END};

static void ss_svga(lr_ss_t *s, svga_t *svga) {
        ss_struct(s, svga, sizeof(*svga), lr_svga_keep);
        ss_raw(s, svga->vram, svga->vram_max);
}

/* the video memory window and timings the registers stand for, as
 * svga_out() sets them */
static void lr_svga_loaded(svga_t *svga) {
        switch (svga->gdcreg[6] & 0xc) {
        case 0x0:
                mem_mapping_set_addr(&svga->mapping, 0xa0000, 0x20000);
                break;
        case 0x4:
                mem_mapping_set_addr(&svga->mapping, 0xa0000, 0x10000);
                break;
        case 0x8:
                mem_mapping_set_addr(&svga->mapping, 0xb0000, 0x08000);
                break;
        case 0xc:
                mem_mapping_set_addr(&svga->mapping, 0xb8000, 0x08000);
                break;
        }
        svga_recalctimings(svga);
        memset(svga->changedvram, 0xff, 0x1000000 >> 12);
        svga->fullchange = changeframecount;
}

static void ss_video(lr_ss_t *s) {
        svga_t *svga = (svga_t *)lr_device_priv(&vga_device); /* vga_t begins with its svga_t */
        ss_tag(s, "VGA");
        if (svga)
                ss_svga(s, svga);
        if (s->load && s->buf && s->ok && svga)
                lr_svga_loaded(svga);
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
                                         LR_KEEP(sb_t, dsp.wb_timer),     LR_KEEP(sb_t, emu8k),
                                         LR_KEEP_END};
        sb_t *sb = lr_state_sb();
        opl_state_t opl[2];
        int c;
        ss_tag(s, "SND");
        if (!sb)
                return;
        ss_struct(s, sb, sizeof(*sb), keep);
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
        ss_video(s);
        ss_ide(s);
        ss_sound(s);
        ss_timers(s);
        ss_tag(s, "END");
        return s->ok;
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
        if (!lr_state_run(&s))
                return 0;
        /* what the state stands for, made again */
        cpu_state.ea_seg = &cpu_state.seg_ds;
        mem_state_loaded();
        switch (lr_state_board()) {
        case LR_BOARD_ALI1429:
                ali1429_state_loaded();
                break;
        case LR_BOARD_PIIX_W83877:
                piix_state_loaded();
                w83877tf_state_loaded();
                break;
        }
        mem_a20_recalc();
        pic_updatepending();
        flushmmucache();
        codegen_reset();
        return 1;
}
