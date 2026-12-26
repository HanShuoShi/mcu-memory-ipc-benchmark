#ifndef RT_SHIM_KLIB_STDIO_H
#define RT_SHIM_KLIB_STDIO_H
#include <stdio.h>
#include <stdarg.h>
#ifdef __cplusplus
extern "C" {
#endif
int rt_kprintf(const char *fmt, ...);
#ifdef __cplusplus
}
#endif
#endif
