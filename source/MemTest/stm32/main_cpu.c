/* STM32F407 上的 CPU 微基准入口：只跑 cpubench 的 8 个内核 */
#include "bench.h"
#include "bsp.h"
#include "cpubench.h"
#include <stdio.h>

int main(void)
{
    bsp_init();
    for (volatile int i = 0; i < 100000; i++) { }

    port_printf("{\"meta\":1,\"platform\":\"%s\",\"compiler\":\"%s\",\"sysclk_mhz\":%u,"
                "\"cycles_per_ns_x1000\":%d}\n",
                port_platform_name(), port_compiler(), (unsigned)bsp_sysclk_mhz(),
                (int)(port_cycles_per_ns() * 1000.0));
    port_flush();

    cpu_bench_run_all();

    port_printf("{\"case\":\"done\"}\n");
    log_seal();
    for (;;) { }
}
