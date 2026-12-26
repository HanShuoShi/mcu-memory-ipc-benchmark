/* 伙伴系统（独立实例）：参考代码/Buddy_Memory.c */
#include "bench.h"
#include "Buddy_Memory.h"

static My_Buddy s_b;

static int  x_init(void* a, size_t n) { s_b = Init_Buddy(a, n, NULL, NULL); return s_b != NULL; }
static void x_deinit(void) { if (s_b) Uninit_Buddy(s_b); s_b = NULL; }
static void* x_alloc(size_t n) { return Buddy_malloc(s_b, n); }
static void x_free(void* p) { (void)Buddy_free(s_b, p); }
static void* x_realloc(void* p, size_t n) { return Buddy_realloc(s_b, p, n); }
static size_t x_bsize(void* p) { return (size_t)Get_Buddy_Block_Size(s_b, p); }
static size_t x_avail(void) { return (size_t)Get_Buddy_Available(s_b); }
static size_t x_largest(void) { return (size_t)Get_Buddy_Max_Free(s_b); }
static size_t x_fblocks(void) { return (size_t)Get_Buddy_Free_Count(s_b); }

static const Bench_Ops s_ops = {
    "buddy", "伙伴系统", "Buddy", x_init, x_deinit, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, x_largest, x_fblocks, 0
};
const Bench_Ops* bench_ops_buddy(void) { return &s_ops; }
