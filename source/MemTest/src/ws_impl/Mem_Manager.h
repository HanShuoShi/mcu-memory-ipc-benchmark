#ifndef MEM_MANAGER_H
#define MEM_MANAGER_H

#include<stdbool.h>
#include<stddef.h>

#include"Slab_Cache.h"

/*
*内存管理门面：小块走 Slab 缓存，大块走伙伴系统
*1. 64 个尺寸类：16/32/48/.../1024(步长 16)，超过 1024 的请求直接交给伙伴堆；
*2. 返回给用户的指针前面固定有 16 字节头：
*   小块是 Slab 对象头(魔数 + 缓存指针)，大块是伙伴块头(魔数 + 申请长度)；
*3. 因此 Mem_free 只需要看指针前 16 字节就能判断来源，调用方不用传大小；
*4. 小块不会在每次释放时还给伙伴堆，用 Mem_Trim 集中归还空页，避免频繁分裂/合并；
*5. 线程安全由 Init 注入的锁回调提供，_Safe 只是加锁薄壳。
*/

#define MEM_SMALL_MAX     1024u//最大的尺寸类
#define MEM_CLASS_COUNT   64u//尺寸类数量(16..1024，步长 16)
#define MEM_SLAB_BYTES    8192u//每个 Slab 页字节数

typedef struct Mem_Manager Mem_Manager;//管理器控制块(内部结构定义在.c中)
typedef Mem_Manager* My_Mem;

//自检错误码
enum Mem_Error
{
	MEM_OK = 0, MEM_BAD_ARG = 1, MEM_BAD_STATE = 2, MEM_BAD_CACHE = 3,
	MEM_BUDDY_ERROR = 4, MEM_SLAB_ERROR = 5
};

// ---------------------------------------------外部接口函数

extern My_Mem Init_Mem(void* start_addr, size_t length, void (*Lock_State)(void), void (*Unlock_State)(void));//初始化内存管理器
extern void Uninit_Mem(My_Mem mem);//反初始化并把内存段还给调用者

extern void* Mem_malloc(My_Mem mem, size_t size);//申请内存
extern bool Mem_free(My_Mem mem, void* addr);//释放内存
extern void* Mem_realloc(My_Mem mem, void* addr, size_t size);//重新分配内存
extern void* Mem_calloc(My_Mem mem, size_t num, size_t size);//申请并清零

extern void* Mem_malloc_Safe(My_Mem mem, size_t size);//申请内存(线程安全)
extern bool Mem_free_Safe(My_Mem mem, void* addr);//释放内存(线程安全)
extern void* Mem_realloc_Safe(My_Mem mem, void* addr, size_t size);//重新分配内存(线程安全)
extern void* Mem_calloc_Safe(My_Mem mem, size_t num, size_t size);//申请并清零(线程安全)

extern size_t Mem_Block_Size(My_Mem mem, void* addr);//获取用户块可用字节
extern size_t Get_Mem_Total(My_Mem mem);//获取堆区总字节
extern size_t Get_Mem_Used(My_Mem mem);//获取已分配块字节(含块头)
extern size_t Get_Mem_Available(My_Mem mem);//获取剩余可用字节
extern size_t Get_Mem_Overhead(My_Mem mem);//获取内存段中未被伙伴堆管理的字节(伙伴堆控制块/对齐/尾部)
extern size_t Get_Mem_Small_Used(My_Mem mem);//获取小块活动对象占用的字节
extern size_t Get_Mem_Small_Count(My_Mem mem);//获取小块活动对象数量
extern size_t Get_Mem_Page_Count(My_Mem mem);//获取 Slab 页总数
extern size_t Get_Mem_Class_Size(My_Mem mem, unsigned int index);//获取第 index 个尺寸类的字节数

extern size_t Mem_Trim(My_Mem mem);//归还所有小块缓存的空页，返回归还字节数
extern size_t Mem_Trim_Safe(My_Mem mem);//归还空页(线程安全)
extern size_t Check_Mem(My_Mem mem, void** Error_Addr);//整管理器自检

extern void* Mem_Copy(void* Goal, const void* Origin, size_t Length);//内存拷贝(支持重叠)
extern void Mem_Reset(void* addr, size_t Length);//内存清零

#endif
