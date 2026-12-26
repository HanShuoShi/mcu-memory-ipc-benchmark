/* 调度器挂起/恢复的空实现：单任务基准测试里只需保证不被打断 */
#include "FreeRTOS.h"

void vTaskSuspendAll( void ) { }
BaseType_t xTaskResumeAll( void ) { return pdTRUE; }
