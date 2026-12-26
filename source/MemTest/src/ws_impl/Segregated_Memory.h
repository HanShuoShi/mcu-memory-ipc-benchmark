#ifndef SEGREGATED_MEMORY_H
#define SEGREGATED_MEMORY_H

#include<stdbool.h>

#ifndef NULL
#define NULL ((void*)0)
#endif

//可修改的内存对齐字节数(2的指数倍大小)
#define Offset_Byte   8

//块大小低3位保留，用其中的低2位做标志位
#define BLOCK_USED      0x01u
#define BLOCK_PREV_USED 0x02u

typedef unsigned char Byte;

typedef unsigned int UINT_L;

typedef struct Heap_Control Heap_Control;//堆控制块(内部结构定义在.c中)

typedef Heap_Control* My_Heap;

//整堆自检的错误码
enum Heap_Error
{
	HEAP_OK = 0, HEAP_UNINIT = 1, HEAP_BAD_ADDR = 2, HEAP_BAD_SIZE = 3,
	HEAP_BAD_FOOT = 4, HEAP_BAD_PREV = 5, HEAP_ADJACENT_FREE = 6,
	HEAP_BAD_SENTINEL = 7, HEAP_BAD_LIST = 8, HEAP_SUM_MISMATCH = 9,
	HEAP_COUNT_MISMATCH = 10
};

// ---------------------------------------------外部接口函数

//内存段起点会向上对齐到Offset_Byte；长度需要容纳控制块、索引数组、一个空闲块和尾部哨兵块
//(1KB以上的内存段才建议使用，控制块与索引数组约占1~3KB)
extern My_Heap Init_Heap(void* start_addr, UINT_L length, void (*Lock_State)(void), void (*Unlock_State)(void));//初始化内存管理器
extern void Uninit_Heap(My_Heap heap);//反初始化内存管理器

extern void* My_malloc(My_Heap heap, UINT_L size);//申请内存
extern void My_free(My_Heap heap, void* addr);//释放内存
extern void* My_realloc(My_Heap heap, void* addr, UINT_L size);//重新分配内存
extern void* My_calloc(My_Heap heap, UINT_L num, UINT_L size);//申请内存并清零

extern void* My_malloc_Safe(My_Heap heap, UINT_L size);//申请内存(线程安全)
extern void My_free_Safe(My_Heap heap, void* addr);//释放内存(线程安全)
extern void* My_realloc_Safe(My_Heap heap, void* addr, UINT_L size);//重新分配内存(线程安全)
extern void* My_calloc_Safe(My_Heap heap, UINT_L num, UINT_L size);//申请并清零(线程安全)

extern UINT_L Get_Heap_Overhead(My_Heap heap);//获取管理结构与哨兵块占用的字节
extern UINT_L Get_Current_Total(My_Heap heap);//获取管理的总字节
extern UINT_L Get_Current_Available(My_Heap heap);//获取当前可用字节
extern UINT_L Get_Current_Used(My_Heap heap);//获取当前已使用字节
extern UINT_L Get_Current_Block_Size(My_Heap heap, void* addr);//获取用户块可用字节
extern UINT_L Get_Current_Node_Count(My_Heap heap);//获取当前空闲块数量
extern UINT_L Get_Current_Max_Node(My_Heap heap);//获取当前最大空闲块
extern UINT_L Get_Current_Min_Node(My_Heap heap);//获取当前最小空闲块
extern UINT_L Check_Control_Data(My_Heap heap, void* addr);//检查单块控制信息
extern UINT_L Check_Heap(My_Heap heap, void** Error_Addr);//整堆自检，返回错误码

extern void Memory_Reset(void* addr, UINT_L Length);//内存重置(清零)
extern void* Mem_Copy(void* Goal, const void* Origin, UINT_L Length);//内存拷贝(支持重叠)

#endif
