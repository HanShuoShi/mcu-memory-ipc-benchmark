/* MinGW 没有 sys/errno.h，转接标准 errno.h */
#ifndef RT_SHIM_SYS_ERRNO_H
#define RT_SHIM_SYS_ERRNO_H
#include <errno.h>
#endif
