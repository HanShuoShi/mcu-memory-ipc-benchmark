/* 最小启动文件：向量表 + 复位处理 + 默认中断 */
#include <stdint.h>

extern uint32_t _estack;
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;
extern int main(void);

void Reset_Handler(void);
void Default_Handler(void);

void SysTick_Handler(void) __attribute__((weak, alias("Default_Handler")));
void usart1_isr(void) __attribute__((weak, alias("Default_Handler")));

__attribute__((section(".isr_vector"), used))
void (* const g_vectors[])(void) = {
    (void (*)(void))(&_estack),
    Reset_Handler,
    Default_Handler,   /* NMI */
    Default_Handler,   /* HardFault */
    Default_Handler,   /* MemManage */
    Default_Handler,   /* BusFault */
    Default_Handler,   /* UsageFault */
    0, 0, 0, 0,
    Default_Handler,   /* SVCall */
    Default_Handler,   /* DebugMon */
    0,
    Default_Handler,   /* PendSV */
    SysTick_Handler,   /* SysTick */
};

void Reset_Handler(void)
{
    /* 必须在使用任何浮点指令前打开 FPU（CP10/CP11），
       否则 hard-float ABI 生成的 VFP 指令会触发 NOCP 硬错误。 */
    *(volatile uint32_t*)0xE000ED88 |= (0xFu << 20);   /* CPACR */
    __asm volatile ("dsb");
    __asm volatile ("isb");

    uint32_t* src = &_sidata;
    uint32_t* dst = &_sdata;
    while (dst < &_edata) *dst++ = *src++;
    dst = &_sbss;
    while (dst < &_ebss) *dst++ = 0;
    (void)main();
    for (;;) { }
}

void Default_Handler(void)
{
    for (;;) { }
}
