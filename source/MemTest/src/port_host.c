/* 主机（x86-64 / Windows）移植层 */
#include "bench.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#include <intrin.h>
static LARGE_INTEGER s_freq;
static int s_qpc_ready = 0;
#else
#include <time.h>
#endif

static double s_cycles_per_ns = 1.0;

static void port_init_once(void)
{
#ifdef _WIN32
    if (!s_qpc_ready) {
        QueryPerformanceFrequency(&s_freq);
        s_qpc_ready = 1;
    }
#endif
    {
        /* 标定 TSC：用 ns 时钟测 20ms 内的周期数 */
        uint64_t c0, c1, n0, n1;
        int i;
        for (i = 0; i < 3; i++) {
            c0 = __rdtsc();
            n0 = port_now_ns();
            do { n1 = port_now_ns(); } while (n1 - n0 < 20000000ull);
            c1 = __rdtsc();
            s_cycles_per_ns = (double)(c1 - c0) / (double)(n1 - n0);
            if (s_cycles_per_ns > 0.1 && s_cycles_per_ns < 20.0) break;
        }
    }
}

uint64_t port_now_ns(void)
{
#ifdef _WIN32
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    if (!s_qpc_ready) { QueryPerformanceFrequency(&s_freq); s_qpc_ready = 1; }
    return (uint64_t)((double)t.QuadPart * 1e9 / (double)s_freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

uint64_t port_cycles(void)
{
#if defined(_WIN32) || defined(__x86_64__)
    return __rdtsc();
#else
    return port_now_ns() * (uint64_t)s_cycles_per_ns;
#endif
}

double port_cycles_per_ns(void)
{
    if (s_cycles_per_ns <= 0.0) port_init_once();
    return s_cycles_per_ns;
}

int port_selftest(void)
{
    port_init_once();
    return 1;
}

const char* port_platform_name(void)
{
#if defined(_M_X64) || defined(__x86_64__)
    return "x86-64 Windows";
#elif defined(_M_ARM64)
    return "ARM64 Windows";
#else
    return "host";
#endif
}

const char* port_compiler(void)
{
#if defined(__clang__)
    return "clang " __VERSION__;
#elif defined(__GNUC__)
    return "gcc " __VERSION__;
#else
    return "unknown";
#endif
}

void port_puts(const char* s)
{
    fputs(s, stdout);
    fputc('\n', stdout);
}

void port_printf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
}

void port_flush(void) { fflush(stdout); }

void* port_arena_alloc(size_t bytes, int external)
{
    void* p = NULL;
    (void)external;
#ifdef _WIN32
    p = _aligned_malloc(bytes, 64);
#else
    if (posix_memalign(&p, 64, bytes) != 0) p = NULL;
#endif
    if (p) memset(p, 0, bytes);
    return p;
}

void port_arena_free(void* p)
{
#ifdef _WIN32
    _aligned_free(p);
#else
    free(p);
#endif
}

void port_scratch_reset(void) { }
