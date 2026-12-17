#ifndef _SOUND_DBOPL_H_
#define _SOUND_DBOPL_H_
#ifdef __cplusplus
extern "C" {
#endif
void opl_init(void (*timer_callback)(void *param, int timer, int64_t period), void *timer_param, int nr, int is_opl3,
              int opl_emu);
void opl_write(int nr, uint16_t addr, uint8_t val);
uint8_t opl_read(int nr, uint16_t addr);
void opl_timer_over(int nr, int timer);
void opl2_update(int nr, int16_t *buffer, int samples);
void opl3_update(int nr, int16_t *buffer, int samples);
#ifdef __LIBRETRO__
typedef struct opl_state_t {
        uint8_t regs[512];
        int32_t addr;
        int32_t timer[2];
        uint8_t timer_ctrl, status_mask, status;
} opl_state_t;
void opl_state_save(int nr, opl_state_t *st);
void opl_state_load(int nr, const opl_state_t *st);
#endif
#ifdef __cplusplus
}
#endif

#endif /* _SOUND_DBOPL_H_ */
