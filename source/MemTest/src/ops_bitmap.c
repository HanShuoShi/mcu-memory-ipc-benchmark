/* 位图分配器：参考代码/Memory.c（宏 -include renames/ren_bitmap.h 加 bm_ 前缀） */
#include "bench.h"
#include "Memory.h"

static int  x_init(void* a, size_t n) { return Init_Malloc(a, (Uint_L)n, NULL, NULL) ? 1 : 0; }
static void* x_alloc(size_t n) { return My_malloc((Uint_L)n); }
static void x_free(void* p) { My_free(p); }
static void* x_realloc(void* p, size_t n) { return My_realloc(p, (Uint_L)n); }
static size_t x_bsize(void* p) { return (size_t)Get_Current_Memlen(p); }
static size_t x_avail(void) { return (size_t)Get_Avail_Memlen(); }

static const Bench_Ops s_ops = {
    "bitmap", "位图分配器", "Bitmap", x_init, NULL, x_alloc, x_free, x_realloc,
    x_bsize, x_avail, NULL, NULL, BENCH_F_GLOBAL_ARENA
};
const Bench_Ops* bench_ops_bitmap(void) { return &s_ops; }
