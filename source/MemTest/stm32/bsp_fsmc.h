#ifndef BSP_FSMC_H
#define BSP_FSMC_H
#include <stdint.h>

#define FSMC_SRAM_BASE   0x68000000u    /* Bank1 NE3 */
#define FSMC_SRAM_SIZE   (1024u * 1024u)

/* 返回 0 表示成功；addset/datast 为 FSMC 时序（单位 HCLK） */
void fsmc_sram_init(uint32_t addset, uint32_t datast);
int  fsmc_sram_test(uint32_t bytes);          /* 0 = 通过，否则返回出错地址偏移 */
uint32_t fsmc_calibrate(uint32_t* out_addset, uint32_t* out_datast);  /* 返回 0 表示找到可用时序 */
void fsmc_sram_bench(void);                    /* 打印 32 位顺序读写/随机读的带宽与延迟 */
void port_bind_external(void* p, size_t n);    /* 由 port_stm32.c 提供 */

#endif
