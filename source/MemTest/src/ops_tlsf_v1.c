/* TLSF v1：参考代码/TLSF_malloc.c（CONFIG_SYSTEM_BIT 固定 64，位图 volatile） */
#include "bench.h"
#include "TLSF_malloc.h"

static Memory_Head s_head;

static int  x_init(void* a, size_t n) { return Init_TLSF(&s_head, a, (Base_Type)n, 8u, NULL, NULL) ? 1 : 0; }
static void* x_alloc(size_t n) { return TLSF_malloc(&s_head, (Base_Type)n); }
static void x_free(void* p) { TLSF_free(&s_head, p); }
static void* x_realloc(void* p, size_t n) { return TLSF_realloc(&s_head, p, (Base_Type)n); }
static size_t x_bsize(void* p) { return (size_t)Get_Node_Size(&s_head, p); }
static size_t x_avail(void) { return (size_t)Get_Current_Available(&s_head); }

static const Bench_Ops s_ops = {
    "tlsf_v1", "TLSF v1（64 位字长基线）", "TLSF", x_init, NULL, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, NULL, NULL, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_tlsf_v1(void) { return &s_ops; }
