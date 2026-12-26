#ifndef RB_TREE_MEMORY_H
#define RB_TREE_MEMORY_H

#ifndef NULL
#define NULL ((void*)0)
#endif

//可修改的内存对齐数（2的指数倍）
#define Offset_Byte   8

typedef unsigned char Byte;

typedef unsigned int UINT_L;

/*
 *RB_Tree_Memory 的公开契约
 *
 *名称中的 RB 是历史命名（V1/V2 曾用红黑树做尺寸索引）。
 *V3/V4 起热路径只使用位图尺寸类 + 同尺寸双向空闲链：
 *512 个精确小类 + 64 个大对象类，分配/释放/重分配都不再访问树。
 *块头也同步精简（x64 由 40B 降到 24B，用户指针偏移仍为 8B）。
 *
 *除移除仅用于自检的 RB_Rebuild_All() 外，公开 API 与分配语义保持不变；
 *容量/碎片指标会随块头缩小而改善。
 */

// ---------------------------------------------外部接口函数

extern Byte Init_malloc(void* start_addr, UINT_L length, void (*Lock_State)(void), void (*Unlock_State)(void));//初始化内存管理器

extern void Uninit_Memory(void);//反初始化内存管理器

extern void* My_malloc(UINT_L size);//申请内存

extern void My_free(void* addr);//释放内存

extern void* My_realloc(void* ptr, UINT_L Length);//重新分配内存

extern UINT_L Get_Current_Available(void);//获取当前可用内存大小

extern UINT_L Get_Current_Total(void);//获取当前总内存大小

extern UINT_L Get_Current_Block_Size(void* addr);//获取当前内存块大小

extern UINT_L Get_Current_Node_Count(void);//获取当前内存块节点数量

extern UINT_L Get_Current_Max_Node(void);//获取当前内存块节点最大值

extern UINT_L Get_Current_Min_Node(void);//获取当前内存块节点最小值

extern UINT_L Check_Control_Data(void* addr);//检查控制块数据完整性

extern void* My_malloc_Safe(UINT_L size);//申请内存（线程安全）

extern void My_free_Safe(void* addr);//释放内存（线程安全）

extern void* My_realloc_Safe(void* ptr, UINT_L Length);//重新分配内存（线程安全）

extern void Memory_Reset(void* addr, UINT_L Length);//内存重置

extern void* Memcpy_s(void* destinction, void* orignal, UINT_L Length);//安全内存拷贝

#endif
