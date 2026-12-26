/* ESP-IDF multi_heap：components/heap/multi_heap.c（TLSF 之上的多堆管理层） */
#include "bench.h"
#include "multi_heap.h"

static multi_heap_handle_t s_h;

static int x_init(void* a, size_t n)
{
    s_h = multi_heap_register(a, n);
    return s_h != NULL;
}
static void* x_alloc(size_t n) { return multi_heap_malloc(s_h, n); }
static void x_free(void* p) { multi_heap_free(s_h, p); }
static void* x_realloc(void* p, size_t n) { return multi_heap_realloc(s_h, p, n); }
static size_t x_bsize(void* p) { return multi_heap_get_allocated_size(s_h, p); }
static size_t x_avail(void) { return multi_heap_free_size(s_h); }
static size_t x_largest(void)
{
    multi_heap_info_t info;
    multi_heap_get_info(s_h, &info);
    return info.largest_free_block;
}
static size_t x_fblocks(void)
{
    multi_heap_info_t info;
    multi_heap_get_info(s_h, &info);
    return info.free_blocks;
}

static const Bench_Ops s_ops = {
    "multiheap", "ESP-IDF multi_heap", "TLSF+多堆", x_init, NULL, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, x_largest, x_fblocks, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_multiheap(void) { return &s_ops; }
