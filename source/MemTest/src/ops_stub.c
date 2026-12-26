/* 目标板上未编译的实现：提供返回 NULL 的桩，保证注册表强引用可链接。
 * （FreeRTOS heap_x 与 mimalloc 只在主机侧评测：前者与 ESP-IDF 自带堆重叠，
 *   后者依赖操作系统虚拟内存，Xtensa 上无意义。） */
#include "bench.h"

const Bench_Ops* bench_ops_fr1_64(void) { return NULL; }
const Bench_Ops* bench_ops_fr1_192(void) { return NULL; }
const Bench_Ops* bench_ops_fr1_1024(void) { return NULL; }
const Bench_Ops* bench_ops_fr2_64(void) { return NULL; }
const Bench_Ops* bench_ops_fr2_192(void) { return NULL; }
const Bench_Ops* bench_ops_fr2_1024(void) { return NULL; }
const Bench_Ops* bench_ops_fr4_64(void) { return NULL; }
const Bench_Ops* bench_ops_fr4_192(void) { return NULL; }
const Bench_Ops* bench_ops_fr4_1024(void) { return NULL; }
const Bench_Ops* bench_ops_fr5(void) { return NULL; }
const Bench_Ops* bench_ops_mimalloc(void) { return NULL; }
