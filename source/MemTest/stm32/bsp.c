/* STM32F407 最小板级支持：只用寄存器，不依赖 HAL */
#include "bsp.h"
#include <string.h>

#define REG32(a)        (*(volatile uint32_t*)(a))
#define RCC_BASE        0x40023800u
#define RCC_CR          REG32(RCC_BASE + 0x00)
#define RCC_PLLCFGR     REG32(RCC_BASE + 0x04)
#define RCC_CFGR        REG32(RCC_BASE + 0x08)
#define RCC_AHB1ENR     REG32(RCC_BASE + 0x30)
#define RCC_APB1ENR     REG32(RCC_BASE + 0x40)
#define RCC_APB2ENR     REG32(RCC_BASE + 0x44)

#define FLASH_ACR       REG32(0x40023C00u)
#define PWR_CR          REG32(0x40007000u)

#define GPIOA_MODER     REG32(0x40020000u)
#define GPIOA_OSPEEDR   REG32(0x40020008u)
#define GPIOA_AFRL      REG32(0x40020020u)
#define GPIOA_AFRH      REG32(0x40020024u)

#define USART1_SR       REG32(0x40011000u)
#define USART1_DR       REG32(0x40011004u)
#define USART1_BRR      REG32(0x40011008u)
#define USART1_CR1      REG32(0x4001100Cu)

#define TIM2_CR1        REG32(0x40000000u)
#define TIM2_EGR        REG32(0x40000014u)
#define TIM2_CNT        REG32(0x40000024u)
#define TIM2_PSC        REG32(0x40000028u)
#define TIM2_ARR        REG32(0x4000002Cu)

#define DEMCR           REG32(0xE000EDFCu)
#define DWT_CTRL        REG32(0xE0001000u)
#define DWT_CYCCNT      REG32(0xE0001004u)

static uint32_t s_cyc_per_us = 16;
static uint32_t s_sysclk_mhz = 16;

uint32_t bsp_sysclk_mhz(void) { return s_sysclk_mhz; }

#define LOG_MAGIC 0x4D454D42u   /* "MEMB" */

static void log_init(void)
{
    REG32(LOG_BASE_ADDR) = 0;
    REG32(LOG_BASE_ADDR + 4) = 0;
}

void log_append(const char* s)
{
    uint32_t len = REG32(LOG_BASE_ADDR + 4);
    char* dst = (char*)(LOG_BASE_ADDR + 8);
    while (*s && len + 1 < LOG_CAPACITY) {
        dst[len++] = *s++;
    }
    REG32(LOG_BASE_ADDR + 4) = len;
}

void log_seal(void)
{
    REG32(LOG_BASE_ADDR) = LOG_MAGIC;
}

static int wait_flag(volatile uint32_t* reg, uint32_t mask, uint32_t want, uint32_t limit)
{
    while (limit--) {
        if ((*reg & mask) == want) return 1;
    }
    return 0;
}

/* 尝试切到 168 MHz；任一步超时就退回 HSI 16 MHz，保证固件还能跑出结果 */
static void clock_init(void)
{
    RCC_CR |= (1u << 0);                        /* HSION */
    wait_flag(&RCC_CR, 1u << 1, 1u << 1, 200000);

    /* PWR 时钟必须先开，否则 VOS 写不进去 */
    RCC_APB1ENR |= (1u << 28);
    (void)RCC_APB1ENR;

    RCC_CR &= ~(1u << 24);                      /* PLLON off */
    wait_flag(&RCC_CR, 1u << 25, 0, 200000);

    /* HSI 16 MHz / PLLM 16 = 1 MHz；*336 = 336 MHz；/PLLP 2 = 168 MHz；/PLLQ 7 = 48 MHz
       PLLSRC(bit22)=0 表示 PLL 源为 HSI（置 1 会去等永远不会就绪的 HSE） */
    RCC_PLLCFGR = (16u << 0) | (336u << 6) | (0u << 16) | (0u << 22) | (7u << 24);
    FLASH_ACR = (5u << 0) | (1u << 8) | (1u << 9) | (1u << 10);  /* 5WS + 预取/指令/数据 cache */
    PWR_CR |= (3u << 14);                       /* VOS scale 1 */
    (void)PWR_CR;

    RCC_CR |= (1u << 24);
    if (!wait_flag(&RCC_CR, 1u << 25, 1u << 25, 500000)) {
        s_sysclk_mhz = 16; s_cyc_per_us = 16;
        return;                                  /* PLL 没锁上，留在 HSI */
    }

    RCC_CFGR = (0u << 4)     /* AHB /1 */
             | (5u << 10)    /* APB1 /4 = 42 MHz */
             | (4u << 13)    /* APB2 /2 = 84 MHz */
             | (2u << 0);    /* SW = PLL */
    if (!wait_flag(&RCC_CFGR, 3u << 2, 2u << 2, 500000)) {
        RCC_CFGR = (0u << 0);                    /* 切回 HSI */
        FLASH_ACR = 0;
        s_sysclk_mhz = 16; s_cyc_per_us = 16;
        return;
    }
    s_sysclk_mhz = 168;
    s_cyc_per_us = 168;
}

void bsp_init(void)
{
    clock_init();

    RCC_AHB1ENR |= (1u << 0) | (1u << 20);      /* GPIOA + CCM data RAM */
    RCC_APB2ENR |= (1u << 4);                   /* USART1 */
    RCC_APB1ENR |= (1u << 0);                   /* TIM2 */

    log_init();

    /* PA9/PA10 -> AF7 (USART1 TX/RX), 复用推挽 */
    GPIOA_MODER &= ~((3u << 18) | (3u << 20));
    GPIOA_MODER |=  ((2u << 18) | (2u << 20));
    GPIOA_OSPEEDR |= ((2u << 18) | (2u << 20));
    GPIOA_AFRH &= ~((0xFu << 4) | (0xFu << 8));
    GPIOA_AFRH |=  ((7u << 4) | (7u << 8));

    /* PCLK2 = 84 MHz 时 115200 对应 0x2D9；16 MHz 时 16e6/115200 = 138.9 -> 0x8B */
    USART1_BRR = (s_sysclk_mhz == 168u) ? 0x2D9u : 0x8Bu;
    USART1_CR1 = (1u << 3) | (1u << 2) | (1u << 13);   /* TE | RE | UE */

    /* TIM2 计数到 1 MHz：168 MHz 时 APB1 定时器时钟 84 MHz(PRESC=83)，16 MHz 时 16 MHz(PRESC=15) */
    TIM2_PSC = (s_sysclk_mhz == 168u) ? 83u : 15u;
    TIM2_ARR = 0xFFFFFFFFu;
    TIM2_EGR = 1u;
    TIM2_CR1 = 1u;

    /* DWT 周期计数 */
    DEMCR |= (1u << 24);
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1u;
}

void bsp_uart_putc(char c)
{
    while (!(USART1_SR & (1u << 7))) { }   /* TXE */
    USART1_DR = (uint8_t)c;
}

void bsp_uart_write(const char* s)
{
    while (*s) bsp_uart_putc(*s++);
}

uint32_t bsp_us_now(void) { return TIM2_CNT; }
uint32_t bsp_cycles(void) { return DWT_CYCCNT; }
uint32_t bsp_cycles_per_us(void) { return s_cyc_per_us; }
