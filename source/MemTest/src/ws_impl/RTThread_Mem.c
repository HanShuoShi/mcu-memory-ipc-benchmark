#include"RTThread_Mem.h"

#include<stddef.h>
#include<stdint.h>
#include<string.h>

/*
*RT-Thread small memory 等价移植
*
*内存段布局：
*    [ Rt_Smem 块头 12B ][ 用户数据 ... ][ Rt_Smem 块头 ][ 用户数据 ... ] ...
*next / prev 是相对堆起点的字节偏移，next == RT_OFF_END 表示堆尾；
*块大小由「下一块偏移 - 本块偏移」得出，因此不需要单独的 size 字段。
*/

#define RT_ALIGN_SIZE   4u
#define RT_ALIGN_MASK   (RT_ALIGN_SIZE - 1u)
#define RT_OFF_END      0xFFFFFFFFu//链表结束标记
#define RT_SMEM_MAGIC   0x534Du//"SM"，与 16 位 Magic 字段同宽

typedef struct
{
	unsigned short Magic;
	unsigned short Used;//0 空闲、1 已用
	unsigned int Next;//下一块的字节偏移
	unsigned int Prev;//上一块的字节偏移
} Rt_Smem;//12 字节

typedef struct
{
	unsigned char* Base;//对齐后的堆区起点
	unsigned int Total;//堆区总字节
	unsigned int Used_Bytes;//已用块的总字节(含块头)
} Rt_Smem_Ctx;

static Rt_Smem_Ctx Smem_Ctx;

static Rt_Smem* Smem_At(unsigned int offset)
{
	return (Rt_Smem*)(Smem_Ctx.Base + offset);
}

static unsigned int Smem_Offset(Rt_Smem* block)
{
	return (unsigned int)((unsigned char*)block - Smem_Ctx.Base);
}

//块总字节 = 下一块偏移 - 本块偏移；最后一块算到堆尾
static unsigned int Smem_Size(Rt_Smem* block)
{
	unsigned int offset = Smem_Offset(block);
	unsigned int end = (block->Next == RT_OFF_END) ? Smem_Ctx.Total : block->Next;
	return end - offset;
}

void Rt_Smem_Init(void* start_addr, unsigned int length)
{
	uintptr_t addr = (uintptr_t)start_addr;
	unsigned int total = length;
	Rt_Smem* first = NULL;

	Smem_Ctx.Base = NULL;
	Smem_Ctx.Total = 0;
	Smem_Ctx.Used_Bytes = 0;
	if (total < sizeof(Rt_Smem) * 2) return;
	if ((addr & RT_ALIGN_MASK) != 0)
	{//起点向上对齐，长度相应扣掉填充
		unsigned int pad = RT_ALIGN_SIZE - (unsigned int)(addr & RT_ALIGN_MASK);
		addr += pad;
		total -= pad;
	}
	total &= ~RT_ALIGN_MASK;
	if (total < sizeof(Rt_Smem) * 2) return;

	Smem_Ctx.Base = (unsigned char*)addr;
	Smem_Ctx.Total = total;

	//整段作为唯一空闲块
	first = (Rt_Smem*)addr;
	first->Magic = RT_SMEM_MAGIC;
	first->Used = 0;
	first->Next = RT_OFF_END;
	first->Prev = RT_OFF_END;
}

void* Rt_Smem_Malloc(unsigned int size)
{
	unsigned int need = 0;
	unsigned int offset = 0;
	Rt_Smem* block = NULL;

	if (Smem_Ctx.Base == NULL) return NULL;
	if (size == 0) size = 1;
	if (size > 0xFFFFFFFFu - sizeof(Rt_Smem)) return NULL;
	need = size + sizeof(Rt_Smem);
	need = (need + RT_ALIGN_MASK) & ~RT_ALIGN_MASK;

	//从堆首线性扫描，找第一个够大的空闲块(首次适配)
	for (offset = 0;; offset = block->Next)
	{
		block = Smem_At(offset);
		if (block->Magic != RT_SMEM_MAGIC) return NULL;
		if (block->Used == 0 && Smem_Size(block) >= need) break;
		if (block->Next == RT_OFF_END) return NULL;
	}

	//够大就切分，后半块成为新的空闲块
	if (Smem_Size(block) - need >= sizeof(Rt_Smem) + RT_ALIGN_SIZE)
	{
		unsigned int new_offset = offset + need;
		Rt_Smem* rest = Smem_At(new_offset);
		rest->Magic = RT_SMEM_MAGIC;
		rest->Used = 0;
		rest->Next = block->Next;
		rest->Prev = offset;
		if (block->Next != RT_OFF_END) Smem_At(block->Next)->Prev = new_offset;
		block->Next = new_offset;
		Smem_Ctx.Used_Bytes += need;
	}
	else
	{//剩余太小，整块给用户
		Smem_Ctx.Used_Bytes += Smem_Size(block);
	}
	block->Used = 1;
	return (unsigned char*)block + sizeof(Rt_Smem);
}

void Rt_Smem_Free(void* addr)
{
	unsigned int offset = 0;
	Rt_Smem* block = NULL;

	if (addr == NULL || Smem_Ctx.Base == NULL) return;
	block = (Rt_Smem*)((unsigned char*)addr - sizeof(Rt_Smem));
	if (block->Magic != RT_SMEM_MAGIC || block->Used == 0) return;
	offset = Smem_Offset(block);
	if (offset >= Smem_Ctx.Total) return;

	Smem_Ctx.Used_Bytes -= Smem_Size(block);
	block->Used = 0;

	//先与后一个物理相邻块合并
	if (block->Next != RT_OFF_END)
	{
		Rt_Smem* next = Smem_At(block->Next);
		if (next->Used == 0)
		{
			block->Next = next->Next;
			if (next->Next != RT_OFF_END) Smem_At(next->Next)->Prev = offset;
		}
	}
	//再与前一个物理相邻块合并
	if (block->Prev != RT_OFF_END)
	{
		Rt_Smem* prev = Smem_At(block->Prev);
		if (prev->Used == 0 && prev->Magic == RT_SMEM_MAGIC)
		{
			prev->Next = block->Next;
			if (block->Next != RT_OFF_END) Smem_At(block->Next)->Prev = block->Prev;
		}
	}
}

void* Rt_Smem_Realloc(void* addr, unsigned int size)
{
	Rt_Smem* block = NULL;
	unsigned int offset = 0;
	unsigned int old_size = 0;
	unsigned int need = 0;
	void* fresh = NULL;

	if (addr == NULL) return Rt_Smem_Malloc(size);
	if (size == 0)
	{
		Rt_Smem_Free(addr);
		return NULL;
	}
	block = (Rt_Smem*)((unsigned char*)addr - sizeof(Rt_Smem));
	if (block->Magic != RT_SMEM_MAGIC || block->Used == 0) return NULL;
	offset = Smem_Offset(block);
	old_size = Smem_Size(block);

	if (size > 0xFFFFFFFFu - sizeof(Rt_Smem)) return NULL;
	need = size + sizeof(Rt_Smem);
	need = (need + RT_ALIGN_MASK) & ~RT_ALIGN_MASK;
	if (old_size >= need) return addr;

	//后一个块空闲且合起来够用时，原地吞并它(RT-Thread 的 realloc 会这么做)
	if (block->Next != RT_OFF_END)
	{
		Rt_Smem* next = Smem_At(block->Next);
		if (next->Used == 0 && old_size + Smem_Size(next) >= need)
		{
			unsigned int combined = old_size + Smem_Size(next);
			block->Next = next->Next;
			if (next->Next != RT_OFF_END) Smem_At(next->Next)->Prev = offset;
			if (combined - need >= sizeof(Rt_Smem) + RT_ALIGN_SIZE)
			{//吞并后还有富余，再切出一块空闲块
				unsigned int new_offset = offset + need;
				Rt_Smem* rest = Smem_At(new_offset);
				rest->Magic = RT_SMEM_MAGIC;
				rest->Used = 0;
				rest->Next = block->Next;
				rest->Prev = offset;
				if (block->Next != RT_OFF_END) Smem_At(block->Next)->Prev = new_offset;
				block->Next = new_offset;
				Smem_Ctx.Used_Bytes += need - old_size;
			}
			else
			{
				Smem_Ctx.Used_Bytes += combined - old_size;
			}
			return addr;
		}
	}

	fresh = Rt_Smem_Malloc(size);
	if (fresh == NULL) return NULL;
	memcpy(fresh, addr, old_size - sizeof(Rt_Smem) < size ? old_size - sizeof(Rt_Smem) : size);
	Rt_Smem_Free(addr);
	return fresh;
}

unsigned int Rt_Smem_Available(void)
{
	if (Smem_Ctx.Base == NULL) return 0;
	return Smem_Ctx.Total - Smem_Ctx.Used_Bytes;
}

unsigned int Rt_Smem_Total(void)
{
	return Smem_Ctx.Total;
}
