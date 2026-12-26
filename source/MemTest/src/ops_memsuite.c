/* Slab 缓存 + 伙伴系统门面：参考代码/Mem_Manager.c（内含 Buddy/Slab） */
#include "bench.h"
#include "Mem_Manager.h"

static My_Mem s_m;

static int  x_init(void* a, size_t n) { s_m = Init_Mem(a, n, NULL, NULL); return s_m != NULL; }
static void x_deinit(void) { if (s_m) Uninit_Mem(s_m); s_m = NULL; }
static void* x_alloc(size_t n) { return Mem_malloc(s_m, n); }
static void x_free(void* p) { (void)Mem_free(s_m, p); }
static void* x_realloc(void* p, size_t n) { return Mem_realloc(s_m, p, n); }
static size_t x_bsize(void* p) { return (size_t)Mem_Block_Size(s_m, p); }
static size_t x_avail(void) { return (size_t)Get_Mem_Available(s_m); }

static const Bench_Ops s_ops = {
    "memsuite", "Slab+伙伴系统", "Slab+Buddy", x_init, x_deinit, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, NULL, NULL, 0
};
const Bench_Ops* bench_ops_memsuite(void) { return &s_ops; }
