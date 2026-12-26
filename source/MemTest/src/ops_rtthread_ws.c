/* RT-Thread small memory 等价移植：参考代码/RTThread_Mem.c */
#include "bench.h"
#include "RTThread_Mem.h"

static int  x_init(void* a, size_t n) { Rt_Smem_Init(a, (unsigned int)n); return 1; }
static void* x_alloc(size_t n) { return Rt_Smem_Malloc((unsigned int)n); }
static void x_free(void* p) { Rt_Smem_Free(p); }
static void* x_realloc(void* p, size_t n) { return Rt_Smem_Realloc(p, (unsigned int)n); }
static size_t x_avail(void) { return (size_t)Rt_Smem_Available(); }

static const Bench_Ops s_ops = {
    "rtthread", "RT-Thread 小内存（移植）", "RT-Thread", x_init, NULL, x_alloc, x_free, x_realloc,
    NULL, x_avail, NULL, NULL, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_rtthread_ws(void) { return &s_ops; }
