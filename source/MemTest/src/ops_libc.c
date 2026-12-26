/* 系统 malloc（参考基准；不使用测试 arena，容量指标不可比） */
#include "bench.h"
#include <stdlib.h>

static int  x_init(void* a, size_t n) { (void)a; (void)n; return 1; }
static void* x_alloc(size_t n) { return malloc(n); }
static void x_free(void* p) { free(p); }
static void* x_realloc(void* p, size_t n) { return realloc(p, n); }

static const Bench_Ops s_ops = {
    "libc", "系统 malloc（参考）", "libc", x_init, NULL, x_alloc, x_free, x_realloc,
    NULL, NULL, NULL, NULL, 0
};
const Bench_Ops* bench_ops_libc(void) { return &s_ops; }
