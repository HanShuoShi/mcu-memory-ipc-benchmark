/* 分级空闲链（隐式双向链表 + 索引数组）：参考代码/Segregated_Memory.c */
#include "bench.h"
#include "Segregated_Memory.h"

static My_Heap s_h;

static int  x_init(void* a, size_t n) { s_h = Init_Heap(a, (UINT_L)n, NULL, NULL); return s_h != NULL; }
static void x_deinit(void) { if (s_h) Uninit_Heap(s_h); s_h = NULL; }
static void* x_alloc(size_t n) { return My_malloc(s_h, (UINT_L)n); }
static void x_free(void* p) { My_free(s_h, p); }
static void* x_realloc(void* p, size_t n) { return My_realloc(s_h, p, (UINT_L)n); }
static size_t x_bsize(void* p) { return (size_t)Get_Current_Block_Size(s_h, p); }
static size_t x_avail(void) { return (size_t)Get_Current_Available(s_h); }
static size_t x_largest(void) { return (size_t)Get_Current_Max_Node(s_h); }
static size_t x_fblocks(void) { return (size_t)Get_Current_Node_Count(s_h); }

static const Bench_Ops s_ops = {
    "seg", "分级空闲链分配器", "Segregated-Fit", x_init, x_deinit, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, x_largest, x_fblocks, 0
};
const Bench_Ops* bench_ops_seg(void) { return &s_ops; }
