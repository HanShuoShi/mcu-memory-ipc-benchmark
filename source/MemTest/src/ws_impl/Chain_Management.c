#include"Chain_Management.h"

/*
*二级链式索引分配器
*内存布局：[Head_Info][空闲块 ......][内存段末尾]
*块内布局：[块头 Memory_Base][用户数据][尾部边界标记 Memory_Block*]
*三级索引：
*  主链 back ：按块长度的桶基址升序，一个桶对应一段连续的长度区间；
*  次链 down ：同桶内按块长度严格降序，桶首节点就是桶内最大块；
*  等链 equal：挂在前面两级节点上，串起块长度完全相同的块。
*查找时先沿主链定位到「桶内最大块够大」的第一个桶，再沿次链降到最后一个够大的节点，即为最佳适配块。
*块长度统一以 OFFSET_BYTE 为单位，块头位域 + 尾部边界标记一起支持 O(1) 前后合并。
*/

//块头：位域压到一个 UINT_L 里
typedef struct Memory_Base
{
	UINT_L Block_size : sizeof(UINT_L) * 8 - 1;//块长度(以 OFFSET_BYTE 为单位)
	UINT_L flat : 1;//使用标志：1 已分配、0 空闲
}Memory_Base;

//空闲块节点：空闲时整块用这些字段挂链，分配后前 8 字节之外全部归用户
struct Memory_Block
{
	volatile Memory_Base block;
	struct Memory_Block* front;//同级链上的前驱节点(主链/次链/等链通用)
	struct Memory_Block* back;//主链上的后继节点
	struct Memory_Block* equal;//等链上的后继节点
	struct Memory_Block* down;//次链上的后继节点
};

//内存池控制块
typedef struct Head_Info
{
	UINT_L length;//内存池总字节
	UINT_L Block_size;//内存池总块数(以 OFFSET_BYTE 为单位)
	UINT_L avaliable_block;//当前空闲块数(以 OFFSET_BYTE 为单位)
	UINT_L Down_Info;//次链索引掩码(取块长度的低位)
	UINT_L List_Node_Count;//空闲链表节点数量
	Memory_Block* start_addr;//第一个物理块的地址
	Memory_Block* Head;//主链首节点
	void (*Lock_State)(void);//锁状态
	void (*Unlock_State)(void);//解锁状态
}Head_Info;

volatile Head_Info* Memory_Head = NULL;

#define ALIGN_SIZE(size) (((size) + ((OFFSET_BYTE) - 1)) & ~((OFFSET_BYTE) - 1))

//地址低位：先扩宽成整数再截断，避免 64 位指针直接截成 32 位
#define ADDR_LOW(addr) ((UINT_L)(unsigned long long)(addr))

//最小块：块头 + 尾部边界标记，切分后剩余部分必须不小于它
#define MIN_BLOCK_BYTE (ALIGN_SIZE(sizeof(Memory_Block)) + sizeof(Memory_Block*))
#define MIN_BLOCK_UNIT (MIN_BLOCK_BYTE / OFFSET_BYTE)

//桶宽/大堆阈值见 Chain_Management.h 的 CHAIN_BUCKET_SHIFT / CHAIN_LARGE_HEAP

//内部函数声明
static void Chain_add(Memory_Block* Add);
static Memory_Block* Chain_find(UINT_L Length);
static void Chain_delete(Memory_Block* Del);
static Byte* Get_Pool_End(void);
static Memory_Block** Get_Block_Foot(Memory_Block* Block);
static UINT_L Get_Block_Offset(Memory_Block* Block);
static Memory_Block* Get_Block_By_Addr(void* addr);
static UINT_L Check_Block_Node(Memory_Block* Node);
static UINT_L Check_Equal_Chain(Memory_Block* Head, UINT_L* Count, UINT_L* Sum);
static UINT_L Chain_Fail(void** Error_Addr, void* addr, UINT_L code);

//取内存池末尾地址(不包含)
static Byte* Get_Pool_End(void)
{
	return ((Byte*)Memory_Head->start_addr) + Memory_Head->Block_size * OFFSET_BYTE;
}

//取块末尾的边界标记地址：最后 8 字节存放回指块首的指针
static Memory_Block** Get_Block_Foot(Memory_Block* Block)
{
	return (Memory_Block**)(((Byte*)Block) + (Block->block.Block_size * OFFSET_BYTE) - sizeof(Memory_Block*));
}

//取块相对首块的块号(以 OFFSET_BYTE 为单位)
static UINT_L Get_Block_Offset(Memory_Block* Block)
{
	return (UINT_L)(((Byte*)Block) - ((Byte*)Memory_Head->start_addr)) / OFFSET_BYTE;
}

//由用户地址找回块头：校验范围、对齐、块长度和尾部边界标记
static Memory_Block* Get_Block_By_Addr(void* addr)
{
	Byte* Addr = (Byte*)addr;
	Byte* Start = (Byte*)Memory_Head->start_addr;
	Memory_Block* Block = NULL;
	if (Addr < Start + ALIGN_SIZE(sizeof(Memory_Base))) return NULL;//落在控制块里，不可能是用户地址
	if (Addr >= Get_Pool_End()) return NULL;//越过内存池末尾
	if ((ADDR_LOW(Addr - Start) % OFFSET_BYTE) != 0) return NULL;//未按 OFFSET_BYTE 对齐
	Block = (Memory_Block*)(Addr - ALIGN_SIZE(sizeof(Memory_Base)));
	if (Block->block.Block_size < MIN_BLOCK_UNIT || Block->block.Block_size > Memory_Head->Block_size) return NULL;//块长度非法
	if ((Get_Block_Offset(Block) + Block->block.Block_size) > Memory_Head->Block_size) return NULL;//块末尾越过内存池
	if (*Get_Block_Foot(Block) != Block) return NULL;//尾部标记不回指，说明不是块首地址
	return Block;
}

//校验节点确实是一个物理块的块首地址
static UINT_L Check_Block_Node(Memory_Block* Node)
{
	Byte* Start = (Byte*)Memory_Head->start_addr;
	Byte* End_Addr = Get_Pool_End();
	Memory_Block* Pre_Block = NULL;
	UINT_L Size = 0;
	if ((Byte*)Node < Start || (Byte*)Node >= End_Addr) return 0;//不在内存池内
	if ((ADDR_LOW((Byte*)Node - Start) % OFFSET_BYTE) != 0) return 0;//未按 OFFSET_BYTE 对齐
	Size = Node->block.Block_size;
	if (Size < MIN_BLOCK_UNIT || Size > Memory_Head->Block_size) return 0;//块长度非法
	if ((Byte*)Node + Size * OFFSET_BYTE > End_Addr) return 0;//越过内存池末尾
	if (*Get_Block_Foot(Node) != Node) return 0;//尾部标记不回指
	if ((Byte*)Node == Start) return 1;//首块前面没有物理块
	Pre_Block = *((Memory_Block**)(((Byte*)Node) - sizeof(Memory_Block*)));//前一块的尾部标记就是前一块的块首
	if ((Byte*)Pre_Block < Start || (Byte*)Pre_Block >= (Byte*)Node) return 0;//前块地址非法
	if (Pre_Block->block.Block_size > Memory_Head->Block_size) return 0;//前块长度非法
	if ((Byte*)Pre_Block + Pre_Block->block.Block_size * OFFSET_BYTE != (Byte*)Node) return 0;//前块长度对不上
	return 1;
}

//自检失败：记录出错地址并返回错误码
static UINT_L Chain_Fail(void** Error_Addr, void* addr, UINT_L code)
{
	if (Error_Addr != NULL) *Error_Addr = addr;
	return code;
}

//添加节点：主链按桶基址升序、次链按块长度降序、等链挂同尺寸块
static void Chain_add(Memory_Block* Add)
{
	UINT_L Heigh_Info = ~(Memory_Head->Down_Info);
	UINT_L Heigh_Bit = Add->block.Block_size & Heigh_Info;
	Memory_Block* Goal_Heigh = Memory_Head->Head;
	Memory_Block* Heigh_Pre = NULL;
	Add->back = Add->down = Add->equal = Add->front = NULL;
	Add->block.flat = 0;
	while (Goal_Heigh != NULL && Goal_Heigh->block.Block_size < Heigh_Bit)
	{//主链按桶基址从小到大排列
		Heigh_Pre = Goal_Heigh;
		Goal_Heigh = Goal_Heigh->back;
	}
	if (Goal_Heigh == NULL || (Goal_Heigh->block.Block_size & Heigh_Info) != Heigh_Bit)
	{//目标桶不存在：作为新桶插入主链
		if (Heigh_Pre == NULL)
			Memory_Head->Head = Add;
		else
			Add->front = Heigh_Pre, Heigh_Pre->back = Add;
		if (Goal_Heigh != NULL) Add->back = Goal_Heigh, Goal_Heigh->front = Add;
	}
	else
	{//目标桶已存在：进次链或等链
		Memory_Block* Low_Pre = NULL;
		Memory_Block* Goal_Low = Goal_Heigh;
		while (Goal_Low != NULL && Goal_Low->block.Block_size > Add->block.Block_size)
		{//次链按块长度从大到小排列
			Low_Pre = Goal_Low;
			Goal_Low = Goal_Low->down;
		}
		if (Goal_Low != NULL && Goal_Low->block.Block_size == Add->block.Block_size)
		{//同尺寸：挂到等链第二条
			Add->front = Goal_Low, Add->equal = Goal_Low->equal;
			if (Goal_Low->equal != NULL) Goal_Low->equal->front = Add;
			Goal_Low->equal = Add;
		}
		else if (Low_Pre == NULL)
		{//比桶内最大块还大：顶替原桶首成为新桶首
			Add->front = Goal_Low->front, Add->back = Goal_Low->back, Add->down = Goal_Low;
			if (Goal_Low->front == NULL)
				Memory_Head->Head = Add;
			else
				Goal_Low->front->back = Add;
			if (Goal_Low->back != NULL) Goal_Low->back->front = Add, Goal_Low->back = NULL;
			Goal_Low->front = Add;
		}
		else
		{//插入次链中间
			Low_Pre->down = Add, Add->front = Low_Pre;
			if (Goal_Low != NULL) Add->down = Goal_Low, Goal_Low->front = Add;
		}
	}
	Memory_Head->List_Node_Count++;
}

//查找节点：返回不小于 Length 的最小空闲块(最佳适配)
static Memory_Block* Chain_find(UINT_L Length)
{
	Memory_Block* Goal_Heigh = Memory_Head->Head;
	Memory_Block* Goal_Low = NULL;
	while (Goal_Heigh != NULL && Goal_Heigh->block.Block_size < Length)
	{//桶首就是桶内最大块，最大块都不够大就换下一个桶
		Goal_Heigh = Goal_Heigh->back;
	}
	if (Goal_Heigh == NULL) return NULL;
	Goal_Low = Goal_Heigh;
	while (Goal_Low->down != NULL && Goal_Low->down->block.Block_size >= Length)
	{//次链按块长度降序，一直走到最后一个仍然够大的节点
		Goal_Low = Goal_Low->down;
	}
	if (Goal_Low->block.Block_size < Length) return NULL;//兜底：桶内没有够大的块
	return Goal_Low->equal == NULL ? Goal_Low : Goal_Low->equal;//同尺寸块优先取等链上的
}

//删除节点
static void Chain_delete(Memory_Block* Del)
{
	Memory_Block* Del_Replace = NULL;
	Memory_Block* Del_Front = Del->front;
	//判断删除节点挂在哪一级链上：主链的节点前驱的 back 指向它，次链看 down，等链看 equal
	if (Del_Front == NULL || Del_Front->back == Del)
	{//如果是主链上的节点
		if (Del->equal != NULL)
		{//用等链上的节点顶替删除节点
			Del_Replace = Del->equal;
			Del_Replace->front = Del->front, Del_Replace->back = Del->back, Del_Replace->down = Del->down;
			if (Del_Front != NULL) Del_Front->back = Del_Replace;
			if (Del->back != NULL) Del->back->front = Del_Replace;
			if (Del->down != NULL) Del->down->front = Del_Replace;
		}
		else if (Del->down != NULL)
		{//用次链首节点顶替删除节点
			Del_Replace = Del->down;
			Del_Replace->front = Del->front, Del_Replace->back = Del->back;
			if (Del_Front != NULL) Del_Front->back = Del_Replace;
			if (Del->back != NULL) Del->back->front = Del_Replace;
		}
		else if (Del->back != NULL)
		{//用主链后继节点顶替删除节点
			Del_Replace = Del->back;
			Del_Replace->front = Del->front;
			if (Del_Front != NULL) Del_Front->back = Del_Replace;
		}
		else
		{//没有后继节点
			if (Del_Front != NULL) Del_Front->back = NULL;
		}
		if (Del->front == NULL) Memory_Head->Head = Del_Replace;
	}
	else if (Del_Front->down == Del)
	{//如果是次链上的节点
		if (Del->equal != NULL)
		{//用等链上的节点顶替删除节点
			Del_Replace = Del->equal;
			Del_Replace->front = Del->front, Del_Replace->down = Del->down;
			Del_Front->down = Del_Replace;
			if (Del->down != NULL) Del->down->front = Del_Replace;
		}
		else if (Del->down != NULL)
		{//用次链后继节点顶替删除节点
			Del_Replace = Del->down;
			Del_Replace->front = Del->front;
			Del_Front->down = Del_Replace;
		}
		else
		{//没有后继节点
			Del_Front->down = NULL;
		}
	}
	else
	{//如果是等链上的节点
		if (Del->equal != NULL)
		{//用等链后继节点顶替删除节点
			Del_Replace = Del->equal;
			Del_Replace->front = Del->front;
		}
		Del_Front->equal = Del_Replace;
	}
	Del->block.flat = 1;//标记为已分配状态
	Memory_Head->List_Node_Count--;//更新节点数量
}

//初始化内存池
extern Byte Init_malloc(void* start_addr, UINT_L Length, void (*Lock_State)(void), void (*Unlock_State)(void))
{
	UINT_L Offset = 0, Sum_Length = 0, Down_Sum = 0, Factor = 0, N = 0;
	UINT_L Min_Length = ALIGN_SIZE(sizeof(Head_Info)) + MIN_BLOCK_BYTE;
	//初始化检查
	if (start_addr == NULL) return 0;//内存段地址非法
	if (Length < Min_Length + (OFFSET_BYTE - 1)) return 0;//内存池过小，放不下控制块和一个空闲块
	//地址对齐处理：起点向上对齐到 OFFSET_BYTE
	Offset = (OFFSET_BYTE - (ADDR_LOW(start_addr) & (OFFSET_BYTE - 1))) & (OFFSET_BYTE - 1);
	start_addr = ((Byte*)start_addr) + Offset;
	Length -= Offset;
	//计算内存池信息：控制块之后的部分向下对齐到 OFFSET_BYTE
	Sum_Length = (Length - ALIGN_SIZE(sizeof(Head_Info))) & ~(OFFSET_BYTE - 1);
	if (Sum_Length < MIN_BLOCK_BYTE) return 0;//剩余空间放不下一个空闲块
	Memory_Head = (Head_Info*)start_addr;
	Memory_Head->length = Sum_Length;
	Memory_Head->Block_size = Sum_Length / OFFSET_BYTE;
	Memory_Head->avaliable_block = Sum_Length / OFFSET_BYTE;
	//计算次链索引掩码：大堆固定 4 位(桶宽 128 B)，中小堆沿用自适应位宽
	//512KB~2GB 实测：512KB 保持小堆自适应略优；4MB 以上 128B 桶比 64B 桶 mix 快 6%~24%；
	//1MB 以下主链桶数本来就少，保持自适应(256~512 B 桶)避免主链扫描变长。
	Down_Sum = Sum_Length / OFFSET_BYTE;
	for (UINT_L i = Down_Sum; i > 0; i >>= 1, Factor++);
	N = Factor / 2 + 3;
	if (Sum_Length >= CHAIN_LARGE_HEAP)
		Memory_Head->Down_Info = (0x01u << CHAIN_BUCKET_SHIFT) - 1;
	else
		Memory_Head->Down_Info = (0x01u << (N / 2)) - 1;
	//初始化首块：控制块之后的整段空间挂成唯一的空闲块
	Memory_Head->start_addr = (Memory_Block*)(((Byte*)start_addr) + ALIGN_SIZE(sizeof(Head_Info)));
	Memory_Head->Head = Memory_Head->start_addr;
	Memory_Head->Head->block.Block_size = Sum_Length / OFFSET_BYTE;
	Memory_Head->Head->block.flat = 0;
	Memory_Head->Head->front = Memory_Head->Head->back = Memory_Head->Head->down = Memory_Head->Head->equal = NULL;
	*Get_Block_Foot(Memory_Head->Head) = Memory_Head->Head;
	Memory_Head->Lock_State = Lock_State;//锁状态函数指针赋值
	Memory_Head->Unlock_State = Unlock_State;//解锁状态函数指针赋值
	Memory_Head->List_Node_Count = 1;
	return 1;
}

//内存池分配
extern void* My_malloc(UINT_L Length)
{
	Memory_Block* Find = NULL;
	Memory_Block* Isolation = NULL;
	UINT_L Block_size = 0, Sum_size = 0;
	if (Length == 0 || Memory_Head == NULL) return NULL;//申请长度为 0 或未初始化
	if (Length > Memory_Head->length) return NULL;//超过内存池容量，同时避免下面的加法溢出
	//块长度 = 用户长度 + 块头 + 尾部边界标记，按 OFFSET_BYTE 换算成块单位
	Sum_size = Length + ALIGN_SIZE(sizeof(Memory_Base)) + sizeof(Memory_Block*);
	Sum_size = Sum_size < MIN_BLOCK_BYTE ? MIN_BLOCK_BYTE : Sum_size;
	Block_size = ALIGN_SIZE(Sum_size) / OFFSET_BYTE;
	Find = Chain_find(Block_size);
	if (Find == NULL) return NULL;
	Chain_delete(Find);
	if (Find->block.Block_size >= (Block_size + MIN_BLOCK_UNIT))
	{//剩余部分还够组成一个空闲块，切分
		Isolation = (Memory_Block*)(((Byte*)Find) + Block_size * OFFSET_BYTE);//切分块的块首
		Isolation->block.Block_size = Find->block.Block_size - Block_size;
		*Get_Block_Foot(Isolation) = Isolation;//原块末尾的边界标记改指切分块
		Find->block.Block_size = Block_size;
		*Get_Block_Foot(Find) = Find;//切分块的边界标记
		Chain_add(Isolation);
	}
	else
		Block_size = Find->block.Block_size;//剩余部分不够分，整块交出
	Memory_Head->avaliable_block -= Block_size;
	return ((Byte*)Find) + ALIGN_SIZE(sizeof(Memory_Base));
}

//重新分配内存
extern void* My_realloc(void* ptr, UINT_L Length)
{
	void* addr = ptr;
	Memory_Block* Ptr_Block = NULL;
	Memory_Block* Add_addr = NULL;
	Memory_Block* Division_addr = NULL;
	UINT_L Ptr_len = 0, Sum_size = 0, Block_size = 0, Remain_Block = 0, Data_len = 0;
	if (ptr == NULL) return My_malloc(Length);//等价于申请
	if (Length == 0) { My_free(ptr); return NULL; }//等价于释放
	if (Memory_Head == NULL || Length > Memory_Head->length) return NULL;//未初始化或长度越界
	Ptr_Block = Get_Block_By_Addr(ptr);
	if (Ptr_Block == NULL || Ptr_Block->block.flat == 0) return NULL;//地址非法或块已被释放
	Ptr_len = Ptr_Block->block.Block_size;
	//计算重新分配后的块长度
	Sum_size = Length + ALIGN_SIZE(sizeof(Memory_Base)) + sizeof(Memory_Block*);
	Sum_size = Sum_size < MIN_BLOCK_BYTE ? MIN_BLOCK_BYTE : Sum_size;
	Block_size = ALIGN_SIZE(Sum_size) / OFFSET_BYTE;
	if (Ptr_len > Block_size)
	{//申请的块比原来的块小
		if (Ptr_len >= (Block_size + MIN_BLOCK_UNIT))
		{//剩余部分够大，切分成一个空闲块
			Division_addr = (Memory_Block*)(((Byte*)Ptr_Block) + Block_size * OFFSET_BYTE);
			Division_addr->block.Block_size = Ptr_len - Block_size;
			*Get_Block_Foot(Division_addr) = Division_addr;//切分块末尾的边界标记
			Ptr_Block->block.Block_size = Block_size;
			*Get_Block_Foot(Ptr_Block) = Ptr_Block;//原块新的边界标记
			Division_addr->block.flat = 1;//切分块交给 My_free 回收
			My_free(((Byte*)Division_addr) + ALIGN_SIZE(sizeof(Memory_Base)));
		}
	}
	else if (Ptr_len < Block_size)
	{//申请的块比原来的块大
		Add_addr = (Memory_Block*)(((Byte*)Ptr_Block) + Ptr_len * OFFSET_BYTE);//相邻的下一个物理块
		if ((Byte*)Add_addr < Get_Pool_End() && Add_addr->block.flat == 0 &&
			(Add_addr->block.Block_size + Ptr_len) >= Block_size)
		{//后块空闲且合并后够大，原地扩展
			Chain_delete(Add_addr);
			Remain_Block = (Add_addr->block.Block_size + Ptr_len) - Block_size;//合并后切剩的块长度
			if (Remain_Block >= MIN_BLOCK_UNIT)
			{//剩余部分单独成块
				Add_addr = (Memory_Block*)(((Byte*)Add_addr) + (Block_size - Ptr_len) * OFFSET_BYTE);
				Add_addr->block.Block_size = Remain_Block;
				*Get_Block_Foot(Add_addr) = Add_addr;
				Chain_add(Add_addr);
			}
			else
				Block_size = Add_addr->block.Block_size + Ptr_len;//后块全部并入当前块
			Ptr_Block->block.Block_size = Block_size;
			*Get_Block_Foot(Ptr_Block) = Ptr_Block;
			Memory_Head->avaliable_block -= (Block_size - Ptr_len);
		}
		else
		{//原地扩不下，申请新块、拷贝数据、释放旧块
			addr = My_malloc(Length);
			if (addr == NULL) return NULL;//申请失败时原块保持不变
			Data_len = Ptr_len * OFFSET_BYTE - ALIGN_SIZE(sizeof(Memory_Base)) - sizeof(Memory_Block*);//旧块可装的用户字节
			Data_len = Data_len < Length ? Data_len : Length;//只拷贝旧块装得下的部分
			Memcpy_s(addr, ptr, Data_len);
			My_free(ptr);
		}
	}
	return addr;
}

//内存池释放
extern void My_free(void* addr)
{
	Memory_Block* Free_Block = NULL;
	Memory_Block* Pre_Free = NULL, * Next_Free = NULL;
	UINT_L Free_len = 0;
	if (addr == NULL || Memory_Head == NULL) return;//空指针或未初始化
	Free_Block = Get_Block_By_Addr(addr);
	if (Free_Block == NULL || Free_Block->block.flat == 0) return;//地址非法或重复释放
	Free_len = Free_Block->block.Block_size;
	//前区合并：前一块的尾部边界标记就在当前块首之前
	if (Free_Block != Memory_Head->start_addr)
	{
		Pre_Free = *((Memory_Block**)(((Byte*)Free_Block) - sizeof(Memory_Block*)));
		if ((Byte*)Pre_Free >= (Byte*)Memory_Head->start_addr && (Byte*)Pre_Free < (Byte*)Free_Block && Pre_Free->block.flat == 0)
		{//前一块空闲且地址合法，合并后整块从链表里换到前面节点的位置
			Chain_delete(Pre_Free);
			Pre_Free->block.Block_size += Free_len;
			Free_Block = Pre_Free;
		}
	}
	//后区合并
	if ((Get_Block_Offset(Free_Block) + Free_Block->block.Block_size) != Memory_Head->Block_size)
	{
		Next_Free = (Memory_Block*)(((Byte*)Free_Block) + Free_Block->block.Block_size * OFFSET_BYTE);
		if (Next_Free->block.flat == 0)
		{//后一块空闲，直接并入
			Chain_delete(Next_Free);
			Free_Block->block.Block_size += Next_Free->block.Block_size;
		}
	}
	//更新边界标记并重新入链
	*Get_Block_Foot(Free_Block) = Free_Block;
	Chain_add(Free_Block);
	Memory_Head->avaliable_block += Free_len;
}

//反初始化
extern void UnInit_malloc(void)
{
	Memory_Head = NULL;
}

//获取总内存大小
extern UINT_L Get_Current_Block_size(void)
{
	if (Memory_Head == NULL) return 0;
	return Memory_Head->Block_size * OFFSET_BYTE;
}

//获取当前可用内存
extern UINT_L Get_Current_Available(void)
{
	if (Memory_Head == NULL) return 0;
	return Memory_Head->avaliable_block * OFFSET_BYTE;
}

//获取内存池总大小
extern UINT_L Get_Total_Length(void)
{
	if (Memory_Head == NULL) return 0;
	return Memory_Head->length;
}

//获取已使用内存大小
extern UINT_L Get_Used_MemLen(void)
{
	if (Memory_Head == NULL) return 0;
	return (Memory_Head->Block_size - Memory_Head->avaliable_block) * OFFSET_BYTE;
}

//获取当前最大可用块长度(字节)
extern UINT_L Get_Current_Max_Len(void)
{
	Memory_Block* Goal_Heigh = NULL;
	if (Memory_Head == NULL || Memory_Head->Head == NULL) return 0;
	Goal_Heigh = Memory_Head->Head;
	while (Goal_Heigh != NULL && Goal_Heigh->back != NULL)
	{//主链最后一个节点所在的桶最大
		Goal_Heigh = Goal_Heigh->back;
	}
	return Goal_Heigh == NULL ? 0 : Goal_Heigh->block.Block_size * OFFSET_BYTE;
}

//获取当前最小可用块长度(字节)
extern UINT_L Get_Current_Min_Len(void)
{
	Memory_Block* Goal_Heigh = NULL;
	if (Memory_Head == NULL || Memory_Head->Head == NULL) return 0;
	Goal_Heigh = Memory_Head->Head;
	while (Goal_Heigh != NULL && Goal_Heigh->down != NULL)
	{//首块所在桶最小，沿次链走到最小块
		Goal_Heigh = Goal_Heigh->down;
	}
	return Goal_Heigh == NULL ? 0 : Goal_Heigh->block.Block_size * OFFSET_BYTE;
}

//获取当前可用节点数量
extern UINT_L Get_Current_ListNode(void)
{
	if (Memory_Head == NULL) return 0;
	return Memory_Head->List_Node_Count;
}

//获取动态内存的可用大小
extern UINT_L Get_Current_MemLen(void* addr)
{
	Memory_Block* Block = NULL;
	if (addr == NULL || Memory_Head == NULL) return 0;
	Block = Get_Block_By_Addr(addr);
	if (Block == NULL || Block->block.flat == 0) return 0;//地址非法或块已空闲
	return Block->block.Block_size * OFFSET_BYTE - ALIGN_SIZE(sizeof(Memory_Base)) - sizeof(Memory_Block*);
}

//检查元数据数据是否被破坏
extern UINT_L Check_Control_Data(void* addr)
{
	if (addr == NULL || Memory_Head == NULL) return 0;//地址非法或未初始化
	return Get_Block_By_Addr(addr) == NULL ? 0 : 1;//返回检查结果：1正确 0错误
}

//整堆自检：顺序扫描物理块 + 遍历三级索引链，返回错误码，Error_Addr 返回出问题的块
extern UINT_L Check_Chain_List(void** Error_Addr)
{
	Memory_Block* Block = NULL, * Pre_Block = NULL;
	Memory_Block* Main_Pre = NULL, * Node = NULL, * Second_Pre = NULL;
	UINT_L Sum = 0, Free_Count = 0, List_Count = 0, List_Sum = 0, Step = 0, Code = 0;
	Byte* End_Addr = NULL;
	if (Error_Addr != NULL) *Error_Addr = NULL;
	if (Memory_Head == NULL) return CHAIN_UNINIT;
	End_Addr = Get_Pool_End();
	//一、顺序扫描物理块：长度合法、尾部标记回指、空闲块不物理相邻
	for (Block = Memory_Head->start_addr; (Byte*)Block < End_Addr;)
	{
		UINT_L Size = Block->block.Block_size;
		if (Size < MIN_BLOCK_UNIT || Size > Memory_Head->Block_size || ((Byte*)Block + Size * OFFSET_BYTE) > End_Addr)
			return Chain_Fail(Error_Addr, Block, CHAIN_BAD_SIZE);//块长度非法
		if (*Get_Block_Foot(Block) != Block)
			return Chain_Fail(Error_Addr, Block, CHAIN_BAD_FOOT);//尾部标记不回指
		if (Block->block.flat == 0)
		{//空闲块：不能与前一个物理块相邻
			if (Pre_Block != NULL && Pre_Block->block.flat == 0) return Chain_Fail(Error_Addr, Block, CHAIN_ADJACENT_FREE);
			Free_Count++, Sum += Size;
		}
		Pre_Block = Block;
		Block = (Memory_Block*)(((Byte*)Block) + Size * OFFSET_BYTE);
	}
	if ((Byte*)Block != End_Addr) return Chain_Fail(Error_Addr, Block, CHAIN_BAD_SIZE);//没有刚好走到末尾
	//二、遍历三级链：主链桶基址严格递增、次链块长度严格递减、等链尺寸完全相同
	for (Node = Memory_Head->Head; Node != NULL; Node = Node->back)
	{
		if (Node->front != Main_Pre) return Chain_Fail(Error_Addr, Node, CHAIN_BAD_MAIN);//前驱不互指
		if (Node->block.flat != 0) return Chain_Fail(Error_Addr, Node, CHAIN_BAD_MAIN);//链上节点必须是空闲块
		if (Check_Block_Node(Node) == 0) return Chain_Fail(Error_Addr, Node, CHAIN_BAD_NODE);//不是物理块首地址
		if (Main_Pre != NULL && (Main_Pre->block.Block_size & ~Memory_Head->Down_Info) >= (Node->block.Block_size & ~Memory_Head->Down_Info))
			return Chain_Fail(Error_Addr, Node, CHAIN_BAD_MAIN);//桶基址没有严格递增
		if (++Step > Memory_Head->Block_size) return Chain_Fail(Error_Addr, Node, CHAIN_BAD_MAIN);//主链成环
		Main_Pre = Node;
		List_Count++, List_Sum += Node->block.Block_size;
		Code = Check_Equal_Chain(Node, &List_Count, &List_Sum);//桶首节点上的等链
		if (Code != CHAIN_OK) return Chain_Fail(Error_Addr, Node, Code);
		Second_Pre = Node;
		for (Memory_Block* Second = Node->down; Second != NULL; Second = Second->down)
		{//次链
			if (Second->front != Second_Pre) return Chain_Fail(Error_Addr, Second, CHAIN_BAD_SECOND);//前驱不互指
			if (Second->back != NULL) return Chain_Fail(Error_Addr, Second, CHAIN_BAD_SECOND);//次链节点不应占用主链字段
			if ((Second->block.Block_size & ~Memory_Head->Down_Info) != (Node->block.Block_size & ~Memory_Head->Down_Info))
				return Chain_Fail(Error_Addr, Second, CHAIN_BAD_SECOND);//与桶首不在同一个桶
			if (Second->block.Block_size >= Second_Pre->block.Block_size) return Chain_Fail(Error_Addr, Second, CHAIN_BAD_SECOND);//没有严格递减
			if (Second->block.flat != 0) return Chain_Fail(Error_Addr, Second, CHAIN_BAD_SECOND);//链上节点必须是空闲块
			if (Check_Block_Node(Second) == 0) return Chain_Fail(Error_Addr, Second, CHAIN_BAD_NODE);//不是物理块首地址
			if (++Step > Memory_Head->Block_size) return Chain_Fail(Error_Addr, Second, CHAIN_BAD_SECOND);//次链成环
			Second_Pre = Second;
			List_Count++, List_Sum += Second->block.Block_size;
			Code = Check_Equal_Chain(Second, &List_Count, &List_Sum);//次链节点上的等链
			if (Code != CHAIN_OK) return Chain_Fail(Error_Addr, Second, Code);
		}
	}
	//三、统计对账：空闲块个数与长度和必须和链表、控制块一致
	if (List_Count != Free_Count) return Chain_Fail(Error_Addr, NULL, CHAIN_COUNT_MISMATCH);//有块漏挂或多挂
	if (List_Sum != Sum) return Chain_Fail(Error_Addr, NULL, CHAIN_SUM_MISMATCH);//链表块长度之和与物理块不符
	if (Sum != Memory_Head->avaliable_block) return Chain_Fail(Error_Addr, NULL, CHAIN_SUM_MISMATCH);//空闲块数与统计值不符
	if (Free_Count != Memory_Head->List_Node_Count) return Chain_Fail(Error_Addr, NULL, CHAIN_COUNT_MISMATCH);//节点计数不符
	return CHAIN_OK;
}

//校验挂在某个节点上的等链：尺寸相同、前驱互指、不占用其它链字段
static UINT_L Check_Equal_Chain(Memory_Block* Head, UINT_L* Count, UINT_L* Sum)
{
	Memory_Block* Pre = Head;
	Memory_Block* Equal = NULL;
	UINT_L Size = Head->block.Block_size, Step = 0;
	for (Equal = Head->equal; Equal != NULL; Equal = Equal->equal)
	{
		if (Equal->front != Pre) return CHAIN_BAD_EQUAL;//前驱不互指
		if (Equal->back != NULL || Equal->down != NULL) return CHAIN_BAD_EQUAL;//等链节点不应占用主链/次链字段
		if (Equal->block.Block_size != Size) return CHAIN_BAD_EQUAL;//尺寸不同
		if (Equal->block.flat != 0) return CHAIN_BAD_EQUAL;//链上节点必须是空闲块
		if (Check_Block_Node(Equal) == 0) return CHAIN_BAD_NODE;//不是物理块首地址
		if (++Step > Memory_Head->Block_size) return CHAIN_BAD_EQUAL;//等链成环
		(*Count)++, *Sum += Size;
		Pre = Equal;
	}
	return CHAIN_OK;
}

//线程安全的内存申请接口
extern void* My_malloc_Safe(UINT_L size)
{
	void* addr = NULL;
	if (Memory_Head == NULL) return NULL;//未初始化
	if (Memory_Head->Lock_State != NULL) Memory_Head->Lock_State();//加锁
	addr = My_malloc(size);
	if (Memory_Head->Unlock_State != NULL) Memory_Head->Unlock_State();//解锁
	return addr;
}

//线程安全的内存释放接口
extern void My_free_Safe(void* addr)
{
	if (Memory_Head == NULL) return;//未初始化
	if (Memory_Head->Lock_State != NULL) Memory_Head->Lock_State();//加锁
	My_free(addr);
	if (Memory_Head->Unlock_State != NULL) Memory_Head->Unlock_State();//解锁
}

//线程安全的内存重新分配接口
extern void* My_realloc_Safe(void* ptr, UINT_L Length)
{
	void* addr = NULL;
	if (Memory_Head == NULL) return NULL;//未初始化
	if (Memory_Head->Lock_State != NULL) Memory_Head->Lock_State();//加锁
	addr = My_realloc(ptr, Length);
	if (Memory_Head->Unlock_State != NULL) Memory_Head->Unlock_State();//解锁
	return addr;
}

//内存重置
extern void Memory_Reset(void* addr, UINT_L Length)
{
	Byte* addr_byte = (Byte*)addr;
	long long* addr_int = NULL;
	UINT_L Len = 0;
	if (addr == NULL || Length == 0) return;
	//地址非对齐部分逐字节清零
	for (; Length != 0 && (ADDR_LOW(addr_byte) & (sizeof(long long) - 1)) != 0; Length--)
	{
		*addr_byte++ = 0;
	}
	addr_int = (long long*)addr_byte;
	Len = Length / sizeof(long long);
	for (; Len != 0; Len--)
	{
		*addr_int++ = 0;
	}
	//剩余部分处理
	Len = Length % sizeof(long long);
	addr_byte = (Byte*)addr_int;
	for (; Len != 0; Len--)
	{
		*addr_byte++ = 0;
	}
}

//内存拷贝：按对齐情况分段处理，同时保证重叠区间拷贝方向正确
extern void* Memcpy_s(void* destinction, void* orignal, UINT_L Length)
{
	Byte* dest = (Byte*)destinction;
	Byte* orign = (Byte*)orignal;
	long long* dest_int = NULL;
	long long* orign_int = NULL;
	UINT_L Len = 0;
	if (!destinction || !orignal || Length == 0) return NULL;
	if ((dest > orign) && (orign + Length > dest))
	{//目标地址在源地址之后且区间重叠：从后往前拷
		dest += Length, orign += Length;
		if ((ADDR_LOW(dest - orign) & (sizeof(long long) - 1)) != 0)
		{//源与目的的对齐差不是 8 的整数倍，按 8 字节搬运必然有一边错位：逐字节拷
			for (; Length != 0; Length--) *(--dest) = *(--orign);
		}
		else
		{//对齐差是 8 的整数倍：先把尾部对齐，再按 8 字节倒着拷
			for (; Length != 0 && (ADDR_LOW(dest) & (sizeof(long long) - 1)) != 0; Length--) *(--dest) = *(--orign);
			dest_int = (long long*)dest, orign_int = (long long*)orign;
			for (Len = Length / sizeof(long long); Len != 0; Len--) *(--dest_int) = *(--orign_int);
			dest = (Byte*)dest_int, orign = (Byte*)orign_int;
			for (Len = Length % sizeof(long long); Len != 0; Len--) *(--dest) = *(--orign);
		}
	}
	else
	{//不重叠或目标地址在前：从前往后拷
		if ((ADDR_LOW(dest - orign) & (sizeof(long long) - 1)) != 0)
		{//源与目的的对齐差不是 8 的整数倍：逐字节拷
			for (; Length != 0; Length--) *dest++ = *orign++;
		}
		else
		{//对齐差是 8 的整数倍：先把首部对齐，再按 8 字节正着拷
			for (; Length != 0 && (ADDR_LOW(dest) & (sizeof(long long) - 1)) != 0; Length--) *dest++ = *orign++;
			dest_int = (long long*)dest, orign_int = (long long*)orign;
			for (Len = Length / sizeof(long long); Len != 0; Len--) *dest_int++ = *orign_int++;
			dest = (Byte*)dest_int, orign = (Byte*)orign_int;
			for (Len = Length % sizeof(long long); Len != 0; Len--) *dest++ = *orign++;
		}
	}
	return destinction;
}
