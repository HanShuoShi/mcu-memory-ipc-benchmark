/* STM32F407 移植层：TIM2 给微秒，DWT 给周期，CCM 里的静态数组做 arena */
#include "bench.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "bsp.h"

static char s_line[512];

uint64_t port_now_ns(void)
{
    /* 32 位微秒计数器，最多 71 分钟回绕；单个用例远小于此 */
    return (uint64_t)bsp_us_now() * 1000ull;
}

uint64_t port_cycles(void)
{
    return (uint64_t)bsp_cycles();
}

double port_cycles_per_ns(void)
{
    return (double)bsp_cycles_per_us() / 1000.0;
}

int port_selftest(void) { return 1; }

const char* port_platform_name(void) { return "STM32F407VET6"; }

const char* port_compiler(void)
{
    return "arm-none-eabi-gcc " __VERSION__;
}

void port_puts(const char* s)
{
    size_t n = strlen(s);
    if (n > sizeof(s_line) - 2) n = sizeof(s_line) - 2;
    memcpy(s_line, s, n);
    s_line[n] = '\n';
    s_line[n + 1] = 0;
    bsp_uart_write(s_line);
    log_append(s_line);
}

void port_printf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_line, sizeof(s_line), fmt, ap);
    va_end(ap);
    bsp_uart_write(s_line);
    log_append(s_line);
}

void port_flush(void) { }

/* arena：静态数组，按 64 字节对齐；片内 SRAM 只有 128 KB，测试用 64 KB */
static unsigned char s_arena[64 * 1024 + 128] __attribute__((aligned(64)));

/* 除测试 arena 外，用例内部还会申请工作区的临时缓冲（槽位表、指针数组等）。
   这里给它们单独一块 bump 区，并在每个用例开始前复位，避免与 arena 互相踩。 */
static unsigned char s_scratch[18 * 1024] __attribute__((aligned(8)));
/* 外扩 SRAM（FSMC）作为 arena：由 main 绑定 */
static unsigned char* s_ext_base;
static size_t s_ext_size;

void port_bind_external(void* p, size_t n) { s_ext_base = (unsigned char*)p; s_ext_size = n; }
static size_t s_scratch_used;

#define SCRATCH_OWN_THRESHOLD (32u * 1024u)   /* 大于它的请求视为测试 arena 本体 */

void* port_arena_alloc(size_t bytes, int external)
{
    if (external && s_ext_base && bytes <= s_ext_size) {
        s_scratch_used = 0;          /* 外部 SRAM 不做 memset：1 MB 走 FSMC 太慢且无必要 */
        return s_ext_base;
    }
    if (bytes >= SCRATCH_OWN_THRESHOLD) {
        if (bytes > sizeof(s_arena)) return NULL;
        memset(s_arena, 0, bytes);
        s_scratch_used = 0;
        return s_arena;
    }
    if (s_scratch_used + bytes > sizeof(s_scratch)) return NULL;
    {
        void* p = &s_scratch[s_scratch_used];
        s_scratch_used += (bytes + 7u) & ~(size_t)7u;
        memset(p, 0, bytes);
        return p;
    }
}

void port_arena_free(void* p) { (void)p; }

void port_scratch_reset(void) { s_scratch_used = 0; }
