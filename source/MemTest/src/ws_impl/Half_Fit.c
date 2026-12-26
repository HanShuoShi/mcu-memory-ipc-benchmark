#include"Half_Fit.h"

#include<stddef.h>

#include<stdint.h>

/*
*Half-Fit 实现：按 2 的幂分级 + 32 位位图 + 双向空闲链表 + Prev_Size 合并
*
*与论文原型的差异（可移植性）：
* 1. 原型在 32 KB 池里用 10 位相对地址把 Prev/Next/Size/Flag 压进 4 B 块头；
*    本实现要支持任意地址、最大 4 GB 的段，块头用 8 B：Prev_Size + Size_Flag；
* 2. 原型用固定 32 B 粒度；本实现以 8 B 对齐，最小块 16 B（8 B 头 + 8 B 链表节点）；
* 3. 原型只有一条全局堆；本实现每个 Init_HalfFit 一个句柄，控制块放在段首；
* 4. 原型不处理非法指针；本实现增加入参校验、重复释放忽略、整堆自检。
*
*块布局（8 B 对齐）：
*   [Prev_Size 4 B][Size_Flag 4 B][用户数据 ......]
*   Prev_Size：前一个物理块的总字节，首块为 0；用于 O(1) 向前合并；
*   Size_Flag：高 29 位为本块总字节，低 3 位为标志，bit0 = 已分配；
*   下一块地址 = 本块地址 + Size；尾哨兵的 Size=0 且 USED 置位。
*
*空闲块在用户区前 8 B 放双向链表节点（Next/Prev 都是相对 Base 的 32 位偏移，0 表示空），
*所以最小块必须 ≥ 16 B；用户申请 1～8 B 时也给 16 B 块。
*/

//空闲链表节点：放在空闲块的用户区，覆盖 8 B
typedef struct HalfFit_Node
{
	UINT_L Next;//下一个空闲块相对 Base 的偏移，0 表示链尾
	UINT_L Prev;//上一个空闲块相对 Base 的偏移，0 表示链首
}HalfFit_Node;

//块头：8 B
typedef struct HalfFit_Block
{
	UINT_L Prev_Size;//前一个物理块的总字节，首块为 0
	UINT_L Size_Flag;//总字节 | 标志位
}HalfFit_Block;

//堆控制块：放在内存段起点，块区从 First 开始
struct HalfFit_Control
{
	UINT_L Magic;//魔数，防止未初始化/野句柄
	Byte* Base;//对齐后的内存段起点
	UINT_L Segment;//对齐后的内存段总字节
	UINT_L Total;//可分配块区总字节（First～End）
	UINT_L First;//首块偏移
	UINT_L End;//尾哨兵偏移
	UINT_L Bitmap;//非空级别位图，bit i 对应第 i 条空闲链
	UINT_L Free_Head[HF_CLASS_COUNT];//每条空闲链的头偏移
	UINT_L Available;//当前空闲块可给用户的字节总和
	UINT_L Used;//当前已分配块的总字节（含块头）
	UINT_L Max_Used;//历史峰值已分配块字节
	UINT_L Free_Count;//空闲块数量
	void (*Lock_State)(void);//可选加锁回调
	void (*Unlock_State)(void);//可选解锁回调
};

//内存对齐：向上取到 8 的倍数
#define HF_ALIGN_SIZE(size) (((size) + (HF_ALIGN_BYTE - 1u)) & ~(HF_ALIGN_BYTE - 1u))

#define HF_ALL_BITS 0xFFFFFFFFu

#define HF_NULL_OFFSET 0u

// ---------------------------------------------位运算与地址换算

//统计 32 位整数的前导零；调用者保证 value != 0
static UINT_L HF_Clz32(UINT_L value)
{
#if (defined(__GNUC__) || defined(__clang__)) && !defined(HF_NO_BUILTIN)
	return (UINT_L)__builtin_clz(value);
#else
	UINT_L count = 0;
	if ((value & 0xFFFF0000u) == 0) { count += 16u; value <<= 16; }
	if ((value & 0xFF000000u) == 0) { count += 8u; value <<= 8; }
	if ((value & 0xF0000000u) == 0) { count += 4u; value <<= 4; }
	if ((value & 0xC0000000u) == 0) { count += 2u; value <<= 2; }
	if ((value & 0x80000000u) == 0) { count += 1u; }
	return count;
#endif
}

//统计 32 位整数的尾随零；调用者保证 value != 0
static UINT_L HF_Ctz32(UINT_L value)
{
#if (defined(__GNUC__) || defined(__clang__)) && !defined(HF_NO_BUILTIN)
	return (UINT_L)__builtin_ctz(value);
#else
	UINT_L count = 0;
	if ((value & 0x0000FFFFu) == 0) { count += 16u; value >>= 16; }
	if ((value & 0x000000FFu) == 0) { count += 8u; value >>= 8; }
	if ((value & 0x0000000Fu) == 0) { count += 4u; value >>= 4; }
	if ((value & 0x00000003u) == 0) { count += 2u; value >>= 2; }
	if ((value & 0x00000001u) == 0) { count += 1u; }
	return count;
#endif
}

//块大小所在的级别：floor(log2(size))；size 必须 ≥ HF_MIN_BLOCK
static UINT_L HF_Class_Floor(UINT_L size)
{
	return 31u - HF_Clz32(size);
}

//请求需要的级别：ceil(log2(size))；保证该级别块的总字节 ≥ size
static UINT_L HF_Class_Ceil(UINT_L size)
{
	return (size <= 1u) ? 0u : (32u - HF_Clz32(size - 1u));
}

//Half-Fit 的分配尺寸：把需求向上取整到 2 的幂
//这样同一请求释放后仍落在同一个级别，下一次同尺寸请求可以直接复用；
//代价是最坏 50% 的内部碎片（请求刚好超过 2^(i-1)，却拿到 2^i 的块）。
static UINT_L HF_Alloc_Size(UINT_L cls)
{
	return (cls >= 31u) ? 0x80000000u : (1u << cls);
}

//根据偏移取块头
static HalfFit_Block* HF_Block_At(My_HalfFit heap, UINT_L offset)
{
	return (HalfFit_Block*)(heap->Base + offset);
}

//根据偏移取空闲链表节点
static HalfFit_Node* HF_Node_At(My_HalfFit heap, UINT_L offset)
{
	return (HalfFit_Node*)(heap->Base + offset + HF_BLOCK_HEAD);
}

//块总字节
static UINT_L HF_Block_Size(My_HalfFit heap, UINT_L offset)
{
	return HF_Block_At(heap, offset)->Size_Flag & HF_SIZE_MASK;
}

//块是否已分配
static UINT_L HF_Block_Used(My_HalfFit heap, UINT_L offset)
{
	return HF_Block_At(heap, offset)->Size_Flag & HF_USED;
}

//写块头；size 会先与掩码相与，used 只取 0/1
static void HF_Write_Block(My_HalfFit heap, UINT_L offset, UINT_L prev_size, UINT_L size, UINT_L used)
{
	HalfFit_Block* block = HF_Block_At(heap, offset);
	block->Prev_Size = prev_size;
	block->Size_Flag = (size & HF_SIZE_MASK) | (used ? HF_USED : 0u);
}

//把“下一块”的 Prev_Size 改成 size；失败返回 0
static UINT_L HF_Set_Next_Prev(My_HalfFit heap, UINT_L offset, UINT_L size)
{
	UINT_L next = offset + size;
	if (next > heap->End) return 0;
	HF_Block_At(heap, next)->Prev_Size = size;
	return 1;
}

// ---------------------------------------------空闲链表

//头插空闲块
static void HF_List_Push(My_HalfFit heap, UINT_L cls, UINT_L offset)
{
	HalfFit_Node* node = HF_Node_At(heap, offset);
	UINT_L head = heap->Free_Head[cls];
	node->Next = head, node->Prev = HF_NULL_OFFSET;
	if (head != HF_NULL_OFFSET) HF_Node_At(heap, head)->Prev = offset;
	heap->Free_Head[cls] = offset;
	heap->Bitmap |= (1u << cls);
}

//从指定级别摘除一个空闲块
static void HF_List_Remove(My_HalfFit heap, UINT_L cls, UINT_L offset)
{
	HalfFit_Node* node = HF_Node_At(heap, offset);
	UINT_L next = node->Next, prev = node->Prev;
	if (prev != HF_NULL_OFFSET) HF_Node_At(heap, prev)->Next = next;
	else heap->Free_Head[cls] = next;
	if (next != HF_NULL_OFFSET) HF_Node_At(heap, next)->Prev = prev;
	if (heap->Free_Head[cls] == HF_NULL_OFFSET) heap->Bitmap &= ~(1u << cls);
}

//弹出指定级别的链首
static UINT_L HF_List_Pop(My_HalfFit heap, UINT_L cls)
{
	UINT_L offset = heap->Free_Head[cls];
	if (offset != HF_NULL_OFFSET) HF_List_Remove(heap, cls, offset);
	return offset;
}

//把一个已经写好块头、且内部没有相邻空闲块的空闲块入链并记账
static void HF_Link_Free(My_HalfFit heap, UINT_L offset, UINT_L prev_size, UINT_L size)
{
	HF_Write_Block(heap, offset, prev_size, size, 0u);
	HF_Set_Next_Prev(heap, offset, size);
	heap->Available += size - HF_BLOCK_HEAD;
	heap->Free_Count++;
	HF_List_Push(heap, HF_Class_Floor(size), offset);
}

//把 offset+size 处的空闲块并进来；返回合并后的大小
static UINT_L HF_Merge_Next_Free(My_HalfFit heap, UINT_L offset, UINT_L size)
{
	UINT_L next = offset + size;
	if (next >= heap->End) return size;
	if (HF_Block_Used(heap, next)) return size;
	{
		UINT_L next_size = HF_Block_Size(heap, next);
		if (next_size < HF_MIN_BLOCK || next + next_size > heap->End) return size;
		HF_List_Remove(heap, HF_Class_Floor(next_size), next);
		heap->Available -= next_size - HF_BLOCK_HEAD;
		heap->Free_Count--;
		return size + next_size;
	}
}

//在 offset 处放一个空闲块，并自动吃掉后面的空闲块
static void HF_Add_Free_After(My_HalfFit heap, UINT_L offset, UINT_L size, UINT_L prev_size)
{
	size = HF_Merge_Next_Free(heap, offset, size);
	HF_Link_Free(heap, offset, prev_size, size);
}

// ---------------------------------------------入参校验

//判断堆句柄是否可用
static UINT_L HF_Valid_Heap(My_HalfFit heap)
{
	if (heap == NULL || heap->Magic != HF_MAGIC || heap->Base == NULL) return 0;
	return 1;
}

//把一个用户指针换算成已分配块的偏移与总字节；成功返回 1
static UINT_L HF_Get_Used_Block(My_HalfFit heap, void* addr, UINT_L* offset, UINT_L* size)
{
	UINT_L off = 0, block_size = 0, prev_size = 0;
	HalfFit_Block* block = NULL;
	if (offset == NULL || size == NULL || addr == NULL) return 0;
	if ((Byte*)addr < heap->Base + heap->First + HF_BLOCK_HEAD) return 0;
	if ((Byte*)addr >= heap->Base + heap->End) return 0;
	off = (UINT_L)((Byte*)addr - heap->Base);
	if (off < HF_BLOCK_HEAD) return 0;
	off -= HF_BLOCK_HEAD;
	if ((off & (HF_ALIGN_BYTE - 1u)) != 0 || off < heap->First || off >= heap->End) return 0;
	block = HF_Block_At(heap, off);
	block_size = block->Size_Flag & HF_SIZE_MASK;
	if ((block->Size_Flag & HF_USED) == 0) return 0;
	if (block_size < HF_MIN_BLOCK || (block_size & (HF_ALIGN_BYTE - 1u)) != 0) return 0;
	if (off + block_size > heap->End) return 0;
	if (HF_Block_At(heap, off + block_size)->Prev_Size != block_size) return 0;
	prev_size = block->Prev_Size;
	if (prev_size != 0 && ((prev_size & (HF_ALIGN_BYTE - 1u)) != 0 || prev_size > off)) return 0;
	*offset = off;
	*size = block_size;
	return 1;
}

// ---------------------------------------------初始化 / 反初始化

/*
*函数功能：初始化 Half-Fit 堆；
*形参参数：
* {
* start_addr：调用者提供的内存段起点；
* length：内存段字节数（最大 4 GB）；
* Lock_State / Unlock_State：可选的加锁/解锁回调，允许为 NULL；
* }
* 返回值：成功返回堆句柄，失败返回 NULL；
*/
My_HalfFit Init_HalfFit(void* start_addr, UINT_L length, void (*Lock_State)(void), void (*Unlock_State)(void))
{
	UINT_L raw = 0, pad = 0, first = 0, end = 0, total = 0;
	Byte* base = NULL;
	My_HalfFit heap = NULL;

	if (start_addr == NULL || length < (UINT_L)sizeof(HalfFit_Control) + HF_MIN_BLOCK + HF_BLOCK_HEAD) return NULL;
	raw = (UINT_L)(size_t)start_addr;
	pad = (HF_ALIGN_BYTE - (raw & (HF_ALIGN_BYTE - 1u))) & (HF_ALIGN_BYTE - 1u);
	if (length <= pad) return NULL;
	base = (Byte*)start_addr + pad;
	length -= pad;
	first = HF_ALIGN_SIZE((UINT_L)sizeof(HalfFit_Control));
	end = (length - HF_BLOCK_HEAD) & ~(HF_ALIGN_BYTE - 1u);
	if (first + HF_MIN_BLOCK > end) return NULL;
	total = end - first;

	heap = (My_HalfFit)base;
	heap->Magic = HF_MAGIC;
	heap->Base = base;
	heap->Segment = length;
	heap->Total = total;
	heap->First = first;
	heap->End = end;
	heap->Bitmap = 0;
	heap->Available = 0;
	heap->Used = 0;
	heap->Max_Used = 0;
	heap->Free_Count = 0;
	heap->Lock_State = Lock_State;
	heap->Unlock_State = Unlock_State;
	{
		UINT_L i = 0;
		for (; i < HF_CLASS_COUNT; i++) heap->Free_Head[i] = HF_NULL_OFFSET;
	}

	//内存段布局：[控制块][首块 ...... ][尾哨兵 8 B]
	HF_Write_Block(heap, first, 0u, total, 0u);
	HF_Write_Block(heap, end, total, 0u, HF_USED);
	HF_Link_Free(heap, first, 0u, total);
	return heap;
}

//反初始化：清魔数和锁回调；内存段归还调用者
void Uninit_HalfFit(My_HalfFit heap)
{
	if (heap == NULL) return;
	heap->Magic = 0;
	heap->Base = NULL;
	heap->Lock_State = NULL;
	heap->Unlock_State = NULL;
}

// ---------------------------------------------申请 / 释放 / 重分配

/*
*函数功能：申请一块内存；
*形参参数：
* {
* size：用户请求字节数，0 返回 NULL；
* }
* 返回值：成功返回 8 B 对齐的用户地址，失败返回 NULL；
*
*申请路径（严格 O(1)，不遍历链表找块）：
* 1. 需要量 need = align(size + 8)，取级别 cls = ceil(log2(need))；
* 2. 实际分配尺寸 alloc = 2^cls（Half-Fit 的向上取整）；
* 3. 位图里取“≥ cls 的第一个非空级别”j，弹出链首块（必然 ≥ 2^j ≥ alloc）；
* 4. 剩余 ≥ 16 B 就切出 remainder，按 remainder 的 floor 级别入链；
*    剩余 < 16 B 就把整块给调用者，避免产生无法再分割的碎块。
*/
void* HalfFit_malloc(My_HalfFit heap, UINT_L size)
{
	UINT_L need = 0, cls = 0, mask = 0, index = 0;
	UINT_L offset = 0, total = 0, prev_size = 0, alloc_size = 0, remain = 0;
	UINT_L alloc_need = 0;

	if (!HF_Valid_Heap(heap) || size == 0) return NULL;
	if (size > HF_SIZE_MASK - HF_BLOCK_HEAD - HF_ALIGN_BYTE) return NULL;
	need = HF_ALIGN_SIZE(size + HF_BLOCK_HEAD);
	if (need < HF_MIN_BLOCK) need = HF_MIN_BLOCK;
	if (need > HF_SIZE_MASK) return NULL;
	cls = HF_Class_Ceil(need);
	if (cls >= HF_CLASS_COUNT) return NULL;
	if (cls < HF_CLASS_MIN) cls = HF_CLASS_MIN;
	alloc_need = HF_Alloc_Size(cls);
	if (alloc_need < need || alloc_need > HF_SIZE_MASK) return NULL;
	mask = heap->Bitmap & (HF_ALL_BITS << cls);
	if (mask == 0) return NULL;
	index = HF_Ctz32(mask);
	offset = HF_List_Pop(heap, index);
	if (offset == HF_NULL_OFFSET) return NULL;

	total = HF_Block_Size(heap, offset);
	if (total < alloc_need || offset + total > heap->End) return NULL;
	prev_size = HF_Block_At(heap, offset)->Prev_Size;
	heap->Available -= total - HF_BLOCK_HEAD;
	heap->Free_Count--;

	if (total - alloc_need >= HF_MIN_BLOCK)
	{//切出 remainder：Prev_Size = alloc_need，自身大小 = total - alloc_need
		alloc_size = alloc_need;
		remain = total - alloc_need;
		HF_Write_Block(heap, offset + alloc_need, alloc_need, remain, 0u);
		HF_Set_Next_Prev(heap, offset + alloc_need, remain);
		HF_Write_Block(heap, offset, prev_size, alloc_need, HF_USED);
		heap->Available += remain - HF_BLOCK_HEAD;
		heap->Free_Count++;
		HF_List_Push(heap, HF_Class_Floor(remain), offset + alloc_need);
	}
	else
	{//剩余不足一个最小块，整块给出
		alloc_size = total;
		HF_Write_Block(heap, offset, prev_size, total, HF_USED);
	}

	heap->Used += alloc_size;
	if (heap->Used > heap->Max_Used) heap->Max_Used = heap->Used;
	return (void*)(heap->Base + offset + HF_BLOCK_HEAD);
}

/*
*函数功能：释放一块内存；
*形参参数：
* {
* addr：HalfFit_malloc 返回的地址；NULL、越界、未对齐、重复释放都直接忽略；
* }
* 返回值：无；
*
*释放路径（严格 O(1)）：
* 1. 用块头 Size 找下一块，若空闲则从它的级别链摘除并合并；
* 2. 用块头 Prev_Size 找前一块，若空闲则摘除并合并；
* 3. 合并后的块按 floor(log2(Size)) 入链，并修正“下一块的 Prev_Size”。
*/
void HalfFit_free(My_HalfFit heap, void* addr)
{
	UINT_L offset = 0, size = 0, prev_size = 0, next = 0;

	if (!HF_Valid_Heap(heap) || addr == NULL) return;
	if (!HF_Get_Used_Block(heap, addr, &offset, &size)) return;
	prev_size = HF_Block_At(heap, offset)->Prev_Size;
	heap->Used -= size;

	//先向后合并：下一块若空闲，摘链、扣账、累加大小
	next = offset + size;
	if (next < heap->End && HF_Block_Used(heap, next) == 0)
	{
		UINT_L next_size = HF_Block_Size(heap, next);
		if (next_size >= HF_MIN_BLOCK && next + next_size <= heap->End)
		{
			HF_List_Remove(heap, HF_Class_Floor(next_size), next);
			heap->Available -= next_size - HF_BLOCK_HEAD;
			heap->Free_Count--;
			size += next_size;
		}
	}

	//再向前合并：Prev_Size 是前块总字节，前块空闲才合并
	if (prev_size != 0)
	{
		UINT_L prev = offset - prev_size;
		if (prev >= heap->First && HF_Block_Used(heap, prev) == 0)
		{
			UINT_L prev_real = HF_Block_Size(heap, prev);
			if (prev_real == prev_size)
			{
				HF_List_Remove(heap, HF_Class_Floor(prev_size), prev);
				heap->Available -= prev_size - HF_BLOCK_HEAD;
				heap->Free_Count--;
				offset = prev;
				size += prev_size;
				prev_size = HF_Block_At(heap, prev)->Prev_Size;
			}
		}
	}

	HF_Link_Free(heap, offset, prev_size, size);
}

/*
*函数功能：重新分配内存；
*形参参数：
* {
* addr：原块地址；NULL 等价 malloc；
* size：新大小；0 等价 free 并返回 NULL；
* }
* 返回值：成功返回用户地址（可能原地扩展/缩小），失败返回 NULL 且原块不动；
*/
void* HalfFit_realloc(My_HalfFit heap, void* addr, UINT_L size)
{
	UINT_L offset = 0, old_total = 0, need = 0, alloc_need = 0;
	UINT_L prev_size = 0, next = 0, next_size = 0, total = 0, remain = 0;

	if (!HF_Valid_Heap(heap)) return NULL;
	if (addr == NULL) return HalfFit_malloc(heap, size);
	if (size == 0) { HalfFit_free(heap, addr); return NULL; }
	if (!HF_Get_Used_Block(heap, addr, &offset, &old_total)) return NULL;
	if (size > HF_SIZE_MASK - HF_BLOCK_HEAD - HF_ALIGN_BYTE) return NULL;
	need = HF_ALIGN_SIZE(size + HF_BLOCK_HEAD);
	if (need < HF_MIN_BLOCK) need = HF_MIN_BLOCK;
	if (need > HF_SIZE_MASK) return NULL;
	if (HF_Class_Ceil(need) >= HF_CLASS_COUNT) return NULL;
	alloc_need = HF_Alloc_Size(HF_Class_Ceil(need));
	if (alloc_need < need || alloc_need > HF_SIZE_MASK) return NULL;
	prev_size = HF_Block_At(heap, offset)->Prev_Size;

	if (alloc_need <= old_total)
	{//缩小：剩余 ≥ 16 B 就切出去，并按剩余块大小重新入链
		if (old_total - alloc_need >= HF_MIN_BLOCK)
		{
			remain = old_total - alloc_need;
			HF_Write_Block(heap, offset + alloc_need, alloc_need, remain, 0u);
			HF_Set_Next_Prev(heap, offset + alloc_need, remain);
			HF_Write_Block(heap, offset, prev_size, alloc_need, HF_USED);
			HF_Add_Free_After(heap, offset + alloc_need, remain, alloc_need);
			heap->Used -= old_total - alloc_need;
		}
		return addr;
	}

	//原地扩展：下一块空闲且合起来够用
	next = offset + old_total;
	if (next < heap->End && HF_Block_Used(heap, next) == 0)
	{
		next_size = HF_Block_Size(heap, next);
		if (next_size >= HF_MIN_BLOCK && old_total + next_size >= alloc_need)
		{
			HF_List_Remove(heap, HF_Class_Floor(next_size), next);
			heap->Available -= next_size - HF_BLOCK_HEAD;
			heap->Free_Count--;
			total = old_total + next_size;
			if (total - alloc_need >= HF_MIN_BLOCK)
			{
				remain = total - alloc_need;
				HF_Write_Block(heap, offset + alloc_need, alloc_need, remain, 0u);
				HF_Set_Next_Prev(heap, offset + alloc_need, remain);
				HF_Write_Block(heap, offset, prev_size, alloc_need, HF_USED);
				HF_Add_Free_After(heap, offset + alloc_need, remain, alloc_need);
				heap->Used += alloc_need - old_total;
			}
			else
			{
				HF_Write_Block(heap, offset, prev_size, total, HF_USED);
				HF_Set_Next_Prev(heap, offset, total);
				heap->Used += total - old_total;
			}
			if (heap->Used > heap->Max_Used) heap->Max_Used = heap->Used;
			return addr;
		}
	}

	//不能原地扩展：申请新块、拷贝旧数据、释放旧块
	{
		void* fresh = HalfFit_malloc(heap, size);
		UINT_L copy = old_total - HF_BLOCK_HEAD;
		if (fresh == NULL) return NULL;
		if (copy > size) copy = size;
		HalfFit_Memcpy(fresh, (void*)(heap->Base + offset + HF_BLOCK_HEAD), copy);
		HalfFit_free(heap, addr);
		return fresh;
	}
}

/*
*函数功能：申请并清零；
*形参参数：
* {
* num：元素个数；
* size：元素字节数；
* }
* 返回值：成功返回用户地址，失败或溢出返回 NULL；
*/
void* HalfFit_calloc(My_HalfFit heap, UINT_L num, UINT_L size)
{
	UINT_L total = 0;
	void* addr = NULL;
	if (num == 0 || size == 0) return NULL;
	if (num > HF_ALL_BITS / size) return NULL;
	total = num * size;
	addr = HalfFit_malloc(heap, total);
	if (addr != NULL) HalfFit_Memset(addr, 0, total);
	return addr;
}

// ---------------------------------------------线程安全薄壳

//加锁申请；锁回调为空时不加锁
void* HalfFit_malloc_Safe(My_HalfFit heap, UINT_L size)
{
	void* addr = NULL;
	if (!HF_Valid_Heap(heap)) return NULL;
	if (heap->Lock_State != NULL) heap->Lock_State();
	addr = HalfFit_malloc(heap, size);
	if (heap->Unlock_State != NULL) heap->Unlock_State();
	return addr;
}

//加锁释放
void HalfFit_free_Safe(My_HalfFit heap, void* addr)
{
	if (!HF_Valid_Heap(heap)) return;
	if (heap->Lock_State != NULL) heap->Lock_State();
	HalfFit_free(heap, addr);
	if (heap->Unlock_State != NULL) heap->Unlock_State();
}

//加锁重分配
void* HalfFit_realloc_Safe(My_HalfFit heap, void* addr, UINT_L size)
{
	void* fresh = NULL;
	if (!HF_Valid_Heap(heap)) return NULL;
	if (heap->Lock_State != NULL) heap->Lock_State();
	fresh = HalfFit_realloc(heap, addr, size);
	if (heap->Unlock_State != NULL) heap->Unlock_State();
	return fresh;
}

//加锁 calloc
void* HalfFit_calloc_Safe(My_HalfFit heap, UINT_L num, UINT_L size)
{
	void* fresh = NULL;
	if (!HF_Valid_Heap(heap)) return NULL;
	if (heap->Lock_State != NULL) heap->Lock_State();
	fresh = HalfFit_calloc(heap, num, size);
	if (heap->Unlock_State != NULL) heap->Unlock_State();
	return fresh;
}

// ---------------------------------------------统计接口

//可分配块区总字节
UINT_L Get_HalfFit_Total(My_HalfFit heap)
{
	return HF_Valid_Heap(heap) ? heap->Total : 0;
}

//当前空闲块可给用户的字节总和
UINT_L Get_HalfFit_Available(My_HalfFit heap)
{
	return HF_Valid_Heap(heap) ? heap->Available : 0;
}

//当前已分配块总字节（含块头）
UINT_L Get_HalfFit_Used(My_HalfFit heap)
{
	return HF_Valid_Heap(heap) ? heap->Used : 0;
}

//控制块、对齐、尾哨兵占用
UINT_L Get_HalfFit_Overhead(My_HalfFit heap)
{
	if (!HF_Valid_Heap(heap)) return 0;
	return heap->Segment - heap->Total;
}

//用户块可写字节
UINT_L Get_HalfFit_Block_Size(My_HalfFit heap, void* addr)
{
	UINT_L offset = 0, size = 0;
	if (!HF_Valid_Heap(heap)) return 0;
	if (!HF_Get_Used_Block(heap, addr, &offset, &size)) return 0;
	return size - HF_BLOCK_HEAD;
}

//空闲块数量
UINT_L Get_HalfFit_Free_Count(My_HalfFit heap)
{
	return HF_Valid_Heap(heap) ? heap->Free_Count : 0;
}

//最大空闲块可给用户的字节；需要遍历所有空闲块，仅用于统计
UINT_L Get_HalfFit_Max_Free(My_HalfFit heap)
{
	UINT_L cls = 0, best = 0;
	if (!HF_Valid_Heap(heap)) return 0;
	for (; cls < HF_CLASS_COUNT; cls++)
	{
		UINT_L offset = heap->Free_Head[cls], steps = 0;
		while (offset != HF_NULL_OFFSET && steps <= heap->Free_Count)
		{
			UINT_L size = HF_Block_Size(heap, offset);
			if (size >= HF_MIN_BLOCK && size - HF_BLOCK_HEAD > best) best = size - HF_BLOCK_HEAD;
			offset = HF_Node_At(heap, offset)->Next;
			steps++;
		}
	}
	return best;
}

//最小空闲块可给用户的字节；没有空闲块返回 0
UINT_L Get_HalfFit_Min_Free(My_HalfFit heap)
{
	UINT_L cls = 0, worst = HF_ALL_BITS;
	if (!HF_Valid_Heap(heap)) return 0;
	for (; cls < HF_CLASS_COUNT; cls++)
	{
		UINT_L offset = heap->Free_Head[cls], steps = 0;
		while (offset != HF_NULL_OFFSET && steps <= heap->Free_Count)
		{
			UINT_L size = HF_Block_Size(heap, offset);
			if (size >= HF_MIN_BLOCK && size - HF_BLOCK_HEAD < worst) worst = size - HF_BLOCK_HEAD;
			offset = HF_Node_At(heap, offset)->Next;
			steps++;
		}
	}
	return (worst == HF_ALL_BITS) ? 0 : worst;
}

//历史峰值已分配块字节
UINT_L Get_HalfFit_Max_Used(My_HalfFit heap)
{
	return HF_Valid_Heap(heap) ? heap->Max_Used : 0;
}

// ---------------------------------------------整堆自检

/*
*函数功能：逐块校验 Half-Fit 的不变量；
*形参参数：
* {
* heap：堆句柄；
* Error_Addr：回传出错地址，可为 NULL；
* }
* 返回值：HALF_FIT_OK 表示通过，其余为错误码；
*
*校验项：
* 1. 块大小、对齐、Prev_Size、尾哨兵；
* 2. 相邻空闲块、空闲链表双向关系、位图与链表一致；
* 3. Used/Available/Free_Count 与逐块统计对账。
*/
UINT_L Check_HalfFit(My_HalfFit heap, void** Error_Addr)
{
	UINT_L offset = 0, prev_size = 0, prev_free = 0;
	UINT_L sum = 0, used_sum = 0, free_sum = 0, free_count = 0;
	UINT_L blocks = 0, max_blocks = 0, bitmap = 0;
	UINT_L counts[HF_CLASS_COUNT];
	UINT_L i = 0;

	if (Error_Addr != NULL) *Error_Addr = NULL;
	if (!HF_Valid_Heap(heap)) return HALF_FIT_UNINIT;
	if (heap->First < (UINT_L)sizeof(HalfFit_Control) || heap->First >= heap->End ||
		(heap->First & (HF_ALIGN_BYTE - 1u)) != 0 || (heap->End & (HF_ALIGN_BYTE - 1u)) != 0 ||
		heap->End > heap->Segment || heap->End - heap->First != heap->Total)
	{
		if (Error_Addr != NULL) *Error_Addr = heap->Base;
		return HALF_FIT_BAD_ADDR;
	}
	for (; i < HF_CLASS_COUNT; i++) counts[i] = 0;
	max_blocks = heap->Total / HF_MIN_BLOCK + 2u;

	offset = heap->First;
	while (offset < heap->End)
	{
		HalfFit_Block* block = HF_Block_At(heap, offset);
		UINT_L size = block->Size_Flag & HF_SIZE_MASK;
		if ((offset & (HF_ALIGN_BYTE - 1u)) != 0 || offset < heap->First)
		{
			if (Error_Addr != NULL) *Error_Addr = heap->Base + offset;
			return HALF_FIT_BAD_ADDR;
		}
		if (size < HF_MIN_BLOCK || (size & (HF_ALIGN_BYTE - 1u)) != 0 || size > heap->End - offset)
		{
			if (Error_Addr != NULL) *Error_Addr = heap->Base + offset;
			return HALF_FIT_BAD_HEAD;
		}
		if (block->Prev_Size != prev_size)
		{
			if (Error_Addr != NULL) *Error_Addr = heap->Base + offset;
			return HALF_FIT_BAD_PREV;
		}
		if (blocks > max_blocks)
		{//块数超过总字节/最小块，说明链表成环或块大小被写坏
			if (Error_Addr != NULL) *Error_Addr = heap->Base + offset;
			return HALF_FIT_BAD_HEAD;
		}
		if (block->Size_Flag & HF_USED)
		{
			used_sum += size;
			prev_free = 0;
		}
		else
		{
			UINT_L cls = HF_Class_Floor(size);
			if (prev_free)
			{
				if (Error_Addr != NULL) *Error_Addr = heap->Base + offset;
				return HALF_FIT_ADJACENT_FREE;
			}
			if (cls < HF_CLASS_MIN || cls >= HF_CLASS_COUNT)
			{
				if (Error_Addr != NULL) *Error_Addr = heap->Base + offset;
				return HALF_FIT_BAD_HEAD;
			}
			counts[cls]++;
			free_sum += size - HF_BLOCK_HEAD;
			free_count++;
			prev_free = 1;
		}
		sum += size;
		blocks++;
		prev_size = size;
		offset += size;
	}

	if (offset != heap->End)
	{
		if (Error_Addr != NULL) *Error_Addr = heap->Base + heap->End;
		return HALF_FIT_BAD_ADDR;
	}
	{
		HalfFit_Block* end_block = HF_Block_At(heap, heap->End);
		if ((end_block->Size_Flag & HF_SIZE_MASK) != 0 || (end_block->Size_Flag & HF_USED) == 0)
		{
			if (Error_Addr != NULL) *Error_Addr = heap->Base + heap->End;
			return HALF_FIT_BAD_HEAD;
		}
		if (end_block->Prev_Size != prev_size)
		{
			if (Error_Addr != NULL) *Error_Addr = heap->Base + heap->End;
			return HALF_FIT_BAD_PREV;
		}
	}
	if (sum != heap->Total || heap->Used != used_sum ||
		heap->Available != free_sum || heap->Free_Count != free_count ||
		used_sum + free_sum + free_count * HF_BLOCK_HEAD != heap->Total)
	{
		if (Error_Addr != NULL) *Error_Addr = heap->Base + heap->First;
		return HALF_FIT_SUM_MISMATCH;
	}

	for (i = 0; i < HF_CLASS_COUNT; i++)
	{
		UINT_L offset_list = heap->Free_Head[i], prev = HF_NULL_OFFSET, steps = 0;
		if (offset_list == HF_NULL_OFFSET)
		{
			if (counts[i] != 0)
			{
				if (Error_Addr != NULL) *Error_Addr = heap->Base + heap->First;
				return HALF_FIT_BAD_BITMAP;
			}
			continue;
		}
		if (counts[i] == 0 || (heap->Bitmap & (1u << i)) == 0)
		{
			if (Error_Addr != NULL) *Error_Addr = heap->Base + offset_list;
			return HALF_FIT_BAD_BITMAP;
		}
		bitmap |= (1u << i);
		while (offset_list != HF_NULL_OFFSET && steps <= counts[i] + 2u)
		{
			HalfFit_Block* block = NULL;
			HalfFit_Node* node = NULL;
			if (offset_list < heap->First || offset_list >= heap->End ||
				(offset_list & (HF_ALIGN_BYTE - 1u)) != 0)
			{
				if (Error_Addr != NULL) *Error_Addr = heap->Base + offset_list;
				return HALF_FIT_BAD_LIST;
			}
			block = HF_Block_At(heap, offset_list);
			node = HF_Node_At(heap, offset_list);
			if ((block->Size_Flag & HF_USED) != 0 ||
				HF_Class_Floor(block->Size_Flag & HF_SIZE_MASK) != i ||
				node->Prev != prev)
			{
				if (Error_Addr != NULL) *Error_Addr = heap->Base + offset_list;
				return HALF_FIT_BAD_LIST;
			}
			prev = offset_list;
			offset_list = node->Next;
			steps++;
		}
		if (steps != counts[i])
		{
			if (Error_Addr != NULL) *Error_Addr = heap->Base + heap->First;
			return HALF_FIT_COUNT_MISMATCH;
		}
	}
	if (bitmap != heap->Bitmap)
	{
		if (Error_Addr != NULL) *Error_Addr = heap->Base + heap->First;
		return HALF_FIT_BAD_BITMAP;
	}
	return HALF_FIT_OK;
}

// ---------------------------------------------无 libc 的内存操作

//清零
void HalfFit_Memset(void* addr, int value, UINT_L length)
{
	Byte* goal = (Byte*)addr;
	Byte byte_value = (Byte)value;
	if (goal == NULL || length == 0) return;
	while (length-- > 0) *goal++ = byte_value;
}

//拷贝：支持源/目标重叠；地址比较用 uintptr_t，避免不同对象指针比较的未定义行为
void* HalfFit_Memcpy(void* goal, const void* origin, UINT_L length)
{
	Byte* goal_byte = (Byte*)goal;
	const Byte* origin_byte = (const Byte*)origin;
	uintptr_t goal_addr = (uintptr_t)goal;
	uintptr_t origin_addr = (uintptr_t)origin;
	if (goal_byte == NULL || origin_byte == NULL || length == 0) return goal;
	if (goal_byte == origin_byte) return goal;
	if (goal_addr < origin_addr)
	{
		while (length-- > 0) *goal_byte++ = *origin_byte++;
	}
	else
	{
		goal_byte += length;
		origin_byte += length;
		while (length-- > 0) *--goal_byte = *--origin_byte;
	}
	return goal;
}
