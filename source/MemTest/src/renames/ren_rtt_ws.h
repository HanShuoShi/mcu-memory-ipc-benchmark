/* RTThread_Mem.c（工作区 RT-Thread 等价移植）符号前缀 rtp_ */
#ifndef REN_RTT_WS_H
#define REN_RTT_WS_H
#define Rt_Smem_Init             rtp_Rt_Smem_Init
#define Rt_Smem_Malloc           rtp_Rt_Smem_Malloc
#define Rt_Smem_Free             rtp_Rt_Smem_Free
#define Rt_Smem_Realloc          rtp_Rt_Smem_Realloc
#define Rt_Smem_Available        rtp_Rt_Smem_Available
#define Rt_Smem_Total            rtp_Rt_Smem_Total
#endif
