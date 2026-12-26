/* 三级链（主链/次链/等链）：参考代码/Chain_Management.c */
#include "bench.h"
#include "Chain_Management.h"

static int  x_init(void* a, size_t n) { return Init_malloc(a, (UINT_L)n, NULL, NULL) ? 1 : 0; }
static void* x_alloc(size_t n) { return My_malloc((UINT_L)n); }
static void x_free(void* p) { My_free(p); }
static void* x_realloc(void* p, size_t n) { return My_realloc(p, (UINT_L)n); }
static size_t x_bsize(void* p) { return (size_t)Get_Current_MemLen(p); }
static size_t x_avail(void) { return (size_t)Get_Current_Available(); }
static size_t x_largest(void) { return (size_t)Get_Current_Max_Len(); }
static size_t x_fblocks(void) { return (size_t)Get_Current_ListNode(); }
static void x_deinit(void) { UnInit_malloc(); }

static const Bench_Ops s_ops = {
    "chain", "三级链分配器", "Segregated-Chain", x_init, x_deinit, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, x_largest, x_fblocks, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_chain(void) { return &s_ops; }
