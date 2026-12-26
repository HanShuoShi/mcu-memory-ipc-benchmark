#include"Segregated_Memory.h"
#include<stdint.h>

/*
*特点：不依赖任何库函数，用调用者提供的一段内存实现堆管理；
*
*优点：
* 1、两级索引 + 分级空闲链表，常规情况下一次索引定位就能完成分配；
* 2、块头尾双边界标记，前后合并均为O(1)，空闲块不会累积碎片；
* 3、按对齐字节切块，返回地址始终满足Offset_Byte对齐；
* 4、控制块自举在内存段首部，不需要额外申请管理结构；
* 5、索引级数随内存段大小自适应，小内存段不浪费控制块空间；
* 6、支持多线程锁机制（用户自定义锁函数），核心算法本身不加锁；
* 7、支持整堆自检，结构损坏时可以定位到出问题的块；
* 8、支持C99标准，除位扫描外无平台相关依赖；
* 9、接口与早期的内存管理器保持一致，可以直接替换。
*
*说明：同一层索引下的空闲链表长度通常很短，链表内按块大小逐个比较，
*      因此既保证「取出的块一定装得下」，又避免把刚好够用的块跳过。
*
*内存布局：
* [堆控制块][二级索引位图][空闲链表数组][空闲块 ...... ][哨兵块]
*
*块布局：
* [块头Info+Reserve][用户数据或空闲链表节点][尾部标记Size]
*/

#define HEAP_MAGIC 0x48454150UL//堆控制块有效标志("HEAP")

#define LIST_SL_BITS 4//二级索引位宽
#define LIST_SL_SUM  (1u << LIST_SL_BITS)//二级索引数量

#define BLOCK_SIZE_MASK (~(UINT_L)0x07)//块大小掩码，低3位保留

//空闲块链表节点，直接占用空闲块的数据区
typedef struct Free_Link
{
	struct Free_Link* Prev;//前一个空闲块
	struct Free_Link* Next;//后一个空闲块
}Free_Link;

//块头，用户数据从块头之后开始
typedef struct Block_Head
{
	volatile UINT_L Info;//块大小(低3位保留)与使用标志位
	UINT_L Reserve;//保留字段，保证数据区按Offset_Byte对齐；空闲时作为链表标记
}Block_Head;

//堆控制块(类型别名已在头文件给出，这里只定义结构体本身)
struct Heap_Control
{
	UINT_L Magic;//有效标志
	UINT_L Total_Size;//管理的块区总字节
	UINT_L Overhead;//管理结构与哨兵块占用的字节
	UINT_L Available_Size;//当前可用的块字节
	UINT_L Free_Sum;//当前空闲块数量
	UINT_L Align_Byte;//对齐字节
	UINT_L List_Sum;//一级索引数量(随内存段大小自适应)
	UINT_L List_Bit;//一级位图索引
	UINT_L* Map_Bit;//二级位图索引，长度List_Sum
	Free_Link** Free_List;//空闲链表，长度List_Sum * LIST_SL_SUM
	Byte* Start_Addr;//第一个块头的地址
	Byte* End_Addr;//尾部哨兵块地址
	void (*Lock_State)(void);//锁函数指针
	void (*Unlock_State)(void);//解锁函数指针
};

//只取地址低位做对齐判断，避免64位下指针被截断的告警
#define Pointer_Low(addr) ((UINT_L)(uintptr_t)(addr))

//向上取到对齐字节的整数倍
#define ALIGN_SIZE(size) (((size) + ((UINT_L)Offset_Byte - 1)) & ~((UINT_L)Offset_Byte - 1))
//取块大小(清掉标志位)
#define Get_Block_Size(Block) ((Block)->Info & BLOCK_SIZE_MASK)
//取后一个块
#define Get_Next_Block(Block) ((Block_Head*)((Byte*)(Block) + Get_Block_Size(Block)))
//取用户数据首地址
#define Get_Block_Data(Block) ((Byte*)(Block) + sizeof(Block_Head))
//取尾部标记地址
#define Get_Block_Foot(Block) ((UINT_L*)((Byte*)(Block) + Get_Block_Size(Block) - sizeof(UINT_L)))

//最小块字节数：块头 + 空闲链表节点 + 尾部标记
static const UINT_L BLOCK_Min_SIZE = ALIGN_SIZE(sizeof(Block_Head) + sizeof(Free_Link) + sizeof(UINT_L));

#if defined(__GNUC__) || defined(__clang__)

//硬件指令实现：返回最高位1的下标，x为0时返回-1
static inline int Get_highest_bit_position(UINT_L x)
{
	return x ? (int)((sizeof(UINT_L) << 3) - 1 - (UINT_L)__builtin_clz(x)) : -1;
}

//硬件指令实现：返回最低位1的下标，x为0时返回-1
static inline int Get_lowest_bit_position(UINT_L x)
{
	return __builtin_ffs((int)x) - 1;
}

#else

//软件实现：返回最高位1的下标，x为0时返回-1
static int Get_highest_bit_position(UINT_L x)
{
	int Position = (int)(sizeof(UINT_L) << 3) - 1;
	if (x == 0) return -1;
	while (Position > 0 && (x >> Position) == 0) Position--;
	return Position;
}

//软件实现：返回最低位1的下标，x为0时返回-1
static int Get_lowest_bit_position(UINT_L x)
{
	int Position = 0;
	if (x == 0) return -1;
	while ((x & 0x01u) == 0) x >>= 1, Position++;
	return Position;
}

#endif

//把块大小映射成空闲链表下标(一级下标 * 二级数量 + 二级下标)
static inline UINT_L Map_Index(UINT_L size)
{
	int Position_bit = Get_highest_bit_position(size);
	if (Position_bit < LIST_SL_BITS) Position_bit = LIST_SL_BITS;//小于二级索引范围的一律并入最小一级
	return ((UINT_L)Position_bit << LIST_SL_BITS) | (((size >> (Position_bit - LIST_SL_BITS)) ^ LIST_SL_SUM) & (LIST_SL_SUM - 1));
}

//把一个空闲块挂入分级空闲链表
static void Add_Node(My_Heap heap, Block_Head* Block)
{
	UINT_L Size = Get_Block_Size(Block);
	UINT_L Index = Map_Index(Size);
	UINT_L Level = Index >> LIST_SL_BITS, Unit = Index & (LIST_SL_SUM - 1);
	Free_Link* Node = (Free_Link*)Get_Block_Data(Block);
	Block->Info = Size | (Block->Info & BLOCK_PREV_USED);//清除使用标志，保留前块标志
	Block->Reserve = 1;//标记为已挂入空闲链表
	Node->Prev = NULL;
	Node->Next = heap->Free_List[Index];
	if (Node->Next != NULL) Node->Next->Prev = Node;
	heap->Free_List[Index] = Node;
	heap->Map_Bit[Level] |= (UINT_L)0x01 << Unit;
	heap->List_Bit |= (UINT_L)0x01 << Level;
	heap->Free_Sum++;//空闲块数量加一
}

//把一个空闲块从分级空闲链表中摘除
static void Delete_Node(My_Heap heap, Block_Head* Block)
{
	UINT_L Index = Map_Index(Get_Block_Size(Block));
	UINT_L Level = Index >> LIST_SL_BITS, Unit = Index & (LIST_SL_SUM - 1);
	Free_Link* Node = (Free_Link*)Get_Block_Data(Block);
	if (Node->Prev != NULL)
		Node->Prev->Next = Node->Next;
	else
		heap->Free_List[Index] = Node->Next;
	if (Node->Next != NULL) Node->Next->Prev = Node->Prev;
	if (heap->Free_List[Index] == NULL)
	{//本链表已空，清掉对应的二级和一级索引位
		heap->Map_Bit[Level] &= ~((UINT_L)0x01 << Unit);
		if (heap->Map_Bit[Level] == 0) heap->List_Bit &= ~((UINT_L)0x01 << Level);
	}
	Block->Reserve = 0;//标记为已离开空闲链表
	heap->Free_Sum--;//空闲块数量减一
}

//把指定块从链表中取出并标记为已使用
static Block_Head* Take_Block(My_Heap heap, Block_Head* Block)
{
	if (Block == NULL) return NULL;
	Delete_Node(heap, Block);
	Block->Info |= BLOCK_USED;//标记为已使用
	return Block;
}

//取出指定链表头的空闲块
static Block_Head* Take_Node(My_Heap heap, UINT_L Index)
{
	Free_Link* Node = heap->Free_List[Index];
	if (Node == NULL) return NULL;
	return Take_Block(heap, (Block_Head*)((Byte*)Node - sizeof(Block_Head)));
}

//在分级空闲链表中查找第一个装得下Need的块
static Block_Head* Find_Block(My_Heap heap, UINT_L Need)
{
	UINT_L Index = Map_Index(Need);
	UINT_L Level = Index >> LIST_SL_BITS;
	UINT_L Map = 0;
	if (Level >= heap->List_Sum) return NULL;
	Map = heap->Map_Bit[Level] & ((~(UINT_L)0x00) << (Index & (LIST_SL_SUM - 1)));
	while (Map != 0)
	{//同一层内逐个链表查找：同一条链表里的块不一定都够大
		UINT_L Current = (Level << LIST_SL_BITS) | (UINT_L)Get_lowest_bit_position(Map);
		Free_Link* Node = heap->Free_List[Current];
		while (Node != NULL)
		{
			Block_Head* Block = (Block_Head*)((Byte*)Node - sizeof(Block_Head));
			if (Get_Block_Size(Block) >= Need) return Take_Block(heap, Block);//找到足够大的块
			Node = Node->Next;
		}
		Map &= ~((UINT_L)0x01 << Get_lowest_bit_position(Map));//本链表全部不够大，跳过
	}
	if (Level + 1 >= heap->List_Sum) return NULL;
	Map = heap->List_Bit & ((~(UINT_L)0x00) << (Level + 1));
	if (Map == 0) return NULL;
	Level = (UINT_L)Get_lowest_bit_position(Map);//更高层链表里的块一定装得下，直接取链表头
	return Take_Node(heap, (Level << LIST_SL_BITS) | (UINT_L)Get_lowest_bit_position(heap->Map_Bit[Level]));
}

//把用户地址换算成块头，并校验块头块尾自洽；不合法返回NULL
static Block_Head* Get_Block_By_Data(My_Heap heap, void* addr)
{
	Block_Head* Block = NULL;
	UINT_L Size = 0;
	if (heap == NULL || heap->Magic != HEAP_MAGIC || addr == NULL) return NULL;
	if ((Byte*)addr < heap->Start_Addr + sizeof(Block_Head) || (Byte*)addr >= heap->End_Addr) return NULL;//地址不在块区
	if (Pointer_Low(addr) & (heap->Align_Byte - 1)) return NULL;//地址未对齐
	Block = (Block_Head*)((Byte*)addr - sizeof(Block_Head));
	if ((Block->Info & BLOCK_USED) == 0) return NULL;//重复释放或块已空闲
	Size = Get_Block_Size(Block);
	if (Size < BLOCK_Min_SIZE || (Size & ((UINT_L)Offset_Byte - 1))) return NULL;//块大小非法
	if ((Byte*)Block + Size > heap->End_Addr) return NULL;//块越过块区
	if (*Get_Block_Foot(Block) != Size) return NULL;//块头块尾不自洽，按非法地址处理
	return Block;
}

//初始化内存管理器
extern My_Heap Init_Heap(void* start_addr, UINT_L length, void (*Lock_State)(void), void (*Unlock_State)(void))
{//形参：1、内存段首地址； 2、内存段长度； 3、加锁函数； 4、解锁函数
	My_Heap heap = NULL;
	Byte* Start = (Byte*)start_addr;
	Block_Head* Block = NULL;
	Block_Head* End = NULL;
	UINT_L List_Sum = 0, Map_Offset = 0, List_Offset = 0, Body_Offset = 0, Sum_Len = 0;
	if (start_addr == NULL) return NULL;
	if (Pointer_Low(Start) & (Offset_Byte - 1))
	{//地址对齐处理：向上取到对齐边界
		UINT_L Offset = (UINT_L)Offset_Byte - (Pointer_Low(Start) & (Offset_Byte - 1));
		if (length <= Offset) return NULL;
		Start += Offset, length -= Offset;
	}
	length &= ~((UINT_L)Offset_Byte - 1);//长度向下取整到对齐边界
	List_Sum = (UINT_L)Get_highest_bit_position(length) + 1;//一级索引数量随内存段大小自适应
	if (List_Sum < (LIST_SL_BITS + 1)) List_Sum = LIST_SL_BITS + 1;
	if (List_Sum > (sizeof(UINT_L) << 3)) List_Sum = sizeof(UINT_L) << 3;
	//计算控制块、位图、空闲链表数组的位置
	Map_Offset = ALIGN_SIZE(sizeof(Heap_Control));
	List_Offset = Map_Offset + ALIGN_SIZE(List_Sum * sizeof(UINT_L));
	Body_Offset = ALIGN_SIZE(List_Offset + List_Sum * LIST_SL_SUM * sizeof(Free_Link*));
	if (length < Body_Offset + (UINT_L)sizeof(Block_Head) + BLOCK_Min_SIZE) return NULL;//内存段太小
	Sum_Len = (length - Body_Offset - (UINT_L)sizeof(Block_Head)) & ~((UINT_L)Offset_Byte - 1);//除去哨兵块后的块区长度
	if (Sum_Len < BLOCK_Min_SIZE) return NULL;
	//初始化控制块信息
	heap = (My_Heap)Start;
	heap->Total_Size = Sum_Len;
	heap->Overhead = length - Sum_Len;
	heap->Available_Size = Sum_Len;
	heap->Free_Sum = 0;
	heap->Align_Byte = Offset_Byte;
	heap->List_Sum = List_Sum;
	heap->List_Bit = 0;
	heap->Map_Bit = (UINT_L*)((Byte*)heap + Map_Offset);
	heap->Free_List = (Free_Link**)((Byte*)heap + List_Offset);
	heap->Start_Addr = (Byte*)heap + Body_Offset;
	heap->End_Addr = heap->Start_Addr + Sum_Len;
	heap->Lock_State = Lock_State;
	heap->Unlock_State = Unlock_State;
	//初始化位图与空闲链表
	for (UINT_L i = 0; i < List_Sum; i++) heap->Map_Bit[i] = 0;
	for (UINT_L i = 0; i < List_Sum * LIST_SL_SUM; i++) heap->Free_List[i] = NULL;
	//第一个块覆盖整个块区，前块标志按已使用处理
	Block = (Block_Head*)heap->Start_Addr;
	Block->Info = Sum_Len | BLOCK_PREV_USED;
	Block->Reserve = 0;
	*Get_Block_Foot(Block) = Sum_Len;
	Add_Node(heap, Block);
	//尾部哨兵块：大小为0且恒为已使用，用来截断合并与遍历
	End = (Block_Head*)heap->End_Addr;
	End->Info = BLOCK_USED;
	End->Reserve = 0;
	heap->Magic = HEAP_MAGIC;
	return heap;
}

//反初始化内存管理器
extern void Uninit_Heap(My_Heap heap)
{
	if (heap == NULL) return;
	heap->Magic = 0;//只清理有效标志，内存段归还调用者
}

//申请内存
extern void* My_malloc(My_Heap heap, UINT_L size)
{//形参：1、堆控制块地址； 2、申请字节数
	Block_Head* Block = NULL;
	Block_Head* Remain = NULL;
	UINT_L Sum_Size = 0, Block_Size = 0, Prev_flag = 0;
	if (heap == NULL || heap->Magic != HEAP_MAGIC || size == 0) return NULL;
	if (size > (~(UINT_L)0x00) - (UINT_L)sizeof(Block_Head) - (UINT_L)sizeof(UINT_L)) return NULL;//判断是否溢出
	Sum_Size = ALIGN_SIZE(size + (UINT_L)sizeof(Block_Head) + (UINT_L)sizeof(UINT_L));//计算整块字节数
	Sum_Size = Sum_Size < BLOCK_Min_SIZE ? BLOCK_Min_SIZE : Sum_Size;
	Block = Find_Block(heap, Sum_Size);//查找装得下申请大小的空闲块
	if (Block == NULL) return NULL;
	Block_Size = Get_Block_Size(Block);
	Prev_flag = Block->Info & BLOCK_PREV_USED;
	if (Block_Size >= Sum_Size + BLOCK_Min_SIZE)
	{//剩余空间还能成一块，切分出去
		Remain = (Block_Head*)((Byte*)Block + Sum_Size);
		Remain->Info = (Block_Size - Sum_Size) | BLOCK_PREV_USED;
		Remain->Reserve = 0;
		*Get_Block_Foot(Remain) = Block_Size - Sum_Size;
		Block->Info = Sum_Size | BLOCK_USED | Prev_flag;
		Add_Node(heap, Remain);
	}
	else
	{//剩余空间太小，整块交出
		Sum_Size = Block_Size;
		Block->Info = Block_Size | BLOCK_USED | Prev_flag;
	}
	*Get_Block_Foot(Block) = Get_Block_Size(Block);//已使用块同样写尾部标记，作为越界写的哨兵
	Get_Next_Block(Block)->Info |= BLOCK_PREV_USED;//后块的前块标志置位
	heap->Available_Size -= Sum_Size;//更新可用字节
	return Get_Block_Data(Block);
}

//释放内存
extern void My_free(My_Heap heap, void* addr)
{//形参：1、堆控制块地址； 2、用户内存首地址
	Block_Head* Block = NULL;
	Block_Head* Next = NULL;
	UINT_L Freed_Size = 0, Free_Size = 0;
	Block = Get_Block_By_Data(heap, addr);//校验地址与控制信息，非法地址直接返回
	if (Block == NULL) return;
	Freed_Size = Free_Size = Get_Block_Size(Block);
	if ((Block->Info & BLOCK_PREV_USED) == 0)
	{//前一个块是空闲块，向前合并
		UINT_L Pre_Size = *((UINT_L*)((Byte*)Block - sizeof(UINT_L)));
		Block_Head* Pre_Block = (Block_Head*)((Byte*)Block - Pre_Size);
		Delete_Node(heap, Pre_Block);
		Free_Size += Pre_Size;
		Block = Pre_Block;
	}
	Next = (Block_Head*)((Byte*)Block + Free_Size);
	if (Next < (Block_Head*)heap->End_Addr && (Next->Info & BLOCK_USED) == 0)
	{//后一个块是空闲块，向后合并
		Delete_Node(heap, Next);
		Free_Size += Get_Block_Size(Next);
	}
	Block->Info = Free_Size | (Block->Info & BLOCK_PREV_USED);
	Block->Reserve = 0;
	*Get_Block_Foot(Block) = Free_Size;//重写尾部标记
	Get_Next_Block(Block)->Info &= ~BLOCK_PREV_USED;//后块的前块标志置空
	Add_Node(heap, Block);
	heap->Available_Size += Freed_Size;//更新可用字节
}

//重新分配内存
extern void* My_realloc(My_Heap heap, void* addr, UINT_L size)
{//形参：1、堆控制块地址； 2、原内存首地址； 3、新字节数
	Block_Head* Block = NULL;
	Block_Head* Next = NULL;
	Block_Head* Remain = NULL;
	UINT_L Sum_Size = 0, Block_Size = 0, Next_Size = 0, Merge_Size = 0, Prev_flag = 0, Copy_Len = 0;
	void* New_Addr = NULL;
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return NULL;
	if (addr == NULL) return My_malloc(heap, size);//原地址为空等价于申请内存
	if (size == 0) { My_free(heap, addr); return NULL; }//新长度为0等价于释放内存
	Block = Get_Block_By_Data(heap, addr);//校验地址与控制信息
	if (Block == NULL) return NULL;
	if (size > (~(UINT_L)0x00) - (UINT_L)sizeof(Block_Head) - (UINT_L)sizeof(UINT_L)) return NULL;
	Sum_Size = ALIGN_SIZE(size + (UINT_L)sizeof(Block_Head) + (UINT_L)sizeof(UINT_L));
	Sum_Size = Sum_Size < BLOCK_Min_SIZE ? BLOCK_Min_SIZE : Sum_Size;
	Block_Size = Get_Block_Size(Block);
	Prev_flag = Block->Info & BLOCK_PREV_USED;
	if (Block_Size >= Sum_Size)
	{//原块够大，从尾部切出剩余部分
		if (Block_Size >= Sum_Size + BLOCK_Min_SIZE)
		{
			UINT_L Remain_Size = Block_Size - Sum_Size;
			Remain = (Block_Head*)((Byte*)Block + Sum_Size);
			Next = (Block_Head*)((Byte*)Block + Block_Size);//切出位置原来的后块
			Block->Info = Sum_Size | BLOCK_USED | Prev_flag;
			*Get_Block_Foot(Block) = Sum_Size;//补写尾部标记
			if (Next < (Block_Head*)heap->End_Addr && (Next->Info & BLOCK_USED) == 0)
			{//后块本来是空闲块，切出的块必须并进去，避免出现相邻空闲块
				Delete_Node(heap, Next);
				Remain_Size += Get_Block_Size(Next);
			}
			Remain->Info = Remain_Size | BLOCK_PREV_USED;
			Remain->Reserve = 0;
			*Get_Block_Foot(Remain) = Remain_Size;
			Get_Next_Block(Remain)->Info &= ~BLOCK_PREV_USED;//切出的块是空闲块
			Add_Node(heap, Remain);
			heap->Available_Size += Block_Size - Sum_Size;//切出的部分重新变为可用
		}
		return addr;
	}
	Next = (Block_Head*)((Byte*)Block + Block_Size);
	if (Next < (Block_Head*)heap->End_Addr && (Next->Info & BLOCK_USED) == 0)
	{//后一个块是空闲块，尝试原地合并扩容
		Next_Size = Get_Block_Size(Next);
		Merge_Size = Block_Size + Next_Size;
		if (Merge_Size >= Sum_Size)
		{
			Delete_Node(heap, Next);
			heap->Available_Size -= Next_Size;//被吃掉的空闲块不再可用
			if (Merge_Size >= Sum_Size + BLOCK_Min_SIZE)
			{//合并后仍然过大，再切出剩余部分
				Remain = (Block_Head*)((Byte*)Block + Sum_Size);
				Remain->Info = (Merge_Size - Sum_Size) | BLOCK_PREV_USED;
				Remain->Reserve = 0;
				*Get_Block_Foot(Remain) = Merge_Size - Sum_Size;
				Block->Info = Sum_Size | BLOCK_USED | Prev_flag;
				*Get_Block_Foot(Block) = Sum_Size;//补写尾部标记
				Get_Next_Block(Remain)->Info &= ~BLOCK_PREV_USED;
				Add_Node(heap, Remain);
				heap->Available_Size += Merge_Size - Sum_Size;
			}
			else
			{
				Block->Info = Merge_Size | BLOCK_USED | Prev_flag;
				*Get_Block_Foot(Block) = Merge_Size;//补写尾部标记
				Get_Next_Block(Block)->Info |= BLOCK_PREV_USED;
			}
			return addr;
		}
	}
	New_Addr = My_malloc(heap, size);//无法原地扩容，重新申请后拷贝
	if (New_Addr == NULL) return NULL;//申请失败时原块保持不变
	Copy_Len = Block_Size - (UINT_L)sizeof(Block_Head) - (UINT_L)sizeof(UINT_L);//计算原块的数据长度
	Copy_Len = Copy_Len > size ? size : Copy_Len;
	Mem_Copy(New_Addr, addr, Copy_Len);
	My_free(heap, addr);
	return New_Addr;
}

//申请内存并清零
extern void* My_calloc(My_Heap heap, UINT_L num, UINT_L size)
{//形参：1、堆控制块地址； 2、元素数量； 3、单个元素字节数
	void* addr = NULL;
	if (heap == NULL || heap->Magic != HEAP_MAGIC || num == 0 || size == 0) return NULL;
	if (num > (~(UINT_L)0x00) / size) return NULL;//乘法前先判断溢出
	addr = My_malloc(heap, num * size);
	if (addr != NULL) Memory_Reset(addr, num * size);
	return addr;
}

//线程安全的内存申请接口
extern void* My_malloc_Safe(My_Heap heap, UINT_L size)
{
	void* addr = NULL;
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return NULL;
	if (heap->Lock_State == NULL || heap->Unlock_State == NULL) return NULL;//没有配置锁函数就按失败处理
	heap->Lock_State();
	addr = My_malloc(heap, size);
	heap->Unlock_State();
	return addr;
}

//线程安全的内存释放接口
extern void My_free_Safe(My_Heap heap, void* addr)
{
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return;
	if (heap->Lock_State == NULL || heap->Unlock_State == NULL) return;
	heap->Lock_State();
	My_free(heap, addr);
	heap->Unlock_State();
}

//线程安全的内存重新分配接口
extern void* My_realloc_Safe(My_Heap heap, void* addr, UINT_L size)
{
	void* New_Addr = NULL;
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return NULL;
	if (heap->Lock_State == NULL || heap->Unlock_State == NULL) return NULL;
	heap->Lock_State();
	New_Addr = My_realloc(heap, addr, size);
	heap->Unlock_State();
	return New_Addr;
}

//线程安全的内存申请并清零接口
extern void* My_calloc_Safe(My_Heap heap, UINT_L num, UINT_L size)
{
	void* addr = NULL;
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return NULL;
	if (heap->Lock_State == NULL || heap->Unlock_State == NULL) return NULL;
	heap->Lock_State();
	addr = My_calloc(heap, num, size);
	heap->Unlock_State();
	return addr;
}

//获取管理结构与哨兵块占用的字节
extern UINT_L Get_Heap_Overhead(My_Heap heap)
{
	return (heap == NULL || heap->Magic != HEAP_MAGIC) ? 0 : heap->Overhead;
}

//获取管理的块区总字节
extern UINT_L Get_Current_Total(My_Heap heap)
{
	return (heap == NULL || heap->Magic != HEAP_MAGIC) ? 0 : heap->Total_Size;
}

//获取当前可用字节
extern UINT_L Get_Current_Available(My_Heap heap)
{
	return (heap == NULL || heap->Magic != HEAP_MAGIC) ? 0 : heap->Available_Size;
}

//获取当前已使用字节(含块头尾开销)
extern UINT_L Get_Current_Used(My_Heap heap)
{
	return (heap == NULL || heap->Magic != HEAP_MAGIC) ? 0 : heap->Total_Size - heap->Available_Size;
}

//获取用户块的可用字节
extern UINT_L Get_Current_Block_Size(My_Heap heap, void* addr)
{
	Block_Head* Block = Get_Block_By_Data(heap, addr);
	if (Block == NULL) return 0;
	return Get_Block_Size(Block) - (UINT_L)sizeof(Block_Head) - (UINT_L)sizeof(UINT_L);
}

//获取当前空闲块数量
extern UINT_L Get_Current_Node_Count(My_Heap heap)
{
	return (heap == NULL || heap->Magic != HEAP_MAGIC) ? 0 : heap->Free_Sum;
}

//获取当前最大空闲块
extern UINT_L Get_Current_Max_Node(My_Heap heap)
{
	Block_Head* Block = NULL;
	UINT_L Max = 0, Size = 0;
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return 0;
	for (Block = (Block_Head*)heap->Start_Addr; (Byte*)Block < heap->End_Addr; Block = Get_Next_Block(Block))
	{
		Size = Get_Block_Size(Block);
		if (Size == 0) break;
		if ((Block->Info & BLOCK_USED) == 0 && Size > Max) Max = Size;
	}
	return Max;
}

//获取当前最小空闲块
extern UINT_L Get_Current_Min_Node(My_Heap heap)
{
	Block_Head* Block = NULL;
	UINT_L Min = 0, Size = 0;
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return 0;
	for (Block = (Block_Head*)heap->Start_Addr; (Byte*)Block < heap->End_Addr; Block = Get_Next_Block(Block))
	{
		Size = Get_Block_Size(Block);
		if (Size == 0) break;
		if ((Block->Info & BLOCK_USED) == 0 && (Min == 0 || Size < Min)) Min = Size;
	}
	return Min;
}

//检查单块控制信息是否完整
extern UINT_L Check_Control_Data(My_Heap heap, void* addr)
{
	return (Get_Block_By_Data(heap, addr) != NULL) ? 1 : 0;//返回检查结果：1正确 0错误
}

//整堆自检：返回错误码，Error_Addr返回出问题的块
extern UINT_L Check_Heap(My_Heap heap, void** Error_Addr)
{
	Block_Head* Block = NULL;
	UINT_L Sum = 0, Count = 0, Free_Size = 0, Prev_Used = 1, List_Count = 0;
	if (Error_Addr != NULL) *Error_Addr = NULL;
	if (heap == NULL || heap->Magic != HEAP_MAGIC) return HEAP_UNINIT;
	for (Block = (Block_Head*)heap->Start_Addr; (Byte*)Block < heap->End_Addr; Block = (Block_Head*)((Byte*)Block + Get_Block_Size(Block)))
	{
		UINT_L Size = Get_Block_Size(Block);
		if (Size < BLOCK_Min_SIZE || (Size & ((UINT_L)Offset_Byte - 1)) || (Byte*)Block + Size > heap->End_Addr)
		{//块大小非法
			if (Error_Addr != NULL) *Error_Addr = Block;
			return HEAP_BAD_SIZE;
		}
		if (*Get_Block_Foot(Block) != Size)
		{//块头与尾部标记不一致
			if (Error_Addr != NULL) *Error_Addr = Block;
			return HEAP_BAD_FOOT;
		}
		if (((Block->Info & BLOCK_PREV_USED) != 0) != (Prev_Used != 0))
		{//前块标志与实际状态不符
			if (Error_Addr != NULL) *Error_Addr = Block;
			return HEAP_BAD_PREV;
		}
		if ((Block->Info & BLOCK_USED) == 0)
		{//空闲块：不能与相邻空闲块并存，且必须带链表标记
			if (Prev_Used == 0)
			{
				if (Error_Addr != NULL) *Error_Addr = Block;
				return HEAP_ADJACENT_FREE;
			}
			if (Block->Reserve != 1)
			{
				if (Error_Addr != NULL) *Error_Addr = Block;
				return HEAP_BAD_LIST;
			}
			Count++;
			Free_Size += Size;
		}
		else if (Block->Reserve != 0)
		{//已使用块不应带有链表标记
			if (Error_Addr != NULL) *Error_Addr = Block;
			return HEAP_BAD_LIST;
		}
		Sum += Size;
		Prev_Used = Block->Info & BLOCK_USED;
	}
	if ((Byte*)Block != heap->End_Addr)
	{//没有刚好走到哨兵块
		if (Error_Addr != NULL) *Error_Addr = Block;
		return HEAP_BAD_SIZE;
	}
	if (Get_Block_Size(Block) != 0 || (Block->Info & BLOCK_USED) == 0)
	{//哨兵块必须大小为0且恒为已使用
		if (Error_Addr != NULL) *Error_Addr = Block;
		return HEAP_BAD_SENTINEL;
	}
	if (((Block->Info & BLOCK_PREV_USED) != 0) != (Prev_Used != 0)) return HEAP_BAD_PREV;
	if (Sum != heap->Total_Size) return HEAP_SUM_MISMATCH;
	if (Free_Size != heap->Available_Size) return HEAP_SUM_MISMATCH;
	if (Count != heap->Free_Sum) return HEAP_COUNT_MISMATCH;
	for (UINT_L Index = 0; Index < heap->List_Sum * LIST_SL_SUM; Index++)
	{//遍历空闲链表，校验链表自身的完整性
		Free_Link* Node = heap->Free_List[Index];
		UINT_L Step = 0;
		while (Node != NULL)
		{
			Block_Head* Head = (Block_Head*)((Byte*)Node - sizeof(Block_Head));
			if ((Byte*)Head < heap->Start_Addr || (Byte*)Head >= heap->End_Addr) return HEAP_BAD_LIST;
			if ((Head->Info & BLOCK_USED) != 0 || Head->Reserve != 1) return HEAP_BAD_LIST;
			if (Map_Index(Get_Block_Size(Head)) != Index) return HEAP_BAD_LIST;//节点挂错了链表
			if (Node->Next != NULL && Node->Next->Prev != Node) return HEAP_BAD_LIST;//双向链表互相指错
			List_Count++;
			if (++Step > Count) return HEAP_BAD_LIST;//链表成环
			Node = Node->Next;
		}
	}
	if (List_Count != Count) return HEAP_COUNT_MISMATCH;
	return HEAP_OK;
}

//内存重置(清零)
extern void Memory_Reset(void* addr, UINT_L Length)
{
	Byte* addr_byte = (Byte*)addr;
	UINT_L Len = 0;
	if (addr == NULL || Length == 0) return;
	for (; Length != 0 && (Pointer_Low(addr_byte) & (sizeof(unsigned long long) - 1)); Length--)
	{//头部非对齐部分逐字节清零
		*addr_byte++ = 0;
	}
	Len = Length / sizeof(unsigned long long);
	if (Len != 0)
	{
		unsigned long long* addr_word = (unsigned long long*)addr_byte;
		for (; Len != 0; Len--) *addr_word++ = 0;
		addr_byte = (Byte*)addr_word;
	}
	Len = Length % sizeof(unsigned long long);
	for (; Len != 0; Len--) *addr_byte++ = 0;
}

//内存拷贝(支持区域重叠)
extern void* Mem_Copy(void* Goal, const void* Origin, UINT_L Length)
{
	Byte* Goal_Byte = (Byte*)Goal;
	const Byte* Origin_Byte = (const Byte*)Origin;
	UINT_L Len = 0;
	if (Goal == NULL || Origin == NULL || Length == 0) return Goal;
	if (Goal_Byte < Origin_Byte && Origin_Byte < Goal_Byte + Length)
	{//区域重叠且目标在前，从头部向尾部逐字节拷贝
		for (Len = 0; Len < Length; Len++) Goal_Byte[Len] = Origin_Byte[Len];
		return Goal;
	}
	if (Origin_Byte < Goal_Byte && Goal_Byte < Origin_Byte + Length)
	{//区域重叠且目标在后，从尾部向头部逐字节拷贝
		for (Len = Length; Len != 0; Len--) Goal_Byte[Len - 1] = Origin_Byte[Len - 1];
		return Goal;
	}
	if (((Pointer_Low(Goal_Byte) | Pointer_Low(Origin_Byte)) & (sizeof(unsigned long long) - 1)) == 0)
	{//不重叠且双端对齐，按8字节搬移
		unsigned long long* Goal_Word = (unsigned long long*)Goal_Byte;
		const unsigned long long* Origin_Word = (const unsigned long long*)Origin_Byte;
		for (Len = Length / sizeof(unsigned long long); Len != 0; Len--) *Goal_Word++ = *Origin_Word++;
		Goal_Byte = (Byte*)Goal_Word;
		Origin_Byte = (const Byte*)Origin_Word;
		for (Len = Length % sizeof(unsigned long long); Len != 0; Len--) *Goal_Byte++ = *Origin_Byte++;
		return Goal;
	}
	for (Len = 0; Len < Length; Len++) Goal_Byte[Len] = Origin_Byte[Len];
	return Goal;
}

