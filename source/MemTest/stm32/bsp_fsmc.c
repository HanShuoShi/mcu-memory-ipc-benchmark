/* STM32F407 FSMC 外扩 SRAM（Bank1 NE3，16 位，0x68000000，1 MB）
   时序可调，用于“最快可用时序”的自动标定；只用寄存器，不依赖 HAL。 */
#include "bsp_fsmc.h"
#include "bench.h"
#include <string.h>

#define REG32(a)        (*(volatile uint32_t*)(a))
#define RCC_BASE        0x40023800u
#define RCC_AHB1ENR     REG32(RCC_BASE + 0x30)
#define RCC_AHB3ENR     REG32(RCC_BASE + 0x38)

#define FSMC_BANK1      0xA0000000u
#define FSMC_BCR3      REG32(FSMC_BANK1 + 0x10)
#define FSMC_BTR3      REG32(FSMC_BANK1 + 0x14)

typedef struct { uint32_t port; uint32_t pin; } Pin;

#define PORT_D 0x40020C00u
#define PORT_E 0x40021000u
#define PORT_F 0x40021400u
#define PORT_G 0x40021800u

/* NE3 + 16 位数据 + A0..A18 + NOE/NWE/NBL */
static const Pin k_pins[] = {
    { PORT_D, 0 }, { PORT_D, 1 }, { PORT_D, 4 }, { PORT_D, 5 },
    { PORT_D, 7 }, { PORT_D, 8 }, { PORT_D, 9 }, { PORT_D, 10 },
    { PORT_D, 11 }, { PORT_D, 12 }, { PORT_D, 13 }, { PORT_D, 14 }, { PORT_D, 15 },
    { PORT_E, 0 }, { PORT_E, 1 },
    { PORT_E, 7 }, { PORT_E, 8 }, { PORT_E, 9 }, { PORT_E, 10 }, { PORT_E, 11 },
    { PORT_E, 12 }, { PORT_E, 13 }, { PORT_E, 14 }, { PORT_E, 15 },
    { PORT_F, 0 }, { PORT_F, 1 }, { PORT_F, 2 }, { PORT_F, 3 }, { PORT_F, 4 }, { PORT_F, 5 },
    { PORT_F, 12 }, { PORT_F, 13 }, { PORT_F, 14 }, { PORT_F, 15 },
    { PORT_G, 0 }, { PORT_G, 1 }, { PORT_G, 2 }, { PORT_G, 3 }, { PORT_G, 4 }, { PORT_G, 5 },
    { PORT_G, 10 },
};

static void gpio_af12(uint32_t port, uint32_t pin)
{
    volatile uint32_t* moder = (volatile uint32_t*)(port + 0x00);
    volatile uint32_t* ospeed = (volatile uint32_t*)(port + 0x08);
    volatile uint32_t* pupd = (volatile uint32_t*)(port + 0x0C);
    volatile uint32_t* afr = (volatile uint32_t*)(port + 0x20 + (pin >= 8 ? 4 : 0));
    uint32_t idx = (pin >= 8) ? (pin - 8) : pin;
    *moder &= ~(3u << (pin * 2));
    *moder |= (2u << (pin * 2));            /* 复用功能 */
    *ospeed |= (3u << (pin * 2));           /* 最高速度 */
    *pupd &= ~(3u << (pin * 2));
    *afr &= ~(0xFu << (idx * 4));
    *afr |= (12u << (idx * 4));             /* AF12 = FSMC */
}

void fsmc_sram_init(uint32_t addset, uint32_t datast)
{
    unsigned i;
    RCC_AHB3ENR |= (1u << 0);               /* FSMC 时钟 */
    RCC_AHB1ENR |= (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6);
    for (i = 0; i < sizeof(k_pins) / sizeof(k_pins[0]); i++)
        gpio_af12(k_pins[i].port, k_pins[i].pin);

    /* BCR3: MBKEN(bit0) | WREN(bit12) | MWID=16bit(bits5:4=01) | MTYP=SRAM(bits3:2=00)
       注意 MBKEN 必须置 1，否则访问该区域会直接触发总线错误 */
    FSMC_BCR3 = 0x00001011u;
    /* BTR3: DATAST[15:8] | ADDHLD[7:4] | ADDSET[3:0]，异步 Mode A */
    FSMC_BTR3 = ((datast & 0xFFu) << 8) | ((addset & 0xFu));
}

int fsmc_sram_test(uint32_t bytes)
{
    volatile uint16_t* p = (volatile uint16_t*)FSMC_SRAM_BASE;
    uint32_t n = bytes / 2, i, pat[4] = { 0x5555, 0xAAAA, 0x00FF, 0xFF00 };

    /* 1) 地址即数据：检查地址线短路/断路 */
    for (i = 0; i < n; i++) p[i] = (uint16_t)(i * 7u + (i >> 16));
    for (i = 0; i < n; i++)
        if (p[i] != (uint16_t)(i * 7u + (i >> 16))) return (int)(i * 2);

    /* 2) 交替图案：检查相邻位串扰 */
    for (unsigned k = 0; k < 4; k++) {
        for (i = 0; i < n; i++) p[i] = (uint16_t)pat[k];
        for (i = 0; i < n; i++)
            if (p[i] != (uint16_t)pat[k]) return (int)(i * 2);
    }
    /* 3) 32 位访问：16 位总线应拆成两次传输，仍须正确 */
    {
        volatile uint32_t* q = (volatile uint32_t*)FSMC_SRAM_BASE;
        uint32_t m = n / 2;
        for (i = 0; i < m; i++) q[i] = 0xDEADBEEFu ^ i;
        for (i = 0; i < m; i++)
            if (q[i] != (0xDEADBEEFu ^ i)) return (int)(i * 4);
    }
    return 0;
}

uint32_t fsmc_calibrate(uint32_t* out_addset, uint32_t* out_datast)
{
    /* 从快到慢试，取第一个通过全量测试的时序 */
    static const uint8_t cand[][2] = {
        {0, 2}, {1, 3}, {1, 5}, {2, 6}, {3, 8}, {5, 12}, {7, 15}
    };
    for (unsigned i = 0; i < sizeof(cand) / sizeof(cand[0]); i++) {
        fsmc_sram_init(cand[i][0], cand[i][1]);
        if (fsmc_sram_test(FSMC_SRAM_SIZE) == 0) {
            *out_addset = cand[i][0];
            *out_datast = cand[i][1];
            return 0;
        }
    }
    return 1;
}

void fsmc_sram_bench(void)
{
    volatile uint32_t* q = (volatile uint32_t*)FSMC_SRAM_BASE;
    uint32_t i, n = 16384;                  /* 64 KB */
    uint64_t c0, c1, ns;
    uint32_t acc = 0, x = 1;

    c0 = port_cycles();
    for (i = 0; i < n; i++) q[i] = i;
    c1 = port_cycles();
    port_printf("{\"m\":\"seq_write32\",\"n\":%u,\"cyc\":%llu}\n", (unsigned)n, (unsigned long long)(c1 - c0));

    c0 = port_cycles();
    for (i = 0; i < n; i++) acc += q[i];
    c1 = port_cycles();
    port_printf("{\"m\":\"seq_read32\",\"n\":%u,\"cyc\":%llu,\"acc\":%u}\n", (unsigned)n, (unsigned long long)(c1 - c0), acc);

    c0 = port_cycles();
    for (i = 0; i < n; i++) { x = x * 1664525u + 1013904223u; acc += q[(x >> 18) & (n - 1)]; }
    c1 = port_cycles();
    port_printf("{\"m\":\"rand_read32\",\"n\":%u,\"cyc\":%llu,\"acc\":%u}\n", (unsigned)n, (unsigned long long)(c1 - c0), acc);

    /* 16 位访问对比：同样的字节量用 16 位读写 */
    {
        volatile uint16_t* p = (volatile uint16_t*)FSMC_SRAM_BASE;
        uint32_t n16 = 32768;
        c0 = port_cycles();
        for (i = 0; i < n16; i++) p[i] = (uint16_t)i;
        c1 = port_cycles();
        port_printf("{\"m\":\"seq_write16\",\"n\":%u,\"cyc\":%llu}\n", (unsigned)n16, (unsigned long long)(c1 - c0));
    }
    (void)ns;
}
