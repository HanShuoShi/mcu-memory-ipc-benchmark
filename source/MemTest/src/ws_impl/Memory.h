#ifndef MEMORY_H
#define MEMORY_H

#ifndef NULL
#define NULL ((void*)0)
#endif

//内存对齐的字节大小(2的指数倍大小)
#define OFFSET_BYTE  8

typedef unsigned char Uint8;

typedef unsigned long Uint_L;

/*
 *位图内存分配器（Memory）
 *
 * - 以 OFFSET_BYTE(8B) 为块单位，用 64 位位图记录占用情况；
 * - 分配时从上次位置循环查找连续空闲位，近似 O(1) 分摊；
 * - 不做块合并，释放只清位图；适合固定块/小对象池；
 * - 位图紧跟在控制块之后，控制块和位图都按 8B 对齐。
 *
 *以下接口除特别说明外，都要求先成功调用 Init_Malloc；
 *未初始化时返回 0/NULL，不保证线程安全，线程安全版本见 *_Safe。
 */

//初始化内存池：起点向上对齐到 OFFSET_BYTE，长度至少容纳控制块和位图
//成功返回 1，失败返回 0
extern Uint8 Init_Malloc(void* start_addr, Uint_L Length, void (*Lock_State)(void), void (*Unlock_State)(void));

//申请 size 字节：成功返回用户地址，失败返回 NULL
extern void* My_malloc(Uint_L size);

//释放 My_malloc 返回的地址；非法/越界/重复释放会被忽略
extern void My_free(void* start_addr);

//重新分配：
//  - length==0 返回 NULL，原块保持不变（不释放）；
//  - 缩小直接清尾部位；放大能原地扩就原地扩，否则申请新块、拷贝、释放旧块；
//  - 失败返回 NULL，原块保持不变
extern void* My_realloc(void* start_addr, Uint_L length);

//当前可用字节数
extern Uint_L Get_Avail_Memlen(void);

//内存池总字节数（位图容量口径）
extern Uint_L Get_Total_Memlen(void);

//获取 addr 所属块的用户可用字节数；addr 必须是 My_malloc 的返回值
extern Uint_L Get_Current_Memlen(void* addr);

//以下为加锁版本：初始化时传入的 Lock_State/Unlock_State 为空则不加锁
extern void* My_malloc_Safe(Uint_L size);

extern void My_free_Safe(void* addr);

extern void* My_realloc_Safe(void* ptr, Uint_L Length);

#endif
