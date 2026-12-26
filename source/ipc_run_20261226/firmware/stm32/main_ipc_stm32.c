/* STM32F407VET6 IPC microbenchmark: timed kernels run from internal SRAM. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "bsp.h"
#include "ipc_kernels.h"

typedef uint32_t (*kernel_fn)(uint32_t, uint32_t);

typedef struct {
    const char *name;
    kernel_fn fn;
    uint32_t insns_per_iter;
} Kernel;

static uint32_t s_chase_word __attribute__((aligned(16)));
static volatile uint32_t s_sink;

static void emit(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    line[sizeof(line) - 1] = '\0';
    log_append(line);
    bsp_uart_write(line);
}

static uint32_t read_cycles(void)
{
    uint32_t c = bsp_cycles();
    __asm__ volatile("" ::: "memory");
    return c;
}

static void run_one(const Kernel *k, uint32_t iters, uint32_t arg)
{
    enum { TRIALS = 9 };
    (void)k->fn(iters / 4u, arg);
    for (unsigned trial = 0; trial < TRIALS; trial++) {
        uint32_t c0 = read_cycles();
        uint32_t ret = k->fn(iters, arg);
        uint32_t c1 = read_cycles();
        uint32_t cycles = c1 - c0;
        s_sink ^= ret;
        uint64_t insns = (uint64_t)iters * k->insns_per_iter;
        uint32_t ipc_milli = cycles ? (uint32_t)((insns * 1000ull) / cycles) : 0u;
        emit("{\"case\":\"ipc\",\"core\":0,\"kernel\":\"%s\",\"trial\":%u,"
             "\"iters\":%lu,\"instr_per_iter\":%lu,\"instructions\":%llu,"
             "\"cycles\":%lu,\"ipc_x1000\":%lu}\n",
             k->name, trial, (unsigned long)iters,
             (unsigned long)k->insns_per_iter, (unsigned long long)insns,
             (unsigned long)cycles, (unsigned long)ipc_milli);
    }
}

int main(void)
{
    static const Kernel kernels[] = {
        {"alu_dep",   ipc_alu_dep,   IPC_ALU_DEP_INSNS},
        {"alu_indep", ipc_alu_indep, IPC_ALU_INDEP_INSNS},
        {"mul_dep",   ipc_mul_dep,   IPC_MUL_DEP_INSNS},
        {"mul_indep", ipc_mul_indep, IPC_MUL_INDEP_INSNS},
        {"load_dep",  ipc_load_dep,  IPC_LOAD_DEP_INSNS},
    };
    enum { ITERS = 20000 };
    bsp_init();
    for (volatile int i = 0; i < 1000000; i++) { }
    s_chase_word = (uint32_t)(uintptr_t)&s_chase_word;
    __asm__ volatile("" ::: "memory");
    uint32_t alu_arg = 0x12345678u;
    emit("{\"meta\":1,\"test\":\"ipc\",\"platform\":\"STM32F407VET6\","
         "\"core\":0,\"cpu_mhz\":%lu,\"compiler\":\"%s\","
         "\"cycle_source\":\"DWT CYCCNT\",\"code_location\":\".RamFunc.ipc\","
         "\"trials\":9,\"iters\":%u}\n",
         (unsigned long)bsp_sysclk_mhz(), __VERSION__, (unsigned)ITERS);
    for (unsigned i = 0; i < sizeof(kernels) / sizeof(kernels[0]); i++) {
        uint32_t arg = kernels[i].fn == ipc_load_dep ? (uint32_t)(uintptr_t)&s_chase_word : alu_arg;
        run_one(&kernels[i], ITERS, arg);
    }
    emit("{\"case\":\"done\",\"sink\":%lu}\n", (unsigned long)s_sink);
    __asm__ volatile("dsb" ::: "memory");
    log_seal();
    for (;;) { }
}
