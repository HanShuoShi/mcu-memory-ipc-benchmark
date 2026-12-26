#include"Slab_Cache.h"
#include<stdint.h>

/*
*Slab 缓存实现说明：
*1. 一页 = 伙伴系统的一个整块，页头紧跟在伙伴块头之后；
*2. 页内槽位 = 16 字节对象头 + 对象体，对象头记录魔数和所属缓存，用于识别指针来源；
*3. 对象空闲时，把「下一个空闲对象」的指针写在对象体前 8 字节，不再另开链表节点；
*4. 三条页链表按使用量分类，分配只碰 Partial/Empty，释放只做 O(1) 挪动；
*5. Check_Slab 会把页内每个槽位与空闲链表逐一对账，能抓出重复释放、越界指针和链表断链。
*/

#define SLAB_CACHE_MAGIC   ((size_t)0x5AB0CAFEu)//缓存控制块标记
#define SLAB_PAGE_MAGIC    ((size_t)0x5AB0BEEFu)//页头标记

//页内每个对象的固定头(固定 16 字节，32/64 位下布局一致)
typedef struct Slab_Object
{
	uint64_t Magic;//活动对象标记；释放后写 0
	uint64_t Owner;//所属缓存指针
}Slab_Object;

//编译期约束：对象头必须和伙伴块头一样是 16 字节
typedef char Slab_Object_Size_Check[(sizeof(Slab_Object) == BUDDY_HEAD_SIZE) ? 1 : -1];

//slab 页头(放在伙伴块用户区起点)
typedef struct Slab_Page
{
	size_t Magic;//页头标记
	struct Slab_Cache* Owner;//所属缓存
	struct Slab_Page* Next;//页链表后继
	struct Slab_Page* Prev;//页链表前驱
	size_t Capacity;//本页槽位数
	size_t Used;//本页已用槽位数
	void* Free_List;//本页空闲对象链表
}Slab_Page;

//对象缓存控制块
struct Slab_Cache
{
	size_t Magic;//控制块标记
	My_Buddy Heap;//底层伙伴堆
	size_t Object_Size;//对象体字节数
	size_t Stride;//单个槽位字节数(对象头 + 对象体，16 字节对齐)
	size_t Block_Size;//每页对应的伙伴块字节数
	size_t Block_Usable;//伙伴块可用字节(去掉伙伴块头)
	size_t Head_Size;//页头占用字节(对齐后)
	unsigned int Order;//每页对应的伙伴块阶
	size_t Capacity;//每页对象数
	size_t Page_Count;//当前页数
	size_t Object_Used;//当前活动对象数
	Slab_Page* Empty;//全空页
	Slab_Page* Partial;//部分使用页
	Slab_Page* Full;//全满页
};

// ---------------------------------------------内部函数

//判断缓存控制块是否可用
static bool Cache_Valid(My_Slab cache)
{
	return cache != NULL && cache->Magic == SLAB_CACHE_MAGIC;
}

//向上对齐
static size_t Align_Up(size_t value, size_t align)
{
	return (value + align - 1) & ~(align - 1);
}

//页链表头插
static void List_Add(Slab_Page** head, Slab_Page* page)
{
	page->Prev = NULL;
	page->Next = *head;
	if (*head != NULL) (*head)->Prev = page;
	*head = page;
}

//页链表摘除；返回 false 表示 page 不在该链表上
static bool List_Remove(Slab_Page** head, Slab_Page* page)
{
	if (page->Prev != NULL) page->Prev->Next = page->Next;
	else if (*head == page) *head = page->Next;
	else return false;
	if (page->Next != NULL) page->Next->Prev = page->Prev;
	page->Prev = NULL;
	page->Next = NULL;
	return true;
}

//由对象指针定位页头：先减到伙伴块起点，再加伙伴块头
static Slab_Page* Page_Of_Object(My_Slab cache, void* object)
{
	Mem_Byte* base = Get_Buddy_Base(cache->Heap);
	size_t heap_size = Get_Buddy_Size(cache->Heap);
	if (base == NULL || heap_size == 0 || cache->Block_Size == 0) return NULL;
	size_t p = (size_t)object;
	size_t start = (size_t)base;
	if (p < start + BUDDY_HEAD_SIZE) return NULL;
	size_t offset = p - start;
	if (offset >= heap_size) return NULL;
	size_t page_offset = offset & ~(cache->Block_Size - 1);
	if (page_offset + cache->Block_Size > heap_size) return NULL;
	return (Slab_Page*)(base + page_offset + BUDDY_HEAD_SIZE);
}

//申请一页，并把页内所有槽位串成空闲链表
static Slab_Page* Allocate_Page(My_Slab cache)
{
	void* block = Buddy_Alloc_Order(cache->Heap, cache->Order);
	if (block == NULL) return NULL;
	Slab_Page* page = (Slab_Page*)block;
	page->Magic = SLAB_PAGE_MAGIC;
	page->Owner = cache;
	page->Next = NULL;
	page->Prev = NULL;
	page->Capacity = cache->Capacity;
	page->Used = 0;
	page->Free_List = NULL;

	Mem_Byte* start = (Mem_Byte*)page + cache->Head_Size;
	for (size_t i = cache->Capacity; i > 0; i--)
	{
		void* object = start + (i - 1) * cache->Stride + sizeof(Slab_Object);
		*(void**)object = page->Free_List;
		page->Free_List = object;
	}
	cache->Page_Count++;
	List_Add(&cache->Empty, page);
	return page;
}

// ---------------------------------------------外部接口函数

//创建对象缓存
My_Slab Init_Slab(My_Buddy heap, size_t object_size, size_t slab_size)
{//形参：1、底层伙伴堆； 2、对象体字节数； 3、每页字节数(0 表示默认 8KB)
	if (Get_Buddy_Size(heap) == 0) return NULL;//堆未初始化
	if (object_size == 0 || object_size > SLAB_MAX_OBJECT) return NULL;
	if (slab_size == 0) slab_size = SLAB_DEFAULT_BYTES;
	if (slab_size < 256) return NULL;//页太小，放不下页头和对象

	size_t stride = Align_Up(sizeof(Slab_Object) + object_size, BUDDY_ALIGN);
	if (stride < sizeof(void*)) return NULL;//对象体至少要能放下空闲链表指针
	unsigned int order = Get_Buddy_Order_For_Size(heap, slab_size);
	if (order > Get_Buddy_Max_Order(heap)) return NULL;
	size_t block_size = Get_Buddy_Order_Size(heap, order);
	if (block_size < BUDDY_HEAD_SIZE) return NULL;
	size_t block_usable = block_size - BUDDY_HEAD_SIZE;
	size_t head_size = Align_Up(sizeof(Slab_Page), BUDDY_ALIGN);
	if (block_usable <= head_size + stride) return NULL;
	size_t capacity = (block_usable - head_size) / stride;
	if (capacity == 0 || capacity > SLAB_MAX_CAPACITY) return NULL;

	My_Slab cache = (My_Slab)Buddy_malloc(heap, sizeof(Slab_Cache));
	if (cache == NULL) return NULL;
	cache->Magic = SLAB_CACHE_MAGIC;
	cache->Heap = heap;
	cache->Object_Size = object_size;
	cache->Stride = stride;
	cache->Block_Size = block_size;
	cache->Block_Usable = block_usable;
	cache->Head_Size = head_size;
	cache->Order = order;
	cache->Capacity = capacity;
	cache->Page_Count = 0;
	cache->Object_Used = 0;
	cache->Empty = NULL;
	cache->Partial = NULL;
	cache->Full = NULL;
	return cache;
}

//销毁缓存
void Uninit_Slab(My_Slab cache)
{
	if (!Cache_Valid(cache)) return;
	My_Buddy heap = cache->Heap;
	cache->Magic = 0;
	Slab_Page* lists[3];
	lists[0] = cache->Empty;
	lists[1] = cache->Partial;
	lists[2] = cache->Full;
	for (unsigned int i = 0; i < 3; i++)
	{
		Slab_Page* page = lists[i];
		while (page != NULL)
		{
			Slab_Page* next = page->Next;//先取后继，再归还本页
			page->Magic = 0;
			Buddy_free(heap, page);
			page = next;
		}
	}
	Buddy_free(heap, cache);//最后归还缓存控制块本身
}

//申请一个对象
void* Slab_Alloc(My_Slab cache)
{
	if (!Cache_Valid(cache)) return NULL;
	Slab_Page* page = cache->Partial;
	if (page == NULL) page = cache->Empty;
	if (page == NULL) page = Allocate_Page(cache);
	if (page == NULL) return NULL;

	bool from_empty = page->Used == 0;
	bool removed = from_empty ? List_Remove(&cache->Empty, page) : List_Remove(&cache->Partial, page);
	if (!removed) return NULL;

	void* object = page->Free_List;
	if (object == NULL)//理论上不会发生，出错时把页放回原链表
	{
		if (from_empty) List_Add(&cache->Empty, page);
		else List_Add(&cache->Partial, page);
		return NULL;
	}
	page->Free_List = *(void**)object;
	page->Used++;
	cache->Object_Used++;

	Slab_Object* head = (Slab_Object*)((Mem_Byte*)object - sizeof(Slab_Object));
	head->Magic = SLAB_OBJECT_MAGIC;
	head->Owner = (uint64_t)(uintptr_t)cache;

	if (page->Used < page->Capacity) List_Add(&cache->Partial, page);
	else List_Add(&cache->Full, page);
	return object;
}

//释放一个对象
bool Slab_Free(My_Slab cache, void* object)
{
	if (!Cache_Valid(cache) || object == NULL) return false;
	Mem_Byte* base = Get_Buddy_Base(cache->Heap);
	size_t heap_size = Get_Buddy_Size(cache->Heap);
	size_t p = (size_t)object;
	if (base == NULL || heap_size == 0) return false;
	if ((p & (BUDDY_ALIGN - 1)) != 0) return false;//对象指针必须 16 字节对齐
	if (p < (size_t)base + BUDDY_HEAD_SIZE || p >= (size_t)base + heap_size) return false;

	Slab_Object* head = (Slab_Object*)((Mem_Byte*)object - sizeof(Slab_Object));
	if (head->Magic != SLAB_OBJECT_MAGIC) return false;//重复释放
	if ((My_Slab)(uintptr_t)head->Owner != cache) return false;//跨缓存释放
	Slab_Page* page = Page_Of_Object(cache, object);
	if (page == NULL || page->Magic != SLAB_PAGE_MAGIC || page->Owner != cache) return false;
	if (page->Used == 0 || page->Used > page->Capacity) return false;

	size_t start = (size_t)page + cache->Head_Size;
	size_t head_addr = (size_t)head;
	if (head_addr < start) return false;
	size_t delta = head_addr - start;
	if ((delta % cache->Stride) != 0) return false;
	if (delta / cache->Stride >= page->Capacity) return false;

	bool from_full = page->Used == page->Capacity;
	bool removed = from_full ? List_Remove(&cache->Full, page) : List_Remove(&cache->Partial, page);
	if (!removed) return false;

	*(void**)object = page->Free_List;//对象体前 8 字节存下一个空闲对象
	page->Free_List = object;
	page->Used--;
	cache->Object_Used--;
	head->Magic = 0;
	head->Owner = 0;

	if (page->Used == 0) List_Add(&cache->Empty, page);
	else List_Add(&cache->Partial, page);
	return true;
}

//归还所有空页
size_t Slab_Trim(My_Slab cache)
{
	if (!Cache_Valid(cache)) return 0;
	size_t freed = 0;
	while (cache->Empty != NULL)
	{
		Slab_Page* page = cache->Empty;
		if (page->Used != 0) break;//空链表里出现活动页说明状态已坏，不能归还
		if (!List_Remove(&cache->Empty, page)) break;
		size_t bytes = cache->Block_Size;
		page->Magic = 0;
		page->Owner = NULL;
		if (!Buddy_free(cache->Heap, page))//归还失败时恢复链表，避免丢页
		{
			page->Magic = SLAB_PAGE_MAGIC;
			page->Owner = cache;
			List_Add(&cache->Empty, page);
			break;
		}
		cache->Page_Count--;
		freed += bytes;
	}
	return freed;
}

// ---------------------------------------------线程安全壳

void* Slab_Alloc_Safe(My_Slab cache)
{
	if (!Cache_Valid(cache)) return NULL;
	Buddy_Lock(cache->Heap);
	void* object = Slab_Alloc(cache);
	Buddy_Unlock(cache->Heap);
	return object;
}

bool Slab_Free_Safe(My_Slab cache, void* object)
{
	if (!Cache_Valid(cache)) return false;
	Buddy_Lock(cache->Heap);
	bool ok = Slab_Free(cache, object);
	Buddy_Unlock(cache->Heap);
	return ok;
}

size_t Slab_Trim_Safe(My_Slab cache)
{
	if (!Cache_Valid(cache)) return 0;
	Buddy_Lock(cache->Heap);
	size_t freed = Slab_Trim(cache);
	Buddy_Unlock(cache->Heap);
	return freed;
}

// ---------------------------------------------统计接口

size_t Get_Slab_Object_Size(My_Slab cache)
{
	return Cache_Valid(cache) ? cache->Object_Size : 0;
}

size_t Get_Slab_Stride(My_Slab cache)
{
	return Cache_Valid(cache) ? cache->Stride : 0;
}

size_t Get_Slab_Capacity(My_Slab cache)
{
	return Cache_Valid(cache) ? cache->Capacity : 0;
}

size_t Get_Slab_Block_Size(My_Slab cache)
{
	return Cache_Valid(cache) ? cache->Block_Size : 0;
}

size_t Get_Slab_Used_Count(My_Slab cache)
{
	return Cache_Valid(cache) ? cache->Object_Used : 0;
}

size_t Get_Slab_Free_Count(My_Slab cache)
{
	if (!Cache_Valid(cache)) return 0;
	size_t total = cache->Page_Count * cache->Capacity;
	return total >= cache->Object_Used ? total - cache->Object_Used : 0;
}

size_t Get_Slab_Page_Count(My_Slab cache)
{
	return Cache_Valid(cache) ? cache->Page_Count : 0;
}

// ---------------------------------------------整缓存自检

typedef struct Slab_Check
{
	size_t Error_Code;
	void* Error_Addr;
	size_t Page_Count;
	size_t Object_Used;
}Slab_Check;

//记录第一个错误并返回 false
static bool Slab_Fail(Slab_Check* state, size_t code, void* addr)
{
	if (state->Error_Code == SLAB_OK)
	{
		state->Error_Code = code;
		state->Error_Addr = addr;
	}
	return false;
}

//检查一页：页头、对象头、空闲链表、活动对象数
static bool Check_Page(My_Slab cache, Slab_Page* page, size_t kind, Slab_Check* state)
{
	if (page->Magic != SLAB_PAGE_MAGIC || page->Owner != cache)
		return Slab_Fail(state, SLAB_BAD_HEAD, page);
	if (page->Capacity != cache->Capacity) return Slab_Fail(state, SLAB_BAD_STATE, page);
	if (page->Used > page->Capacity) return Slab_Fail(state, SLAB_COUNT_MISMATCH, page);
	if (kind == 0 && page->Used != 0) return Slab_Fail(state, SLAB_COUNT_MISMATCH, page);
	if (kind == 1 && (page->Used == 0 || page->Used == page->Capacity)) return Slab_Fail(state, SLAB_COUNT_MISMATCH, page);
	if (kind == 2 && page->Used != page->Capacity) return Slab_Fail(state, SLAB_COUNT_MISMATCH, page);

	Mem_Byte* base = Get_Buddy_Base(cache->Heap);
	size_t offset = (size_t)page - (size_t)base;
	if (offset < BUDDY_HEAD_SIZE) return Slab_Fail(state, SLAB_BAD_ADDR, page);
	offset -= BUDDY_HEAD_SIZE;
	if ((offset & (cache->Block_Size - 1)) != 0) return Slab_Fail(state, SLAB_BAD_ADDR, page);
	if ((size_t)page + cache->Block_Usable > (size_t)base + Get_Buddy_Size(cache->Heap))
		return Slab_Fail(state, SLAB_BAD_ADDR, page);

	Mem_Byte* start = (Mem_Byte*)page + cache->Head_Size;
	if (cache->Head_Size + cache->Capacity * cache->Stride > cache->Block_Usable)
		return Slab_Fail(state, SLAB_BAD_STATE, page);

	Mem_Byte seen[(SLAB_MAX_CAPACITY + 7) / 8];
	for (size_t i = 0; i < sizeof(seen); i++) seen[i] = 0;

	void* object = page->Free_List;
	size_t free_count = 0;
	while (object != NULL)
	{
		if (++free_count > page->Capacity) return Slab_Fail(state, SLAB_BAD_OBJECT, object);
		size_t p = (size_t)object;
		size_t end = (size_t)start + page->Capacity * cache->Stride;
		if (p < (size_t)start + sizeof(Slab_Object) || p >= end)
			return Slab_Fail(state, SLAB_BAD_ADDR, object);
		size_t head_addr = p - sizeof(Slab_Object);
		size_t delta = head_addr - (size_t)start;
		if ((delta % cache->Stride) != 0) return Slab_Fail(state, SLAB_BAD_ADDR, object);
		size_t index = delta / cache->Stride;
		if ((seen[index >> 3] & (Mem_Byte)(1u << (index & 7))) != 0)
			return Slab_Fail(state, SLAB_BAD_OBJECT, object);//空闲链表成环
		seen[index >> 3] |= (Mem_Byte)(1u << (index & 7));
		object = *(void**)object;
	}

	size_t used_count = 0;
	for (size_t i = 0; i < page->Capacity; i++)
	{
		Slab_Object* head = (Slab_Object*)(start + i * cache->Stride);
		void* object_addr = (Mem_Byte*)head + sizeof(Slab_Object);
		bool marked = (seen[i >> 3] & (Mem_Byte)(1u << (i & 7))) != 0;
		if (head->Magic == SLAB_OBJECT_MAGIC)
		{
			if (marked) return Slab_Fail(state, SLAB_BAD_OBJECT, object_addr);
			if ((My_Slab)(uintptr_t)head->Owner != cache) return Slab_Fail(state, SLAB_BAD_OBJECT, object_addr);
			used_count++;
		}
		else if (!marked) return Slab_Fail(state, SLAB_BAD_OBJECT, object_addr);
	}
	if (used_count != page->Used) return Slab_Fail(state, SLAB_COUNT_MISMATCH, page);
	if (used_count + free_count != page->Capacity) return Slab_Fail(state, SLAB_COUNT_MISMATCH, page);

	state->Page_Count++;
	state->Object_Used += used_count;
	return true;
}

//整缓存自检
size_t Check_Slab(My_Slab cache, void** Error_Addr)
{
	if (Error_Addr != NULL) *Error_Addr = NULL;
	if (!Cache_Valid(cache)) return SLAB_BAD_STATE;
	My_Buddy heap = cache->Heap;
	if (Get_Buddy_Size(heap) == 0) return SLAB_BAD_STATE;
	if (cache->Object_Size == 0 || cache->Object_Size > SLAB_MAX_OBJECT) return SLAB_BAD_STATE;
	if (cache->Stride != Align_Up(sizeof(Slab_Object) + cache->Object_Size, BUDDY_ALIGN)) return SLAB_BAD_STATE;
	if (cache->Head_Size != Align_Up(sizeof(Slab_Page), BUDDY_ALIGN)) return SLAB_BAD_STATE;
	if (cache->Order > Get_Buddy_Max_Order(heap)) return SLAB_BAD_STATE;
	if (cache->Block_Size != Get_Buddy_Order_Size(heap, cache->Order)) return SLAB_BAD_STATE;
	if (cache->Block_Usable != cache->Block_Size - BUDDY_HEAD_SIZE) return SLAB_BAD_STATE;
	if (cache->Block_Usable <= cache->Head_Size + cache->Stride) return SLAB_BAD_STATE;
	if (cache->Capacity != (cache->Block_Usable - cache->Head_Size) / cache->Stride) return SLAB_BAD_STATE;
	if (cache->Capacity == 0 || cache->Capacity > SLAB_MAX_CAPACITY) return SLAB_BAD_STATE;

	Slab_Check state;
	state.Error_Code = SLAB_OK;
	state.Error_Addr = NULL;
	state.Page_Count = 0;
	state.Object_Used = 0;

	Slab_Page* lists[3];
	lists[0] = cache->Empty;
	lists[1] = cache->Partial;
	lists[2] = cache->Full;
	size_t guard = Get_Buddy_Size(heap) / cache->Block_Size + 1;
	for (unsigned int kind = 0; kind < 3; kind++)
	{
		Slab_Page* prev = NULL;
		Slab_Page* page = lists[kind];
		size_t count = 0;
		while (page != NULL)
		{
			if (++count > guard)
			{
				Slab_Fail(&state, SLAB_BAD_LIST, page);
				break;
			}
			if (page->Prev != prev)
			{
				Slab_Fail(&state, SLAB_BAD_LIST, page);
				break;
			}
			if (prev != NULL && prev->Next != page)
			{
				Slab_Fail(&state, SLAB_BAD_LIST, page);
				break;
			}
			if (!Check_Page(cache, page, kind, &state)) break;
			prev = page;
			page = page->Next;
		}
		if (state.Error_Code != SLAB_OK) break;
	}

	if (state.Error_Code == SLAB_OK && state.Page_Count != cache->Page_Count)
		Slab_Fail(&state, SLAB_COUNT_MISMATCH, cache->Empty);
	if (state.Error_Code == SLAB_OK && state.Object_Used != cache->Object_Used)
		Slab_Fail(&state, SLAB_COUNT_MISMATCH, cache->Partial);
	if (Error_Addr != NULL) *Error_Addr = state.Error_Addr;
	return state.Error_Code;
}
