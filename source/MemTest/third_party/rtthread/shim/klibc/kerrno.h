/* MinGW 上没有 RT-Thread 的 klibc/kerrno.h，用系统 errno.h 顶替 */
#ifndef RT_SHIM_KLIB_ERRNO_H
#define RT_SHIM_KLIB_ERRNO_H
#include <errno.h>
#ifndef RT_EOK
#define RT_EOK 0
#endif
#endif
