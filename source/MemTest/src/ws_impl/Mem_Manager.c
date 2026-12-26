#include"Mem_Manager.h"
#include<stdint.h>

/*
*内存管理门面实现说明：
*1. 初始化顺序：伙伴堆 -> 管理器控制块 -> 64 个 Slab 缓存；
*2. 小块请求按尺寸类进 Slab，大块请求直接进伙伴堆；
*3. 所有用户指针前 16 字节都是头：Slab 对象头魔数或伙伴块头魔数；
*4. free 只看头就能判断来源，不需要调用方说明大小，也不依赖全局映射表；
*5. 小块空页不会立刻归还，Mem_Trim 统一回收，避免反复向伙伴系统申请/合并。
*/

#define MEM_MANAGER_MAGIC  ((size_t)0x4D454D4Du)//管理器控制块标记
#define MEM_SIZE_MAX       ((size_t)-1)

//第 i 个尺寸类的字节数：16..1024，步长 16
static size_t Class_Bytes(unsigned int index)
{
	return (size_t)(index + 1) * 16;
}

//管理器控制块
struct Mem_Manager
{
	size_t Magic;//控制块标记
	My_Buddy Heap;//底层伙伴堆
	My_Slab Caches[MEM_CLASS_COUNT];//各尺寸类的 Slab 缓存
};

// ---------------------------------------------内部函数

//判断管理器是否可用
static bool Mem_Valid(My_Mem mem)
{
	return mem != NULL && mem->Magic == MEM_MANAGER_MAGIC && Get_Buddy_Size(mem->Heap) != 0;
}

//计算尺寸类下标；超过最大类返回 MEM_CLASS_COUNT
static unsigned int Class_Index(size_t size)
{
	if (size == 0 || size > MEM_SMALL_MAX) return MEM_CLASS_COUNT;
	return (unsigned int)((size - 1) / 16);
}

//检查地址是否落在堆区内，并返回指针前的 16 字节头
static uint64_t* User_Head(My_Mem mem, void* addr)
{
	My_Buddy heap = mem->Heap;
	Mem_Byte* base = Get_Buddy_Base(heap);
	size_t total = Get_Buddy_Size(heap);
	if (base == NULL || total == 0 || addr == NULL) return NULL;
	size_t p = (size_t)addr;
	if ((p & (BUDDY_ALIGN - 1)) != 0) return NULL;//用户指针必须 16 字节对齐
	if (p < (size_t)base + BUDDY_HEAD_SIZE) return NULL;
	if (p >= (size_t)base + total) return NULL;
	return (uint64_t*)((Mem_Byte*)addr - BUDDY_HEAD_SIZE);
}

//在尺寸类数组里查找缓存指针
static bool Find_Cache(My_Mem mem, My_Slab cache, unsigned int* index)
{
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++)
	{
		if (mem->Caches[i] == cache)
		{
			if (index != NULL) *index = i;
			return true;
		}
	}
	return false;
}

// ---------------------------------------------外部接口函数

//初始化内存管理器
My_Mem Init_Mem(void* start_addr, size_t length, void (*Lock_State)(void), void (*Unlock_State)(void))
{//形参：1、内存段起点； 2、字节数； 3、加锁回调； 4、解锁回调
	My_Buddy heap = Init_Buddy(start_addr, length, Lock_State, Unlock_State);
	if (heap == NULL) return NULL;
	My_Mem mem = (My_Mem)Buddy_malloc(heap, sizeof(Mem_Manager));
	if (mem == NULL)
	{
		Uninit_Buddy(heap);
		return NULL;
	}
	mem->Magic = MEM_MANAGER_MAGIC;
	mem->Heap = heap;
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++) mem->Caches[i] = NULL;

	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++)//逐个创建尺寸类缓存
	{
		mem->Caches[i] = Init_Slab(heap, Class_Bytes(i), MEM_SLAB_BYTES);
		if (mem->Caches[i] == NULL)
		{
			for (unsigned int j = 0; j < i; j++) Uninit_Slab(mem->Caches[j]);//回滚已创建的缓存
			mem->Magic = 0;
			Buddy_free(heap, mem);
			Uninit_Buddy(heap);
			return NULL;
		}
	}
	return mem;
}

//反初始化
void Uninit_Mem(My_Mem mem)
{
	if (!Mem_Valid(mem)) return;
	My_Buddy heap = mem->Heap;
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++) Uninit_Slab(mem->Caches[i]);
	mem->Magic = 0;
	Buddy_free(heap, mem);//最后归还管理器控制块
	Uninit_Buddy(heap);
}

//申请内存
void* Mem_malloc(My_Mem mem, size_t size)
{
	if (!Mem_Valid(mem) || size == 0) return NULL;
	if (size <= MEM_SMALL_MAX)
	{
		unsigned int index = Class_Index(size);
		if (index >= MEM_CLASS_COUNT) return NULL;
		void* addr = Slab_Alloc(mem->Caches[index]);//优先用精确尺寸类
		if (addr != NULL) return addr;
		/*
		*精确类连新页都扩不出来时，借用更大尺寸类的现有空闲对象：
		*只借用“已有空闲槽位”的缓存，不触发新页，避免把大页浪费在小请求上。
		*/
		for (unsigned int i = index + 1; i < MEM_CLASS_COUNT; i++)
		{
			if (Get_Slab_Free_Count(mem->Caches[i]) == 0) continue;
			addr = Slab_Alloc(mem->Caches[i]);
			if (addr != NULL) return addr;
		}
	}
	return Buddy_malloc(mem->Heap, size);
}

//释放内存
bool Mem_free(My_Mem mem, void* addr)
{
	if (!Mem_Valid(mem) || addr == NULL) return false;
	uint64_t* head = User_Head(mem, addr);
	if (head == NULL) return false;
	if (head[0] == SLAB_OBJECT_MAGIC)//小块：对象头里记录了所属缓存
	{
		My_Slab cache = (My_Slab)(uintptr_t)head[1];
		if (!Find_Cache(mem, cache, NULL)) return false;
		return Slab_Free(cache, addr);
	}
	return Buddy_free(mem->Heap, addr);//大块：伙伴块头会自行校验
}

//重新分配内存
void* Mem_realloc(My_Mem mem, void* addr, size_t size)
{
	if (!Mem_Valid(mem)) return NULL;
	if (addr == NULL) return Mem_malloc(mem, size);//等价 malloc
	if (size == 0)//等价 free
	{
		Mem_free(mem, addr);
		return NULL;
	}
	size_t old_size = Mem_Block_Size(mem, addr);
	if (old_size == 0) return NULL;
	if (size <= old_size) return addr;//原块够用，不搬数据

	void* new_addr = Mem_malloc(mem, size);
	if (new_addr == NULL) return NULL;//失败时原块保持不变
	Mem_Copy(new_addr, addr, old_size);
	Mem_free(mem, addr);
	return new_addr;
}

//申请并清零
void* Mem_calloc(My_Mem mem, size_t num, size_t size)
{
	if (!Mem_Valid(mem) || num == 0 || size == 0) return NULL;
	if (num > MEM_SIZE_MAX / size) return NULL;//先查乘法溢出
	void* addr = Mem_malloc(mem, num * size);
	if (addr != NULL) Mem_Reset(addr, num * size);
	return addr;
}

// ---------------------------------------------线程安全壳

void* Mem_malloc_Safe(My_Mem mem, size_t size)
{
	if (!Mem_Valid(mem)) return NULL;
	Buddy_Lock(mem->Heap);
	void* addr = Mem_malloc(mem, size);
	Buddy_Unlock(mem->Heap);
	return addr;
}

bool Mem_free_Safe(My_Mem mem, void* addr)
{
	if (!Mem_Valid(mem)) return false;
	Buddy_Lock(mem->Heap);
	bool ok = Mem_free(mem, addr);
	Buddy_Unlock(mem->Heap);
	return ok;
}

void* Mem_realloc_Safe(My_Mem mem, void* addr, size_t size)
{
	if (!Mem_Valid(mem)) return NULL;
	Buddy_Lock(mem->Heap);
	void* result = Mem_realloc(mem, addr, size);
	Buddy_Unlock(mem->Heap);
	return result;
}

void* Mem_calloc_Safe(My_Mem mem, size_t num, size_t size)
{
	if (!Mem_Valid(mem)) return NULL;
	Buddy_Lock(mem->Heap);
	void* addr = Mem_calloc(mem, num, size);
	Buddy_Unlock(mem->Heap);
	return addr;
}

// ---------------------------------------------统计接口

size_t Mem_Block_Size(My_Mem mem, void* addr)
{
	if (!Mem_Valid(mem) || addr == NULL) return 0;
	uint64_t* head = User_Head(mem, addr);
	if (head == NULL) return 0;
	if (head[0] == SLAB_OBJECT_MAGIC)
	{
		My_Slab cache = (My_Slab)(uintptr_t)head[1];
		if (!Find_Cache(mem, cache, NULL)) return 0;
		return Get_Slab_Object_Size(cache);
	}
	return Get_Buddy_Block_Size(mem->Heap, addr);
}

size_t Get_Mem_Total(My_Mem mem)
{
	return Mem_Valid(mem) ? Get_Buddy_Total(mem->Heap) : 0;
}

size_t Get_Mem_Used(My_Mem mem)
{
	return Mem_Valid(mem) ? Get_Buddy_Used(mem->Heap) : 0;
}

size_t Get_Mem_Available(My_Mem mem)
{
	return Mem_Valid(mem) ? Get_Buddy_Available(mem->Heap) : 0;
}

size_t Get_Mem_Overhead(My_Mem mem)
{
	return Mem_Valid(mem) ? Get_Buddy_Overhead(mem->Heap) : 0;
}

size_t Get_Mem_Small_Used(My_Mem mem)
{
	if (!Mem_Valid(mem)) return 0;
	size_t used = 0;
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++)
		used += Get_Slab_Used_Count(mem->Caches[i]) * Get_Slab_Object_Size(mem->Caches[i]);
	return used;
}

size_t Get_Mem_Small_Count(My_Mem mem)
{
	if (!Mem_Valid(mem)) return 0;
	size_t count = 0;
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++) count += Get_Slab_Used_Count(mem->Caches[i]);
	return count;
}

size_t Get_Mem_Page_Count(My_Mem mem)
{
	if (!Mem_Valid(mem)) return 0;
	size_t count = 0;
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++) count += Get_Slab_Page_Count(mem->Caches[i]);
	return count;
}

size_t Get_Mem_Class_Size(My_Mem mem, unsigned int index)
{
	if (!Mem_Valid(mem) || index >= MEM_CLASS_COUNT) return 0;
	return Class_Bytes(index);
}

//归还所有小块缓存的空页
size_t Mem_Trim(My_Mem mem)
{
	if (!Mem_Valid(mem)) return 0;
	size_t freed = 0;
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++) freed += Slab_Trim(mem->Caches[i]);
	return freed;
}

//归还空页(线程安全)
size_t Mem_Trim_Safe(My_Mem mem)
{
	if (!Mem_Valid(mem)) return 0;
	Buddy_Lock(mem->Heap);
	size_t freed = Mem_Trim(mem);
	Buddy_Unlock(mem->Heap);
	return freed;
}

//整管理器自检
size_t Check_Mem(My_Mem mem, void** Error_Addr)
{
	if (Error_Addr != NULL) *Error_Addr = NULL;
	if (!Mem_Valid(mem)) return MEM_BAD_STATE;
	void* error = NULL;
	size_t code = Check_Buddy(mem->Heap, &error);
	if (code != BUDDY_OK)
	{
		if (Error_Addr != NULL) *Error_Addr = error;
		return MEM_BUDDY_ERROR;
	}
	for (unsigned int i = 0; i < MEM_CLASS_COUNT; i++)
	{
		if (mem->Caches[i] == NULL) return MEM_BAD_CACHE;
		code = Check_Slab(mem->Caches[i], &error);
		if (code != SLAB_OK)
		{
			if (Error_Addr != NULL) *Error_Addr = error;
			return MEM_SLAB_ERROR;
		}
	}
	return MEM_OK;
}

// ---------------------------------------------内存工具

//内存拷贝(支持重叠)：按地址大小决定正向还是反向
void* Mem_Copy(void* Goal, const void* Origin, size_t Length)
{
	if (Goal == NULL || Origin == NULL) return NULL;
	if (Length == 0 || Goal == Origin) return Goal;
	Mem_Byte* goal = (Mem_Byte*)Goal;
	const Mem_Byte* origin = (const Mem_Byte*)Origin;
	size_t g = (size_t)Goal;
	size_t o = (size_t)Origin;
	if (g < o)
	{
		for (size_t i = 0; i < Length; i++) goal[i] = origin[i];
	}
	else
	{
		for (size_t i = Length; i > 0; i--) goal[i - 1] = origin[i - 1];
	}
	return Goal;
}

//内存清零
void Mem_Reset(void* addr, size_t Length)
{
	if (addr == NULL) return;
	Mem_Byte* p = (Mem_Byte*)addr;
	for (size_t i = 0; i < Length; i++) p[i] = 0;
}
