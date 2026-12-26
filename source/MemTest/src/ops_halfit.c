/* Half-Fit（Ogasawara 1995）：参考代码/Half_Fit.c */
#include "bench.h"
#include "Half_Fit.h"

static My_HalfFit s_h;

static int  x_init(void* a, size_t n) { s_h = Init_HalfFit(a, (UINT_L)n, NULL, NULL); return s_h != NULL; }
static void x_deinit(void) { if (s_h) Uninit_HalfFit(s_h); s_h = NULL; }
static void* x_alloc(size_t n) { return HalfFit_malloc(s_h, (UINT_L)n); }
static void x_free(void* p) { HalfFit_free(s_h, p); }
static void* x_realloc(void* p, size_t n) { return HalfFit_realloc(s_h, p, (UINT_L)n); }
static size_t x_bsize(void* p) { return (size_t)Get_HalfFit_Block_Size(s_h, p); }
static size_t x_avail(void) { return (size_t)Get_HalfFit_Available(s_h); }
static size_t x_largest(void) { return (size_t)Get_HalfFit_Max_Free(s_h); }
static size_t x_fblocks(void) { return (size_t)Get_HalfFit_Free_Count(s_h); }

static const Bench_Ops s_ops = {
    "halfit", "Half-Fit 分配器", "Half-Fit", x_init, x_deinit, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, x_largest, x_fblocks, 0
};
const Bench_Ops* bench_ops_halfit(void) { return &s_ops; }
