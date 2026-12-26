/* FSMC 外扩 1MB SRAM 上的分配器对比测试
 * 分批烧录：FSMC_BATCH=0 跑前半组，=1 跑后半组，回读 CCM 日志后合并。
 * rbtree 已知在含 realloc 的混合负载下会写坏链表指针（见 tools/repro_rbtree.md），
 * 目标板上不纳入，仅在主机侧复现记录。 */
#include "bench.h"
#include "bsp.h"
#include "bsp_fsmc.h"
#include <stdio.h>

#ifndef FSMC_BATCH
#define FSMC_BATCH 0
#endif
/* FSMC_ROUND: 0=仅 64KB 轮次, 1=仅大池(1MB)轮次, 2=两轮都跑。
   CCM 日志 60KB 容量有限，单轮才放得下一批实现的完整结果。 */
#ifndef FSMC_ROUND
#define FSMC_ROUND 2
#endif

static const char* k_all[] = {
    "tlsf_v2", "tlsf_v1", "tlsf_of", "multiheap", "memsuite", "seg", "chain",
    "bitmap", "halfit", "rtthread", "rtthread_of", "buddy", "libc",
    "fr4_64", "fr5"
};
#define ALL_N (sizeof(k_all) / sizeof(k_all[0]))
#define BATCH_SIZE 8

static void run_job(const char* name, size_t pool)
{
    const Bench_Ops* ops = bench_find(name);
    if (!ops) {
        port_printf("{\"case\":\"skip\",\"impl\":\"%s\",\"reason\":\"not_built\"}\n", name);
        return;
    }
    port_printf("{\"case\":\"begin\",\"impl\":\"%s\",\"pool\":%u,\"external\":1}\n",
                name, (unsigned)pool);
    port_flush();
    (void)bench_run_suite(ops, pool, "all", 1);
    port_flush();
}

int main(void)
{
    uint32_t addset = 0, datast = 0;
    uint32_t rc;
    /* 前 64 KB 保留给 heap_4 静态堆（.extheap），arena 从其后开始；
       可用区整段绑定给端口，测试池再扣掉前后哨兵（各 64 B）与 64 B 对齐余量 */
    size_t ext_avail = FSMC_SRAM_SIZE - 65536u;
    size_t big_pool = ext_avail - 128u - 64u;

    bsp_init();
    for (volatile int i = 0; i < 100000; i++) { }

    rc = fsmc_calibrate(&addset, &datast);
    port_printf("{\"meta\":1,\"platform\":\"%s\",\"sysclk_mhz\":%u,\"fsmc_base\":%u,"
                "\"fsmc_size\":%u,\"calib_ok\":%u,\"addset\":%u,\"datast\":%u,\"batch\":%d}\n",
                port_platform_name(), (unsigned)bsp_sysclk_mhz(),
                (unsigned)FSMC_SRAM_BASE, (unsigned)FSMC_SRAM_SIZE,
                (unsigned)(rc == 0), (unsigned)addset, (unsigned)datast, (int)FSMC_BATCH);
    port_flush();

    if (rc != 0) {
        port_printf("{\"case\":\"fsmc_fail\",\"err_off\":%d}\n",
                    fsmc_sram_test(FSMC_SRAM_SIZE));
        log_seal();
        for (;;) { }
    }

    fsmc_sram_bench();
    port_flush();

    port_bind_external((void*)(FSMC_SRAM_BASE + 65536u), ext_avail);

    unsigned lo = FSMC_BATCH * BATCH_SIZE;
    unsigned hi = lo + BATCH_SIZE;
    if (hi > ALL_N) hi = ALL_N;

#if FSMC_ROUND != 1
    for (unsigned i = lo; i < hi; i++) run_job(k_all[i], 65536u);
#endif
#if FSMC_ROUND != 0
    for (unsigned i = lo; i < hi; i++) run_job(k_all[i], big_pool);
#endif

    port_printf("{\"case\":\"done\"}\n");
    log_seal();
    for (;;) { }
}
