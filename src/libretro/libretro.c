/*
 * PCem libretro core: the frontend in place of src/sdl2 and src/wx-ui.
 *
 * The machine is a PCem machine configuration. Loading a .cfg made by
 * standalone PCem runs that machine; with a disc image or no content, the
 * core writes one from its options (system/pcem/configs/libretro.cfg) and
 * runs it. The emulation runs on the frontend's thread, 10 ms of emulated
 * time per runpc() as in the standalone's main thread.
 *
 * Disc images (floppies for drive A:, CD images for the CD-ROM drive) are
 * swapped through the frontend's disk control, as the standalone's Disc and
 * CD-ROM menus do; MIDI out goes to the frontend's MIDI device.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <math.h>
#include <strings.h>

#include "libretro.h"

#include "ibm.h"
#include "cdrom-ioctl.h"
#include "cdrom-image.h"
#include "cdrom-null.h"
#include "ide.h"
#include "config.h"
#include "cpu.h"
#include "device.h"
#include "disc.h"
#include "gameport.h"
#include "lpt.h"
#include "mem.h"
#include "model.h"
#include "mouse.h"
#include "nvr.h"
#include "rtc.h"
#include "paths.h"
#include "pic.h"
#include "plat-joystick.h"
#include "plat-keyboard.h"
#include "plat-midi.h"
#include "plat-mouse.h"
#include "plugin.h"
#include "sound.h"
#include "thread.h"
#include "timer.h"
#include "video.h"
#include "hdd.h"
#include "codegen.h"
#include "ide_atapi.h"
#include "scsi_zip.h"
#include "sound_mpu401_uart.h"
#include "nvr_defaults.h"
#ifdef USE_NETWORKING
#include "nethandler.h"
#endif
#include "libretro_vfs.h" /* content at saf:// paths: fopen through the frontend */

#ifdef _WIN32
#include <direct.h>
#define lr_mkdir(p) _mkdir(p)
#else
#define lr_mkdir(p) mkdir(p, 0755)
#endif

#ifndef LOWORD
#define LOWORD(x) ((x) & 0xffff)
#endif
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define LR_SAMPLE_RATE 48000
#define LR_MAX_W 2048
#define LR_MAX_H 1536

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;

/* paths.c: PCem's directory, system/pcem/ */
char libretro_pcem_path[512];

/* What the standalone frontends define for the emulator */
uint64_t timer_freq;
int gfx_present[GFX_MAX];
int romspresent[ROM_MAX];
int running = 0;
int mousecapture = 1;
int mouse_buttons;
int mouse[3];
uint8_t pcem_key[272];
int rawinputkey[272];
int joysticks_present;
joystick_t joystick_state[MAX_JOYSTICKS];
plat_joystick_t plat_joystick_state[MAX_PLAT_JOYSTICKS];
int sound_buf_len_al = 48000 / 20;
VIDEO_BITMAP *screen = NULL;
int video_width = 640, video_height = 480;

extern void initpc(int argc, char *argv[]);
extern void runpc(void);
extern void resetpchard(void);
extern void savenvr(void);
extern void onesec(void);
extern void dumppic(void);
extern void dumpregs(void);
extern void (*_savenvr)();
extern void (*_dumppic)();
extern void (*_dumpregs)();
extern void (*_sound_speed_changed)();
extern void video_blit_complete(void);
extern int loadbios(void);

/* ---------------------------------------------------------------- logging */

static void lr_log(enum retro_log_level level, const char *fmt, ...) {
        char buf[1024];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        if (log_cb)
                log_cb(level, "[PCem] %s", buf);
        else
                fprintf(stderr, "[PCem] %s", buf);
}

static void lr_message(const char *msg, unsigned frames) {
        struct retro_message m = {msg, frames};
        lr_log(RETRO_LOG_INFO, "%s\n", msg);
        if (environ_cb)
                environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &m);
}

/* ------------------------------------------------------- platform: misc */

void set_window_title(const char *s) {}
void updatewindowsize(int x, int y) {
        video_width = x;
        video_height = y;
}
void startblit() {}
void endblit() {}
void stop_emulation_now(void) { cycles -= 99999999; }
int confirm() { return 1; }
unsigned int get_ticks() { return 0; }
void delay_ms(unsigned int ms) {}

/* Emulated time, not wall time: the core runs a frame's worth per retro_run */
static uint64_t lr_time_us;
uint64_t timer_read() { return lr_time_us; }

void hline(VIDEO_BITMAP *b, int x1, int y, int x2, int col) {
        if (y < 0 || y >= buffer32->h)
                return;
        for (; x1 < x2; x1++)
                ((uint32_t *)b->line[y])[x1] = col;
}

void destroy_bitmap(VIDEO_BITMAP *b) {
        if (b) {
                free(b->dat);
                free(b);
        }
}

VIDEO_BITMAP *create_bitmap(int x, int y) {
        VIDEO_BITMAP *b = malloc(sizeof(VIDEO_BITMAP) + (y * sizeof(uint8_t *)));
        int c;
        b->dat = malloc(x * y * 4);
        for (c = 0; c < y; c++)
                b->line[c] = b->dat + (c * x * 4);
        b->w = x;
        b->h = y;
        return b;
}

/* No host CD-ROM drives: images only (the ioctl files define these) */
#ifndef HAVE_HOST_CDROM
int cdrom_drive;
int old_cdrom_drive;
#endif
/* No host CD-ROM drives: the drive the machine is given in their place is
 * PCem's empty one. Before, ATAPI was left without a drive, and a machine
 * with an IDE controller and no CD image crashed when its BIOS probed it. */
#ifdef HAVE_HOST_CDROM
/* The host's drives through PCem's own code for the platform
 * (cdrom-ioctl-linux.c, cdrom-ioctl.c, cdrom-ioctl-osx.c), built with its
 * functions renamed to host_* (Makefile.libretro). Drive 0 is no host drive:
 * the empty one, as without host drives. */
extern int host_ioctl_open(char d);
extern void host_ioctl_reset();
extern void host_ioctl_close();
extern void host_ioctl_set_drive(char d);
extern void host_ioctl_audio_callback(int16_t *output, int len);
extern void host_ioctl_audio_stop();
int ioctl_open(char d) { return d ? host_ioctl_open(d) : cdrom_null_open(d); }
void ioctl_reset() { host_ioctl_reset(); }
void ioctl_close() { host_ioctl_close(); }
void ioctl_set_drive(char d) {
        if (d) {
                host_ioctl_set_drive(d);
        } else {
                host_ioctl_close();
                cdrom_null_open(d);
        }
}
void ioctl_audio_callback(int16_t *output, int len) { host_ioctl_audio_callback(output, len); }
void ioctl_audio_stop() { host_ioctl_audio_stop(); }
#else
int ioctl_open(char d) { return cdrom_null_open(d); }
void ioctl_reset() {}
void ioctl_close() {}
void ioctl_set_drive(char d) { cdrom_null_open(d); }
void ioctl_audio_callback(int16_t *output, int len) { memset(output, 0, len * 2); }
void ioctl_audio_stop() {}
#endif

/* ------------------------------------------------------------------ video */

static uint32_t lr_frame[LR_MAX_W * LR_MAX_H];
static unsigned lr_frame_w = 640, lr_frame_h = 480;
static int lr_frame_new;
static void *lr_frame_mutex;

static void lr_blit_memtoscreen(int x, int y, int y1, int y2, int w, int h) {
        int yy;

        if (w <= 0 || h <= 0 || w > LR_MAX_W || h > LR_MAX_H) {
                video_blit_complete();
                return;
        }
        thread_lock_mutex(lr_frame_mutex);
        if (y1 < 0)
                y1 = 0;
        if (y2 > h)
                y2 = h;
        for (yy = y1; yy < y2; yy++) {
                if ((y + yy) < 0 || (y + yy) >= buffer32->h)
                        continue;
                memcpy(&lr_frame[yy * w], &((uint32_t *)buffer32->line[y + yy])[x], w * 4);
        }
        lr_frame_w = w;
        lr_frame_h = h;
        lr_frame_new = 1;
        thread_unlock_mutex(lr_frame_mutex);
        video_blit_complete();
}

/* ------------------------------------------------------------------ sound */

/* 48 kHz stereo from the sound cards, CD audio at 44.1 kHz mixed in */
#define LR_RING (LR_SAMPLE_RATE * 2)
static int16_t lr_ring[LR_RING * 2];
static unsigned lr_ring_r, lr_ring_w;
static int16_t lr_cd_ring[LR_RING * 2];
static unsigned lr_cd_r, lr_cd_w;
static double lr_cd_frac;
static void *lr_sound_mutex;

void initalmain(int argc, char *argv[]) {}
void inital() {}
void closeal() {}
void check() {}

static int16_t clamp16(int32_t v) { return v < -32768 ? -32768 : (v > 32767 ? 32767 : v); }

void givealbuffer(int32_t *buf) {
        int c;
        thread_lock_mutex(lr_sound_mutex);
        for (c = 0; c < sound_buf_len_al; c++) {
                unsigned i = (lr_ring_w % LR_RING) * 2;
                int32_t l = buf[c * 2], r = buf[c * 2 + 1];
                /* CD audio, 44.1 kHz taken at the 48 kHz rate */
                if (lr_cd_r != lr_cd_w) {
                        unsigned j = (lr_cd_r % LR_RING) * 2;
                        l += lr_cd_ring[j];
                        r += lr_cd_ring[j + 1];
                        lr_cd_frac += 44100.0 / 48000.0;
                        while (lr_cd_frac >= 1.0 && lr_cd_r != lr_cd_w) {
                                lr_cd_r++;
                                lr_cd_frac -= 1.0;
                        }
                }
                lr_ring[i] = clamp16(l);
                lr_ring[i + 1] = clamp16(r);
                lr_ring_w++;
                if (lr_ring_w - lr_ring_r > LR_RING)
                        lr_ring_r = lr_ring_w - LR_RING;
        }
        thread_unlock_mutex(lr_sound_mutex);
}

void givealbuffer_cd(int16_t *buf) {
        int c;
        thread_lock_mutex(lr_sound_mutex);
        for (c = 0; c < CD_BUFLEN; c++) {
                unsigned i = (lr_cd_w % LR_RING) * 2;
                lr_cd_ring[i] = buf[c * 2];
                lr_cd_ring[i + 1] = buf[c * 2 + 1];
                lr_cd_w++;
                if (lr_cd_w - lr_cd_r > LR_RING)
                        lr_cd_r = lr_cd_w - LR_RING;
        }
        thread_unlock_mutex(lr_sound_mutex);
}

static void lr_flush_audio(void) {
        static int16_t out[LR_RING * 2];
        unsigned n = 0;
        thread_lock_mutex(lr_sound_mutex);
        while (lr_ring_r != lr_ring_w && n < LR_RING) {
                unsigned i = (lr_ring_r % LR_RING) * 2;
                out[n * 2] = lr_ring[i];
                out[n * 2 + 1] = lr_ring[i + 1];
                lr_ring_r++;
                n++;
        }
        thread_unlock_mutex(lr_sound_mutex);
        if (n && audio_batch_cb)
                audio_batch_cb(out, n);
}

/* ------------------------------------------------------------------ input */

/* PC/XT scan codes (set 1) of the frontend's keys; 0x80 marks the E0 ones */
static const struct {
        unsigned retrok;
        uint16_t scan;
} lr_keymap[] = {
        {RETROK_ESCAPE, 0x01},     {RETROK_1, 0x02},          {RETROK_2, 0x03},          {RETROK_3, 0x04},
        {RETROK_4, 0x05},          {RETROK_5, 0x06},          {RETROK_6, 0x07},          {RETROK_7, 0x08},
        {RETROK_8, 0x09},          {RETROK_9, 0x0a},          {RETROK_0, 0x0b},          {RETROK_MINUS, 0x0c},
        {RETROK_EQUALS, 0x0d},     {RETROK_BACKSPACE, 0x0e},  {RETROK_TAB, 0x0f},        {RETROK_q, 0x10},
        {RETROK_w, 0x11},          {RETROK_e, 0x12},          {RETROK_r, 0x13},          {RETROK_t, 0x14},
        {RETROK_y, 0x15},          {RETROK_u, 0x16},          {RETROK_i, 0x17},          {RETROK_o, 0x18},
        {RETROK_p, 0x19},          {RETROK_LEFTBRACKET, 0x1a}, {RETROK_RIGHTBRACKET, 0x1b}, {RETROK_RETURN, 0x1c},
        {RETROK_LCTRL, 0x1d},      {RETROK_a, 0x1e},          {RETROK_s, 0x1f},          {RETROK_d, 0x20},
        {RETROK_f, 0x21},          {RETROK_g, 0x22},          {RETROK_h, 0x23},          {RETROK_j, 0x24},
        {RETROK_k, 0x25},          {RETROK_l, 0x26},          {RETROK_SEMICOLON, 0x27},  {RETROK_QUOTE, 0x28},
        {RETROK_BACKQUOTE, 0x29},  {RETROK_LSHIFT, 0x2a},     {RETROK_BACKSLASH, 0x2b},  {RETROK_z, 0x2c},
        {RETROK_x, 0x2d},          {RETROK_c, 0x2e},          {RETROK_v, 0x2f},          {RETROK_b, 0x30},
        {RETROK_n, 0x31},          {RETROK_m, 0x32},          {RETROK_COMMA, 0x33},      {RETROK_PERIOD, 0x34},
        {RETROK_SLASH, 0x35},      {RETROK_RSHIFT, 0x36},     {RETROK_KP_MULTIPLY, 0x37}, {RETROK_LALT, 0x38},
        {RETROK_SPACE, 0x39},      {RETROK_CAPSLOCK, 0x3a},   {RETROK_F1, 0x3b},         {RETROK_F2, 0x3c},
        {RETROK_F3, 0x3d},         {RETROK_F4, 0x3e},         {RETROK_F5, 0x3f},         {RETROK_F6, 0x40},
        {RETROK_F7, 0x41},         {RETROK_F8, 0x42},         {RETROK_F9, 0x43},         {RETROK_F10, 0x44},
        {RETROK_NUMLOCK, 0x45},    {RETROK_SCROLLOCK, 0x46},  {RETROK_KP7, 0x47},        {RETROK_KP8, 0x48},
        {RETROK_KP9, 0x49},        {RETROK_KP_MINUS, 0x4a},   {RETROK_KP4, 0x4b},        {RETROK_KP5, 0x4c},
        {RETROK_KP6, 0x4d},        {RETROK_KP_PLUS, 0x4e},    {RETROK_KP1, 0x4f},        {RETROK_KP2, 0x50},
        {RETROK_KP3, 0x51},        {RETROK_KP0, 0x52},        {RETROK_KP_PERIOD, 0x53},  {RETROK_LESS, 0x56},
        {RETROK_F11, 0x57},        {RETROK_F12, 0x58},        {RETROK_KP_ENTER, 0x9c},   {RETROK_RCTRL, 0x9d},
        {RETROK_KP_DIVIDE, 0xb5},  {RETROK_PRINT, 0xb7},      {RETROK_RALT, 0xb8},       {RETROK_HOME, 0xc7},
        {RETROK_UP, 0xc8},         {RETROK_PAGEUP, 0xc9},     {RETROK_LEFT, 0xcb},       {RETROK_RIGHT, 0xcd},
        {RETROK_END, 0xcf},        {RETROK_DOWN, 0xd0},       {RETROK_PAGEDOWN, 0xd1},   {RETROK_INSERT, 0xd2},
        {RETROK_DELETE, 0xd3},     {RETROK_LSUPER, 0xdb},     {RETROK_RSUPER, 0xdc},     {RETROK_MENU, 0xdd},
};

void keyboard_init() { memset(pcem_key, 0, sizeof(pcem_key)); }
void keyboard_close() {}
void keyboard_poll_host() {}

static void lr_poll_keyboard(void) {
        unsigned c;
        for (c = 0; c < sizeof(lr_keymap) / sizeof(lr_keymap[0]); c++) {
                int down = input_state_cb(0, RETRO_DEVICE_KEYBOARD, 0, lr_keymap[c].retrok) ? 1 : 0;
                pcem_key[lr_keymap[c].scan] = down;
                rawinputkey[lr_keymap[c].scan] = down;
        }
}

static int lr_mouse_x, lr_mouse_y, lr_mouse_z;

void mouse_init() { memset(mouse, 0, sizeof(mouse)); }
void mouse_close() {}
void mouse_poll_host() {}
void mouse_get_mickeys(int *x, int *y, int *z) {
        *x = lr_mouse_x;
        *y = lr_mouse_y;
        *z = lr_mouse_z;
        lr_mouse_x = lr_mouse_y = lr_mouse_z = 0;
}

static void lr_poll_mouse(void) {
        lr_mouse_x += input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_X);
        lr_mouse_y += input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_Y);
        if (input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_WHEELUP))
                lr_mouse_z--;
        if (input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_WHEELDOWN))
                lr_mouse_z++;
        mouse_buttons = 0;
        if (input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT))
                mouse_buttons |= 1;
        if (input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT))
                mouse_buttons |= 2;
        if (input_state_cb(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_MIDDLE))
                mouse_buttons |= 4;
}

/* Two gamepads as PC joysticks: the left stick (or D-pad) and four buttons */
/* The RetroPads the machine's gameport joysticks are mapped to: the D-pad or
 * the left stick for X and Y, the right stick for the third and fourth axes,
 * B A Y X L R L2 R2 Select Start for buttons 1 to 10, the D-pad for a hat */
#define LR_PADS 4
#define LR_PAD_BUTTONS 10
static const unsigned lr_pad_buttons[LR_PAD_BUTTONS] = {
        RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_A,  RETRO_DEVICE_ID_JOYPAD_Y,  RETRO_DEVICE_ID_JOYPAD_X,
        RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R,  RETRO_DEVICE_ID_JOYPAD_L2, RETRO_DEVICE_ID_JOYPAD_R2,
        RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START};

void joystick_init() {
        int c;
        joysticks_present = LR_PADS;
        memset(plat_joystick_state, 0, sizeof(plat_joystick_state));
        for (c = 0; c < joysticks_present; c++) {
                int d;
                snprintf(plat_joystick_state[c].name, 64, "RetroPad %d", c + 1);
                plat_joystick_state[c].nr_axes = 4;
                plat_joystick_state[c].nr_buttons = LR_PAD_BUTTONS;
                plat_joystick_state[c].nr_povs = 1;
                for (d = 0; d < 4; d++) {
                        snprintf(plat_joystick_state[c].axis[d].name, 32, "Axis %d", d);
                        plat_joystick_state[c].axis[d].id = d;
                }
                for (d = 0; d < LR_PAD_BUTTONS; d++) {
                        snprintf(plat_joystick_state[c].button[d].name, 32, "Button %d", d);
                        plat_joystick_state[c].button[d].id = d;
                }
                snprintf(plat_joystick_state[c].pov[0].name, 32, "D-pad");
                plat_joystick_state[c].pov[0].id = 0;
        }
}

void joystick_close() {}

/* What each RetroPad input is on the gameport, for the frontend's controls */
static void lr_set_input_descriptors(void) {
        static struct retro_input_descriptor desc[LR_PADS * 18 + 1];
        static const char *names[LR_PAD_BUTTONS] = {"Button 1", "Button 2", "Button 3", "Button 4", "Button 5",
                                                   "Button 6", "Button 7", "Button 8", "Button 9", "Button 10"};
        unsigned p, d, n = 0;
        for (p = 0; p < LR_PADS; p++) {
                struct retro_input_descriptor dpad[4] = {{p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up"},
                                                         {p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down"},
                                                         {p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left"},
                                                         {p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right"}};
                for (d = 0; d < 4; d++)
                        desc[n++] = dpad[d];
                for (d = 0; d < LR_PAD_BUTTONS; d++) {
                        struct retro_input_descriptor b = {p, RETRO_DEVICE_JOYPAD, 0, lr_pad_buttons[d], names[d]};
                        desc[n++] = b;
                }
                {
                        struct retro_input_descriptor a[4] = {
                                {p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "X Axis"},
                                {p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Y Axis"},
                                {p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, "Axis 3"},
                                {p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, "Axis 4"}};
                        for (d = 0; d < 4; d++)
                                desc[n++] = a[d];
                }
        }
        memset(&desc[n], 0, sizeof(desc[n]));
        environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, desc);
}

static int joystick_get_axis(int joystick_nr, int mapping) {
        if (mapping & POV_X) {
                int pov = plat_joystick_state[joystick_nr].p[mapping & 3];
                if (LOWORD(pov) == 0xFFFF)
                        return 0;
                return sin((2 * M_PI * (double)pov) / 36000.0) * 32767;
        } else if (mapping & POV_Y) {
                int pov = plat_joystick_state[joystick_nr].p[mapping & 3];
                if (LOWORD(pov) == 0xFFFF)
                        return 0;
                return -cos((2 * M_PI * (double)pov) / 36000.0) * 32767;
        }
        return plat_joystick_state[joystick_nr].a[plat_joystick_state[joystick_nr].axis[mapping].id];
}

void joystick_poll() {
        int c, d;
        for (c = 0; c < joysticks_present; c++) {
                int x = input_state_cb(c, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
                int y = input_state_cb(c, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);
                int up = input_state_cb(c, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP);
                int down = input_state_cb(c, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN);
                int left = input_state_cb(c, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT);
                int right = input_state_cb(c, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT);
                if (left)
                        x = -32768;
                else if (right)
                        x = 32767;
                if (up)
                        y = -32768;
                else if (down)
                        y = 32767;
                plat_joystick_state[c].a[0] = x;
                plat_joystick_state[c].a[1] = y;
                plat_joystick_state[c].a[2] =
                        input_state_cb(c, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X);
                plat_joystick_state[c].a[3] =
                        input_state_cb(c, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y);
                for (d = 0; d < LR_PAD_BUTTONS; d++)
                        plat_joystick_state[c].b[d] = input_state_cb(c, RETRO_DEVICE_JOYPAD, 0, lr_pad_buttons[d]) ? 128 : 0;
                if (up && right)
                        plat_joystick_state[c].p[0] = 4500;
                else if (down && right)
                        plat_joystick_state[c].p[0] = 13500;
                else if (down && left)
                        plat_joystick_state[c].p[0] = 22500;
                else if (up && left)
                        plat_joystick_state[c].p[0] = 31500;
                else if (up)
                        plat_joystick_state[c].p[0] = 0;
                else if (right)
                        plat_joystick_state[c].p[0] = 9000;
                else if (down)
                        plat_joystick_state[c].p[0] = 18000;
                else if (left)
                        plat_joystick_state[c].p[0] = 27000;
                else
                        plat_joystick_state[c].p[0] = 0xFFFF;
        }

        for (c = 0; c < joystick_get_max_joysticks(joystick_type); c++) {
                if (joystick_state[c].plat_joystick_nr) {
                        int joystick_nr = joystick_state[c].plat_joystick_nr - 1;

                        for (d = 0; d < joystick_get_axis_count(joystick_type); d++)
                                joystick_state[c].axis[d] = joystick_get_axis(joystick_nr, joystick_state[c].axis_mapping[d]);
                        for (d = 0; d < joystick_get_button_count(joystick_type); d++)
                                joystick_state[c].button[d] =
                                        plat_joystick_state[joystick_nr].b[joystick_state[c].button_mapping[d]];
                        for (d = 0; d < joystick_get_pov_count(joystick_type); d++) {
                                int x, y;
                                double angle, magnitude;

                                x = joystick_get_axis(joystick_nr, joystick_state[c].pov_mapping[d][0]);
                                y = joystick_get_axis(joystick_nr, joystick_state[c].pov_mapping[d][1]);

                                angle = (atan2((double)y, (double)x) * 360.0) / (2 * M_PI);
                                magnitude = sqrt((double)x * (double)x + (double)y * (double)y);

                                if (magnitude < 16384)
                                        joystick_state[c].pov[d] = -1;
                                else
                                        joystick_state[c].pov[d] = ((int)angle + 90 + 360) % 360;
                        }
                } else {
                        for (d = 0; d < joystick_get_axis_count(joystick_type); d++)
                                joystick_state[c].axis[d] = 0;
                        for (d = 0; d < joystick_get_button_count(joystick_type); d++)
                                joystick_state[c].button[d] = 0;
                        for (d = 0; d < joystick_get_pov_count(joystick_type); d++)
                                joystick_state[c].pov[d] = -1;
                }
        }
}

/* ---------------------------------------------------------------- options */

#define LR_MAX_VALUES 128

static struct retro_core_option_v2_category lr_option_cats[] = {
        {"system", "System", "The machine the core makes when no PCem configuration is loaded. Changes take effect at Restart."},
        {NULL, NULL, NULL},
};

static struct retro_core_option_v2_definition lr_option_defs[] = {
        {"pcem_model", "Model", NULL,
         "The machine, from those whose ROMs are in system/pcem/roms. Used when the content is not a PCem configuration (.cfg).",
         NULL, "system", {{NULL, NULL}}, NULL},
        {"pcem_gfxcard", "Graphics Card", NULL, "The graphics card, for a model without its own graphics.", NULL, "system",
         {{NULL, NULL}}, NULL},
        {"pcem_sndcard", "Sound Card", NULL, "The sound card.", NULL, "system", {{NULL, NULL}}, NULL},
        /* filled in from the models whose ROMs are there (lr_fill_options) */
        {"pcem_cpu_manu", "CPU Manufacturer", NULL,
         "The CPU's maker, among those the model takes (Intel, AMD, Cyrix, ...). Default: the model's first.", NULL, "system",
         {{"default", "Default"}, {NULL, NULL}}, "default"},
        {"pcem_cpu_speed", "CPU Speed", NULL,
         "The CPU's clock: the model's CPU of that maker that is the fastest at most this fast, else its slowest. "
         "Default: the model's first CPU.",
         NULL, "system", {{"default", "Default"}, {NULL, NULL}}, "default"},
        {"pcem_fpu", "FPU", NULL,
         "A math coprocessor in its socket, the model's first one for that CPU (8087, 287, 387). CPUs with one built in "
         "(486DX and later) always have it.",
         NULL, "system", {{"none", "None"}, {"installed", "Installed"}, {NULL, NULL}}, "none"},
        {"pcem_gus", "Gravis UltraSound", NULL, "A Gravis UltraSound besides the sound card.", NULL, "system",
         {{"disabled", NULL}, {"enabled", NULL}, {NULL, NULL}}, "disabled"},
        {"pcem_voodoo", "3dfx Voodoo Graphics", NULL, "A 3dfx Voodoo beside the graphics card. Needs a PCI model.", NULL,
         "system", {{"disabled", NULL}, {"enabled", NULL}, {NULL, NULL}}, "disabled"},
        {"pcem_gameblaster", "Game Blaster", NULL, "A Creative Game Blaster (CMS) besides the sound card.", NULL, "system",
         {{"disabled", NULL}, {"enabled", NULL}, {NULL, NULL}}, "disabled"},
        {"pcem_ssi2001", "Innovation SSI-2001", NULL, "An Innovation SSI-2001 (SID) besides the sound card.", NULL, "system",
         {{"disabled", NULL}, {"enabled", NULL}, {NULL, NULL}}, "disabled"},
        /* filled in with PCem's gameport joysticks (lr_fill_options) */
        {"pcem_joystick", "Joystick", NULL,
         "The joysticks on the machine's gameport, from RetroPads 1 to 4: D-pad or left stick for X and Y, right stick "
         "for the third and fourth axes, B, A, Y, X, L, R, L2, R2, Select, Start for buttons 1 to 10, D-pad for a hat. "
         "Default: two 2-button joysticks, as standalone PCem.",
         NULL, "system", {{NULL, NULL}}, NULL},
        {"pcem_mem", "Memory", NULL, "The memory, within what the model takes.", NULL, "system",
         {{"1", "1 MB"}, {"2", "2 MB"}, {"4", "4 MB"}, {"8", "8 MB"}, {"16", "16 MB"}, {"32", "32 MB"}, {"64", "64 MB"},
          {"128", "128 MB"}, {"256", "256 MB"}, {NULL, NULL}},
         "16"},
#ifdef USE_NETWORKING
        /* standalone's default is no network card */
        {"pcem_netcard", "Network Card", NULL,
         "A network card on the host's network through NAT, as standalone PCem's SLiRP: the guest gets 10.2.0.15 by DHCP, "
         "with 10.2.0.2 as its gateway and 10.2.0.3 as its DNS server. The NE2000 is at I/O 0x300, IRQ 10; the RTL8029AS "
         "needs a PCI model.",
         NULL, "system",
         {{"none", "None"}, {"ne2000", "Novell NE2000 (ISA)"}, {"rtl8029as", "Realtek RTL8029AS (PCI)"}, {NULL, NULL}},
         "none"},
#endif
#ifdef HAVE_HOST_CDROM
        /* filled in with the host's drives (lr_fill_host_cdroms) */
        {"pcem_host_cdrom", "Host CD-ROM Drive", NULL,
         "A CD-ROM drive of the host as the machine's CD-ROM drive (on the secondary IDE channel), when the content is no "
         "CD image. On macOS only drives with a disc in them are listed.",
         NULL, "system", {{"none", "None"}, {NULL, NULL}}, "none"},
#endif
#ifndef PCEM_NO_JIT
        /* not offered where there is no executable memory for it: iOS, tvOS, Switch */
        {"pcem_dynarec", "CPU Recompiler", NULL,
         "Runs 486 and later CPUs through PCem's recompiler instead of the interpreter, much faster.", NULL, "system",
         {{"enabled", NULL}, {"disabled", NULL}, {NULL, NULL}}, "enabled"},
#endif
        {NULL, NULL, NULL, NULL, NULL, NULL, {{NULL, NULL}}, NULL},
};

#ifdef HAVE_HOST_CDROM
#define LR_MAX_HOST_CDROMS 16
static char lr_host_cdroms[LR_MAX_HOST_CDROMS][2][64];
/* host_cdrom.c, apart from PCem's headers, whose register macros break the
 * system's */
extern int lr_list_host_cdroms(char (*list)[2][64], int max);

static void lr_fill_host_cdroms(struct retro_core_option_v2_definition *def) {
        int c, n;
        snprintf(lr_host_cdroms[0][0], 64, "none");
        snprintf(lr_host_cdroms[0][1], 64, "None");
        n = 1 + lr_list_host_cdroms(lr_host_cdroms + 1, LR_MAX_HOST_CDROMS - 1);
        for (c = 0; c < n; c++) {
                def->values[c].value = lr_host_cdroms[c][0];
                def->values[c].label = lr_host_cdroms[c][1];
        }
        def->values[n].value = NULL;
        def->values[n].label = NULL;
}

/* The config lines for the chosen host drive */
static void lr_write_host_cdrom(FILE *f, const char *v) {
#ifdef _WIN32
        fprintf(f, "cdrom_drive = %d\n", (int)(unsigned char)v[0]);
#elif defined(__APPLE__)
        fprintf(f, "cdrom_drive = %d\n", atoi(v));
#else
        fprintf(f, "cdrom_drive = 1\n");
        fprintf(f, "cdrom_device_path = %s\n", v);
#endif
}
#endif

/* CPU Manufacturer and CPU Speed: every maker and clock of the models whose
 * ROMs are there, as the per-model lists would not fit an option */
static char lr_manu_names[16][8];
static char lr_speed_names[LR_MAX_VALUES][2][16];

static void lr_fill_cpu_manus(struct retro_core_option_v2_definition *def) {
        int m, k, i, n = 0;
        for (m = 0; m < model_count(); m++) {
                if (!models[m] || !romspresent[models[m]->id])
                        continue;
                for (k = 0; k < 5 && models[m]->cpu[k].cpus; k++) {
                        const char *name = models[m]->cpu[k].name;
                        if (!name[0])
                                continue;
                        for (i = 0; i < n && strcmp(lr_manu_names[i], name); i++)
                                ;
                        if (i == n && n < 15)
                                snprintf(lr_manu_names[n++], 8, "%s", name);
                }
        }
        def->values[0].value = "default";
        def->values[0].label = "Default";
        for (i = 0; i < n; i++) {
                def->values[i + 1].value = lr_manu_names[i];
                def->values[i + 1].label = lr_manu_names[i];
        }
        def->values[n + 1].value = NULL;
}

static char lr_joystick_values[JOYSTICK_MAX][8];

static void lr_fill_joysticks(struct retro_core_option_v2_definition *def) {
        int c, n = 1;
        def->values[0].value = "none";
        def->values[0].label = "None";
        for (c = 0; c < JOYSTICK_MAX && n < LR_MAX_VALUES - 1 && joystick_get_name(c); c++) {
                snprintf(lr_joystick_values[c], 8, "%d", c);
                def->values[n].value = lr_joystick_values[c];
                def->values[n].label = joystick_get_name(c);
                n++;
        }
        def->values[n].value = NULL;
        def->default_value = n > 1 ? def->values[1].value : "none";
}

/* [Joysticks] for the type chosen: joystick n on RetroPad n, its axes,
 * buttons and hats on the pad's in order */
static void lr_write_joysticks(FILE *f, const char *v) {
        int type, c, d;
        if (!v || !strcmp(v, "none"))
                return;
        type = atoi(v);
        if (!joystick_get_name(type))
                return;
        fprintf(f, "joystick = %s\n\n[Joysticks]\n", joystick_get_name(type));
        for (c = 0; c < joystick_get_max_joysticks(type) && c < LR_PADS; c++) {
                fprintf(f, "joystick_%d_nr = %d\n", c, c + 1);
                for (d = 0; d < joystick_get_axis_count(type); d++)
                        fprintf(f, "joystick_%d_axis_%d = %d\n", c, d, d < 4 ? d : 0);
                for (d = 0; d < joystick_get_button_count(type); d++)
                        fprintf(f, "joystick_%d_button_%d = %d\n", c, d, d < LR_PAD_BUTTONS ? d : 0);
                for (d = 0; d < joystick_get_pov_count(type); d++) {
                        fprintf(f, "joystick_%d_pov_%d_x = %d\n", c, d, (int)(POV_X | 0)); /* as config_set_int writes it */
                        fprintf(f, "joystick_%d_pov_%d_y = %d\n", c, d, (int)(POV_Y | 0));
                }
        }
}

static int lr_cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

static void lr_fill_cpu_speeds(struct retro_core_option_v2_definition *def) {
        int m, k, c, i, n = 0;
        static int speeds[LR_MAX_VALUES];
        for (m = 0; m < model_count(); m++) {
                if (!models[m] || !romspresent[models[m]->id])
                        continue;
                for (k = 0; k < 5 && models[m]->cpu[k].cpus; k++) {
                        for (c = 0; models[m]->cpu[k].cpus[c].cpu_type != -1; c++) {
                                int khz = (models[m]->cpu[k].cpus[c].rspeed + 500) / 1000;
                                for (i = 0; i < n && speeds[i] != khz; i++)
                                        ;
                                if (i == n && n < LR_MAX_VALUES - 2)
                                        speeds[n++] = khz;
                        }
                }
        }
        qsort(speeds, n, sizeof(int), lr_cmp_int);
        def->values[0].value = "default";
        def->values[0].label = "Default";
        for (i = 0; i < n; i++) {
                snprintf(lr_speed_names[i][0], 16, "%d", speeds[i]);
                if (speeds[i] % 1000)
                        snprintf(lr_speed_names[i][1], 16, "%d.%02d MHz", speeds[i] / 1000, (speeds[i] % 1000) / 10);
                else
                        snprintf(lr_speed_names[i][1], 16, "%d MHz", speeds[i] / 1000);
                def->values[i + 1].value = lr_speed_names[i][0];
                def->values[i + 1].label = lr_speed_names[i][1];
        }
        def->values[n + 1].value = NULL;
}

/* The model's CPU for the options: of the maker asked for (else the first),
 * the fastest at most the clock asked for (else the slowest) */
static void lr_pick_cpu(int m, const char *manu, const char *speed, int *manu_out, int *cpu_out) {
        int k = 0, c, best = -1, slowest = 0, want;
        if (manu && strcmp(manu, "default")) {
                int j;
                for (j = 0; j < 5 && models[m]->cpu[j].cpus; j++)
                        if (!strcmp(models[m]->cpu[j].name, manu))
                                k = j;
        }
        *manu_out = k;
        *cpu_out = 0;
        if (!speed || !strcmp(speed, "default"))
                return;
        want = atoi(speed);
        for (c = 0; models[m]->cpu[k].cpus[c].cpu_type != -1; c++) {
                int khz = (models[m]->cpu[k].cpus[c].rspeed + 500) / 1000;
                if (khz <= want && (best < 0 || khz >= (models[m]->cpu[k].cpus[best].rspeed + 500) / 1000))
                        best = c; /* the later of equal clocks: DX after SX */
                if (models[m]->cpu[k].cpus[c].rspeed < models[m]->cpu[k].cpus[slowest].rspeed)
                        slowest = c;
        }
        *cpu_out = best >= 0 ? best : slowest;
}

static char lr_model_names[ROM_MAX][2][64];
static char lr_gfx_names[256][2][64];
static char lr_snd_names[64][2][64];

static void lr_fill_options(void) {
        int c, n;
        struct retro_core_option_v2_definition *model_def = &lr_option_defs[0];
        struct retro_core_option_v2_definition *gfx_def = &lr_option_defs[1];
        struct retro_core_option_v2_definition *snd_def = &lr_option_defs[2];

        n = 0;
        for (c = 0; c < model_count() && n < LR_MAX_VALUES - 1; c++) {
                if (!models[c] || !romspresent[models[c]->id])
                        continue;
                snprintf(lr_model_names[n][0], 64, "%s", models[c]->internal_name);
                snprintf(lr_model_names[n][1], 64, "%s", models[c]->name);
                model_def->values[n].value = lr_model_names[n][0];
                model_def->values[n].label = lr_model_names[n][1];
                n++;
        }
        if (!n) {
                model_def->values[0].value = "none";
                model_def->values[0].label = "No ROMs in system/pcem/roms";
                n = 1;
        }
        model_def->values[n].value = NULL;
        model_def->default_value = model_def->values[0].value;

        n = 0;
        for (c = 0; video_card_getname(c) && video_card_getname(c)[0] && n < LR_MAX_VALUES - 1; c++) {
                if (!video_card_available(c))
                        continue;
                snprintf(lr_gfx_names[n][0], 64, "%s", video_get_internal_name(c));
                snprintf(lr_gfx_names[n][1], 64, "%s", video_card_getname(c));
                gfx_def->values[n].value = lr_gfx_names[n][0];
                gfx_def->values[n].label = lr_gfx_names[n][1];
                n++;
        }
        if (!n) {
                gfx_def->values[0].value = "none";
                gfx_def->values[0].label = "None";
                n = 1;
        }
        gfx_def->values[n].value = NULL;
        gfx_def->default_value = gfx_def->values[0].value;
        for (c = 0; c < n; c++)
                if (!strcmp(gfx_def->values[c].value, "vga"))
                        gfx_def->default_value = "vga";

        n = 0;
        for (c = 0; sound_card_get_internal_name(c) && sound_card_get_internal_name(c)[0] && n < 63; c++) {
                if (!sound_card_available(c))
                        continue;
                snprintf(lr_snd_names[n][0], 64, "%s", sound_card_get_internal_name(c));
                snprintf(lr_snd_names[n][1], 64, "%s", sound_card_getname(c));
                snd_def->values[n].value = lr_snd_names[n][0];
                snd_def->values[n].label = lr_snd_names[n][1];
                n++;
        }
        snd_def->values[n].value = NULL;
        snd_def->default_value = n ? snd_def->values[0].value : NULL;
        for (c = 0; c < n; c++)
                if (!strcmp(snd_def->values[c].value, "sb2"))
                        snd_def->default_value = "sb2";
#ifdef HAVE_HOST_CDROM
        for (c = 0; lr_option_defs[c].key; c++)
                if (!strcmp(lr_option_defs[c].key, "pcem_host_cdrom"))
                        lr_fill_host_cdroms(&lr_option_defs[c]);
#endif
        for (c = 0; lr_option_defs[c].key; c++) {
                if (!strcmp(lr_option_defs[c].key, "pcem_joystick"))
                        lr_fill_joysticks(&lr_option_defs[c]);
                else if (!strcmp(lr_option_defs[c].key, "pcem_cpu_manu"))
                        lr_fill_cpu_manus(&lr_option_defs[c]);
                else if (!strcmp(lr_option_defs[c].key, "pcem_cpu_speed"))
                        lr_fill_cpu_speeds(&lr_option_defs[c]);
        }
}

static const char *lr_get_option(const char *key) {
        struct retro_variable var = {key, NULL};
        if (environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
                return var.value;
        return NULL;
}

static void lr_publish_options(void) {
        struct retro_core_options_v2 opts = {lr_option_cats, lr_option_defs};
        unsigned version = 0;
        if (environ_cb(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &version) && version >= 2)
                environ_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &opts);
}

/* A hard disk image as the content: a .vhd or .hdd, or an .img or .ima too
 * big for a floppy. Its geometry is the VHD footer's, else the one its
 * partition table was made with, else 16 heads and 63 sectors. */
static char lr_hdd[700];
static int lr_hdd_spt, lr_hdd_hpc, lr_hdd_cyl;
static bool lr_has_ext(const char *path, const char *ext);

#ifdef _WIN32
#define lr_fseek _fseeki64
#define lr_ftell _ftelli64
#else
#define lr_fseek fseeko
#define lr_ftell ftello
#endif

static int64_t lr_file_size(FILE *f) {
        lr_fseek(f, 0, SEEK_END);
        return lr_ftell(f);
}

static bool lr_is_hdd_image(const char *path) {
        FILE *f;
        int64_t size;
        if (lr_has_ext(path, "vhd") || lr_has_ext(path, "hdd"))
                return true;
        if (!lr_has_ext(path, "img") && !lr_has_ext(path, "ima"))
                return false;
        f = fopen(path, "rb");
        if (!f)
                return false;
        size = lr_file_size(f);
        fclose(f);
        return size > 2949120; /* 2.88 MB, the biggest floppy */
}

static void lr_hdd_geometry(const char *path) {
        uint8_t b[512];
        int64_t size;
        FILE *f = fopen(path, "rb");
        lr_hdd_spt = 63;
        lr_hdd_hpc = 16;
        lr_hdd_cyl = 0;
        if (!f)
                return;
        size = lr_file_size(f);
        if (size >= 512) {
                lr_fseek(f, size - 512, SEEK_SET);
                if (fread(b, 1, 512, f) == 512 && !memcmp(b, "conectix", 8)) {
                        lr_hdd_cyl = (b[0x38] << 8) | b[0x39];
                        lr_hdd_hpc = b[0x3a];
                        lr_hdd_spt = b[0x3b];
                        fclose(f);
                        return;
                }
        }
        lr_fseek(f, 0, SEEK_SET);
        if (fread(b, 1, 512, f) == 512 && b[510] == 0x55 && b[511] == 0xaa) {
                int i;
                for (i = 0; i < 4; i++) {
                        const uint8_t *e = b + 446 + 16 * i;
                        int heads = e[5] + 1, spt = e[6] & 63;
                        if (e[4] && spt && heads > 1 && heads <= 255) {
                                lr_hdd_hpc = heads;
                                lr_hdd_spt = spt;
                                break;
                        }
                }
        }
        fclose(f);
        lr_hdd_cyl = (int)(size / (512 * (int64_t)lr_hdd_hpc * lr_hdd_spt));
        if (lr_hdd_cyl > 16383)
                lr_hdd_cyl = 16383;
}

/* The machine configuration the core writes from its options */
static void lr_write_options_config(const char *fn, const char *floppy, const char *cd) {
        const char *v;
        FILE *f = fopen(fn, "w");
        if (!f)
                return;
        if ((v = lr_get_option("pcem_model"))) {
                int m = model_get_model_from_internal_name((char *)v);
                fprintf(f, "model = %s\n", v);
                if (m >= 0 && models[m]) {
                        int manu, cpu_i;
                        const char *fpu = "none";
                        lr_pick_cpu(m, lr_get_option("pcem_cpu_manu"), lr_get_option("pcem_cpu_speed"), &manu, &cpu_i);
                        fprintf(f, "cpu_manufacturer = %d\ncpu = %d\n", manu, cpu_i);
                        if ((v = lr_get_option("pcem_fpu")) && !strcmp(v, "installed")) {
                                const FPU *fpus = models[m]->cpu[manu].cpus[cpu_i].fpus;
                                int c;
                                for (c = 0; fpus && fpus[c].name; c++)
                                        if (fpus[c].type != FPU_NONE) {
                                                fpu = fpus[c].internal_name;
                                                break;
                                        }
                        }
                        fprintf(f, "fpu = %s\n", fpu);
                        /* a hard disk image as the content: on the controller
                         * the model takes, IDE on an AT, XTIDE on an XT */
                        if (lr_hdd[0]) {
                                fprintf(f, "hdd_controller = %s\n", (models[m]->flags & MODEL_AT) ? "ide" : "xtide");
                                fprintf(f, "hdc_fn = %s\nhdc_sectors = %d\nhdc_heads = %d\nhdc_cylinders = %d\n", lr_hdd,
                                        lr_hdd_spt, lr_hdd_hpc, lr_hdd_cyl);
                        }
                }
        }
        fprintf(f, "gus = %d\n", (v = lr_get_option("pcem_gus")) && !strcmp(v, "enabled"));
        fprintf(f, "voodoo = %d\n", (v = lr_get_option("pcem_voodoo")) && !strcmp(v, "enabled"));
        fprintf(f, "gameblaster = %d\n", (v = lr_get_option("pcem_gameblaster")) && !strcmp(v, "enabled"));
        fprintf(f, "ssi2001 = %d\n", (v = lr_get_option("pcem_ssi2001")) && !strcmp(v, "enabled"));
        if ((v = lr_get_option("pcem_gfxcard")))
                fprintf(f, "gfxcard = %s\n", v);
        if ((v = lr_get_option("pcem_sndcard")))
                fprintf(f, "sndcard = %s\n", v);
#ifdef USE_NETWORKING
        if ((v = lr_get_option("pcem_netcard")))
                fprintf(f, "netcard = %s\n", strcmp(v, "none") ? v : "");
#endif
        v = lr_get_option("pcem_mem");
        fprintf(f, "mem_size = %d\n", (v ? atoi(v) : 16) * 1024);
#ifdef PCEM_NO_JIT
        fprintf(f, "cpu_use_dynarec = 0\n");
#else
        v = lr_get_option("pcem_dynarec");
        fprintf(f, "cpu_use_dynarec = %d\n", (!v || !strcmp(v, "enabled")) ? 1 : 0);
#endif
        if (floppy)
                fprintf(f, "disc_a = %s\n", floppy);
        /* the CD-ROM drive is on the secondary IDE channel, PCem's default */
        if (cd) {
                fprintf(f, "cdrom_drive = %d\n", CDROM_IMAGE);
                fprintf(f, "cdrom_path = %s\n", cd);
        }
#ifdef HAVE_HOST_CDROM
        else if ((v = lr_get_option("pcem_host_cdrom")) && strcmp(v, "none"))
                lr_write_host_cdrom(f, v);
#endif
        /* last: it begins the [Joysticks] section */
        lr_write_joysticks(f, lr_get_option("pcem_joystick"));
        fclose(f);
}

/* ------------------------------------------------------------------- MIDI */

/* The MPU-401's and the Sound Blaster's MIDI out, to the frontend's MIDI
 * device (Settings > Audio > MIDI), as the standalone sends it to the host's;
 * and MIDI in from the frontend's input device to the MPU-401 in UART mode,
 * which the standalone does not have */
static struct retro_midi_interface lr_midi;
static int lr_midi_ok;
static int lr_started;

void midi_init() {
        lr_midi_ok = environ_cb && environ_cb(RETRO_ENVIRONMENT_GET_MIDI_INTERFACE, &lr_midi) && lr_midi.write;
}
void midi_close() {
        if (lr_midi_ok && lr_midi.flush)
                lr_midi.flush();
}
void midi_write(uint8_t val) {
        if (lr_midi_ok && lr_midi.output_enabled && lr_midi.output_enabled())
                lr_midi.write(val, 0);
}
int midi_get_num_devs() { return 1; }
void midi_get_dev_name(int num, char *s) { strcpy(s, "RetroArch MIDI"); }

/* ------------------------------------------------------------ disc images */

/* One list for both drives: a floppy image goes into drive A:, a CD image
 * (.iso, .cue) into the CD-ROM drive. The frontend's eject and insert act on
 * the drive of the selected image, as the standalone's Eject and Load do. */
#define LR_MAX_IMAGES 64
#define LR_DRIVE_FLOPPY 0
#define LR_DRIVE_CD 1
static char lr_images[LR_MAX_IMAGES][700];
static unsigned lr_num_images, lr_image_index;
static bool lr_tray_open;
static int lr_inserted[2] = {-1, -1}; /* the image in each drive */

static bool lr_has_ext(const char *path, const char *ext) {
        const char *dot = strrchr(path, '.');
        return dot && !strcasecmp(dot + 1, ext);
}

static int lr_image_drive(const char *path) {
        return (lr_has_ext(path, "iso") || lr_has_ext(path, "cue")) ? LR_DRIVE_CD : LR_DRIVE_FLOPPY;
}

static void lr_add_image(const char *path) {
        if (lr_num_images < LR_MAX_IMAGES && path && path[0])
                snprintf(lr_images[lr_num_images++], sizeof(lr_images[0]), "%s", path);
}

/* An .m3u lists the images, one per line, relative to the .m3u */
static void lr_add_m3u(const char *m3u) {
        char line[700], dir[700], *p;
        FILE *f = fopen(m3u, "r");
        if (!f)
                return;
        snprintf(dir, sizeof(dir), "%s", m3u);
        p = strrchr(dir, '/');
#ifdef _WIN32
        if (!p || strrchr(dir, '\\') > p)
                p = strrchr(dir, '\\');
#endif
        if (p)
                p[1] = 0;
        else
                dir[0] = 0;
        while (fgets(line, sizeof(line), f)) {
                char full[1400];
                line[strcspn(line, "\r\n")] = 0;
                if (!line[0] || line[0] == '#')
                        continue;
                if (line[0] == '/' || line[0] == '\\' || (line[0] && line[1] == ':'))
                        lr_add_image(line);
                else {
                        snprintf(full, sizeof(full), "%s%s", dir, line);
                        lr_add_image(full);
                }
        }
        fclose(f);
}

/* The first image of each kind, which the machine starts with */
static const char *lr_first_image(int drive) {
        unsigned i;
        for (i = 0; i < lr_num_images; i++)
                if (lr_image_drive(lr_images[i]) == drive)
                        return lr_images[i];
        return NULL;
}

static void lr_eject_drive(int drive) {
        if (drive == LR_DRIVE_FLOPPY) {
                disc_close(0);
        } else if (atapi) {
                /* as the standalone's CD-ROM > Empty: no drive behind the
                 * ATAPI interface but the null one, which has no disc */
                atapi->exit();
                if (cdrom_drive == CDROM_IMAGE)
                        image_close();
                cdrom_drive = -1;
                cdrom_null_open(cdrom_drive);
        }
        lr_inserted[drive] = -1;
}

static void lr_insert_image(unsigned index) {
        int drive = lr_image_drive(lr_images[index]);
        if (lr_inserted[drive] >= 0)
                lr_eject_drive(drive);
        if (drive == LR_DRIVE_FLOPPY) {
                /* PCem keeps a floppy's path in 256 characters */
                if (strlen(lr_images[index]) >= sizeof(discfns[0])) {
                        lr_message("PCem: the floppy image's path is too long", 300);
                        return;
                }
                disc_load(0, lr_images[index]);
                if (!discfns[0][0]) {
                        lr_message("PCem: the floppy image could not be loaded", 300);
                        return;
                }
        } else {
                if (atapi)
                        atapi->exit();
                if (cdrom_drive > 0 && cdrom_drive != CDROM_IMAGE)
                        ioctl_close(); /* the host drive it had */
                if (image_open(lr_images[index])) {
                        lr_message("PCem: the CD image could not be opened", 300);
                        cdrom_drive = -1;
                        cdrom_null_open(cdrom_drive);
                        return;
                }
                cdrom_drive = CDROM_IMAGE;
        }
        lr_inserted[drive] = index;
}

static bool lr_set_eject_state(bool ejected) {
        int drive;
        if (!lr_started || lr_tray_open == ejected)
                return true;
        lr_tray_open = ejected;
        if (lr_image_index >= lr_num_images || !lr_images[lr_image_index][0])
                return true;
        drive = lr_image_drive(lr_images[lr_image_index]);
        if (ejected) {
                if (lr_inserted[drive] >= 0)
                        lr_eject_drive(drive);
        } else {
                lr_insert_image(lr_image_index);
        }
        saveconfig(NULL);
        return true;
}

static bool lr_get_eject_state(void) { return lr_tray_open; }
static unsigned lr_get_image_index(void) { return lr_image_index; }
static unsigned lr_get_num_images(void) { return lr_num_images; }

static bool lr_set_image_index(unsigned index) {
        if (index > lr_num_images)
                return false;
        lr_image_index = index;
        return true;
}

static bool lr_replace_image_index(unsigned index, const struct retro_game_info *info) {
        int d;
        if (index >= lr_num_images)
                return false;
        for (d = 0; d < 2; d++) {
                if (lr_inserted[d] == (int)index)
                        lr_eject_drive(d);
                else if (!info && lr_inserted[d] > (int)index)
                        lr_inserted[d]--;
        }
        if (info && info->path) {
                snprintf(lr_images[index], sizeof(lr_images[0]), "%s", info->path);
                return true;
        }
        memmove(lr_images[index], lr_images[index + 1], (lr_num_images - index - 1) * sizeof(lr_images[0]));
        lr_num_images--;
        if (lr_image_index > index)
                lr_image_index--;
        return true;
}

static bool lr_add_image_index(void) {
        if (lr_num_images >= LR_MAX_IMAGES)
                return false;
        lr_images[lr_num_images++][0] = 0;
        return true;
}

static bool lr_get_image_path(unsigned index, char *path, size_t len) {
        if (index >= lr_num_images || !lr_images[index][0])
                return false;
        snprintf(path, len, "%s", lr_images[index]);
        return true;
}

static bool lr_get_image_label(unsigned index, char *label, size_t len) {
        const char *base;
        if (index >= lr_num_images || !lr_images[index][0])
                return false;
        base = strrchr(lr_images[index], '/');
#ifdef _WIN32
        if (!base || strrchr(lr_images[index], '\\') > base)
                base = strrchr(lr_images[index], '\\');
#endif
        snprintf(label, len, "%s", base ? base + 1 : lr_images[index]);
        return true;
}

static struct retro_disk_control_callback lr_disk_control = {
        lr_set_eject_state, lr_get_eject_state, lr_get_image_index, lr_set_image_index,
        lr_get_num_images, lr_replace_image_index, lr_add_image_index};

static struct retro_disk_control_ext_callback lr_disk_control_ext = {
        lr_set_eject_state, lr_get_eject_state, lr_get_image_index, lr_set_image_index,
        lr_get_num_images, lr_replace_image_index, lr_add_image_index, NULL,
        lr_get_image_path, lr_get_image_label};

/* -------------------------------------------------------------- lifecycle */

static int lr_initialised;
static int lr_started;
static double lr_ms_acc;
static int lr_runs;

static void lr_make_dirs(void) {
        static const char *dirs[] = {"", "roms", "nvr", "configs", "screenshots", "logs", "nvr/default"};
        char s[600];
        unsigned c;
        for (c = 0; c < sizeof(dirs) / sizeof(dirs[0]); c++) {
                snprintf(s, sizeof(s), "%s%s", libretro_pcem_path, dirs[c]);
                lr_mkdir(s);
        }
}

/* A machine's first start: its CMOS came from no file of its own, so it
 * holds a default model's settings (or nothing), and the BIOS would stop at
 * a CMOS error until F1 or Setup. The core sets what it knows, as Setup
 * would: the hard disks the machine has (user type 47 with their geometry,
 * or none), the memory, and a valid clock, then the checksum. AT CMOS only
 * (bytes 0x10-0x2d, checksum at 0x2e); IBM's PS/1 and PS/2 keep theirs. */
extern int nvr_not_own;

static void lr_fill_cmos(void) {
        int d, sum, ext;
        /* not IBM's PS/1 and PS/2, whose CMOS is their own (MODEL_PS2 alone is
         * a PS/2 keyboard and mouse controller, as on Socket 7 boards) */
        if (!nvr_not_own || !models[model] || !(models[model]->flags & MODEL_AT) || (models[model]->flags & MODEL_MCA) ||
            !strncmp(models[model]->internal_name, "ibmps", 5))
                return;
        nvrram[0x12] = 0;
        for (d = 0; d < 2; d++) {
                uint8_t *p = &nvrram[d ? 0x24 : 0x1b];
                int on = strcmp(hdd_controller_name, "none") && ide_fn[d][0] && hdc[d].tracks && hdc[d].hpc && hdc[d].spt;
                nvrram[0x19 + d] = on ? 47 : 0;
                if (on) {
                        nvrram[0x12] |= d ? 0x0f : 0xf0;
                        p[0] = hdc[d].tracks & 0xff;
                        p[1] = hdc[d].tracks >> 8;
                        p[2] = hdc[d].hpc;
                        p[3] = p[4] = 0xff; /* no write precompensation */
                        p[5] = hdc[d].hpc > 8 ? 8 : 0;
                        p[6] = hdc[d].tracks & 0xff; /* landing zone */
                        p[7] = hdc[d].tracks >> 8;
                        p[8] = hdc[d].spt;
                }
        }
        /* base memory 640 KB, the rest extended (in KB, at most 63 MB) */
        ext = mem_size - 1024;
        if (ext < 0)
                ext = 0;
        if (ext > 0xfc00)
                ext = 0xfc00;
        nvrram[0x15] = 640 & 0xff;
        nvrram[0x16] = 640 >> 8;
        nvrram[0x17] = nvrram[0x30] = ext & 0xff;
        nvrram[0x18] = nvrram[0x31] = ext >> 8;
        /* the clock in 24-hour BCD, as PCem sets an empty CMOS: the defaults
         * of some models have it in 12-hour mode, whose PM hours (0x92) the
         * BIOS takes for a clock that was never set */
        nvrram[RTC_REGB] = (nvrram[RTC_REGB] & ~RTC_DM) | RTC_2412;
        if (enable_sync)
                time_internal_sync(nvrram);
        nvrram[RTC_REGD] = 0x80; /* the clock is valid */
        nvrram[0x0e] = 0;        /* and so were the last POST's checks */
        for (sum = 0, d = 0x10; d <= 0x2d; d++)
                sum += nvrram[d];
        nvrram[0x2e] = sum >> 8;
        nvrram[0x2f] = sum & 0xff;
}

/* The default CMOS settings of the machines (and the EEPROMs PCem keeps with
 * them), from the repository's nvr/ folder, which standalone PCem ships next
 * to its executable: without them an AT machine's first start stops at its
 * BIOS's CMOS error until F1 or Setup. A machine's own NVR, once it has one,
 * comes first; a default file already there, from the user, is kept. */
static void lr_install_nvr_defaults(void) {
        char s[700];
        unsigned c;
        for (c = 0; c < sizeof(lr_nvr_defaults) / sizeof(lr_nvr_defaults[0]); c++) {
                FILE *f;
                snprintf(s, sizeof(s), "%snvr/default/%s", libretro_pcem_path, lr_nvr_defaults[c].name);
                f = fopen(s, "rb");
                if (f) {
                        fclose(f);
                        continue;
                }
                f = fopen(s, "wb");
                if (!f)
                        continue;
                fwrite(lr_nvr_defaults[c].data, 1, lr_nvr_defaults[c].size, f);
                fclose(f);
        }
}

/* The standalone's pc_main and start_emulation, without the windows */
static void lr_emulator_init(void) {
        if (lr_initialised)
                return;
        _savenvr = savenvr;
        _dumppic = dumppic;
        _dumpregs = dumpregs;
        _sound_speed_changed = sound_speed_changed;

        paths_init();
        init_plugin_engine();
        model_init_builtin();
        video_init_builtin();
        lpt_init_builtin();
        sound_init_builtin();
        hdd_controller_init_builtin();
        mouse_init_builtin();
        joystick_init_builtin();
#ifdef USE_NETWORKING
        network_card_init_builtin();
#endif
        lr_initialised = 1;
}

static void lr_check_roms(void) {
        int c, d = romset;
        readflash = 0;
        for (c = 0; c < ROM_MAX; c++) {
                romset = c;
                romspresent[c] = loadbios();
        }
        romset = d;
        for (c = 0; c < GFX_MAX; c++)
                gfx_present[c] = video_card_available(video_old_to_new(c));
}

void retro_set_environment(retro_environment_t cb) {
        struct retro_log_callback logging;
        bool no_content = true;
        const char *sys = NULL;

        environ_cb = cb;
        pcem_vfs_init(cb);
        if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging))
                log_cb = logging.log;
        cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &no_content);
        {
                unsigned dci_version = 0;
                if (cb(RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION, &dci_version) && dci_version >= 1)
                        cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, &lr_disk_control_ext);
                else
                        cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, &lr_disk_control);
        }

        if (cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &sys) && sys && !libretro_pcem_path[0]) {
#ifdef _WIN32
                snprintf(libretro_pcem_path, sizeof(libretro_pcem_path), "%s\\pcem\\", sys);
#else
                snprintf(libretro_pcem_path, sizeof(libretro_pcem_path), "%s/pcem/", sys);
#endif
                lr_make_dirs();
                lr_install_nvr_defaults();
                lr_emulator_init();
                lr_check_roms();
                lr_fill_options();
        }
        if (lr_initialised)
                lr_publish_options();
}

void retro_set_video_refresh(retro_video_refresh_t cb) { video_cb = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) {}
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch_cb = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll_cb = cb; }
void retro_set_input_state(retro_input_state_t cb) { input_state_cb = cb; }
void retro_set_controller_port_device(unsigned port, unsigned device) {}

unsigned retro_api_version(void) { return RETRO_API_VERSION; }

void retro_get_system_info(struct retro_system_info *info) {
        memset(info, 0, sizeof(*info));
        info->library_name = "PCem";
#ifdef LR_CORE_VERSION
        info->library_version = LR_CORE_VERSION;
#else
        info->library_version = "v18";
#endif
        info->valid_extensions = "cfg|img|ima|vfd|flp|360|720|1200|1440|2880|fdi|iso|cue|m3u|vhd|hdd";
        info->need_fullpath = true;
        info->block_extract = true;
}

void retro_get_system_av_info(struct retro_system_av_info *info) {
        memset(info, 0, sizeof(*info));
        info->geometry.base_width = 640;
        info->geometry.base_height = 480;
        info->geometry.max_width = LR_MAX_W;
        info->geometry.max_height = LR_MAX_H;
        info->geometry.aspect_ratio = 4.0f / 3.0f;
        info->timing.fps = 60.0;
        info->timing.sample_rate = LR_SAMPLE_RATE;
}

void retro_init(void) {
        enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
        if (environ_cb)
                environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);
        lr_frame_mutex = thread_create_mutex();
        lr_sound_mutex = thread_create_mutex();
}

void retro_deinit(void) {}

static char *lr_argv[8];
static char lr_cfg_path[700];
static int lr_from_options;

bool retro_load_game(const struct retro_game_info *game) {
        int argc = 1;
        static char arg0[] = "pcem";
        static char arg_config[] = "--config";

        if (!lr_initialised) {
                lr_message("PCem: no system directory from the frontend", 600);
                return false;
        }
        lr_argv[0] = arg0;
        lr_set_input_descriptors();
        lr_from_options = !(game && game->path && lr_has_ext(game->path, "cfg"));
        lr_num_images = 0;
        lr_image_index = 0;
        lr_tray_open = false;
        lr_inserted[0] = lr_inserted[1] = -1;
        if (!lr_from_options) {
                snprintf(lr_cfg_path, sizeof(lr_cfg_path), "%s", game->path);
        } else {
                lr_hdd[0] = 0;
                if (game && game->path && lr_has_ext(game->path, "m3u"))
                        lr_add_m3u(game->path);
                else if (game && game->path && lr_is_hdd_image(game->path)) {
                        snprintf(lr_hdd, sizeof(lr_hdd), "%s", game->path);
                        lr_hdd_geometry(lr_hdd);
                } else if (game && game->path)
                        lr_add_image(game->path);
                snprintf(lr_cfg_path, sizeof(lr_cfg_path), "%sconfigs/libretro.cfg", libretro_pcem_path);
                lr_write_options_config(lr_cfg_path, lr_first_image(LR_DRIVE_FLOPPY), lr_first_image(LR_DRIVE_CD));
        }
        lr_argv[argc++] = arg_config;
        lr_argv[argc++] = lr_cfg_path;

        initpc(argc, lr_argv);
        mpu401_uart_forget_all();
        resetpchard();
        sound_init();
        joystick_init();

        /* start_emulation: the configured ROM set, else one that is present */
        loadconfig(NULL);
        if (!loadbios()) {
                int c;
                for (c = 0; c < ROM_MAX; c++) {
                        if (romspresent[c]) {
                                romset = c;
                                model = model_getmodel(romset);
                                break;
                        }
                }
                if (c == ROM_MAX) {
                        lr_message("PCem: no ROMs. Put the PCem ROM set into system/pcem/roms.", 900);
                        return false;
                }
        }
        if (!video_card_available(video_old_to_new(gfxcard))) {
                int c;
                for (c = GFX_MAX - 1; c >= 0; c--) {
                        if (gfx_present[c]) {
                                gfxcard = c;
                                break;
                        }
                }
        }
        loadbios();
        mpu401_uart_forget_all();
        resetpchard();
        lr_fill_cmos();
        midi_init();

        /* The discs the machine started with: those of the content, or of
         * the .cfg, which the list then begins with; its CD image also when
         * the .cfg has the drive empty, as a disc ejected last time leaves it */
        if (!lr_from_options) {
                if (discfns[0][0])
                        lr_add_image(discfns[0]);
                if (image_path[0])
                        lr_add_image(image_path);
        }
        {
                unsigned i;
                for (i = 0; i < lr_num_images; i++) {
                        int d = lr_image_drive(lr_images[i]);
                        if (lr_inserted[d] < 0 && ((d == LR_DRIVE_FLOPPY && discfns[0][0] && !strcmp(discfns[0], lr_images[i])) ||
                                                   (d == LR_DRIVE_CD && cdrom_drive == CDROM_IMAGE && !strcmp(image_path, lr_images[i]))))
                                lr_inserted[d] = i;
                }
        }

        video_blit_memtoscreen_func = lr_blit_memtoscreen;
        timer_freq = 1000000;
        running = 1;
        lr_started = 1;
        lr_ms_acc = 0;
        lr_runs = 0;
        lr_log(RETRO_LOG_INFO, "%s, %s\n", model_getname(), lr_cfg_path);
        return true;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info *info, size_t num) { return false; }

void retro_unload_game(void) {
        if (!lr_started)
                return;
        running = 0;
        savenvr();
        saveconfig(NULL);
        mpu401_uart_forget_all();
        device_close_all();
        mem_mapping_clear();
        midi_close();
        /* closepc() without its debug dumps (ram.dmp and others into the
         * working directory), and without an ATAPI drive on machines that
         * have none: atapi is NULL on an XT */
        codegen_close();
        if (atapi && atapi->exit)
                atapi->exit();
        disc_close(0);
        disc_close(1);
        closevideo();
        lpt1_device_close();
        mouse_emu_close();
        mpu401_uart_forget_all();
        device_close_all();
        zip_eject();
        lr_inserted[0] = lr_inserted[1] = -1;
        lr_started = 0;
}

/* Restart: a machine made from the core options is made again from them, as
 * standalone PCem rebuilds the machine when its settings change */
void retro_reset(void) {
        if (!lr_started)
                return;
        if (lr_from_options) {
                savenvr();
                /* with the discs that are in the drives now */
                lr_write_options_config(lr_cfg_path, lr_inserted[0] >= 0 ? lr_images[lr_inserted[0]] : NULL,
                                        lr_inserted[1] >= 0 ? lr_images[lr_inserted[1]] : NULL);
                mpu401_uart_forget_all();
                device_close_all();
                mem_mapping_clear();
                loadconfig(lr_cfg_path);
                if (!loadbios()) {
                        lr_message("PCem: that model's ROMs are not in system/pcem/roms", 600);
                        return;
                }
                if (!video_card_available(video_old_to_new(gfxcard)))
                        lr_message("PCem: that graphics card's ROMs are not in system/pcem/roms", 600);
        }
        mpu401_uart_forget_all();
        resetpchard();
        lr_fill_cmos();
}

void retro_run(void) {
        bool updated = false;

        input_poll_cb();
        /* MIDI in from the frontend's input device to the MPU-401s */
        if (lr_midi_ok && lr_midi.read && lr_midi.input_enabled && lr_midi.input_enabled()) {
                uint8_t b;
                int n = 0;
                while (n++ < 1024 && lr_midi.read(&b))
                        mpu401_uart_receive(b);
        }
        lr_poll_keyboard();
        lr_poll_mouse();

        /* a frame is 1000/60 ms; runpc() emulates 10 ms */
        lr_ms_acc += 1000.0 / 60.0;
        while (lr_ms_acc >= 10.0) {
                runpc();
                lr_time_us += 10000;
                lr_ms_acc -= 10.0;
                if (++lr_runs >= 100) {
                        lr_runs = 0;
                        onesec();
                        if (nvr_dosave) {
                                nvr_dosave = 0;
                                savenvr();
                        }
                }
        }

        video_wait_for_blit();
        thread_lock_mutex(lr_frame_mutex);
        if (lr_frame_new)
                video_cb(lr_frame, lr_frame_w, lr_frame_h, lr_frame_w * 4);
        else
                video_cb(NULL, lr_frame_w, lr_frame_h, lr_frame_w * 4);
        lr_frame_new = 0;
        thread_unlock_mutex(lr_frame_mutex);

        lr_flush_audio();
        if (lr_midi_ok && lr_midi.flush)
                lr_midi.flush();

        if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated) {
                /* System options take effect at Restart (a new config) */
        }
}

/* Save states (savestate.c): only for the machines whose every device the
 * state holds; for the others the size is 0 and RetroArch offers none. The
 * blitter thread is idle while a state is made or loaded. */
size_t lr_state_size(void);
int lr_state_save(void *data, size_t size);
int lr_state_load(const void *data, size_t size);

size_t retro_serialize_size(void) { return lr_started ? lr_state_size() : 0; }
bool retro_serialize(void *data, size_t size) {
        if (!lr_started)
                return false;
        video_wait_for_blit();
        return lr_state_save(data, size) != 0;
}
bool retro_unserialize(const void *data, size_t size) {
        if (!lr_started)
                return false;
        video_wait_for_blit();
        return lr_state_load(data, size) != 0;
}
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned index, bool enabled, const char *code) {}
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void *retro_get_memory_data(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? ram : NULL; }
size_t retro_get_memory_size(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? (size_t)mem_size * 1024 : 0; }
