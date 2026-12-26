/* heap_4 应用分配堆：片内 RAM 放不下 64 KB 静态堆，把 ucHeap 放到
 * FSMC 外扩 SRAM 保留段（链接脚本 .extheap @ 0x68000000，64 KB）。
 * 仅 FSMC 固件使用；内部固件不引用该堆。 */
#include <stdint.h>

uint8_t ucHeap[65536] __attribute__((section(".extheap"), aligned(8)));
