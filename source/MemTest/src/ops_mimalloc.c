/* mimalloc（microsoft/mimalloc, MIT）：通用目的分配器参照组
 * 它自己向操作系统申请段，无法接入固定 arena，因此只用于“不受堆边界约束”的
 * 横向参照（吞吐/延迟/碎片行为），容量类指标不参与比较。 */
#include "bench.h"
#include "mimalloc.h"

static int  x_init(void* a, size_t n) { (void)a; (void)n; return 1; }
static void* x_alloc(size_t n) { return mi_malloc(n); }
static void x_free(void* p) { mi_free(p); }
static void* x_realloc(void* p, size_t n) { return mi_realloc(p, n); }
static size_t x_bsize(void* p) { return mi_usable_size(p); }

static const Bench_Ops s_ops = {
    "mimalloc", "mimalloc（通用目的参照）", "mimalloc", x_init, NULL,
    x_alloc, x_free, x_realloc, x_bsize, NULL, NULL, NULL, 0
};
const Bench_Ops* bench_ops_mimalloc(void) { return &s_ops; }
