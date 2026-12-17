#ifndef _SOUND_MPU401_UART_H_
#define _SOUND_MPU401_UART_H_

typedef struct mpu401_uart_t {
        uint8_t status;
        uint8_t rx_data;

        int uart_mode;
        uint16_t addr;
        int irq;

        int is_aztech;

        /* MIDI in: bytes waiting behind rx_data */
        uint8_t rx_queue[256];
        int rx_head, rx_tail;
} mpu401_uart_t;

void mpu401_uart_init(mpu401_uart_t *mpu, uint16_t addr, int irq, int is_aztech);
void mpu401_uart_update_addr(mpu401_uart_t *mpu, uint16_t addr);
void mpu401_uart_update_irq(mpu401_uart_t *mpu, int irq);

/* MIDI in from the host, to every MPU-401 in UART mode */
void mpu401_uart_receive(uint8_t val);
/* before the devices are closed: their MPU-401s go with them */
void mpu401_uart_forget_all(void);

#endif /* _SOUND_MPU401_UART_H_ */
