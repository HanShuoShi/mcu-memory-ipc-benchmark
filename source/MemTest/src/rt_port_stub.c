/* RT-Thread 运行时垫片：只提供 src/mem.c 需要的内核服务，
 * 目的是让官方 small memory 分配器在无 RTOS 的环境里独立跑基准。 */
#include <stdio.h>
#include <stdarg.h>
#include "rtthread.h"

int rt_kprintf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    return 0;
}

/* 单任务环境：中断开关做成空操作 */
rt_base_t rt_hw_interrupt_disable(void) { return 0; }
void rt_hw_interrupt_enable(rt_base_t level) { (void)level; }

void rt_object_init(struct rt_object* object, enum rt_object_class_type type, const char* name)
{
    object->type = type;
    object->name[0] = 0;
    if (name) {
        rt_size_t i = 0;
        while (name[i] && i < RT_NAME_MAX - 1) { object->name[i] = name[i]; i++; }
        object->name[i] = 0;
    }
}

void rt_object_detach(struct rt_object* object) { object->type = 0; }

rt_uint8_t rt_object_get_type(struct rt_object* object) { return (rt_uint8_t)object->type; }

rt_bool_t rt_object_is_systemobject(struct rt_object* object)
{
    return (object->type & RT_Object_Class_Static) ? RT_TRUE : RT_FALSE;
}

/* 统计用的线程名：固定一个哑线程 */
static struct rt_thread s_dummy_thread;
struct rt_thread* rt_thread_self(void)
{
    static int inited = 0;
    if (!inited) {
        int i;
        for (i = 0; i < RT_NAME_MAX - 1 && i < 7; i++) s_dummy_thread.parent.name[i] = "BENCH\0"[i];
        s_dummy_thread.parent.name[i] = 0;
        inited = 1;
    }
    return &s_dummy_thread;
}
