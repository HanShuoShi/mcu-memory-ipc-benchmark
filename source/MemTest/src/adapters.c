/* 实现注册表：所有被测实现经 bench_find() 按名字取用
 *
 * 每个实现导出一个 const Bench_Ops* bench_ops_xxx(void)。
 * 尚未接入的实现声明为 weak，未定义时链接器给 0，注册表跳过。
 */
#include "bench.h"
#include <string.h>
#include <stdio.h>

/* 注意：这里必须是强引用。ESP-IDF 的 main 组件是静态库，链接器不会为
 * 弱引用去抽取归档成员，只会在解析失败时给 0 —— 表现为"所有实现都 not_built"。
 * 目标板上未编译的实现由 ops_stub.c 提供返回 NULL 的桩。 */
#define OPS_GETTER(nm) \
    extern const Bench_Ops* bench_ops_##nm(void)

OPS_GETTER(bitmap);
OPS_GETTER(chain);
OPS_GETTER(rbtree);
OPS_GETTER(seg);
OPS_GETTER(halfit);
OPS_GETTER(memsuite);
OPS_GETTER(buddy);
OPS_GETTER(tlsf_v1);
OPS_GETTER(tlsf_v2);
OPS_GETTER(rtthread_ws);
OPS_GETTER(tlsf_of);
OPS_GETTER(multiheap);
OPS_GETTER(fr1_64); OPS_GETTER(fr1_192); OPS_GETTER(fr1_1024);
OPS_GETTER(fr2_64); OPS_GETTER(fr2_192); OPS_GETTER(fr2_1024);
OPS_GETTER(fr4_64); OPS_GETTER(fr4_192); OPS_GETTER(fr4_1024);
OPS_GETTER(fr5);
OPS_GETTER(rtthread_of);
OPS_GETTER(mimalloc);
OPS_GETTER(libc);

typedef const Bench_Ops* (*ops_getter_t)(void);

static const ops_getter_t g_all[] = {
    bench_ops_bitmap, bench_ops_chain, bench_ops_rbtree, bench_ops_seg,
    bench_ops_halfit, bench_ops_memsuite, bench_ops_buddy,
    bench_ops_tlsf_v1, bench_ops_tlsf_v2, bench_ops_rtthread_ws,
    bench_ops_tlsf_of, bench_ops_multiheap,
    bench_ops_fr1_64, bench_ops_fr1_192, bench_ops_fr1_1024,
    bench_ops_fr2_64, bench_ops_fr2_192, bench_ops_fr2_1024,
    bench_ops_fr4_64, bench_ops_fr4_192, bench_ops_fr4_1024,
    bench_ops_fr5,
    bench_ops_rtthread_of, bench_ops_mimalloc,
    bench_ops_libc
};

#define IMPL_COUNT ((int)(sizeof(g_all) / sizeof(g_all[0])))

const Bench_Ops* bench_find(const char* name)
{
    for (int i = 0; i < IMPL_COUNT; i++) {
        const Bench_Ops* ops;
        if (!g_all[i]) continue;
        ops = g_all[i]();
        if (ops && strcmp(ops->name, name) == 0) return ops;
    }
    return NULL;
}

void bench_list_impls(void)
{
    int first = 1;
    printf("{\"impls\":[");
    for (int i = 0; i < IMPL_COUNT; i++) {
        const Bench_Ops* ops;
        if (!g_all[i]) continue;
        ops = g_all[i]();
        if (!ops) continue;
        printf("%s\"%s\"", first ? "" : ",", ops->name);
        first = 0;
    }
    printf("]}\n");
}

int bench_impl_count(void)
{
    int n = 0;
    for (int i = 0; i < IMPL_COUNT; i++) {
        if (g_all[i] && g_all[i]()) n++;
    }
    return n;
}
