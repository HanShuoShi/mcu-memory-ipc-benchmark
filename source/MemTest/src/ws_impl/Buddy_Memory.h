#ifndef BUDDY_MEMORY_H
#define BUDDY_MEMORY_H

#include<stdbool.h>
#include<stddef.h>
#include<stdint.h>

#ifndef NULL
#define NULL ((void*)0)
#endif

/*
*伙伴系统(Buddy System)页块分配器
*设计约定：
*1. 只管理调用者给出的一段连续内存，不调用 malloc/free；
*2. 内存段起点向上对齐到 32 字节，剩余空间先按 32 字节取整，再切成若干 2 的幂分区(伙伴森林)，
*   这样即使内存段不是 2 的幂也能全部用上，不会只取最大的一块而浪费尾部；
*3. 最小块 32 字节(16 字节块头 + 16 字节空闲链表节点)，块大小按 2 倍递增；
*4. 每个块的块头有 16 字节，用户指针 = 块头 + 16，故返回地址 16 字节对齐；
*5. 合并时用「相对堆起点的偏移异或块大小」直接算出伙伴地址，不需要额外索引表。
*/

#define BUDDY_MIN_BLOCK   32u//最小块字节数
#define BUDDY_HEAD_SIZE   16u//块头字节数(用户指针 = 块头 + 16)
#define BUDDY_ALIGN       16u//返回给用户的地址对齐字节数
#if SIZE_MAX > 0xFFFFFFFFu
#define BUDDY_MAX_ORDER   28u//最大阶，32 << 28 = 8GB(x64)
#else
#define BUDDY_MAX_ORDER   24u//最大阶，32 << 24 = 512MB(32 位 size_t)
#endif
#define BUDDY_MAX_ZONE    32u//最多切成多少个 2 的幂分区(够覆盖最大堆区的二进制位)

typedef unsigned char Mem_Byte;//字节类型(避免与参考代码里的 Byte 冲突)

typedef struct Buddy_Heap Buddy_Heap;//堆控制块(内部结构定义在.c中)
typedef Buddy_Heap* My_Buddy;

//整堆自检错误码
enum Buddy_Error
{
	BUDDY_OK = 0, BUDDY_BAD_ARG = 1, BUDDY_BAD_STATE = 2, BUDDY_BAD_ADDR = 3,
	BUDDY_BAD_HEAD = 4, BUDDY_BAD_ORDER = 5, BUDDY_BAD_LIST = 6,
	BUDDY_ADJACENT_FREE = 7, BUDDY_SUM_MISMATCH = 8, BUDDY_COUNT_MISMATCH = 9
};

// ---------------------------------------------外部接口函数

//初始化伙伴堆：start_addr 为内存段起点，length 为字节数，锁函数可以都传 NULL
extern My_Buddy Init_Buddy(void* start_addr, size_t length, void (*Lock_State)(void), void (*Unlock_State)(void));//初始化内存管理器
extern void Uninit_Buddy(My_Buddy heap);//反初始化(只清控制块标记，不释放内存段)

extern void* Buddy_malloc(My_Buddy heap, size_t size);//申请内存
extern bool Buddy_free(My_Buddy heap, void* addr);//释放内存
extern void* Buddy_realloc(My_Buddy heap, void* addr, size_t size);//重新分配内存
extern void* Buddy_calloc(My_Buddy heap, size_t num, size_t size);//申请并清零
extern void* Buddy_Alloc_Order(My_Buddy heap, unsigned int order);//按阶申请整块(供上层对象缓存使用)

extern void* Buddy_malloc_Safe(My_Buddy heap, size_t size);//申请内存(线程安全)
extern bool Buddy_free_Safe(My_Buddy heap, void* addr);//释放内存(线程安全)
extern void* Buddy_realloc_Safe(My_Buddy heap, void* addr, size_t size);//重新分配内存(线程安全)
extern void* Buddy_calloc_Safe(My_Buddy heap, size_t num, size_t size);//申请并清零(线程安全)

extern size_t Get_Buddy_Total(My_Buddy heap);//获取堆区总字节
extern size_t Get_Buddy_Used(My_Buddy heap);//获取已分配块字节(含块头)
extern size_t Get_Buddy_Available(My_Buddy heap);//获取剩余可用字节
extern size_t Get_Buddy_Overhead(My_Buddy heap);//获取控制在内存段里额外占用的字节
extern size_t Get_Buddy_Block_Size(My_Buddy heap, void* addr);//获取用户块可用字节
extern size_t Get_Buddy_Free_Count(My_Buddy heap);//获取当前空闲块数量
extern size_t Get_Buddy_Alloc_Count(My_Buddy heap);//获取当前活动分配数量
extern size_t Get_Buddy_Max_Free(My_Buddy heap);//获取最大空闲块可用字节
extern size_t Get_Buddy_Min_Free(My_Buddy heap);//获取最小空闲块可用字节
extern size_t Get_Buddy_Max_Used(My_Buddy heap);//获取历史峰值已用字节

extern Mem_Byte* Get_Buddy_Base(My_Buddy heap);//获取堆区起点(块地址计算的基准)
extern size_t Get_Buddy_Size(My_Buddy heap);//获取堆区总字节(所有分区之和)
extern unsigned int Get_Buddy_Max_Order(My_Buddy heap);//获取最大阶
extern unsigned int Get_Buddy_Order_For_Size(My_Buddy heap, size_t bytes);//获取能容纳 bytes 的最小阶
extern size_t Get_Buddy_Order_Size(My_Buddy heap, unsigned int order);//获取某阶的块字节数

extern void Buddy_Lock(My_Buddy heap);//加锁(分层模块借用堆锁)
extern void Buddy_Unlock(My_Buddy heap);//解锁

extern size_t Check_Buddy(My_Buddy heap, void** Error_Addr);//整堆自检，返回错误码

#endif
