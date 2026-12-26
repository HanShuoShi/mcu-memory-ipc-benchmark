/* 尺寸类索引（RB 为历史命名）：参考代码/RB_Tree_Memory.c */
#include "bench.h"
#include "RB_Tree_Memory.h"

static int  x_init(void* a, size_t n) { return Init_malloc(a, (UINT_L)n, NULL, NULL) ? 1 : 0; }
static void* x_alloc(size_t n) { return My_malloc((UINT_L)n); }
static void x_free(void* p) { My_free(p); }
static void* x_realloc(void* p, size_t n) { return My_realloc(p, (UINT_L)n); }
static size_t x_bsize(void* p) { return (size_t)Get_Current_Block_Size(p); }
static size_t x_avail(void) { return (size_t)Get_Current_Available(); }
static size_t x_largest(void) { return (size_t)Get_Current_Max_Node(); }
static size_t x_fblocks(void) { return (size_t)Get_Current_Node_Count(); }
static void x_deinit(void) { Uninit_Memory(); }

static const Bench_Ops s_ops = {
    "rbtree", "尺寸类索引分配器", "SizeClass", x_init, x_deinit, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, x_largest, x_fblocks, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_rbtree(void) { return &s_ops; }
