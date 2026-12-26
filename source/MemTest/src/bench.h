/*
 * bench.h —— MCU 内存分配器横向评测台（主机 / ESP32-S3 / STM32F407 共用）
 *
 * 设计要点：
 *  1. 被测实现统一到 Bench_Ops：init / alloc / free / realloc / block_size /
 *     avail / largest / free_blocks。不支持的统计接口填 NULL，输出记 -1。
 *  2. 所有场景只通过 Bench_Ops 调用，场景代码与平台无关；平台差异只体现在
 *     port_*（计时、arena 来源、输出）三个函数上。
 *  3. 输出为 JSONL（一行一条记录），不使用浮点 printf，便于在 newlib-nano
 *     这类没有 %f 的交叉工具链上直接跑。
 */
#ifndef BENCH_H
#define BENCH_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* 统一适配接口                                                        */
/* ------------------------------------------------------------------ */
typedef struct Bench_Ops
{
    const char* name;                    /* CLI 名字，如 "tlsf_v2" */
    const char* label;                   /* 报告用中文名 */
    const char* family;                  /* 算法族，如 "TLSF" */
    int   (*init)(void* arena, size_t len);
    void  (*deinit)(void);
    void* (*alloc)(size_t size);
    void  (*free)(void* addr);
    void* (*realloc)(void* addr, size_t size);
    size_t (*block_size)(void* addr);    /* 0/false = 不支持 */
    size_t (*avail)(void);               /* 0 = 不支持 */
    size_t (*largest)(void);             /* 0 = 不支持 */
    size_t (*free_blocks)(void);         /* 0 = 不支持 */
    unsigned flags;                      /* BENCH_F_* */
    /* 无原生 realloc 的实现：用 alloc+copy+free 实现，旧长度由测试台给出 */
    void* (*realloc_old)(void* addr, size_t old_size, size_t new_size);
} Bench_Ops;

#define BENCH_F_GLOBAL_ARENA  0x01u  /* 全局单例，只能有一个活动实例 */
#define BENCH_F_NO_REALLOC    0x02u  /* 没有原生 realloc，用 alloc+copy+free 模拟 */
#define BENCH_F_NO_AVAIL      0x04u  /* 无可用字节统计 */
#define BENCH_F_NO_LARGEST    0x08u  /* 无最大空闲块统计 */
#define BENCH_F_FIXED_OBJ     0x10u  /* 定长对象缓存（非通用分配器） */

const Bench_Ops* bench_find(const char* name);
void bench_list_impls(void);

/* ------------------------------------------------------------------ */
/* 平台移植层（每个目标实现一套）                                      */
/* ------------------------------------------------------------------ */
/* 单调纳秒时钟 */
uint64_t port_now_ns(void);
/* 低成本周期计数器（x86 TSC / Xtensa CCOUNT / Cortex-M DWT） */
uint64_t port_cycles(void);
/* 周期到纳秒的换算系数 */
double   port_cycles_per_ns(void);
/* 复位前的自检：返回非 0 表示硬件/环境异常 */
int      port_selftest(void);
/* 平台名字，写进 JSON meta */
const char* port_platform_name(void);
/* 编译信息 */
const char* port_compiler(void);
/* 打印一行（平台各自实现，末尾自动加换行） */
void port_puts(const char* s);
void port_printf(const char* fmt, ...);
void port_flush(void);
/* 测试用 arena：优先内部 RAM，失败返回 NULL */
void* port_arena_alloc(size_t bytes, int external);
void  port_arena_free(void* p);
/* 目标板可用：在开始每个用例前复位临时分配区（主机/ESP32 为空实现） */
void  port_scratch_reset(void);

/* ------------------------------------------------------------------ */
/* 公共工具                                                            */
/* ------------------------------------------------------------------ */
#define BENCH_GUARD_BYTES 64

typedef struct
{
    unsigned char* base;      /* 对齐后的可用起点 */
    size_t         bytes;     /* 可用字节 */
    void*          raw;       /* 原始指针 */
    unsigned char* guard_lo;  /* 前置哨兵 */
    unsigned char* guard_hi;  /* 后置哨兵 */
    int            external;  /* 1 = 外部 RAM(PSRAM) */
} Bench_Arena;

int  bench_arena_create(Bench_Arena* a, size_t bytes, int external);
int  bench_arena_check(const Bench_Arena* a);   /* 0 = 哨兵完好 */
void bench_arena_destroy(Bench_Arena* a);

/* 64 位确定性伪随机（xorshift64*），所有实现共用同一序列 */
typedef struct { uint64_t s; } Bench_Rng;
void     bench_rng_seed(Bench_Rng* r, uint64_t seed);
uint64_t bench_rng_next(Bench_Rng* r);
uint32_t bench_rng_range(Bench_Rng* r, uint32_t lo, uint32_t hi); /* [lo,hi] */

/* JSON 输出助手：字段名固定，值只输出整数 */
typedef struct
{
    char   buf[768];
    size_t len;
} Bench_Json;

void bj_begin(Bench_Json* j, const char* case_name, const char* impl);
void bj_str(Bench_Json* j, const char* k, const char* v);
void bj_int(Bench_Json* j, const char* k, long long v);
void bj_end(Bench_Json* j);

/* ------------------------------------------------------------------ */
/* 测试用例                                                            */
/* ------------------------------------------------------------------ */
/* 运行一个实现的全部（或指定）用例。返回 0 正常。 */
int bench_run_suite(const Bench_Ops* ops, size_t pool_bytes, const char* only, int external);

/* 用例名表（供 --case 过滤） */
extern const char* const bench_case_names[];
int bench_case_count(void);

/* 鲁棒性用例（误用容错），主机上带信号隔离 */
int bench_run_robust(const Bench_Ops* ops, size_t pool_bytes, const char* only);

#ifdef __cplusplus
}
#endif
#endif /* BENCH_H */
