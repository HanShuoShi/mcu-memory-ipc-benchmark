/* multi_heap.c 从 ESP-IDF 的 soc/esp_macros.h 取 MIN/MAX，这里补齐 */
#ifndef MH_COMPAT_H
#define MH_COMPAT_H
#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#endif
