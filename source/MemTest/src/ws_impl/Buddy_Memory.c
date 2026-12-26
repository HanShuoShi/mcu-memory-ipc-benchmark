#include"Buddy_Memory.h"
#include<stdint.h>

/*
*伙伴系统实现说明：
*1. 堆区被切成 2 的幂大小的块，块头 16 字节，用户区紧跟块头；
*2. 每个阶(order)一条空闲链表，链表节点直接放在空闲块的用户区，不额外占内存；
*3. 申请时从「能容纳请求的最小阶」向上找第一个非空链表，再逐级二分；
*4. 释放时用 off ^ block_size 求伙伴，伙伴空闲且同阶就合并，直到不能合并；
*5. 被合并掉的块头写入 0 作废，避免把大块内部的旧块头误认成空闲块。
*/

#define BUDDY_CONTROL_MAGIC  ((size_t)0xB0D1C0DEu)//堆控制块标记
#define BUDDY_BLOCK_MAGIC    0xB0D1u//块头标记
#define BUDDY_INFO_VALID     ((uint64_t)0x01u << 63)//块头有效位
#define BUDDY_INFO_USED      ((uint64_t)0x01u << 62)//块已使用位
#define BUDDY_INFO_MAGIC     ((uint64_t)BUDDY_BLOCK_MAGIC << 48)//块头魔数
#define BUDDY_TAG            (BUDDY_INFO_MAGIC | BUDDY_INFO_VALID)//有效块头的固定位
#define BUDDY_ORDER_MASK     ((uint64_t)0xFFu)//阶只占低 8 位
#define BUDDY_SIZE_MAX       ((size_t)-1)

//块头：固定 16 字节(32/64 位下布局一致)，每个块(无论空闲还是已用)都从这里开始
typedef struct Block_Head
{
	uint64_t Info;//魔数 + 有效位 + 已用位 + 阶
	uint64_t Req_Size;//申请时记录的字节数
}Block_Head;

//空闲链表节点：放在空闲块的用户区，最小块 32 字节刚好放得下
typedef struct Free_Link
{
	struct Block_Head* Next;
	struct Block_Head* Prev;
}Free_Link;

//编译期约束：块头必须 16 字节，最小块必须放得下块头和空闲链表节点
typedef char Buddy_Head_Size_Check[(sizeof(Block_Head) == BUDDY_HEAD_SIZE) ? 1 : -1];
typedef char Buddy_Min_Block_Check[(BUDDY_MIN_BLOCK >= sizeof(Block_Head) + sizeof(Free_Link)) ? 1 : -1];

//堆控制块
struct Buddy_Heap
{
	size_t Magic;//控制块标记
	Mem_Byte* Raw_Start;//调用者给出的原始内存段起点
	size_t Raw_Length;//调用者给出的原始字节数
	Mem_Byte* Base;//堆区起点(块地址基准)
	size_t Size;//堆区总字节(所有分区之和)
	size_t Zone_Offset[BUDDY_MAX_ZONE];//各分区相对 Base 的偏移
	unsigned int Zone_Order[BUDDY_MAX_ZONE];//各分区的阶
	unsigned int Zone_Count;//分区数量
	size_t Used_Bytes;//已分配块的字节数(含块头)
	size_t Alloc_Count;//当前活动分配数
	size_t Free_Count;//当前空闲块数
	size_t Max_Used;//已用字节历史峰值
	unsigned int Max_Order;//最大阶
	void (*Lock_State)(void);//加锁回调
	void (*Unlock_State)(void);//解锁回调
	Block_Head* Free_List[BUDDY_MAX_ORDER + 1];//各阶空闲链表头
};

// ---------------------------------------------内部函数

//判断控制块是否可用
static bool Heap_Valid(My_Buddy heap)
{
	return heap != NULL && heap->Magic == BUDDY_CONTROL_MAGIC;
}

//向上对齐
static size_t Align_Up(size_t value, size_t align)
{
	return (value + align - 1) & ~(align - 1);
}

//某阶块的字节数
static size_t Block_Bytes(My_Buddy heap, unsigned int order)
{
	(void)heap;//阶只与最小块有关，保留参数是为了调用处语义清楚
	return (size_t)BUDDY_MIN_BLOCK << order;
}

//取空闲链表节点地址
static Free_Link* Link_Of(Block_Head* head)
{
	return (Free_Link*)((Mem_Byte*)head + sizeof(Block_Head));
}

//组装块头信息
static uint64_t Make_Info(unsigned int order, bool used)
{
	return BUDDY_TAG | (used ? BUDDY_INFO_USED : (uint64_t)0) | (uint64_t)(order & 0xFFu);
}

//块头是否有效
static bool Is_Valid(Block_Head* head)
{
	return (head->Info & BUDDY_TAG) == BUDDY_TAG;
}

//块是否已使用
static bool Is_Used(Block_Head* head)
{
	return (head->Info & BUDDY_INFO_USED) != 0;
}

//取块阶
static unsigned int Block_Order(Block_Head* head)
{
	return (unsigned int)(head->Info & BUDDY_ORDER_MASK);
}

//把块挂到对应阶的空闲链表头
static void Push_Free(My_Buddy heap, Block_Head* head, unsigned int order)
{
	Free_Link* link = Link_Of(head);
	head->Info = Make_Info(order, false);
	head->Req_Size = 0;
	link->Prev = NULL;
	link->Next = heap->Free_List[order];
	if (link->Next != NULL) Link_Of(link->Next)->Prev = head;
	heap->Free_List[order] = head;
	heap->Free_Count++;
}

//把块从对应阶的空闲链表摘下来
static void Remove_Free(My_Buddy heap, Block_Head* head, unsigned int order)
{
	Free_Link* link = Link_Of(head);
	if (link->Prev != NULL) Link_Of(link->Prev)->Next = link->Next;
	else heap->Free_List[order] = link->Next;
	if (link->Next != NULL) Link_Of(link->Next)->Prev = link->Prev;
	heap->Free_Count--;
}

//弹出某阶链表头
static Block_Head* Pop_Free(My_Buddy heap, unsigned int order)
{
	Block_Head* head = heap->Free_List[order];
	if (head == NULL) return NULL;
	Remove_Free(heap, head, order);
	return head;
}

//从 from 阶逐级二分到 to 阶，左半块继续使用，右半块挂入空闲链表
static Block_Head* Split_Block(My_Buddy heap, Block_Head* head, unsigned int from, unsigned int to)
{
	while (from > to)
	{
		from--;
		size_t half = Block_Bytes(heap, from);
		Block_Head* right = (Block_Head*)((Mem_Byte*)head + half);
		head->Info = Make_Info(from, false);
		head->Req_Size = 0;
		right->Info = Make_Info(from, false);
		right->Req_Size = 0;
		Push_Free(heap, right, from);
	}
	return head;
}

//取一个字节数不少于 order 阶的块，并二分到 order 阶
static Block_Head* Take_Block(My_Buddy heap, unsigned int order)
{
	unsigned int found = order;
	while (found <= heap->Max_Order && heap->Free_List[found] == NULL) found++;
	if (found > heap->Max_Order) return NULL;
	Block_Head* head = Pop_Free(heap, found);
	if (head == NULL) return NULL;
	return Split_Block(heap, head, found, order);
}

//计算申请字节数所需的阶
static bool Order_For_Size(My_Buddy heap, size_t bytes, unsigned int* order)
{
	if (bytes == 0 || bytes > BUDDY_SIZE_MAX - sizeof(Block_Head)) return false;
	size_t need = bytes + sizeof(Block_Head);
	size_t block = BUDDY_MIN_BLOCK;
	unsigned int current = 0;
	while (block < need)
	{
		if (current >= heap->Max_Order) return false;
		block <<= 1;
		current++;
	}
	*order = current;
	return true;
}

//标记块已使用并更新统计
static void Mark_Used(My_Buddy heap, Block_Head* head, unsigned int order, size_t req_size)
{
	head->Info = Make_Info(order, true);
	head->Req_Size = (uint64_t)req_size;
	size_t bytes = Block_Bytes(heap, order);
	heap->Used_Bytes += bytes;
	heap->Alloc_Count++;
	if (heap->Used_Bytes > heap->Max_Used) heap->Max_Used = heap->Used_Bytes;
}

//由用户指针反推块头，并校验地址、阶、边界
static bool Block_Of_Addr(My_Buddy heap, void* addr, Block_Head** out, unsigned int* order)
{
	if (addr == NULL) return false;
	size_t p = (size_t)addr;
	if ((p & (BUDDY_ALIGN - 1)) != 0) return false;//用户指针必须 16 字节对齐
	size_t base = (size_t)heap->Base;
	if (p < base + sizeof(Block_Head)) return false;
	if (p >= base + heap->Size) return false;
	Block_Head* head = (Block_Head*)((Mem_Byte*)addr - sizeof(Block_Head));
	if (!Is_Valid(head) || !Is_Used(head)) return false;
	unsigned int current = Block_Order(head);
	if (current > heap->Max_Order) return false;
	size_t bytes = Block_Bytes(heap, current);
	size_t offset = (size_t)((Mem_Byte*)head - heap->Base);
	if ((offset & (bytes - 1)) != 0) return false;
	if (offset + bytes > heap->Size) return false;
	*out = head;
	*order = current;
	return true;
}

//与伙伴合并，返回合并后的块和阶
static Block_Head* Merge_Free(My_Buddy heap, Block_Head* head, unsigned int* order_out)
{
	unsigned int order = Block_Order(head);
	while (order < heap->Max_Order)
	{
		size_t bytes = Block_Bytes(heap, order);
		size_t offset = (size_t)((Mem_Byte*)head - heap->Base);
		size_t buddy_offset = offset ^ bytes;
		if (buddy_offset >= heap->Size) break;
		Block_Head* buddy = (Block_Head*)(heap->Base + buddy_offset);
		if (!Is_Valid(buddy) || Is_Used(buddy)) break;
		if (Block_Order(buddy) != order) break;
		Remove_Free(heap, buddy, order);
		if (buddy < head)
		{
			buddy->Info = Make_Info(order + 1, false);
			buddy->Req_Size = 0;
			head->Info = 0;
			head->Req_Size = 0;
			head = buddy;
		}
		else
		{
			head->Info = Make_Info(order + 1, false);
			head->Req_Size = 0;
			buddy->Info = 0;
			buddy->Req_Size = 0;
		}
		order++;
	}
	*order_out = order;
	return head;
}

//内存拷贝(不处理重叠，Buddy 内部只用于 realloc 到新块)
static void Copy_Bytes(void* goal, const void* origin, size_t length)
{
	Mem_Byte* g = (Mem_Byte*)goal;
	const Mem_Byte* o = (const Mem_Byte*)origin;
	for (size_t i = 0; i < length; i++) g[i] = o[i];
}

//内存清零
static void Zero_Bytes(void* addr, size_t length)
{
	Mem_Byte* p = (Mem_Byte*)addr;
	for (size_t i = 0; i < length; i++) p[i] = 0;
}

// ---------------------------------------------外部接口函数

//初始化伙伴堆
My_Buddy Init_Buddy(void* start_addr, size_t length, void (*Lock_State)(void), void (*Unlock_State)(void))
{//形参：1、内存段起点； 2、字节数； 3、加锁回调； 4、解锁回调
	if (start_addr == NULL) return NULL;//内存段不能为空
	if ((Lock_State == NULL) != (Unlock_State == NULL)) return NULL;//锁回调必须成对提供
	if (length < sizeof(Buddy_Heap) + 4 * BUDDY_MIN_BLOCK) return NULL;//至少容纳控制块和几个最小块

	Mem_Byte* raw = (Mem_Byte*)start_addr;
	size_t control_addr = Align_Up((size_t)raw, BUDDY_MIN_BLOCK);//控制块 32 字节对齐
	Mem_Byte* control = (Mem_Byte*)control_addr;
	size_t control_size = Align_Up(sizeof(Buddy_Heap), BUDDY_MIN_BLOCK);
	Mem_Byte* base = control + control_size;
	size_t prefix = (size_t)(base - raw);
	if (length <= prefix + BUDDY_MIN_BLOCK) return NULL;

	size_t avail = length - prefix;
	size_t heap_size = avail & ~((size_t)BUDDY_MIN_BLOCK - 1);//按最小块向下取整
	size_t max_heap = (size_t)BUDDY_MIN_BLOCK << BUDDY_MAX_ORDER;
	if (heap_size > max_heap) heap_size = max_heap;//单堆上限，超出部分留作尾部
	if (heap_size < BUDDY_MIN_BLOCK) return NULL;

	Buddy_Heap* heap = (Buddy_Heap*)control;
	heap->Magic = BUDDY_CONTROL_MAGIC;
	heap->Raw_Start = raw;
	heap->Raw_Length = length;
	heap->Base = base;
	heap->Size = heap_size;
	heap->Zone_Count = 0;
	heap->Used_Bytes = 0;
	heap->Alloc_Count = 0;
	heap->Free_Count = 0;
	heap->Max_Used = 0;
	heap->Max_Order = 0;
	heap->Lock_State = Lock_State;
	heap->Unlock_State = Unlock_State;
	for (unsigned int i = 0; i <= BUDDY_MAX_ORDER; i++) heap->Free_List[i] = NULL;

	/*
	*把堆区贪心切成若干 2 的幂分区：
	*每次取「不大于剩余字节的最大 2 的幂」，因此分区大小严格递减。
	*每个分区的起始偏移都是其大小的整数倍，伙伴地址异或运算只在分区内成立；
	*相邻分区大小不同，跨分区的同阶误合并会被块头里的阶检查挡住。
	*/
	size_t offset = 0;
	size_t remain = heap_size;
	unsigned int max_order = 0;
	while (remain >= BUDDY_MIN_BLOCK)
	{
		size_t zone_bytes = 1;
		while (zone_bytes <= remain / 2) zone_bytes <<= 1;
		if (zone_bytes < BUDDY_MIN_BLOCK) break;
		unsigned int order = 0;
		size_t block = BUDDY_MIN_BLOCK;
		while (block < zone_bytes)
		{
			block <<= 1;
			order++;
		}
		if (order > BUDDY_MAX_ORDER) return NULL;
		if (heap->Zone_Count >= BUDDY_MAX_ZONE) return NULL;
		heap->Zone_Offset[heap->Zone_Count] = offset;
		heap->Zone_Order[heap->Zone_Count] = order;
		heap->Zone_Count++;
		if (order > max_order) max_order = order;
		offset += zone_bytes;
		remain -= zone_bytes;
	}
	if (heap->Zone_Count == 0 || offset != heap_size) return NULL;
	heap->Max_Order = max_order;

	for (unsigned int i = 0; i < heap->Zone_Count; i++)//每个分区初始是一个整块
	{
		Block_Head* zone = (Block_Head*)(base + heap->Zone_Offset[i]);
		Push_Free(heap, zone, heap->Zone_Order[i]);
	}
	return heap;
}

//反初始化
void Uninit_Buddy(My_Buddy heap)
{
	if (Heap_Valid(heap)) heap->Magic = 0;
}

//申请内存
void* Buddy_malloc(My_Buddy heap, size_t size)
{
	if (!Heap_Valid(heap) || size == 0) return NULL;
	unsigned int order = 0;
	if (!Order_For_Size(heap, size, &order)) return NULL;
	Block_Head* head = Take_Block(heap, order);
	if (head == NULL) return NULL;
	Mark_Used(heap, head, order, size);
	return (Mem_Byte*)head + sizeof(Block_Head);
}

//释放内存
bool Buddy_free(My_Buddy heap, void* addr)
{
	if (!Heap_Valid(heap)) return false;
	Block_Head* head = NULL;
	unsigned int order = 0;
	if (!Block_Of_Addr(heap, addr, &head, &order)) return false;//非法地址或重复释放
	size_t bytes = Block_Bytes(heap, order);
	heap->Used_Bytes -= bytes;
	if (heap->Alloc_Count > 0) heap->Alloc_Count--;
	head->Info = Make_Info(order, false);
	head->Req_Size = 0;
	unsigned int merged_order = order;
	head = Merge_Free(heap, head, &merged_order);
	Push_Free(heap, head, merged_order);
	return true;
}

//重新分配内存
void* Buddy_realloc(My_Buddy heap, void* addr, size_t size)
{
	if (!Heap_Valid(heap)) return NULL;
	if (addr == NULL) return Buddy_malloc(heap, size);//等价 malloc
	if (size == 0)//等价 free
	{
		Buddy_free(heap, addr);
		return NULL;
	}
	Block_Head* head = NULL;
	unsigned int order = 0;
	if (!Block_Of_Addr(heap, addr, &head, &order)) return NULL;
	size_t usable = Block_Bytes(heap, order) - sizeof(Block_Head);
	if (size <= usable)
	{
		head->Req_Size = (uint64_t)size;//原块够用，只更新记录，不搬数据
		return addr;
	}
	size_t old_size = (size_t)head->Req_Size;
	if (old_size > usable) old_size = usable;
	void* new_addr = Buddy_malloc(heap, size);
	if (new_addr == NULL) return NULL;//失败时原块保持不变
	Copy_Bytes(new_addr, addr, old_size);
	Buddy_free(heap, addr);
	return new_addr;
}

//申请并清零
void* Buddy_calloc(My_Buddy heap, size_t num, size_t size)
{
	if (num == 0 || size == 0) return NULL;
	if (num > BUDDY_SIZE_MAX / size) return NULL;//先查乘法溢出
	void* addr = Buddy_malloc(heap, num * size);
	if (addr != NULL) Zero_Bytes(addr, num * size);
	return addr;
}

//按阶申请整块(不切分到更小阶)
void* Buddy_Alloc_Order(My_Buddy heap, unsigned int order)
{
	if (!Heap_Valid(heap) || order > heap->Max_Order) return NULL;
	Block_Head* head = Take_Block(heap, order);
	if (head == NULL) return NULL;
	Mark_Used(heap, head, order, Block_Bytes(heap, order) - sizeof(Block_Head));
	return (Mem_Byte*)head + sizeof(Block_Head);
}

// ---------------------------------------------线程安全壳

void* Buddy_malloc_Safe(My_Buddy heap, size_t size)
{
	if (!Heap_Valid(heap)) return NULL;
	Buddy_Lock(heap);
	void* addr = Buddy_malloc(heap, size);
	Buddy_Unlock(heap);
	return addr;
}

bool Buddy_free_Safe(My_Buddy heap, void* addr)
{
	if (!Heap_Valid(heap)) return false;
	Buddy_Lock(heap);
	bool ok = Buddy_free(heap, addr);
	Buddy_Unlock(heap);
	return ok;
}

void* Buddy_realloc_Safe(My_Buddy heap, void* addr, size_t size)
{
	if (!Heap_Valid(heap)) return NULL;
	Buddy_Lock(heap);
	void* result = Buddy_realloc(heap, addr, size);
	Buddy_Unlock(heap);
	return result;
}

void* Buddy_calloc_Safe(My_Buddy heap, size_t num, size_t size)
{
	if (!Heap_Valid(heap)) return NULL;
	Buddy_Lock(heap);
	void* addr = Buddy_calloc(heap, num, size);
	Buddy_Unlock(heap);
	return addr;
}

// ---------------------------------------------统计接口

size_t Get_Buddy_Total(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Size : 0;
}

size_t Get_Buddy_Used(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Used_Bytes : 0;
}

size_t Get_Buddy_Available(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Size - heap->Used_Bytes : 0;
}

size_t Get_Buddy_Overhead(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Raw_Length - heap->Size : 0;
}

size_t Get_Buddy_Block_Size(My_Buddy heap, void* addr)
{
	Block_Head* head = NULL;
	unsigned int order = 0;
	if (!Heap_Valid(heap) || !Block_Of_Addr(heap, addr, &head, &order)) return 0;
	return Block_Bytes(heap, order) - sizeof(Block_Head);
}

size_t Get_Buddy_Free_Count(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Free_Count : 0;
}

size_t Get_Buddy_Alloc_Count(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Alloc_Count : 0;
}

size_t Get_Buddy_Max_Free(My_Buddy heap)
{
	if (!Heap_Valid(heap)) return 0;
	size_t max = 0;
	for (unsigned int order = 0; order <= heap->Max_Order; order++)
	{
		if (heap->Free_List[order] == NULL) continue;
		size_t usable = Block_Bytes(heap, order) - sizeof(Block_Head);
		if (usable > max) max = usable;
	}
	return max;
}

size_t Get_Buddy_Min_Free(My_Buddy heap)
{
	if (!Heap_Valid(heap)) return 0;
	size_t min = 0;
	for (unsigned int order = 0; order <= heap->Max_Order; order++)
	{
		if (heap->Free_List[order] == NULL) continue;
		size_t usable = Block_Bytes(heap, order) - sizeof(Block_Head);
		if (min == 0 || usable < min) min = usable;
	}
	return min;
}

size_t Get_Buddy_Max_Used(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Max_Used : 0;
}

Mem_Byte* Get_Buddy_Base(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Base : NULL;
}

size_t Get_Buddy_Size(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Size : 0;
}

unsigned int Get_Buddy_Max_Order(My_Buddy heap)
{
	return Heap_Valid(heap) ? heap->Max_Order : 0;
}

unsigned int Get_Buddy_Order_For_Size(My_Buddy heap, size_t bytes)
{
	if (!Heap_Valid(heap)) return BUDDY_MAX_ORDER + 1;
	if (bytes == 0) return heap->Max_Order + 1;
	size_t block = BUDDY_MIN_BLOCK;
	unsigned int order = 0;
	while (block < bytes)
	{
		if (order >= heap->Max_Order) return heap->Max_Order + 1;
		block <<= 1;
		order++;
	}
	return order;
}

size_t Get_Buddy_Order_Size(My_Buddy heap, unsigned int order)
{
	if (!Heap_Valid(heap) || order > heap->Max_Order) return 0;
	return Block_Bytes(heap, order);
}

// ---------------------------------------------加锁/解锁

void Buddy_Lock(My_Buddy heap)
{
	if (Heap_Valid(heap) && heap->Lock_State != NULL) heap->Lock_State();
}

void Buddy_Unlock(My_Buddy heap)
{
	if (Heap_Valid(heap) && heap->Unlock_State != NULL) heap->Unlock_State();
}

// ---------------------------------------------整堆自检

typedef struct Check_State
{
	size_t Used_Bytes;//遍历得到的已用字节
	size_t Alloc_Count;//遍历得到的使用中块数
	size_t Free_Count;//遍历得到的空闲块数
	size_t Free_Bytes;//遍历得到的空闲字节
	size_t Free_By_Order[BUDDY_MAX_ORDER + 1];//各阶空闲块数
	size_t Error_Code;//第一个错误码
	void* Error_Addr;//第一个错误地址
}Check_State;

//记录第一个错误并返回 false
static bool Check_Fail(Check_State* state, size_t code, void* addr)
{
	if (state->Error_Code == BUDDY_OK)
	{
		state->Error_Code = code;
		state->Error_Addr = addr;
	}
	return false;
}

//递归检查一个 order 阶区域：要么是一个整块，要么被二分成两个子区域
static bool Check_Region(My_Buddy heap, size_t offset, unsigned int order, Check_State* state)
{
	if (offset >= heap->Size) return Check_Fail(state, BUDDY_BAD_ADDR, heap->Base + (offset < heap->Size ? offset : 0));
	Block_Head* head = (Block_Head*)(heap->Base + offset);
	if (!Is_Valid(head)) return Check_Fail(state, BUDDY_BAD_HEAD, head);
	unsigned int got = Block_Order(head);
	if (got > order) return Check_Fail(state, BUDDY_BAD_ORDER, head);
	if (got == order)
	{
		size_t bytes = Block_Bytes(heap, order);
		if (offset + bytes > heap->Size) return Check_Fail(state, BUDDY_BAD_ADDR, head);
		if (Is_Used(head))
		{
			size_t usable = bytes - sizeof(Block_Head);
			if (head->Req_Size == 0 || head->Req_Size > (uint64_t)usable) return Check_Fail(state, BUDDY_SUM_MISMATCH, head);
			state->Used_Bytes += bytes;
			state->Alloc_Count++;
		}
		else
		{
			state->Free_Count++;
			state->Free_Bytes += bytes;
			state->Free_By_Order[order]++;
			size_t buddy_offset = offset ^ bytes;
			if (buddy_offset < heap->Size)
			{
				Block_Head* buddy = (Block_Head*)(heap->Base + buddy_offset);
				if (Is_Valid(buddy) && !Is_Used(buddy) && Block_Order(buddy) == order)
					return Check_Fail(state, BUDDY_ADJACENT_FREE, buddy);//相邻同阶空闲块本应合并
			}
		}
		return true;
	}
	if (order == 0) return Check_Fail(state, BUDDY_BAD_ORDER, head);
	size_t half = Block_Bytes(heap, order - 1);
	if (offset + half >= heap->Size) return Check_Fail(state, BUDDY_BAD_ADDR, head);
	if (!Check_Region(heap, offset, order - 1, state)) return false;
	return Check_Region(heap, offset + half, order - 1, state);
}

//整堆自检
size_t Check_Buddy(My_Buddy heap, void** Error_Addr)
{
	if (Error_Addr != NULL) *Error_Addr = NULL;
	if (!Heap_Valid(heap)) return BUDDY_BAD_STATE;
	if (heap->Base == NULL || heap->Size < BUDDY_MIN_BLOCK) return BUDDY_BAD_STATE;
	if (heap->Base < heap->Raw_Start) return BUDDY_BAD_STATE;
	if ((size_t)(heap->Base - heap->Raw_Start) + heap->Size > heap->Raw_Length) return BUDDY_BAD_STATE;
	if (heap->Zone_Count == 0 || heap->Zone_Count > BUDDY_MAX_ZONE) return BUDDY_BAD_STATE;

	//分区表必须连续覆盖整个堆区，且大小严格递减(保证伙伴合并不会跨分区)
	size_t expected = 0;
	unsigned int highest = 0;
	for (unsigned int i = 0; i < heap->Zone_Count; i++)
	{
		unsigned int order = heap->Zone_Order[i];
		if (order > BUDDY_MAX_ORDER) return BUDDY_BAD_STATE;
		size_t bytes = Block_Bytes(heap, order);
		if (heap->Zone_Offset[i] != expected) return BUDDY_BAD_STATE;
		if ((heap->Zone_Offset[i] & (bytes - 1)) != 0) return BUDDY_BAD_STATE;
		if (heap->Zone_Offset[i] + bytes > heap->Size) return BUDDY_BAD_STATE;
		if (i > 0 && order >= heap->Zone_Order[i - 1]) return BUDDY_BAD_STATE;
		if (order > highest) highest = order;
		expected += bytes;
	}
	if (expected != heap->Size || highest != heap->Max_Order) return BUDDY_BAD_STATE;

	Check_State state;
	state.Used_Bytes = 0;
	state.Alloc_Count = 0;
	state.Free_Count = 0;
	state.Free_Bytes = 0;
	state.Error_Code = BUDDY_OK;
	state.Error_Addr = NULL;
	for (unsigned int i = 0; i <= BUDDY_MAX_ORDER; i++) state.Free_By_Order[i] = 0;

	for (unsigned int i = 0; i < heap->Zone_Count; i++)
	{
		if (!Check_Region(heap, heap->Zone_Offset[i], heap->Zone_Order[i], &state)) goto check_done;
	}

	//空闲链表完整性：地址、阶、前后指针、环、每阶数量
	for (unsigned int order = 0; order <= heap->Max_Order; order++)
	{
		Block_Head* prev = NULL;
		Block_Head* current = heap->Free_List[order];
		size_t count = 0;
		size_t guard = heap->Size / BUDDY_MIN_BLOCK + 1;
		while (current != NULL)
		{
			if (++count > guard)
			{
				Check_Fail(&state, BUDDY_BAD_LIST, current);
				goto check_done;
			}
			size_t addr = (size_t)current;
			size_t base = (size_t)heap->Base;
			if (addr < base || addr >= base + heap->Size)
			{
				Check_Fail(&state, BUDDY_BAD_ADDR, current);
				goto check_done;
			}
			size_t offset = addr - base;
			if ((offset & (Block_Bytes(heap, order) - 1)) != 0)
			{
				Check_Fail(&state, BUDDY_BAD_ADDR, current);
				goto check_done;
			}
			if (!Is_Valid(current) || Is_Used(current) || Block_Order(current) != order)
			{
				Check_Fail(&state, BUDDY_BAD_HEAD, current);
				goto check_done;
			}
			Free_Link* link = Link_Of(current);
			if (link->Prev != prev)
			{
				Check_Fail(&state, BUDDY_BAD_LIST, current);
				goto check_done;
			}
			if (prev != NULL && Link_Of(prev)->Next != current)
			{
				Check_Fail(&state, BUDDY_BAD_LIST, current);
				goto check_done;
			}
			prev = current;
			current = link->Next;
		}
		if (count != state.Free_By_Order[order])
		{
			Check_Fail(&state, BUDDY_COUNT_MISMATCH, heap->Free_List[order]);
			goto check_done;
		}
	}

	if (state.Used_Bytes != heap->Used_Bytes) Check_Fail(&state, BUDDY_SUM_MISMATCH, heap->Base);
	else if (state.Alloc_Count != heap->Alloc_Count) Check_Fail(&state, BUDDY_COUNT_MISMATCH, heap->Base);
	else if (state.Free_Count != heap->Free_Count) Check_Fail(&state, BUDDY_COUNT_MISMATCH, heap->Base);
	else if (state.Used_Bytes + state.Free_Bytes != heap->Size) Check_Fail(&state, BUDDY_SUM_MISMATCH, heap->Base);
	else if (heap->Max_Used < heap->Used_Bytes) Check_Fail(&state, BUDDY_SUM_MISMATCH, heap->Base);

check_done:
	if (Error_Addr != NULL) *Error_Addr = state.Error_Addr;
	return state.Error_Code;
}
