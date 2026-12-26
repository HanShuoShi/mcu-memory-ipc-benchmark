/* 最小 rtconfig.h：只为在宿主上编译 rt-thread/src/mem.c（small memory）
 * 取值与 RT-Thread 默认 BSP 一致：RT_ALIGN_SIZE=4、启用 RT_USING_SMALL_MEM。 */
#ifndef RT_CONFIG_H__
#define RT_CONFIG_H__

#define RT_NAME_MAX                 8
#define RT_ALIGN_SIZE               4
#define RT_THREAD_PRIORITY_MAX      32
#define RT_TICK_PER_SECOND          1000

#define RT_USING_LIBC
#define RT_USING_SMALL_MEM
#define RT_USING_SMALL_MEM_AS_HEAP
#define RT_USING_HEAP
#define RT_USING_DEVICE
#define RT_USING_OBJECT_SYSTEM

/* 断言在基准里不参与测量 */
#ifndef RT_ASSERT
#define RT_ASSERT(EX)
#endif
#endif
