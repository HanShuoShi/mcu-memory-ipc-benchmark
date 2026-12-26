#ifndef CHAIN_MANAGEMENT_H
#define CHAIN_MANAGEMENT_H

#ifndef NULL
#define NULL ((void*)0)
#endif

/*
 *Chain_Management：主链/次链/等链三级索引的变长内存分配器
 *
 *实现要点：
 *  - 物理块首尾相接，块尾存本块块首指针，free 前后合并 O(1)；
 *  - 主链按桶基址升序，次链按块长度降序，等链串同尺寸块；
 *  - 大堆桶宽 64 B，小堆自适应；realloc 搬移使用本文件的 Memcpy_s。
 *
 *公开 API、块头布局、容量/碎片语义与旧版一致；无 libc/OS 依赖。
 */

//内存对齐的字节大小(2的指数倍大小)
#define OFFSET_BYTE 8

/*
 *桶宽调优参数
 *
 *次链索引使用块长度的低 CHAIN_BUCKET_SHIFT 位做桶内下标：
 *  - 大堆(Sum_Length >= CHAIN_LARGE_HEAP)固定 4 位，桶宽 16 个块单位 = 128 B；
 *  - 小堆继续用 Init_malloc 里的自适应位宽（约 256~512 B 桶）。
 *512KB~2GB 实测：512KB 保持小堆自适应略优；4MB~2GB 用 128B 桶
 *比 64B 桶 mix 快 6%~24%，容量/碎片不变。
 *可在编译时覆盖这两个宏做实验。
 */
#ifndef CHAIN_BUCKET_SHIFT
#define CHAIN_BUCKET_SHIFT 4u
#endif

#ifndef CHAIN_LARGE_HEAP
#define CHAIN_LARGE_HEAP   ((2u * 1024u * 1024u) - 8192u)
#endif

typedef unsigned int UINT_L;

typedef unsigned char Byte;

typedef struct Memory_Block Memory_Block;

//整堆自检的错误码
enum Chain_Error
{
	CHAIN_OK = 0, CHAIN_UNINIT = 1, CHAIN_BAD_SIZE = 2, CHAIN_BAD_FOOT = 3,
	CHAIN_ADJACENT_FREE = 4, CHAIN_BAD_MAIN = 5, CHAIN_BAD_SECOND = 6,
	CHAIN_BAD_EQUAL = 7, CHAIN_BAD_NODE = 8, CHAIN_SUM_MISMATCH = 9,
	CHAIN_COUNT_MISMATCH = 10
};

// ---------------------------------------------外部接口函数

//内存段起点会向上对齐到 OFFSET_BYTE，长度需要容纳控制块和一个最小空闲块
extern Byte Init_malloc(void* start_addr, UINT_L Length, void (*Lock_State)(void), void (*Unlock_State)(void));//初始化内存池

extern void* My_malloc(UINT_L Length);//申请内存

extern void* My_realloc(void* ptr, UINT_L Length);//重新分配：ptr==NULL 等价 malloc；Length==0 释放并返回 NULL；搬移用 Memcpy_s

extern void My_free(void* addr);//释放内存

extern void UnInit_malloc(void);//反初始化内存池

extern UINT_L Get_Current_Block_size(void);//获取内存池管理的总字节

extern UINT_L Get_Current_Available(void);//获取当前可用字节

extern UINT_L Get_Total_Length(void);//获取内存池交给用户的总字节

extern UINT_L Get_Used_MemLen(void);//获取已使用字节

extern UINT_L Get_Current_Max_Len(void);//获取当前最大空闲块字节

extern UINT_L Get_Current_Min_Len(void);//获取当前最小空闲块字节

extern UINT_L Get_Current_ListNode(void);//获取当前空闲块数量

extern UINT_L Get_Current_MemLen(void* addr);//获取动态内存的可用字节

extern UINT_L Check_Control_Data(void* addr);//检查单块控制信息(尾部边界标记)

extern UINT_L Check_Chain_List(void** Error_Addr);//整堆自检，返回错误码

extern void* My_malloc_Safe(UINT_L size);//线程安全的内存申请

extern void My_free_Safe(void* addr);//线程安全的内存释放

extern void* My_realloc_Safe(void* ptr, UINT_L Length);//线程安全的内存重新分配

extern void Memory_Reset(void* addr, UINT_L Length);//内存重置(清零)

extern void* Memcpy_s(void* destinction, void* orignal, UINT_L Length);//内存拷贝(支持重叠区间；My_realloc 搬移也复用它)

#endif
