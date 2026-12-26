/* 单独测量 alloc 与 free 的周期数（分开计时，不混在混合负载里） */
#include "bench.h"
#include "bsp.h"
#include <stdio.h>

#define MAX_BLK 256
static void* p[MAX_BLK];

static const char* k_impls[] = { "tlsf_v2", "tlsf_of", "multiheap", "seg", "chain", "bitmap" };
static const uint32_t k_sizes[] = { 16, 32, 64, 256 };

int main(void)
{
    bsp_init();
    for (volatile int i = 0; i < 100000; i++) { }

    port_printf("{\"meta\":1,\"platform\":\"%s\",\"sysclk_mhz\":%u}\n",
                port_platform_name(), (unsigned)bsp_sysclk_mhz());
    port_flush();

    for (unsigned k = 0; k < sizeof(k_impls) / sizeof(k_impls[0]); k++) {
        const Bench_Ops* ops = bench_find(k_impls[k]);
        if (!ops) continue;
        for (unsigned s = 0; s < sizeof(k_sizes) / sizeof(k_sizes[0]); s++) {
            Bench_Arena a;
            uint32_t size = k_sizes[s], n = 64, i, ok = 0;
            uint64_t c0, c1, ca, cf;

            if (bench_arena_create(&a, 65536, 0) != 0) continue;
            if (ops->init(a.base, a.bytes) != 1) { bench_arena_destroy(&a); continue; }
            for (i = 0; i < n; i++) { p[i] = ops->alloc(size); if (p[i]) ok++; }
            for (i = 0; i < n; i++) if (p[i]) ops->free(p[i]);

            /* 申请：一次放满 64 块 */
            memset(p, 0, sizeof(p));
            c0 = port_cycles();
            for (i = 0; i < n; i++) p[i] = ops->alloc(size);
            c1 = port_cycles();
            ca = c1 - c0;
            /* 释放：64 块全放 */
            c0 = port_cycles();
            for (i = 0; i < n; i++) if (p[i]) ops->free(p[i]);
            c1 = port_cycles();
            cf = c1 - c0;

            port_printf("{\"k\":\"split\",\"impl\":\"%s\",\"size\":%u,\"n\":%u,"
                        "\"alloc_cyc\":%llu,\"free_cyc\":%llu,\"alloc_ns_x100\":%llu,\"free_ns_x100\":%llu}\n",
                        k_impls[k], (unsigned)size, (unsigned)n,
                        (unsigned long long)(ca / n), (unsigned long long)(cf / n),
                        (unsigned long long)(ca * 100 / n / 168), (unsigned long long)(cf * 100 / n / 168));
            port_flush();
            bench_arena_destroy(&a);
        }
    }
    port_printf("{\"case\":\"done\"}\n");
    log_seal();
    for (;;) { }
}
