#include"Memory.h"

#include<stdint.h>
#include<string.h>

/*
*位图分配器（64 位字扫描版）
*
*内存段布局与原来完全一致：
*    [ Manage_Head ][ 位图 ][ 8 字节粒度的块区 ]
*每个块仍用 8 字节的 Bitmap_Memory 记录块总长度，用户指针 = 块首 + 8。
*
*改动只在“怎么找连续空闲位”和“怎么标记位”：
*  1. 位图按 64 位字访问，用 ctz/clz 一次跳过整字；
*  2. need > 64 时，每个字只需要前导/尾部空闲长度，O(1) 判断跨字连续空闲串；
*  3. need <= 64 时用倍增法（m &= m >> k）一次求出字内长度 >= need 的空闲串起点；
*  4. 置位/清位按整字掩码批量处理，不再逐位循环；
*  5. 修正初始化时 avail_len 被加了两遍的问题；
*  6. realloc 原地扩展用字级检查，拷贝改用 memcpy。
*
*对外的函数名、参数、返回值和块头布局都不变。
*/

//无效内存标志位
#define INVALID_ADDR  ~((Uint_L)0x00)
//内存对齐
#define ALIGN_SIZE(size) (((size) + ((OFFSET_BYTE) - 1)) & ~((OFFSET_BYTE) - 1))
//位图按 64 位字处理
#define MAP_BITS 64u
#define MAP_MASK (MAP_BITS - 1u)

//内存块的大小
typedef struct Bitmap_Memory
{
	Uint_L len;//分配出去的内存块长度
}Bitmap_Memory;

//主控制块（字段顺序和大小保持原样，容量计算不受影响）
typedef struct Manage_Head
{
	Uint_L Bit_Len;//记录块的数量
	Uint_L avail_len;//记录可用内存长度
	void* start_memory;//记录开始地址
	Uint_L index;//查找索引
	void (*Lock_State)(void);//锁状态
	void (*Unlock_State)(void);//解锁状态
	Uint8 Bit_map[0];//Bit_Map图
}Manage_Head;

//主控制块指针
volatile static Manage_Head* Head = NULL;

//位图字指针（Head 在 Init 时对齐到 8 字节，Bit_map 的偏移也是 8 的倍数）
static inline uint64_t* Map_Words(void)
{
	return (uint64_t*)(void*)Head->Bit_map;
}

static inline Uint_L Ctz64(uint64_t x)
{
	return (Uint_L)__builtin_ctzll(x);
}

static inline Uint_L Clz64(uint64_t x)
{
	return (Uint_L)__builtin_clzll(x);
}

// ---------------------------------------------位图批量操作

/*
*函数功能：把 [start_index, start_index + Sum_Bit) 这些位标记为 flag；
*flag 为 1 表示已用，0 表示空闲；按 64 位字批量置位/清位。
*/
void Map_Bit_Mask(Uint_L start_index, Uint_L Sum_Bit, Uint8 flag)
{
	uint64_t* map = NULL;
	Uint_L start = start_index;
	Uint_L end = start_index + Sum_Bit;
	Uint_L wi = 0, wj = 0, w = 0;
	uint64_t head = 0, tail = 0;
	if (Head == NULL || Sum_Bit == 0) return;
	map = Map_Words();
	if (end > Head->Bit_Len) end = Head->Bit_Len;
	if (start >= end) return;
	Sum_Bit = end - start;
	wi = start >> 6;
	wj = (end - 1) >> 6;
	head = ~((uint64_t)0) << (start & MAP_MASK);
	tail = (end & MAP_MASK) ? (~((uint64_t)0) >> (MAP_BITS - (end & MAP_MASK))) : ~((uint64_t)0);
	if (wi == wj)
	{
		uint64_t mask = head & tail;
		if (flag) map[wi] |= mask;
		else      map[wi] &= ~mask;
	}
	else
	{
		if (flag)
		{
			map[wi] |= head;
			for (w = wi + 1; w < wj; w++) map[w] = ~((uint64_t)0);
			map[wj] |= tail;
		}
		else
		{
			map[wi] &= ~head;
			for (w = wi + 1; w < wj; w++) map[w] = 0;
			map[wj] &= ~tail;
		}
	}
	if (flag) Head->avail_len -= Sum_Bit;
	else      Head->avail_len += Sum_Bit;
}

//判断 [start, start + count) 是否全部空闲
static int Is_Range_Free(Uint_L start, Uint_L count)
{
	const uint64_t* map = (const uint64_t*)(const void*)Head->Bit_map;
	Uint_L end = start + count;
	Uint_L wi = 0, wj = 0, w = 0;
	uint64_t head = 0, tail = 0;
	if (count == 0) return 1;
	if (end > Head->Bit_Len) return 0;
	wi = start >> 6;
	wj = (end - 1) >> 6;
	head = ~((uint64_t)0) << (start & MAP_MASK);
	tail = (end & MAP_MASK) ? (~((uint64_t)0) >> (MAP_BITS - (end & MAP_MASK))) : ~((uint64_t)0);
	if (wi == wj) return (map[wi] & head & tail) == 0;
	if (map[wi] & head) return 0;
	for (w = wi + 1; w < wj; w++) if (map[w] != 0) return 0;
	return (map[wj] & tail) == 0;
}

// ---------------------------------------------连续空闲位查找

/*
*函数功能：在 64 位字 free_bits 里找第一段长度 >= need（need <= 64）的空闲位；
*返回字内起始位（0~63），没有返回 -1。
*
*做法：先用 m &= m >> k 倍增求出“长度 k（<= need 的最大 2 的幂）”的空闲串起点，
*再对候选点验证剩下的 need-k 位，避免逐位扫描。
*/
static int First_Run64(uint64_t free_bits, Uint_L need)
{
	Uint_L k = 1;
	uint64_t m = free_bits;
	while (k * 2 <= need)
	{
		m &= m >> k;
		k <<= 1;
	}
	if (k == need) return m ? (int)Ctz64(m) : -1;
	while (m)
	{
		Uint_L p = Ctz64(m);
		uint64_t mask = (need >= MAP_BITS) ? ~((uint64_t)0) : ((((uint64_t)1) << need) - 1);
		if (p + need <= MAP_BITS && ((free_bits >> p) & mask) == mask) return (int)p;
		m &= m - 1;
	}
	return -1;
}

/*
*函数功能：在 [begin, end) 里找第一段长度 >= need 的连续空闲位；
*返回值：起始位索引，找不到返回 INVALID_ADDR。
*
*need > 64 时每个字只算前导/尾部空闲长度，O(1) 判断跨字串；
*need <= 64 时再补一次字内查找。这样一次扫描的代价从“逐位”降到“逐字”。
*/
static Uint_L Scan_Range(Uint_L begin, Uint_L end, Uint_L need)
{
	const uint64_t* map = (const uint64_t*)(const void*)Head->Bit_map;
	Uint_L wstart = begin & ~(Uint_L)MAP_MASK;
	Uint_L off = begin & MAP_MASK;
	Uint_L run = 0, i = 0;
	uint64_t f = 0;

	if (need == 0 || begin >= end || end - begin < need) return INVALID_ADDR;
	if (end > Head->Bit_Len) end = Head->Bit_Len;
	if (begin >= end || end - begin < need) return INVALID_ADDR;

	//第一个字：只考虑从 begin 开始的部分
	f = ~map[wstart >> 6];
	if (off) f &= ~((((uint64_t)1) << off) - 1);
	if (wstart + MAP_BITS > end)
	{
		Uint_L rem = end - wstart;
		f &= (rem >= MAP_BITS) ? ~((uint64_t)0) : ((((uint64_t)1) << rem) - 1);
	}
	if (f == 0)
	{
		run = 0;
	}
	else if (off == 0 && f == ~((uint64_t)0))
	{
		if (MAP_BITS >= need) return begin;
		run = MAP_BITS;
	}
	else
	{
		uint64_t used_tail = (~f) >> off;//从 begin 起第一个已用位
		Uint_L pre = (used_tail == 0) ? (MAP_BITS - off) : Ctz64(used_tail);
		if (pre >= need) return begin;
		run = Clz64(~f);//本字尾部连续空闲长度，作为跨字串的开头
	}

	//后续整字
	for (i = wstart + MAP_BITS; i < end; i += MAP_BITS)
	{
		f = ~map[i >> 6];
		if (i + MAP_BITS > end)
		{
			Uint_L rem = end - i;
			f &= (rem >= MAP_BITS) ? ~((uint64_t)0) : ((((uint64_t)1) << rem) - 1);
		}
		if (f == 0)
		{
			run = 0;
			continue;
		}
		if (f == ~((uint64_t)0))
		{
			if (run + MAP_BITS >= need) return i - run;
			run += MAP_BITS;
			continue;
		}
		{
			Uint_L pre = Ctz64(~f);
			if (run + pre >= need) return i - run;
			if (need <= MAP_BITS)
			{
				int p = First_Run64(f, need);
				if (p >= 0) return i + (Uint_L)p;
			}
			run = Clz64(~f);
		}
	}
	return INVALID_ADDR;
}

/*
*函数功能：从上次位置开始循环查找一段长度 >= Sum_Bit 的连续空闲位。
*保留原来的函数名和签名，方便旧代码继续调用。
*/
Uint_L Seek_Map_Bit(Uint_L Sum_Bit)
{
	Uint_L start = 0, goal = 0;
	if (Head == NULL || Sum_Bit == 0 || Sum_Bit > Head->Bit_Len) return INVALID_ADDR;
	start = Head->index;
	if (start >= Head->Bit_Len) start = 0;
	goal = Scan_Range(start, Head->Bit_Len, Sum_Bit);
	if (goal == INVALID_ADDR && start > 0)
	{//绕回时要从 0 重新扫整个位图：跨过游标的空闲串只有从头扫才能看到
		goal = Scan_Range(0, Head->Bit_Len, Sum_Bit);
	}
	return goal;
}

/*
*函数功能：用于初始化内存控制块；
*返回值：初始化成功返回 1，失败返回 0。
*/
Uint8 Init_Malloc(void* start_addr, Uint_L Length, void (*Lock_State)(void), void (*Unlock_State)(void))
{
	Uint_L pad = 0, Block_len = 0, Map_len = 0;
	uint64_t* map = NULL;
	if (start_addr == NULL) return 0;
	//让控制块和位图都按 8 字节对齐（64 位字访问需要）
	pad = (Uint_L)((uintptr_t)start_addr & (OFFSET_BYTE - 1));
	if (pad)
	{
		if (Length <= OFFSET_BYTE - pad) return 0;
		start_addr = (Uint8*)start_addr + (OFFSET_BYTE - pad);
		Length -= OFFSET_BYTE - pad;
	}
	if (Length < sizeof(Manage_Head) + OFFSET_BYTE) return 0;
	Head = start_addr;
	//计算可使用地址的长度：KX + X/8 + N = L，K = OFFSET_BYTE，X = 块数量
	Block_len = (8 * (Length - sizeof(Manage_Head))) / (8 * OFFSET_BYTE + 1);
	//位图字节数向上取整
	Map_len = (Block_len >> 3) + ((Block_len & 0x07) ? 1 : 0);
	Head->Bit_Len = (((Map_len + sizeof(Manage_Head)) % OFFSET_BYTE) ? Block_len - 1 : Block_len);
	Head->start_memory = (Uint8*)start_addr + ALIGN_SIZE(Map_len + sizeof(Manage_Head));
	Head->index = 0;
	Head->Lock_State = Lock_State;
	Head->Unlock_State = Unlock_State;
	//位图清零，Bit_Len 之后的尾部位固定为“已用”
	map = Map_Words();
	memset(map, 0, Map_len);
	if (Head->Bit_Len & MAP_MASK)
	{
		map[Head->Bit_Len >> 6] |= ~((((uint64_t)1) << (Head->Bit_Len & MAP_MASK)) - 1);
	}
	Head->avail_len = Head->Bit_Len;
	return 1;
}

/*
*函数功能：从内存块中分配内存；
*返回值：成功返回用户地址，失败返回 NULL。
*/
void* My_malloc(Uint_L size)
{
	Uint_L Sum_Len = 0, blocks = 0, index = 0;
	Bitmap_Memory* block = NULL;
	if (Head == NULL) return NULL;
	if (size > (Uint_L)-1 - ALIGN_SIZE(sizeof(Bitmap_Memory))) return NULL;
	Sum_Len = ALIGN_SIZE(ALIGN_SIZE(sizeof(Bitmap_Memory)) + size);
	blocks = Sum_Len / OFFSET_BYTE;
	index = Seek_Map_Bit(blocks);
	if (index == INVALID_ADDR) return NULL;
	Map_Bit_Mask(index, blocks, 1);
	block = (Bitmap_Memory*)((Uint8*)Head->start_memory + index * OFFSET_BYTE);
	block->len = Sum_Len;
	Head->index = index + blocks;
	if (Head->index >= Head->Bit_Len) Head->index = 0;
	return (Uint8*)block + ALIGN_SIZE(sizeof(Bitmap_Memory));
}

/*
*函数功能：释放 My_malloc 分配的内存块；
*这里加了边界检查，非法指针直接忽略，不再按越界长度去改位图。
*/
void My_free(void* start_addr)
{
	Bitmap_Memory* block = NULL;
	Uint_L len = 0, index = 0, blocks = 0;
	if (start_addr == NULL || Head == NULL) return;
	block = (Bitmap_Memory*)((Uint8*)start_addr - ALIGN_SIZE(sizeof(Bitmap_Memory)));
	len = block->len;
	if (len == 0 || (len & (OFFSET_BYTE - 1))) return;
	index = (Uint_L)((Uint8*)block - (Uint8*)Head->start_memory) / OFFSET_BYTE;
	blocks = len / OFFSET_BYTE;
	if (index >= Head->Bit_Len || blocks > Head->Bit_Len - index) return;
	Map_Bit_Mask(index, blocks, 0);
}

/*
*函数功能：重新分配内存块；
*缩小时直接清掉尾部位；放大时先看后面的位是否连续空闲，能原地扩就原地扩，
*否则重新申请、memcpy 拷贝、释放原块。
*/
void* My_realloc(void* start_addr, Uint_L length)
{
	Bitmap_Memory* block = NULL;
	Uint_L old_len = 0, new_len = 0, index = 0, old_blocks = 0, new_blocks = 0;
	void* goal = NULL;
	if (Head == NULL) return NULL;
	if (start_addr == NULL) return My_malloc(length);
	if (length == 0) return NULL;
	if (length > (Uint_L)-1 - ALIGN_SIZE(sizeof(Bitmap_Memory))) return NULL;
	block = (Bitmap_Memory*)((Uint8*)start_addr - ALIGN_SIZE(sizeof(Bitmap_Memory)));
	old_len = block->len;
	new_len = ALIGN_SIZE(ALIGN_SIZE(sizeof(Bitmap_Memory)) + length);
	index = (Uint_L)((Uint8*)block - (Uint8*)Head->start_memory) / OFFSET_BYTE;
	old_blocks = old_len / OFFSET_BYTE;
	new_blocks = new_len / OFFSET_BYTE;
	if (old_len >= new_len)
	{//缩小：把尾部多出来的位清掉
		if (old_len > new_len) Map_Bit_Mask(index + new_blocks, old_blocks - new_blocks, 0);
		block->len = new_len;
		return start_addr;
	}
	if (index + new_blocks <= Head->Bit_Len && Is_Range_Free(index + old_blocks, new_blocks - old_blocks))
	{//后面的空闲块够，原地扩展
		Map_Bit_Mask(index + old_blocks, new_blocks - old_blocks, 1);
		block->len = new_len;
		return start_addr;
	}
	goal = My_malloc(length);
	if (goal == NULL) return NULL;
	memcpy(goal, start_addr, old_len - ALIGN_SIZE(sizeof(Bitmap_Memory)));
	My_free(start_addr);
	return goal;
}

/*
*函数功能：获取当前可用内存的长度；
*/
Uint_L Get_Avail_Memlen(void)
{
	if (Head == NULL) return 0;
	return Head->avail_len * OFFSET_BYTE;
}

/*
*函数功能：获取总内存的长度；
*/
Uint_L Get_Total_Memlen(void)
{
	if (Head == NULL) return 0;
	return Head->Bit_Len * OFFSET_BYTE;
}

/*
*函数功能：获得当前内存块的长度；
*/
Uint_L Get_Current_Memlen(void* addr)
{
	Bitmap_Memory* block = NULL;
	if (addr == NULL) return 0;
	block = (Bitmap_Memory*)((Uint8*)addr - ALIGN_SIZE(sizeof(Bitmap_Memory)));
	return block->len - ALIGN_SIZE(sizeof(Bitmap_Memory));
}

//线程安全的内存申请接口
void* My_malloc_Safe(Uint_L size)
{
	void* addr = NULL;
	if (Head->Lock_State != NULL) Head->Lock_State();
	addr = My_malloc(size);
	if (Head->Unlock_State != NULL) Head->Unlock_State();
	return addr;
}

//线程安全的内存释放接口
void My_free_Safe(void* addr)
{
	if (Head->Lock_State != NULL) Head->Lock_State();
	My_free(addr);
	if (Head->Unlock_State != NULL) Head->Unlock_State();
}

//线程安全的内存重新分配接口
void* My_realloc_Safe(void* ptr, Uint_L Length)
{
	void* addr = NULL;
	if (Head->Lock_State != NULL) Head->Lock_State();
	addr = My_realloc(ptr, Length);
	if (Head->Unlock_State != NULL) Head->Unlock_State();
	return addr;
}
