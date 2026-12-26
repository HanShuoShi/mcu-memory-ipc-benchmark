/* FreeRTOS 官方 heap_1/2/4/5（FreeRTOS-Kernel/portable/MemMang）
 *
 * heap_1/2/4 使用编译期静态堆（configTOTAL_HEAP_SIZE），因此按 64K/192K/1M
 * 各编译一份，运行时按 arena 大小精确匹配；heap_5 支持运行时注册内存区，
 * 直接用测试台 arena。
 * 内核没有 pvPortRealloc()，这里用 alloc + memcpy(old) + free 实现，
 * 并通过 Bench_Ops.realloc_old 把旧长度传进来。
 */
#include "bench.h"
#include <string.h>

#define FR_DECL4(pfx) \
    extern void*  pfx##_pvPortMalloc(size_t);          \
    extern void   pfx##_vPortFree(void*);              \
    extern void*  pfx##_pvPortCalloc(size_t, size_t);  \
    extern size_t pfx##_xPortGetFreeHeapSize(void);    \
    extern size_t pfx##_xPortGetMinimumEverFreeHeapSize(void); \
    extern void   pfx##_vPortGetHeapStats(void*)

#define FR_DECL2(pfx) \
    extern void*  pfx##_pvPortMalloc(size_t);          \
    extern void   pfx##_vPortFree(void*);              \
    extern void*  pfx##_pvPortCalloc(size_t, size_t);  \
    extern size_t pfx##_xPortGetFreeHeapSize(void)

#ifdef BENCH_FR_FULL
FR_DECL4(fr1_64);   FR_DECL4(fr1_192);   FR_DECL4(fr1_1024);
FR_DECL2(fr2_64);   FR_DECL2(fr2_192);   FR_DECL2(fr2_1024);
FR_DECL4(fr4_192);   FR_DECL4(fr4_1024);
#endif
FR_DECL4(fr4_64);
FR_DECL4(fr5);

#define FR_REALLOC(tag, pfx)                                                  \
    static void* tag##_realloc_old(void* p, size_t oldn, size_t newn)         \
    {                                                                         \
        void* np;                                                             \
        size_t cp = (oldn < newn) ? oldn : newn;                              \
        if (!p) return pfx##_pvPortMalloc(newn);                              \
        np = pfx##_pvPortMalloc(newn);                                        \
        if (!np) return NULL;                                                 \
        if (cp) memcpy(np, p, cp);                                            \
        pfx##_vPortFree(p);                                                   \
        return np;                                                            \
    }

/* 有 vPortGetHeapStats 的实现（heap_4/5）可以给出最大空闲块 */
typedef struct { size_t a, b, c, d, e, f, g; } HeapStatsShim;

#define FR_STATS_BODY(tag, pfx)                                               \
    static size_t tag##_largest(void)                                         \
    {                                                                         \
        HeapStatsShim st;                                                     \
        pfx##_vPortGetHeapStats(&st);                                         \
        return st.b;                                                          \
    }                                                                         \
    static size_t tag##_fblocks(void)                                         \
    {                                                                         \
        HeapStatsShim st;                                                     \
        pfx##_vPortGetHeapStats(&st);                                         \
        return st.d;                                                          \
    }

#define FR_OPS_EX(tag, pfx, label, sizebytes, flags_, stats_code, lg, fb)      \
    static int tag##_init(void* a, size_t n)                                  \
    {                                                                         \
        (void)a;                                                              \
        return (sizebytes) ? (n == (size_t)(sizebytes)) : 1;                  \
    }                                                                         \
    static void* tag##_alloc(size_t n) { return pfx##_pvPortMalloc(n); }      \
    static void  tag##_free(void* p)   { pfx##_vPortFree(p); }                \
    FR_REALLOC(tag, pfx)                                                      \
    static size_t tag##_avail(void) { return pfx##_xPortGetFreeHeapSize(); }  \
    stats_code                                                                \
    static const Bench_Ops tag##_ops = {                                      \
        #tag, label, "FreeRTOS", tag##_init, NULL,                            \
        tag##_alloc, tag##_free, NULL, NULL, tag##_avail, lg, fb,              \
        (flags_), tag##_realloc_old                                           \
    };                                                                        \
    const Bench_Ops* bench_ops_##tag(void) { return &tag##_ops; }

#define FR_OPS(tag, pfx, label, sizebytes, flags_) \
    FR_OPS_EX(tag, pfx, label, sizebytes, flags_, , NULL, NULL)

#define FR_OPS_STATS(tag, pfx, label, sizebytes, flags_) \
    FR_OPS_EX(tag, pfx, label, sizebytes, flags_, FR_STATS_BODY(tag, pfx), tag##_largest, tag##_fblocks)

#ifdef BENCH_FR_FULL
FR_OPS(fr1_64,   fr1_64,   "FreeRTOS heap_1（64K）",   65536,   BENCH_F_NO_REALLOC)
FR_OPS(fr1_192,  fr1_192,  "FreeRTOS heap_1（192K）",  196608,  BENCH_F_NO_REALLOC)
FR_OPS(fr1_1024, fr1_1024, "FreeRTOS heap_1（1M）",    1048576, BENCH_F_NO_REALLOC)
FR_OPS(fr2_64,   fr2_64,   "FreeRTOS heap_2（64K）",   65536,   BENCH_F_NO_REALLOC)
FR_OPS(fr2_192,  fr2_192,  "FreeRTOS heap_2（192K）",  196608,  BENCH_F_NO_REALLOC)
FR_OPS(fr2_1024, fr2_1024, "FreeRTOS heap_2（1M）",    1048576, BENCH_F_NO_REALLOC)
FR_OPS_STATS(fr4_192,  fr4_192,  "FreeRTOS heap_4（192K）",  196608,  BENCH_F_NO_REALLOC)
FR_OPS_STATS(fr4_1024, fr4_1024, "FreeRTOS heap_4（1M）",    1048576, BENCH_F_NO_REALLOC)
#endif
FR_OPS_STATS(fr4_64,   fr4_64,   "FreeRTOS heap_4（64K）",   65536,   BENCH_F_NO_REALLOC)

/* heap_5：运行时多区注册，可直接使用测试台 arena */
extern void fr5_vPortDefineHeapRegions(const void*);
static int fr5_init(void* a, size_t n)
{
    static struct { unsigned char* p; size_t n; } regions[2];
    regions[0].p = (unsigned char*)a;
    regions[0].n = n;
    regions[1].p = NULL;
    regions[1].n = 0;
    fr5_vPortDefineHeapRegions(regions);
    return 1;
}
static void* fr5_alloc(size_t n) { return fr5_pvPortMalloc(n); }
static void  fr5_free(void* p)   { fr5_vPortFree(p); }
FR_REALLOC(fr5, fr5)
static size_t fr5_avail(void) { return fr5_xPortGetFreeHeapSize(); }
FR_STATS_BODY(fr5, fr5)
static const Bench_Ops fr5_ops = {
    "fr5", "FreeRTOS heap_5（多区）", "FreeRTOS", fr5_init, NULL,
    fr5_alloc, fr5_free, NULL, NULL, fr5_avail, fr5_largest, fr5_fblocks,
    BENCH_F_NO_REALLOC, fr5_realloc_old
};
const Bench_Ops* bench_ops_fr5(void) { return &fr5_ops; }
