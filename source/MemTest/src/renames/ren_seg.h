/* Segregated_Memory.c（分级空闲链）符号前缀 sg_ */
#ifndef REN_SEG_H
#define REN_SEG_H
#define Init_Heap                sg_Init_Heap
#define Uninit_Heap              sg_Uninit_Heap
#define My_malloc                sg_My_malloc
#define My_free                  sg_My_free
#define My_realloc               sg_My_realloc
#define My_calloc                sg_My_calloc
#define My_malloc_Safe           sg_My_malloc_Safe
#define My_free_Safe             sg_My_free_Safe
#define My_realloc_Safe          sg_My_realloc_Safe
#define My_calloc_Safe           sg_My_calloc_Safe
#define Get_Current_Total        sg_Get_Current_Total
#define Get_Current_Available    sg_Get_Current_Available
#define Get_Current_Used         sg_Get_Current_Used
#define Get_Current_Block_Size   sg_Get_Current_Block_Size
#define Get_Current_Node_Count   sg_Get_Current_Node_Count
#define Get_Current_Max_Node     sg_Get_Current_Max_Node
#define Get_Current_Min_Node     sg_Get_Current_Min_Node
#define Get_Heap_Overhead        sg_Get_Heap_Overhead
#define Check_Control_Data       sg_Check_Control_Data
#define Check_Heap               sg_Check_Heap
#define Memory_Reset             sg_Memory_Reset
#define Mem_Copy                 sg_Mem_Copy
#endif
