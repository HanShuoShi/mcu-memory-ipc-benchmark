/* RT-Thread 官方 src/mem.c（small memory）——不改源码，只提供运行时垫片 */
#include "bench.h"
#include "rtthread.h"

static rt_smem_t s_mem;

static int x_init(void* a, size_t n)
{
    s_mem = rt_smem_init("bench", a, n);
    return s_mem != RT_NULL;
}
static void x_deinit(void)
{
    if (s_mem) rt_smem_detach(s_mem);
    s_mem = RT_NULL;
}
static void* x_alloc(size_t n) { return rt_smem_alloc(s_mem, (rt_size_t)n); }
static void x_free(void* p) { rt_smem_free(p); }
static void* x_realloc(void* p, size_t n) { return rt_smem_realloc(s_mem, p, (rt_size_t)n); }

static const Bench_Ops s_ops = {
    "rtthread_of", "RT-Thread 官方 small memory", "RT-Thread", x_init, x_deinit,
    x_alloc, x_free, x_realloc, NULL, NULL, NULL, NULL, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_rtthread_of(void) { return &s_ops; }
