#ifndef RTTHREAD_MEM_H
#define RTTHREAD_MEM_H

#ifndef NULL
#define NULL ((void*)0)
#endif

/*
*RT-Thread small memory(rt_malloc/rt_free 默认使用的内存管理)等价移植
*
*块头 12B(magic / used / next / prev 偏移)，块与块在物理上首尾相接，
*每次分配都从堆首线性扫描，首次适配 + 前后合并；realloc 可以吞并后一个
*空闲块原地扩容。按 RT-Thread 默认的 RT_ALIGN_SIZE = 4 对齐，块偏移用
*32 位，因此单个内存段上限 4GB。
*
*算法与 rt-thread/src/mem.c 一致，仅把全局堆换成 Init 传入的内存段。
*/

extern void Rt_Smem_Init(void* start_addr, unsigned int length);//初始化内存段
extern void* Rt_Smem_Malloc(unsigned int size);//申请内存
extern void Rt_Smem_Free(void* addr);//释放内存
extern void* Rt_Smem_Realloc(void* addr, unsigned int size);//重新分配
extern unsigned int Rt_Smem_Available(void);//当前可用字节
extern unsigned int Rt_Smem_Total(void);//内存段总字节

#endif
