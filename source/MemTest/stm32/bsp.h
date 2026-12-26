#ifndef STM32_BSP_H
#define STM32_BSP_H
#include <stdint.h>
#include <stddef.h>

void bsp_init(void);                 /* 168 MHz PLL(HSI) + CCM + UART1 + TIM2 + DWT */
void bsp_uart_putc(char c);
void bsp_uart_write(const char* s);
uint32_t bsp_us_now(void);           /* TIM2，1 MHz，32 位 */
uint32_t bsp_cycles(void);           /* DWT CYCCNT */
uint32_t bsp_cycles_per_us(void);
uint32_t bsp_sysclk_mhz(void);

/* 结果日志放在 CCM：magic + len + payload */
#define LOG_BASE_ADDR 0x10000000u
#define LOG_CAPACITY  (60u * 1024u)
void log_append(const char* s);
void log_seal(void);

#endif
