/* 最小 FreeRTOS.h 垫片：只提供 heap_*.c 需要的配置宏与类型。
 * 目的：让 FreeRTOS 官方 heap_1/2/4/5.c 在宿主与 MCU 上原样编译，不修改其算法。 */
#ifndef FREERTOS_H
#define FREERTOS_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "portable.h"

#ifndef configTOTAL_HEAP_SIZE
#define configTOTAL_HEAP_SIZE               ( 64u * 1024u )
#endif

#ifndef configAPPLICATION_ALLOCATED_HEAP
#define configAPPLICATION_ALLOCATED_HEAP    0
#endif

#ifndef configSUPPORT_DYNAMIC_ALLOCATION
#define configSUPPORT_DYNAMIC_ALLOCATION    1
#endif

#ifndef configUSE_MALLOC_FAILED_HOOK
#define configUSE_MALLOC_FAILED_HOOK        0
#endif

#ifndef configUSE_TRACE_FACILITY
#define configUSE_TRACE_FACILITY            1
#endif

#ifndef configENABLE_HEAP_PROTECTOR
#define configENABLE_HEAP_PROTECTOR         0
#endif

typedef long          BaseType_t;
typedef unsigned long UBaseType_t;
typedef uint32_t      TickType_t;

#define pdFALSE 0
#define pdTRUE  1
#define pdPASS  1
#define pdFAIL  0

#define PRIVILEGED_FUNCTION
#define PRIVILEGED_DATA
#define configASSERT( x )            ( ( void ) ( x ) )
#define mtCOVERAGE_TEST_MARKER()
#define traceMALLOC( p, s )          ( ( void ) ( p ) )
#define traceFREE( p, s )            ( ( void ) ( p ) )
#define traceBLOCKING_ON_QUEUE_RECEIVE( x )

/* heap_4/5 的 vPortGetHeapStats() 需要该结构（与 FreeRTOS-Kernel 定义一致） */
typedef struct xHeapStats
{
    size_t xAvailableHeapSpaceInBytes;
    size_t xSizeOfLargestFreeBlockInBytes;
    size_t xSizeOfSmallestFreeBlockInBytes;
    size_t xNumberOfFreeBlocks;
    size_t xMinimumEverFreeBytesRemaining;
    size_t xNumberOfSuccessfulAllocations;
    size_t xNumberOfSuccessfulFrees;
} HeapStats_t;

/* 临界区：基准测试为单任务环境，编译成空操作（报告附录中说明） */
#define taskENTER_CRITICAL()
#define taskEXIT_CRITICAL()
#define taskENTER_CRITICAL_FROM_ISR()   0
#define taskEXIT_CRITICAL_FROM_ISR( x ) ( void ) ( x )

/* heap_4/5 需要挂起调度器来保护空闲链表 */
void      vTaskSuspendAll( void );
BaseType_t xTaskResumeAll( void );

#endif /* FREERTOS_H */
