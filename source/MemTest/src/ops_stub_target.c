/* 目标板桩：未在 MCU 上编译的实现返回 NULL，保证注册表强引用可链接。
 * mimalloc 依赖操作系统虚拟内存，Xtensa/Cortex-M 上不参评；
 * FreeRTOS heap_1/2 与 192K/1M 静态堆变体片内 RAM 放不下，仅主机侧评测。 */
#include "bench.h"

const Bench_Ops* bench_ops_mimalloc(void) { return NULL; }

const Bench_Ops* bench_ops_fr1_64(void)   { return NULL; }
const Bench_Ops* bench_ops_fr1_192(void)  { return NULL; }
const Bench_Ops* bench_ops_fr1_1024(void) { return NULL; }
const Bench_Ops* bench_ops_fr2_64(void)   { return NULL; }
const Bench_Ops* bench_ops_fr2_192(void)  { return NULL; }
const Bench_Ops* bench_ops_fr2_1024(void) { return NULL; }
const Bench_Ops* bench_ops_fr4_192(void)  { return NULL; }
const Bench_Ops* bench_ops_fr4_1024(void) { return NULL; }
