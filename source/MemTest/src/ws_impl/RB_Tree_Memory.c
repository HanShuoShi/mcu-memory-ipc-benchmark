#include "RB_Tree_Memory.h"
#include <stdint.h>
 
/*
*特点：不依赖任何库和函数实现内存段管理；
*
*优点：
* 1、利用位图尺寸类和双向空闲链实现，申请内存近似 O(1)。
* 2、支持区间内存合并。
* 3、支持内存申请与释放。
* 4、支持内存对齐，最佳内存适配。
* 5、支持查看当前可用内存。
* 6、较高的空间利用率。
* 7、支持多线程锁机制（用户自定义锁函数）。
* 8、支持内存重置功能。
* 9、支持安全内存操作接口（带锁操作）。
* 10、代码简洁，易于移植。
* 11、支持内存重新分配功能。
* 12、支持获取当前节点数量，最大节点，最小节点功能。
* 13、支持C99标准。
* 14、支持多种数据类型。
* 15、支持静态内存池和动态内存池。
*/
 
 
//状态控制定义
enum Condition_Control_Options
{//状态控制定义,作用是在出错情况下可以知道是在哪个操作过程中出错的方便报错检查
	IDLE = 0x00, MALLOC_ING = 0x01, FREE_ING = 0x02, REALLOC_ING = 0x04
};
 
//内存对齐宏定义
#define ALIGN_SIZE(size) (((size) + ((Offset_Byte) - 1)) & ~((Offset_Byte) - 1))
 
typedef struct Base_Information
{
	UINT_L Block_len : sizeof(UINT_L) * 8 - 1;//基础内存长度
	UINT_L flat : 1;//基础内存使用标志位
}Base_Information;
 
typedef struct MeMory_Information
{
	Base_Information Info;//控制信息
	struct MeMory_Information* parent;//空闲链前驱
	struct MeMory_Information* list;//空闲链后继
}MeMory_Information;
 
typedef struct Control_MeMory
{
	UINT_L Sum_Leng;//总长度
	UINT_L available_Leng;//可用长度
	UINT_L Block_size;//总块长度
	UINT_L Node_count;//节点数量
	UINT_L Condition_Control;//状态控制
	void* start_Memory;//起点开始节点
	void* Condition_Ptr;//状态指针
	void (*Lock_State)(void);//锁状态
	void (*Unlock_State)(void);//解锁状态
}Control_MeMory;
 
 
//线程安全由 _Safe 接口的锁回调负责；volatile 本身不提供原子性，
//反而会让每次字段访问都插入 memw 内存屏障，拖慢热路径。
Control_MeMory* Control_Block = NULL;

/*
*O(1) 尺寸类索引（小对象精确类 + 大对象二次幂类）
*
*512 个精确尺寸类覆盖 8B~4KB 块，更大的块用 floor(log2) + 2 位子类，
*位图找第一个 >= 请求的类，每类一条双向空闲链。
*V3 已删除红黑树自检视图，不再需要 Index_Dirty/RB_Rebuild_All：
*分配、释放、重分配只维护 Size_Head/Size_Map。
*/
#define CLASS_SMALL     512u                 // 块长度 0..511 个 8B 单位，精确类
#define CLASS_LARGE     64u                  // 大对象类：每个倍频 4 个子类
#define CLASS_COUNT     (CLASS_SMALL + CLASS_LARGE)
#define CLASS_WORDS     ((CLASS_COUNT + 31u) / 32u)
#define CLASS_NO        (~(UINT_L)0)

static MeMory_Information* Size_Head[CLASS_COUNT];
static UINT_L Size_Map[CLASS_WORDS];
static UINT_L Word_Map;//Size_Map 中非空字的位图，避免线性扫 18 个字

#if defined(__GNUC__) || defined(__clang__)
#define CLASS_CTZ(x) ((UINT_L)__builtin_ctz((unsigned int)(x)))
#define CLASS_CLZ(x) ((UINT_L)__builtin_clz((unsigned int)(x)))
#else
static UINT_L Class_Ctz(UINT_L x) { UINT_L n = 0; while ((x & 1u) == 0) { x >>= 1; n++; } return n; }
static UINT_L Class_Clz(UINT_L x) { UINT_L n = 0; while ((x & 0x80000000u) == 0) { x <<= 1; n++; } return n; }
#define CLASS_CTZ(x) Class_Ctz(x)
#define CLASS_CLZ(x) Class_Clz(x)
#endif

static inline void Class_Set(UINT_L Class)
{
	UINT_L Word = Class >> 5;
	if (Size_Map[Word] == 0) Word_Map |= (UINT_L)1u << Word;
	Size_Map[Word] |= (UINT_L)1u << (Class & 31u);
}

static inline void Class_Clear(UINT_L Class)
{
	UINT_L Word = Class >> 5;
	Size_Map[Word] &= ~((UINT_L)1u << (Class & 31u));
	if (Size_Map[Word] == 0) Word_Map &= ~((UINT_L)1u << Word);
}

//块长度 -> 所属类：小对象精确，大对象按 floor(log2)+2 位子类
static inline UINT_L Class_Of_Size(UINT_L Units)
{
	UINT_L Fl = 0, Sl = 0;
	if (Units < CLASS_SMALL) return Units;
	Fl = 31u - CLASS_CLZ(Units);
	Sl = (Units >> (Fl - 2u)) & 3u;
	Fl = CLASS_SMALL + (Fl - 9u) * 4u + Sl;
	return Fl < CLASS_COUNT ? Fl : CLASS_COUNT - 1u;
}

//请求 -> 起始类：用 floor 类，类内可能有比请求小的块，Find 时再按尺寸筛
static inline UINT_L Class_For_Request(UINT_L Units)
{
	if (Units < CLASS_SMALL) return Units;
	return Class_Of_Size(Units);
}

//从 Class 起找第一个非空类
static inline UINT_L Class_Find_From(UINT_L Class)
{
	UINT_L Word = 0, Bit = 0, Value = 0, Next = 0;
	if (Class >= CLASS_COUNT) return CLASS_NO;
	Word = Class >> 5;
	Bit = Class & 31u;
	Value = Size_Map[Word] & (~(UINT_L)0 << Bit);
	if (Value != 0) return Word * 32u + CLASS_CTZ(Value);
	if (Word + 1u >= CLASS_WORDS) return CLASS_NO;
	Next = Word_Map & (~(UINT_L)0 << (Word + 1u));
	if (Next == 0) return CLASS_NO;
	Word = CLASS_CTZ(Next);
	return Word * 32u + CLASS_CTZ(Size_Map[Word]);
}

static inline UINT_L Class_Find_Last(void)
{
	UINT_L Word = 0;
	if (Word_Map == 0) return CLASS_NO;
	Word = 31u - CLASS_CLZ(Word_Map);
	return Word * 32u + (31u - CLASS_CLZ(Size_Map[Word]));
}

static inline void Class_Add(MeMory_Information* Add)
{
	UINT_L Class = Class_Of_Size(Add->Info.Block_len);
	Add->Info.flat = 0;
	Add->parent = NULL;
	Add->list = Size_Head[Class];
	if (Add->list != NULL) Add->list->parent = Add;
	Size_Head[Class] = Add;
	Class_Set(Class);
	Control_Block->Node_count++;
}

static inline void Class_Del(MeMory_Information* Del)
{
	UINT_L Class = Class_Of_Size(Del->Info.Block_len);
	if (Del->parent != NULL) Del->parent->list = Del->list;
	else Size_Head[Class] = Del->list;
	if (Del->list != NULL) Del->list->parent = Del->parent;
	Del->parent = Del->list = NULL;
	if (Size_Head[Class] == NULL) Class_Clear(Class);
	Del->Info.flat = 1;
	Control_Block->Node_count--;
}

//把 Old 在类链中的位置直接转给 New（Old 即将被分配或合并掉）。
//调用前提：New 与 Old 属于同一个尺寸类 Class，节点数量不变。
static inline void Class_Relink(MeMory_Information* Old, MeMory_Information* New, UINT_L Class)
{
	if (Old->parent != NULL) Old->parent->list = New;
	else Size_Head[Class] = New;
	if (Old->list != NULL) Old->list->parent = New;
	New->parent = Old->parent;
	New->list = Old->list;
}

//节点地址不变、只改长度；跨类时才摘链/挂链。
static void Class_Resize(MeMory_Information* Node, UINT_L New_Len)
{
	UINT_L Old_Class = Class_Of_Size(Node->Info.Block_len);
	UINT_L New_Class = Class_Of_Size(New_Len);
	if (Old_Class == New_Class)
	{
		Node->Info.Block_len = New_Len;
		return;
	}
	if (Node->parent != NULL) Node->parent->list = Node->list;
	else Size_Head[Old_Class] = Node->list;
	if (Node->list != NULL) Node->list->parent = Node->parent;
	Node->parent = Node->list = NULL;
	if (Size_Head[Old_Class] == NULL) Class_Clear(Old_Class);
	Node->Info.Block_len = New_Len;
	Node->Info.flat = 0;
	Node->list = Size_Head[New_Class];
	if (Node->list != NULL) Node->list->parent = Node;
	Size_Head[New_Class] = Node;
	Class_Set(New_Class);
}
//初始化内存块
extern Byte Init_malloc(void* start_addr, UINT_L length, void (*Lock_State)(void), void (*Unlock_State)(void))
{
	MeMory_Information* First = NULL;
	if (start_addr == NULL) return 0;
	if (length < (ALIGN_SIZE(sizeof(Control_MeMory)) + 2 * ALIGN_SIZE(sizeof(MeMory_Information)) + sizeof(MeMory_Information*))) return 0;
	//初始化头部信息
	{
		uintptr_t Align_Pad = (uintptr_t)start_addr & (Offset_Byte - 1);
		if (Align_Pad != 0)
		{
			start_addr = ((Byte*)start_addr) + (Offset_Byte - Align_Pad);
			length -= (UINT_L)(Offset_Byte - Align_Pad);
		}
	}//地址对齐处理
	Control_Block = (Control_MeMory*)start_addr;//初始化控制块
	{
		UINT_L i = 0;
		for (i = 0; i < CLASS_COUNT; i++) Size_Head[i] = NULL;
		for (i = 0; i < CLASS_WORDS; i++) Size_Map[i] = 0;
		Word_Map = 0;
	}
	Control_Block->Sum_Leng = length - ALIGN_SIZE(sizeof(Control_MeMory));//初始化总长度
	Control_Block->Block_size = Control_Block->Sum_Leng / Offset_Byte;//初始化块大小
	Control_Block->start_Memory = ((Byte*)start_addr) + ALIGN_SIZE(sizeof(Control_MeMory));//初始化起始内存地址
	Control_Block->available_Leng = Control_Block->Block_size * Offset_Byte;//初始化可用内存大小
	Control_Block->Condition_Control = IDLE;//初始化状态控制
	Control_Block->Lock_State = Lock_State;//设置锁函数
	Control_Block->Unlock_State = Unlock_State;//设置解锁函数
	Control_Block->Condition_Ptr = NULL;//初始化状态指针
	Control_Block->Node_count = 0;
	//初始化节点
	First = (MeMory_Information*)Control_Block->start_Memory;
	First->Info.Block_len = Control_Block->Block_size;
	First->Info.flat = 0;
	First->parent = First->list = NULL;
	//用于内存合并的关键信息节点
	MeMory_Information** End_Info = (MeMory_Information**)(((Byte*)First) + (First->Info.Block_len * Offset_Byte - sizeof(MeMory_Information*)));
	*End_Info = First;
	Class_Add(First);
	return 1;
}
//查找合适的节点
static MeMory_Information* Find_Node(UINT_L size)
{
	UINT_L Class = 0;
	if (Control_Block == NULL || size > Control_Block->Block_size) return NULL;
	if (size < CLASS_SMALL)
	{//小对象：精确类或下一个大类的下界都 >= 请求，直接取类首
		Class = Class_Find_From(size);
		return Class == CLASS_NO ? NULL : Size_Head[Class];
	}
	Class = Class_For_Request(size);
	while (Class != CLASS_NO)
	{//大对象：floor 类内可能有更小的块，按链表找第一个够大的
		MeMory_Information* Cur = Size_Head[Class];
		while (Cur != NULL)
		{
			if (Cur->Info.Block_len >= size) return Cur;
			Cur = Cur->list;
		}
		Class = Class_Find_From(Class + 1u);
	}
	return NULL;
}
//申请内存
extern void* My_malloc(UINT_L size)
{
	if (size == 0 || Control_Block == NULL) return NULL;//申请内存为0
	if (size > Control_Block->Sum_Leng) return NULL;//长度溢出/超过整池
	MeMory_Information* Block_addr = NULL;//申请内存块地址
	const UINT_L Min_size = ALIGN_SIZE(sizeof(MeMory_Information)) + sizeof(MeMory_Information*);//计算最小数据块
	UINT_L Sum_size = size + ALIGN_SIZE(sizeof(Base_Information)) + sizeof(MeMory_Information*);//计算申请的总大小
	Sum_size = Sum_size < Min_size ? Min_size : Sum_size;//计算申请的总大小
	UINT_L Block_size = ALIGN_SIZE(Sum_size) / Offset_Byte;//计算申请的块大小
	Block_addr = Find_Node(Block_size);//查找合适的节点
	if (Block_addr == NULL) return NULL;//没有合适的节点
	UINT_L Old_Len = Block_addr->Info.Block_len;//取出节点前记录原长度
	UINT_L Min_Block = Block_size + ALIGN_SIZE(Min_size) / Offset_Byte;//计算最小分割块
	//如果内存块足够大就切开分块
	if (Old_Len >= Min_Block)
	{
		UINT_L Old_Class = Class_Of_Size(Old_Len);
		MeMory_Information* remian_block = (MeMory_Information*)(((Byte*)Block_addr) + Block_size * Offset_Byte);//计算剩余块的地址
		UINT_L Remain_Len = Old_Len - Block_size;//剩余块大小
		remian_block->Info.Block_len = Remain_Len;
		MeMory_Information** End_Info = (MeMory_Information**)(((Byte*)remian_block) + (Remain_Len * Offset_Byte - sizeof(MeMory_Information*)));//计算剩余块的结束节点
		*End_Info = remian_block;//更新结束节点信息
		if (Class_Of_Size(Remain_Len) == Old_Class)
		{//剩余块和原块同类：直接把类链位置转给剩余块，省掉一次摘链/挂链
			Class_Relink(Block_addr, remian_block, Old_Class);
			remian_block->Info.flat = 0;
		}
		else
		{
			Class_Del(Block_addr);
			Class_Add(remian_block);
		}
		Block_addr->Info.Block_len = Block_size;//更新申请块的大小
		Block_addr->Info.flat = 1;
		End_Info = (MeMory_Information**)(((Byte*)remian_block) - sizeof(MeMory_Information*));//计算申请块的结束节点
		*End_Info = Block_addr;//更新结束节点信息
	}
	else
	{
		Class_Del(Block_addr);//取出节点
		Block_size = Old_Len;//更新申请块的大小
	}
	Control_Block->available_Leng -= Block_size * Offset_Byte;//更新可用内存大小
	return (Byte*)Block_addr + ALIGN_SIZE(sizeof(Base_Information));//返回申请内存地址
}
 
extern void My_free(void* addr)
{
	if (addr == NULL || Control_Block == NULL) return;//释放内存为空
	uintptr_t Start = (uintptr_t)Control_Block->start_Memory;
	uintptr_t End = Start + Control_Block->Block_size * Offset_Byte;
	uintptr_t Ptr = (uintptr_t)addr;
	if (Ptr < Start + ALIGN_SIZE(sizeof(Base_Information)) || Ptr >= End || (Ptr & (Offset_Byte - 1)) != 0) return;//池外/未对齐指针
	MeMory_Information* Free_Block = (MeMory_Information*)(Ptr - ALIGN_SIZE(sizeof(Base_Information)));//获取释放块的起始地址
	UINT_L Free_len = Free_Block->Info.Block_len;//获取释放块自身的大小
	UINT_L Free_Offset = (UINT_L)((Ptr - Start) / Offset_Byte) - 1u;
	if (Free_len == 0 || Free_len > Control_Block->Block_size - Free_Offset) return;//长度越界/块内指针
	UINT_L Total_Len = Free_len;//合并后的总大小
	MeMory_Information* Pre_Free = NULL, * Next_Free = NULL;//前后块
	int Pre_Merged = 0, Next_Merged = 0;
	if (Free_Block->Info.flat == 0) return;//判断释放块是否已经释放
	//前区合并
	if (Free_Block != Control_Block->start_Memory)
	{//不是第一个节点
		Pre_Free = *((MeMory_Information**)(((Byte*)Free_Block) - sizeof(MeMory_Information*)));//获取前块地址
		if (Pre_Free->Info.flat == 0)
		{
			Total_Len += Pre_Free->Info.Block_len;
			Free_Block = Pre_Free;//更新释放块地址
			Pre_Merged = 1;
		}
	}
	//后区合并
	UINT_L Free_Index = (UINT_L)(((Byte*)Free_Block - (Byte*)Control_Block->start_Memory) / Offset_Byte);
	if ((Free_Index + Total_Len) != Control_Block->Block_size)
	{//不是最后一个节点
		Next_Free = (MeMory_Information*)((Byte*)Free_Block + Total_Len * Offset_Byte);//获取后块地址
		if (Next_Free->Info.flat == 0)
		{
			UINT_L Next_Len = Next_Free->Info.Block_len;
			Next_Merged = 1;
			if (!Pre_Merged)
			{//释放块原本是已分配块，后块是空闲块：同类时直接转移类链
				UINT_L New_Len = Free_len + Next_Len;
				UINT_L Next_Class = Class_Of_Size(Next_Len);
				if (Class_Of_Size(New_Len) == Next_Class)
				{
					Class_Relink(Next_Free, Free_Block, Next_Class);
					Free_Block->Info.Block_len = New_Len;
					Free_Block->Info.flat = 0;
				}
				else
				{
					Class_Del(Next_Free);
					Free_Block->Info.Block_len = New_Len;
					Class_Add(Free_Block);
				}
				Total_Len = New_Len;
			}
			else
			{//前块已经是空闲块，先摘掉后块，再原地改前块的长度/类
				Class_Del(Next_Free);
				Total_Len += Next_Len;
				Class_Resize(Free_Block, Total_Len);
			}
		}
		else if (Pre_Merged)
		{//只合并了前块
			Class_Resize(Free_Block, Total_Len);
		}
	}
	else if (Pre_Merged)
	{//只合并了前块且已是最后一块
		Class_Resize(Free_Block, Total_Len);
	}
	if (!Pre_Merged && !Next_Merged)
	{
		Free_Block->Info.Block_len = Total_Len;
		Class_Add(Free_Block);
	}
	//更新新节点情况
	MeMory_Information** End_Info = (MeMory_Information**)((Byte*)Free_Block + (Total_Len * Offset_Byte - sizeof(MeMory_Information*)));
	*End_Info = Free_Block;
	Control_Block->available_Leng += Free_len * Offset_Byte;
}
//内存重新分配
extern void* My_realloc(void* ptr, UINT_L Length)
{
	void* New_ptr = ptr;
	MeMory_Information** Ptr_End = NULL;
	MeMory_Information* Division_addr = NULL;
	//判断参数的合法性
	if (Control_Block == NULL)	return NULL;
	if (Length > Control_Block->Sum_Leng) return NULL;//长度溢出/超过整池
	if (ptr == NULL) return My_malloc(Length);//如果原来指针为空就直接申请内存
	if (Length == 0) { My_free(ptr); return NULL; }
	//计算申请内存的大小
	const UINT_L Min_size = ALIGN_SIZE(sizeof(MeMory_Information)) + sizeof(MeMory_Information*);//计算最小数据块
	UINT_L Sum_size = Length + ALIGN_SIZE(sizeof(Base_Information)) + sizeof(MeMory_Information*);//计算申请的总大小
	//获取原来块的大小
	MeMory_Information* Ptr_Block = (MeMory_Information*)(((Byte*)ptr) - ALIGN_SIZE(sizeof(Base_Information)));//获取原来块的起始地址
	if ((Byte*)Ptr_Block < (Byte*)Control_Block->start_Memory ||
		(Byte*)Ptr_Block >= (Byte*)Control_Block->start_Memory + Control_Block->Block_size * Offset_Byte ||
		(Byte*)ptr != (Byte*)Ptr_Block + ALIGN_SIZE(sizeof(Base_Information)) ||
		Ptr_Block->Info.flat == 0) return NULL;//非法/已释放/块内地址
	UINT_L Ptr_len = Ptr_Block->Info.Block_len;//获取原来块的大小
	//计算申请改变的块的大小
	Sum_size = Sum_size < Min_size ? Min_size : Sum_size;//计算申请的总大小
	UINT_L Block_size = ALIGN_SIZE(Sum_size) / Offset_Byte;//计算申请的块大小
	if (Ptr_len > Block_size)
	{//如果原来块大于申请块就进行分割
		UINT_L Min_Block = Block_size + ALIGN_SIZE(Min_size) / Offset_Byte;//计算最小分割块
		if (Ptr_len >= Min_Block)
		{//判断块是否能被再分割
			Division_addr = (MeMory_Information*)(((Byte*)Ptr_Block) + (ALIGN_SIZE(Sum_size)));//获取分割的地址
			Ptr_End = (MeMory_Information**)(((Byte*)Ptr_Block) + ((Ptr_Block->Info.Block_len * Offset_Byte) - sizeof(MeMory_Information*)));//获取结束节点
			Division_addr->Info.Block_len = Ptr_Block->Info.Block_len - Block_size, * Ptr_End = Division_addr;//分割快数据初始化
			Ptr_End = (MeMory_Information**)(((Byte*)Division_addr) - sizeof(MeMory_Information*)), Ptr_Block->Info.Block_len = Block_size;//更新申请块数据
			*Ptr_End = Ptr_Block, Division_addr->Info.flat = 1;//更新结束节点信息
			My_free(((Byte*)Division_addr) + ALIGN_SIZE(sizeof(Base_Information)));//分割块入链表
		}
	}
	else if (Ptr_len < Block_size)
	{//如果原来块小于申请块就进行扩展
		MeMory_Information* Add_addr = (MeMory_Information*)(((Byte*)Ptr_Block) + (Ptr_Block->Info.Block_len * Offset_Byte));//找出相邻下个块的位置
		if ((Byte*)Add_addr < ((Byte*)Control_Block->start_Memory + Control_Block->Block_size * Offset_Byte) && Add_addr->Info.flat == 0 && (Add_addr->Info.Block_len + Ptr_len) >= Block_size)
		{//如果存在充足的后块
			UINT_L Add_Len = Add_addr->Info.Block_len;
			UINT_L Remian_Block = (Add_Len + Ptr_len) - Block_size;//计算剩余块的大小
			if (Remian_Block >= (ALIGN_SIZE(Min_size) / Offset_Byte))//分割块
			{//满足分割
				MeMory_Information* New_Addr = (MeMory_Information*)(((Byte*)Add_addr) + (Block_size - Ptr_len) * Offset_Byte);//计算分割块的位置
				UINT_L Add_Class = Class_Of_Size(Add_Len);
				//注意：New_Addr 可能只比 Add_addr 高 8B，会覆盖 Add_addr 的 parent/list；
				//所以必须先完成类链转移/摘除，再写 New_Addr 的块头。
				if (Class_Of_Size(Remian_Block) == Add_Class)
				{//分割后的剩余块与原后块同类，直接转移类链
					Class_Relink(Add_addr, New_Addr, Add_Class);
					New_Addr->Info.Block_len = Remian_Block;
					New_Addr->Info.flat = 0;
				}
				else
				{
					Class_Del(Add_addr);//取出块
					New_Addr->Info.Block_len = Remian_Block;
					Class_Add(New_Addr);//分割块入链
				}
				Ptr_End = (MeMory_Information**)(((Byte*)New_Addr) + Remian_Block * Offset_Byte - sizeof(MeMory_Information*));//分割块结束节点
				*Ptr_End = New_Addr;//更新结束节点信息
			}
			else
			{//不满足分割
				Class_Del(Add_addr);//取出块
				Block_size = Add_Len + Ptr_len;//将相邻的后块全部纳入整个块中
			}
			Ptr_Block->Info.Block_len = Block_size;//整个新块重新初始化
			Ptr_End = (MeMory_Information**)(((Byte*)Ptr_Block) + Block_size * Offset_Byte - sizeof(MeMory_Information*));//计算结束节点
			*Ptr_End = Ptr_Block;//更新结束节点信息
			Control_Block->available_Leng -= (Block_size - Ptr_len) * Offset_Byte;//更新可用内存大小
		}
		else
		{//重新申请内存块
			New_ptr = Add_addr = My_malloc(Length);//申请新内存
			if (New_ptr == NULL) return NULL;//申请失败
			UINT_L Data_len = (Ptr_len * Offset_Byte) - (ALIGN_SIZE(sizeof(Base_Information)) + sizeof(MeMory_Information*));//计算需要拷贝的数据长度
			//for (unsigned int i = 0; i < Data_len; i++)	((Byte*)Add_addr)[i] = ((Byte*)ptr)[i];//数据拷贝
			Memcpy_s(Add_addr, ptr, Data_len);
			My_free(ptr);//释放原来内存
		}
	}
	return New_ptr;//返回新内存地址
}
//反初始化内存块
extern void Uninit_Memory(void)
{
	Control_Block = NULL;
}
//获取当前内存情况
extern UINT_L Get_Current_Available(void)
{
	return Control_Block == NULL ? 0 : Control_Block->available_Leng;//返回当前可用内存大小
}
//获取当前总内存情况
extern UINT_L Get_Current_Total(void)
{
	return Control_Block == NULL ? 0 : Control_Block->Sum_Leng;//返回当前总内存大小
}
//获取当前块大小
extern UINT_L Get_Current_Block_Size(void* addr)
{
	if (addr == NULL) return 0;
	MeMory_Information* Block = (MeMory_Information*)(((Byte*)addr) - ALIGN_SIZE(sizeof(Base_Information)));//获取块的起始地址
	return Block->Info.Block_len * Offset_Byte - ALIGN_SIZE(sizeof(Base_Information)) - sizeof(MeMory_Information*);//返回当前块可用空间
}
//获取当前节点数量
extern UINT_L Get_Current_Node_Count(void)
{
	return Control_Block == NULL ? 0 : Control_Block->Node_count;//返回当前节点数量
}
//获取当前最大节点大小
extern UINT_L Get_Current_Max_Node(void)
{
	MeMory_Information* Node = NULL;
	UINT_L Class = 0, Max = 0;
	if (Control_Block == NULL) return 0;
	Class = Class_Find_Last();
	if (Class == CLASS_NO) return 0;
	for (Node = Size_Head[Class]; Node != NULL; Node = Node->list)
		if (Node->Info.Block_len > Max) Max = Node->Info.Block_len;
	return Max * Offset_Byte;
}
//获取当前最小节点大小
extern UINT_L Get_Current_Min_Node(void)
{
	MeMory_Information* Node = NULL;
	UINT_L Class = 0, Min = 0xFFFFFFFFu;
	if (Control_Block == NULL) return 0;
	Class = Class_Find_From(0);
	if (Class == CLASS_NO) return 0;
	for (Node = Size_Head[Class]; Node != NULL; Node = Node->list)
		if (Node->Info.Block_len < Min) Min = Node->Info.Block_len;
	return Min * Offset_Byte;
}
//检查元数据数据是否被破坏
extern UINT_L Check_Control_Data(void* addr)
{
	Byte* Start = NULL;
	Byte* End = NULL;
	Byte* Ptr = (Byte*)addr;
	Base_Information* addr_info = NULL;
	MeMory_Information* addr_end = NULL;
	if (addr == NULL || Control_Block == NULL) return 0;//地址不合法
	Start = (Byte*)Control_Block->start_Memory;
	End = Start + Control_Block->Block_size * Offset_Byte;
	if (Ptr < Start || Ptr > End) return 0;//地址不合法
	addr_info = (Base_Information*)(Ptr - ALIGN_SIZE(sizeof(Base_Information)));//获取块的控制信息地址
	if (((Byte*)addr_info + (addr_info->Block_len * Offset_Byte)) > End) return 0;//结束地址不合法
	addr_end = *((MeMory_Information**)(((Byte*)addr_info) + addr_info->Block_len * Offset_Byte - sizeof(MeMory_Information*)));//获取结束节点地址
	return (addr_end == (MeMory_Information*)addr_info) ? 1 : 0;//返回检查结果：1正确    0错误
}
//线程安全的内存申请接口
extern void* My_malloc_Safe(UINT_L size)
{
	void* addr = NULL;
	if (Control_Block->Lock_State != NULL) Control_Block->Lock_State();//加锁
	Control_Block->Condition_Control = MALLOC_ING;//设置状态
	addr = My_malloc(size);//申请内存
	Control_Block->Condition_Control = IDLE;//设置状态为空闲
	if (Control_Block->Unlock_State != NULL) Control_Block->Unlock_State();//解锁
	return addr;
}
//线程安全的内存释放接口
extern void My_free_Safe(void* addr)
{
	if (Control_Block->Lock_State != NULL) Control_Block->Lock_State();//加锁
	Control_Block->Condition_Control = FREE_ING, Control_Block->Condition_Ptr = addr;//设置状态
	My_free(addr);//释放内存
	Control_Block->Condition_Control = IDLE, Control_Block->Condition_Ptr = NULL;//设置状态为空闲
	if (Control_Block->Unlock_State != NULL) Control_Block->Unlock_State();//解锁
}
//线程安全的内存重新分配接口
extern void* My_realloc_Safe(void* ptr, UINT_L Length)
{
	void* addr = NULL;
	if (Control_Block->Lock_State != NULL) Control_Block->Lock_State();//加锁
	Control_Block->Condition_Control = REALLOC_ING, Control_Block->Condition_Ptr = ptr;//设置状态
	addr = My_realloc(ptr, Length);//重新分配内存
	Control_Block->Condition_Control = IDLE, Control_Block->Condition_Ptr = NULL;//设置状态为空闲
	if (Control_Block->Unlock_State != NULL) Control_Block->Unlock_State();//解锁
	return addr;
}
//初始化内存块
extern void Memory_Reset(void* addr, UINT_L Length)
{
	Byte* addr_byte = (Byte*)addr;
	long long* addr_int = NULL;
	UINT_L Len = 0;
	if (addr == NULL || Length == 0) return;
	// 地址处理非对齐部分
	for (; Length && (((uintptr_t)addr_byte & (sizeof(long long) - 1)) != 0); Length--)
	{
		*addr_byte++ = 0;
	}
	addr_int = (long long*)addr_byte;
	Len = Length / sizeof(long long);
	for (; Len; Len--)
	{
		*addr_int++ = 0;
	}
	//剩余部分处理
	Len = Length % sizeof(long long);
	addr_byte = (Byte*)addr_int;
	for (; Len; Len--)
	{
		*addr_byte++ = 0;
	}
}
 
//内存拷贝
extern void* Memcpy_s(void* destinction, void* orignal, UINT_L Length)
{//下面的代码未考虑内存对齐问题
	Byte* dest = (Byte*)destinction;
	Byte* orign = (Byte*)orignal;
	long long* dest_int = NULL;
	long long* orign_int = NULL;
	UINT_L Len = Length % sizeof(long long);
	if (!destinction || !orignal || Length == 0)  return NULL;
	if ((dest > orign) && ((orign + Length) > dest))
	{
		// 当目的地址大于源地址并且复制的长度大于源地址时
		dest += Length;
		orign += Length;
		for (; Len; Len--)
		{
			*(--dest) = *(--orign);
		}
		Len = Length / sizeof(long long);
		dest_int = (long long*)dest;
		orign_int = (long long*)orign;
		for (; Len; Len--)
		{
			*(--dest_int) = *(--orign_int);
		}
	}
	else
	{
		for (; Len; Len--)
		{
			*dest++ = *orign++;
		}
		Len = Length / sizeof(long long);
		dest_int = (long long*)dest;
		orign_int = (long long*)orign;
		for (; Len; Len--)
		{
			*dest_int++ = *orign_int++;
		}
	}
	return destinction;
}
