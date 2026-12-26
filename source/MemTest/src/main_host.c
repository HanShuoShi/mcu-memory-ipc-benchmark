/* 主机侧命令行入口
 *   membench.exe --list
 *   membench.exe --impl tlsf_v2 --pool 65536 --case smoke
 *   membench.exe --impl seg --robust
 */
#include "bench.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long long parse_size(const char* s)
{
    char* end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (end && (*end == 'k' || *end == 'K')) v *= 1024ull;
    else if (end && (*end == 'm' || *end == 'M')) v *= 1024ull * 1024ull;
    return v;
}

int main(int argc, char** argv)
{
    const char* impl = "";
    const char* cases = "all";
    unsigned long long pool = 64ull * 1024ull;
    int robust = 0, list = 0, external = 0;
    int rc;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--list")) list = 1;
        else if (!strcmp(argv[i], "--impl") && i + 1 < argc) impl = argv[++i];
        else if (!strcmp(argv[i], "--case") && i + 1 < argc) cases = argv[++i];
        else if (!strcmp(argv[i], "--pool") && i + 1 < argc) pool = parse_size(argv[++i]);
        else if (!strcmp(argv[i], "--robust")) robust = 1;
        else if (!strcmp(argv[i], "--external")) external = 1;
        else { fprintf(stderr, "unknown arg: %s\n", argv[i]); return 2; }
    }

    (void)port_selftest();

    if (list) { bench_list_impls(); return 0; }

    if (impl[0] == 0) {
        fprintf(stderr, "usage: --impl NAME [--pool BYTES] [--case NAME] [--robust]\n");
        return 2;
    }

    printf("{\"meta\":1,\"platform\":\"%s\",\"compiler\":\"%s\",\"pool\":%llu,"
           "\"cycles_per_ns_x1000\":%d,\"robust\":%d,\"external\":%d}\n",
           port_platform_name(), port_compiler(), (unsigned long long)pool,
           (int)(port_cycles_per_ns() * 1000.0), robust, external);

    {
        const Bench_Ops* ops = bench_find(impl);
        if (!ops) { fprintf(stderr, "no such impl: %s\n", impl); return 3; }
        if (robust) rc = bench_run_robust(ops, (size_t)pool, cases);
        else rc = bench_run_suite(ops, (size_t)pool, cases, external);
    }
    port_flush();
    return rc == 0 ? 0 : 1;
}
