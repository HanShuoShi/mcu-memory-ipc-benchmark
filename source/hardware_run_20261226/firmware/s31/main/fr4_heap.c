/* heap_4 应用分配堆：64 KB 静态堆放在片内 DRAM。
 * 配合 heap_4.c 的 configAPPLICATION_ALLOCATED_HEAP=1 使用。 */
#include <stdint.h>

uint8_t ucHeap[65536] __attribute__((aligned(8)));
