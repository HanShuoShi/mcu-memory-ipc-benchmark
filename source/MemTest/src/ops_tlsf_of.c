/* 官方 TLSF：Matthew Conte tlsf.c（ESP-IDF v5.5.6 / components/heap/tlsf 同步版）
 * 直接使用原始 tlsf.c，不做任何改动；控制块放在 arena 头部。 */
#include "bench.h"
#include "tlsf.h"

static tlsf_t s_t;
static size_t s_free, s_largest;

static bool walk_cb(void* ptr, size_t size, int used, void* user)
{
    (void)ptr; (void)user;
    if (!used) {
        s_free += size;
        if (size > s_largest) s_largest = size;
    }
    return true;
}

static void stats_refresh(void)
{
    s_free = 0;
    s_largest = 0;
    if (s_t) tlsf_walk_pool(tlsf_get_pool(s_t), walk_cb, NULL);
}

static int x_init(void* a, size_t n)
{
    s_t = tlsf_create_with_pool(a, n, n);
    return s_t != NULL;
}
static void* x_alloc(size_t n) { return tlsf_malloc(s_t, n); }
static void x_free(void* p) { tlsf_free(s_t, p); }
static void* x_realloc(void* p, size_t n) { return tlsf_realloc(s_t, p, n); }
static size_t x_bsize(void* p) { return tlsf_block_size(p); }
static size_t x_avail(void) { stats_refresh(); return s_free; }
static size_t x_largest(void) { stats_refresh(); return s_largest; }

static const Bench_Ops s_ops = {
    "tlsf_of", "官方 TLSF（Conte）", "TLSF", x_init, NULL, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, x_largest, NULL, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_tlsf_of(void) { return &s_ops; }
