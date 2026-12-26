#ifndef HALF_FIT_H

#define HALF_FIT_H

#ifndef NULL

#define NULL ((void*)0)

#endif

/*
*Half-Fit 动态内存分配器（Takeshi Ogasawara, 1995）的 MCU 通用实现
*
*核心思想：
* 1. 空闲块按“2 的幂区间”分级：大小在 [2^i, 2^(i+1)) 的块挂到第 i 条空闲链；
* 2. 请求大小先加上块头并对齐，再取“不小于它的最小 2 的幂”作为目标级别；
*    实际分配尺寸也向上取整到该级别基值（2^cls），这样同一尺寸释放后仍落在
*    同一级别，下一次同尺寸请求可以直接复用；目标级别里的任意空闲块都必然
*    装得下请求，不需要在链表里查找；
* 3. 一条 32 位位图标记非空级别，CLZ/CTZ 一次定位，申请与释放均为 O(1)；
* 4. 释放时用块头的 Prev_Size 与下一块头做前后合并，合并后按新大小重新入链；
* 5. 允许“不完全利用（incomplete memory use）”：级别 j 的块只保证服务
*    2^j 以内的请求，超出部分可能长期闲置——这是换取常数时间、不搜索的代价。
*
*本实现的可移植性取舍：
* - 原论文在 32 KB 池里用 10 位相对地址把 Prev/Next/Size/Flag 压进 4 B 块头；
*   本实现要支持任意地址、任意长度（最大 4 GB），改为 8 B 块头：
*   Prev_Size（4 B）+ Size_Flag（4 B）。用户指针 = 块头 + 8，因此天然 8 B 对齐；
* - 空闲链表节点用 32 位相对偏移（0 表示空）；每个句柄对应一段连续内存，
* - 不调用 malloc/free/memcpy/memset，全部由调用者给的内存段和本文件的循环完成；
*   多段/不连续内存请分别 Init，得到多个句柄；句柄之间互不共享全局状态。
*
*三条必须成立的不变量（Check_HalfFit 逐条校验）：
* 1. 每个块的 Size_Flag 低 3 位是标志，其余位是块总字节，且为 8 的倍数；
* 2. 每个块的 Prev_Size 等于前一个物理块的总字节（首块为 0），
*    下一块的 Prev_Size 也等于本块总字节；尾哨兵的 Prev_Size 等于最后一块；
* 3. 不存在相邻的两个空闲块；每个空闲块都挂在其 floor(log2(Size)) 级别的
*    双向链表上，且位图的置位与链表非空一一对应。
*/

//内存对齐的字节大小(2 的指数倍大小)
#define HF_ALIGN_BYTE   8u

//每个块的块头字节数：Prev_Size + Size_Flag
#define HF_BLOCK_HEAD   8u

//最小块：块头 8 B + 空闲链表节点 8 B
#define HF_MIN_BLOCK    16u

//级别数量与最小级别：16 B 对应 2^4
#define HF_CLASS_COUNT  32u

#define HF_CLASS_MIN    4u

//块大小字段的掩码：低 3 位保留给标志
#define HF_SIZE_MASK    0xFFFFFFF8u

//块状态标志
#define HF_USED         0x01u

//堆控制块魔数："HFIT"
#define HF_MAGIC        0x48464954u

typedef unsigned char Byte;

typedef unsigned int UINT_L;

typedef struct HalfFit_Control HalfFit_Control;

typedef HalfFit_Control* My_HalfFit;

//整堆自检的错误码
enum HalfFit_Error
{
	HALF_FIT_OK = 0, HALF_FIT_UNINIT = 1, HALF_FIT_BAD_ARG = 2,
	HALF_FIT_BAD_ADDR = 3, HALF_FIT_BAD_HEAD = 4, HALF_FIT_BAD_PREV = 5,
	HALF_FIT_ADJACENT_FREE = 6, HALF_FIT_BAD_LIST = 7,
	HALF_FIT_BAD_BITMAP = 8, HALF_FIT_SUM_MISMATCH = 9,
	HALF_FIT_COUNT_MISMATCH = 10
};

// ---------------------------------------------外部接口函数

//初始化内存段：成功返回堆句柄，失败返回 NULL
extern My_HalfFit Init_HalfFit(void* start_addr, UINT_L length, void (*Lock_State)(void), void (*Unlock_State)(void));

//反初始化：只清魔数与锁指针，不释放调用者的内存段
extern void Uninit_HalfFit(My_HalfFit heap);

//申请内存：成功返回 8 B 对齐的用户地址，失败返回 NULL
extern void* HalfFit_malloc(My_HalfFit heap, UINT_L size);

//释放内存：非法地址、重复释放、越界指针都直接忽略
extern void HalfFit_free(My_HalfFit heap, void* addr);

//重新分配：失败返回 NULL 且原块保持不变；size==0 等价 free
extern void* HalfFit_realloc(My_HalfFit heap, void* addr, UINT_L size);

//申请并清零：num*size 溢出返回 NULL
extern void* HalfFit_calloc(My_HalfFit heap, UINT_L num, UINT_L size);

//线程安全版本：锁回调为空时退化为不加锁，仍可工作
extern void* HalfFit_malloc_Safe(My_HalfFit heap, UINT_L size);

extern void HalfFit_free_Safe(My_HalfFit heap, void* addr);

extern void* HalfFit_realloc_Safe(My_HalfFit heap, void* addr, UINT_L size);

extern void* HalfFit_calloc_Safe(My_HalfFit heap, UINT_L num, UINT_L size);

// ---------------------------------------------统计接口

//可分配块区的总字节（不含控制块、对齐填充与尾哨兵）
extern UINT_L Get_HalfFit_Total(My_HalfFit heap);

//当前空闲块可给用户的字节总和（每块已扣 8 B 块头）
extern UINT_L Get_HalfFit_Available(My_HalfFit heap);

//当前已分配块的总字节（含块头，便于和 Available 对账）
extern UINT_L Get_HalfFit_Used(My_HalfFit heap);

//内存段中未被块区使用的字节（控制块、对齐、尾哨兵）
extern UINT_L Get_HalfFit_Overhead(My_HalfFit heap);

//获取 addr 所属块的可写字节；非法/未分配返回 0
extern UINT_L Get_HalfFit_Block_Size(My_HalfFit heap, void* addr);

//当前空闲块数量
extern UINT_L Get_HalfFit_Free_Count(My_HalfFit heap);

//当前最大空闲块可给用户的字节
extern UINT_L Get_HalfFit_Max_Free(My_HalfFit heap);

//当前最小空闲块可给用户的字节
extern UINT_L Get_HalfFit_Min_Free(My_HalfFit heap);

//历史峰值已分配块字节
extern UINT_L Get_HalfFit_Max_Used(My_HalfFit heap);

//整堆自检：返回错误码，Error_Addr 回传出错地址
extern UINT_L Check_HalfFit(My_HalfFit heap, void** Error_Addr);

// ---------------------------------------------内部工具（对调用者暴露为通用内存操作）

//内存清零：不依赖 libc
extern void HalfFit_Memset(void* addr, int value, UINT_L length);

//内存拷贝：支持重叠区间
extern void* HalfFit_Memcpy(void* goal, const void* origin, UINT_L length);

#endif
