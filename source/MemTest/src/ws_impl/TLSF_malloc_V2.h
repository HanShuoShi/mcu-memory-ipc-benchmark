#ifndef TLSF_H

#define TLSF_H

#include <stdint.h>

#define BIT_SIZE_CONFIG  16

/* 默认按目标平台指针宽度选择；也可以在编译命令里 -DCONFIG_SYSTEM_BIT=32/64 覆盖。 */
#ifndef CONFIG_SYSTEM_BIT

#if UINTPTR_MAX > 0xFFFFFFFFu

#define CONFIG_SYSTEM_BIT 64

#else

#define CONFIG_SYSTEM_BIT 32

#endif

#endif

#if BIT_SIZE_CONFIG <= CONFIG_SYSTEM_BIT

typedef unsigned char BYTE;

typedef unsigned char UINT_8;

typedef unsigned short UINT_16;

typedef unsigned int UINT_32;

typedef unsigned long long UINT_64;

#if CONFIG_SYSTEM_BIT == 16

typedef UINT_16 Base_Type;

#define CLZ(x) __builtin_clz(x) 

#define FFS(x) __builtin_ffs(x)

#elif CONFIG_SYSTEM_BIT == 32	

typedef UINT_32 Base_Type;

#define CLZ(x) __builtin_clz(x) 

#define FFS(x) __builtin_ffs(x)

#elif CONFIG_SYSTEM_BIT == 64

typedef UINT_64 Base_Type;

#define CLZ(x) __builtin_clzll(x) 

#define FFS(x) __builtin_ffsll(x)

#endif

#define FREE_LIST_SIZE (sizeof(Base_Type)<<3)

/* 二级索引固定为 BIT_SIZE_CONFIG 位，编译期折叠成常量移位/掩码。 */
#if BIT_SIZE_CONFIG == 8

#define TLSF_SL_LOG2 3

#elif BIT_SIZE_CONFIG == 16

#define TLSF_SL_LOG2 4

#elif BIT_SIZE_CONFIG == 32

#define TLSF_SL_LOG2 5

#else

#error "BIT_SIZE_CONFIG must be 8, 16 or 32"

#endif

#define TLSF_SL_COUNT (1 << TLSF_SL_LOG2)

#define TLSF_SL_MASK  (TLSF_SL_COUNT - 1)

#ifndef NULL

#define NULL ((void*)0)

#endif

#if BIT_SIZE_CONFIG==8

typedef UINT_8	TPED_BIT;

#elif BIT_SIZE_CONFIG==16

typedef UINT_16	TPED_BIT;

#elif BIT_SIZE_CONFIG==32

typedef UINT_32	TPED_BIT;

#endif

typedef struct Base_Node
{
	struct
	{
		Base_Type Block_Size : (sizeof(Base_Type) << 3) - 1;
		Base_Type Used_flag : 1;
	};
	void* Pre_addr;
}Base_Node;

typedef struct List_Node
{
	Base_Node Base;
	struct List_Node* Prev;
	struct List_Node* Next;
}List_Node;

typedef struct Memory_Head
{
	Base_Type Total_Size;//管理的内存总大小
	Base_Type Available_Size;//当前可用的内存大小
	Base_Type Map_unit_size;//位图单元大小，单位是字节（保留字段，恒为 TLSF_SL_LOG2）
	Base_Type Align_Byte;//对齐字节
	Base_Type Align_Mask;//对齐掩码，Init 时预计算
	Base_Type Overhead;//块头对齐后的字节数，Init 时预计算
	Base_Type Min_Block;//最小块大小，Init 时预计算
	void* End_Addr_Node;//尾部哨兵块地址
	Base_Type Index_bit;//一级位图索引
	TPED_BIT Map_bit[FREE_LIST_SIZE];//二级位图索引
	List_Node* Free_List_Head[FREE_LIST_SIZE][TLSF_SL_COUNT];//TLSF数组，其中TPED_BIT类型的字节长度控制着二级索引的长度
	void (*Lock)(void);//锁函数指针
	void (*Unlock)(void);//解锁函数指针s
}Memory_Head;

//函数声明实现
static inline int Get_highest_bit_position(Base_Type x);

static int Find_Block(Memory_Head* Head, Base_Type Index_len, Base_Type x);

static inline Base_Type Change_Index(Base_Type size, int Position_bit);

static inline Base_Type Align_Index(Base_Type size);

static void Add_Node(Memory_Head* Head, List_Node* Node);

static List_Node* Take_Out_Node(Memory_Head* Head, Base_Type Index);

static void Delete_Node(Memory_Head* Head, List_Node* Node);

static void* Partition_Node(Memory_Head* Head, void* addr, Base_Type size);

static void Merge_Node(Memory_Head* Head, void* addr);

extern Base_Type Init_TLSF(Memory_Head* Head, void* Memory_addr, Base_Type Memory_size, Base_Type Align_Byte, void (*Lock)(void), void (*Unlock)(void));

extern void* TLSF_malloc(Memory_Head* Head, Base_Type size);

extern void TLSF_free(Memory_Head* Head, void* addr);

extern void* TLSF_realloc(Memory_Head* Head, void* addr, Base_Type size);

extern void* TLSF_calloc(Memory_Head* Head, Base_Type num, Base_Type size);

extern void* TLSF_malloc_Safe(Memory_Head* Head, Base_Type size);

extern void TLSF_free_Safe(Memory_Head* Head, void* addr);

extern void* TLSF_realloc_Safe(Memory_Head* Head, void* addr, Base_Type size);

extern void* TLSF_calloc_Safe(Memory_Head* Head, Base_Type num, Base_Type size);

extern void Memory_Reset(void* addr, Base_Type Length);

extern void* Memcpy_s(void* destinction, void* orignal, Base_Type Length);

extern Base_Type Extend_Memory_Space(Memory_Head* Head, Base_Type size);

extern Base_Type Shrinkage_Memory(Memory_Head* Head, Base_Type Block_num, Base_Type Block_size);

extern Base_Type Get_Head_Total(Memory_Head* Head);

extern Base_Type Get_Current_Available(Memory_Head* Head);

extern Base_Type Get_Node_Size(Memory_Head* Head, void* addr);

#endif

#endif
