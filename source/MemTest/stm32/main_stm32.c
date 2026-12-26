/* STM32F407 实机测试入口：与 ESP32 相同的用例集，结果写 UART1(PA9) 并存 CCM */
#include "bench.h"
#include <stdio.h>
#include <string.h>
#include "bsp.h"

#ifndef STM_BATCH
#define STM_BATCH 0
#endif

typedef struct { const char* name; } Job;

/* fr4_64 的 64 KB 静态堆在 FSMC 外扩 SRAM（.extheap），片内固件未初始化 FSMC，
   且 128 KB 片内 RAM 也放不下“64 KB 测试池 + 64 KB 静态堆”，故片内套件不含 fr4_64；
   heap_4 由 FSMC 固件与 ESP32 套件覆盖。fr5 直接使用测试 arena，可在片内运行。 */
static const char* k_impls[] = {
    "tlsf_v2", "tlsf_v1", "tlsf_of", "multiheap", "memsuite", "seg", "chain",
    "bitmap", "halfit", "rtthread", "rtthread_of", "buddy", "libc",
    "fr5"
};

static void run_job(const Job* j, size_t pool)
{
    const Bench_Ops* ops = bench_find(j->name);
    if (!ops) {
        port_printf("{\"case\":\"skip\",\"impl\":\"%s\",\"reason\":\"not_built\"}\n", j->name);
        return;
    }
    port_printf("{\"case\":\"begin\",\"impl\":\"%s\",\"pool\":%u,\"external\":0}\n",
                j->name, (unsigned)pool);
    port_flush();
    (void)bench_run_suite(ops, pool, "all", 0);
    port_flush();
}

int main(void)
{
    bsp_init();
    for (volatile int i = 0; i < 200000; i++) { }   /* 等 UART 稳定 */

    port_printf("{\"meta\":1,\"platform\":\"%s\",\"compiler\":\"%s\",\"pool\":%u,"
                "\"cycles_per_ns_x1000\":%d,\"scale_pct\":%d,\"sysclk_mhz\":%u}\n",
                port_platform_name(), port_compiler(), 65536u,
                (int)(port_cycles_per_ns() * 1000.0), 25, (unsigned)bsp_sysclk_mhz());
    port_flush();

    unsigned n = sizeof(k_impls) / sizeof(k_impls[0]);
    unsigned lo = STM_BATCH * 8;
    unsigned hi = lo + 8;
    if (hi > n) hi = n;
    for (unsigned i = lo; i < hi; i++) {
        Job j;
        j.name = k_impls[i];
        run_job(&j, 64u * 1024u);
    }

    port_printf("{\"case\":\"done\"}\n");
    log_seal();
    for (;;) { }
}
