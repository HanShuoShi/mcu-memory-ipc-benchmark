/* STM32F407VET6: 512K Flash, 128K SRAM, 64K CCM */
ENTRY(Reset_Handler)
MEMORY
{
  FLASH  (rx)  : ORIGIN = 0x08000000, LENGTH = 512K
  RAM    (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
  CCMRAM (rwx) : ORIGIN = 0x10000000, LENGTH = 64K
  /* FSMC Bank1 NE3：前 64 KB 保留给 heap_4 静态堆，其余 960 KB 做测试 arena */
  SRAM_EXT (rwx) : ORIGIN = 0x68000000, LENGTH = 64K
}
_estack = ORIGIN(RAM) + LENGTH(RAM);

SECTIONS
{
  .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
  .text : {
    *(.text*) *(.rodata*) *(.glue_7) *(.glue_7t) *(.eh_frame)
    KEEP(*(.init)) KEEP(*(.fini))
    . = ALIGN(4);
  } > FLASH
  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH
  .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } > FLASH
  _sidata = LOADADDR(.data);
  .data : {
    . = ALIGN(4);
    _sdata = .;
    *(.data*) *(.RamFunc*)
    . = ALIGN(4);
    _edata = .;
  } > RAM AT > FLASH
  .bss : {
    . = ALIGN(4);
    _sbss = .;
    *(.bss*) *(COMMON)
    . = ALIGN(4);
    _ebss = .;
  } > RAM
  /* CCM：前 60 KB 固定留给结果日志（0x10000000），最后 4 KB 放 .ccmram 变量 */
  .logreserve 0x10000000 (NOLOAD) : {
    . = . + 0xF000;
    _log_end = .;
  } > CCMRAM
  .ccmram 0x1000F000 (NOLOAD) : {
    . = ALIGN(4);
    _ccm_start = .;
    *(.ccmram) *(.ccmram*)
    . = ALIGN(4);
    _ccm_end = .;
  } > CCMRAM
  /* heap_4 静态堆：FSMC 外扩 SRAM 保留段，NOLOAD */
  .extheap 0x68000000 (NOLOAD) : {
    . = ALIGN(8);
    *(.extheap*)
    . = ALIGN(8);
  } > SRAM_EXT
  ._user_heap_stack : {
    . = ALIGN(8);
    _end = .;
    . = . + 0x2000;      /* 栈 8 KB 由 SP 使用，这里仅占位 */
    . = ALIGN(8);
  } > RAM
}
