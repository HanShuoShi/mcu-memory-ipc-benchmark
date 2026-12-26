/* 最小 portable.h 垫片：只为在宿主上编译 FreeRTOS-Kernel/portable/MemMang/heap_*.c */
#ifndef PORTABLE_H
#define PORTABLE_H

#include <stdint.h>
#include <stddef.h>

typedef struct HeapRegion
{
    uint8_t* pucStartAddress;
    size_t   xSizeInBytes;
} HeapRegion_t;

#ifndef portBYTE_ALIGNMENT
#define portBYTE_ALIGNMENT      8
#endif
#define portBYTE_ALIGNMENT_MASK ( portBYTE_ALIGNMENT - 1 )

typedef size_t portPOINTER_SIZE_TYPE;

#endif /* PORTABLE_H */
