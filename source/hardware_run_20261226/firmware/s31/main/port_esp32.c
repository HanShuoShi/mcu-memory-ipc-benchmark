/* ESP32-S31 移植层：esp_timer 给纳秒，RISC-V 周期计数器给周期，heap_caps 给 arena。
 * 由原 ESP32-S3 移植层复制而来，仅修改平台标识、编译器标识与周期读取。
 * 不改变 benchmark engine 或任何被测分配器的行为。 */
#include "bench.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

#include "esp_timer.h"
#include "esp_cpu.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"

static double s_cyc_per_ns = 0.24;

uint64_t port_now_ns(void)
{
    return (uint64_t)esp_timer_get_time() * 1000ull;
}

uint64_t port_cycles(void)
{
    /* ESP-IDF v6.1.1 的 RISC-V rv_utils_get_cycle_count() 返回 32 位
     * mcycle 低半部；bench_core 用 uint32_t 保存差值，回绕由无符号减法处理。 */
    return (uint64_t)esp_cpu_get_cycle_count();
}

double port_cycles_per_ns(void)
{
    s_cyc_per_ns = (double)CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ / 1000.0;
    return s_cyc_per_ns;
}

int port_selftest(void)
{
    port_cycles_per_ns();
    return 1;
}

const char* port_platform_name(void)
{
#if CONFIG_IDF_TARGET_ESP32S31
    return "ESP32-S31-N16R16V";
#elif CONFIG_IDF_TARGET_ESP32S3
    return "ESP32-S3-N16R8";
#else
    return "ESP32";
#endif
}

const char* port_compiler(void)
{
#if __riscv
    return "riscv32-esp-elf-gcc " __VERSION__;
#else
    return "xtensa-esp-elf-gcc " __VERSION__;
#endif
}

void port_puts(const char* s)
{
    fputs(s, stdout);
    fputc('\n', stdout);
}

void port_printf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

void port_flush(void) { fflush(stdout); }

void* port_arena_alloc(size_t bytes, int external)
{
    void* p;
    uint32_t caps = external ? (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                             : (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    p = heap_caps_aligned_alloc(64, bytes, caps);
    if (!p && !external) p = heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_8BIT);
    if (p) memset(p, 0, bytes);
    return p;
}

void port_arena_free(void* p)
{
    heap_caps_free(p);
}

void port_scratch_reset(void) { }
