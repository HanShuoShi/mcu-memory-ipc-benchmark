#ifndef SLAB_CACHE_H
#define SLAB_CACHE_H

#include<stdbool.h>
#include<stddef.h>
#include<stdint.h>

#include"Buddy_Memory.h"

/*
*Slab 对象缓存：把伙伴堆分配的一整块内存切成若干等长对象
*1. 缓存(cache)只负责一种对象大小，创建时向伙伴堆申请控制块；
*2. 每个 slab 页开头是页描述(按 16 字节对齐，x64 下占 64 字节)，剩余空间按「16 字节对象头 + 对象体」切成等长槽位；
*3. 分配/释放都是 O(1)：只做空闲链表头插、尾摘；
*4. slab 分三条链表：Empty(全空)、Partial(部分使用)、Full(全满)；
*5. 归还内存用 Slab_Trim，把 Empty 页还给伙伴堆；Uninit 则把三条链表全部归还。
*/

#define SLAB_DEFAULT_BYTES  8192u//默认每页字节数
#define SLAB_MAX_CAPACITY   4096u//单页最多对象数(限制自检位图大小)
#define SLAB_MAX_OBJECT     1048576u//单个对象体最大字节数
#define SLAB_OBJECT_MAGIC   ((uint64_t)0x5AB0B1ECu)//活动对象头标记(上层据此区分小块/大块)

typedef struct Slab_Cache Slab_Cache;//缓存控制块(内部结构定义在.c中)
typedef Slab_Cache* My_Slab;

//自检错误码
enum Slab_Error
{
	SLAB_OK = 0, SLAB_BAD_ARG = 1, SLAB_BAD_STATE = 2, SLAB_BAD_ADDR = 3,
	SLAB_BAD_HEAD = 4, SLAB_BAD_LIST = 5, SLAB_BAD_OBJECT = 6,
	SLAB_COUNT_MISMATCH = 7
};

// ---------------------------------------------外部接口函数

//创建对象缓存：object_size 为对象体字节数，slab_size 为每页字节数(传 0 用默认 8KB)
extern My_Slab Init_Slab(My_Buddy heap, size_t object_size, size_t slab_size);//初始化对象缓存
extern void Uninit_Slab(My_Slab cache);//销毁缓存并把所有页还给伙伴堆

extern void* Slab_Alloc(My_Slab cache);//申请一个对象
extern bool Slab_Free(My_Slab cache, void* object);//释放一个对象
extern size_t Slab_Trim(My_Slab cache);//归还所有空页，返回归还字节数

extern void* Slab_Alloc_Safe(My_Slab cache);//申请一个对象(线程安全)
extern bool Slab_Free_Safe(My_Slab cache, void* object);//释放一个对象(线程安全)
extern size_t Slab_Trim_Safe(My_Slab cache);//归还空页(线程安全)

extern size_t Get_Slab_Object_Size(My_Slab cache);//获取对象体字节数
extern size_t Get_Slab_Stride(My_Slab cache);//获取单个槽位总字节(含对象头)
extern size_t Get_Slab_Capacity(My_Slab cache);//获取每页对象数
extern size_t Get_Slab_Block_Size(My_Slab cache);//获取每页字节数
extern size_t Get_Slab_Used_Count(My_Slab cache);//获取当前活动对象数
extern size_t Get_Slab_Free_Count(My_Slab cache);//获取当前空闲对象数
extern size_t Get_Slab_Page_Count(My_Slab cache);//获取当前页数

extern size_t Check_Slab(My_Slab cache, void** Error_Addr);//整缓存自检

#endif
