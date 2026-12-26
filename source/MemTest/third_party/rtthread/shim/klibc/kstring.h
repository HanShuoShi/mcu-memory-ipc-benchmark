/* 用标准 C 库顶替 RT-Thread klibc 的字符串实现（基准只关心算法） */
#ifndef RT_SHIM_KLIB_STRING_H
#define RT_SHIM_KLIB_STRING_H
#include <string.h>

#ifndef rt_memcpy
#define rt_memcpy  memcpy
#endif
#ifndef rt_memset
#define rt_memset  memset
#endif
#ifndef rt_memcmp
#define rt_memcmp  memcmp
#endif
#ifndef rt_memmove
#define rt_memmove memmove
#endif
#ifndef rt_strlen
#define rt_strlen  strlen
#endif
#ifndef rt_strcmp
#define rt_strcmp  strcmp
#endif
#ifndef rt_strncmp
#define rt_strncmp strncmp
#endif
#ifndef rt_strncpy
#define rt_strncpy strncpy
#endif
#ifndef rt_strcpy
#define rt_strcpy  strcpy
#endif
#endif
