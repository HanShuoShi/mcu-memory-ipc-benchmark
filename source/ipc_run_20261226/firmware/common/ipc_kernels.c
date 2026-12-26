/*
 * IPC micro-kernels for Cortex-M4, Xtensa LX7 and 32-bit RISC-V.
 *
 * Instructions are deliberately written in assembly so the compiler cannot
 * replace the intended dependency chains with cheaper operations.  Kernels
 * live in on-chip instruction RAM (or the STM32 internal SRAM image) and do
 * not touch flash or PSRAM while timed.
 *
 * Body counts per loop iteration (the same across all three ISAs):
 *   alu_dep   : 16 dependent ADDs             + loop decrement + branch = 18
 *   alu_indep : 16 ADDs across 3 accumulators + loop decrement + branch = 18
 *   mul_dep   : 16 dependent 32-bit MULs      + loop decrement + branch = 18
 *   mul_indep : 4 accumulators x 4 MULs       + loop decrement + branch = 18
 *   load_dep  : 8 dependent 32-bit word loads + loop decrement + branch = 10
 *
 * objdump of the linked images is kept under results/ to audit those counts.
 */
#include "ipc_kernels.h"

#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#define IPC_FN IRAM_ATTR __attribute__((noinline, used))
#elif defined(IPC_STM32)
#define IPC_FN __attribute__((noinline, noclone, used, section(".RamFunc.ipc")))
#else
#error "Define IPC_STM32 or build with ESP_PLATFORM"
#endif

#if defined(IPC_STM32)

IPC_FN uint32_t ipc_alu_dep(uint32_t n, uint32_t x)
{
    __asm__ volatile(
        "1:\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %0, %0, #1\n\t"
        "subs %1, %1, #1\n\t"
        "bne 1b\n\t"
        : "+r"(x), "+r"(n) : : "cc");
    return x;
}

IPC_FN uint32_t ipc_alu_indep(uint32_t n, uint32_t seed)
{
    uint32_t a = seed, b = seed ^ 0x11111111u, c = seed ^ 0x22222222u;
    __asm__ volatile(
        "1:\n\t"
        "adds %0, %0, #1\n\t" "adds %1, %1, #1\n\t" "adds %2, %2, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %1, %1, #1\n\t" "adds %2, %2, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %1, %1, #1\n\t" "adds %2, %2, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %1, %1, #1\n\t" "adds %2, %2, #1\n\t"
        "adds %0, %0, #1\n\t" "adds %1, %1, #1\n\t" "adds %2, %2, #1\n\t"
        "adds %0, %0, #1\n\t"
        "subs %3, %3, #1\n\t"
        "bne 1b\n\t"
        : "+r"(a), "+r"(b), "+r"(c), "+r"(n) : : "cc");
    return a ^ b ^ c;
}

IPC_FN uint32_t ipc_mul_dep(uint32_t n, uint32_t x)
{
    const uint32_t m = 1664525u;
    __asm__ volatile(
        "1:\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "subs %1, %1, #1\n\t"
        "bne 1b\n\t"
        : "+r"(x), "+r"(n) : "r"(m) : "cc");
    return x;
}

IPC_FN uint32_t ipc_mul_indep(uint32_t n, uint32_t seed)
{
    uint32_t a = seed, b = seed ^ 0x13579BDFu, c = seed ^ 0x2468ACE0u, d = seed ^ 0x0BADF00Du;
    const uint32_t m = 1664525u;
    __asm__ volatile(
        "1:\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "subs %4, %4, #1\n\t"
        "bne 1b\n\t"
        : "+r"(a), "+r"(b), "+r"(c), "+r"(d), "+r"(n) : "r"(m) : "cc");
    return a ^ b ^ c ^ d;
}

IPC_FN uint32_t ipc_load_dep(uint32_t n, uint32_t p)
{
    __asm__ volatile(
        "1:\n\t"
        "ldr %0, [%0]\n\t" "ldr %0, [%0]\n\t"
        "ldr %0, [%0]\n\t" "ldr %0, [%0]\n\t"
        "ldr %0, [%0]\n\t" "ldr %0, [%0]\n\t"
        "ldr %0, [%0]\n\t" "ldr %0, [%0]\n\t"
        "subs %1, %1, #1\n\t"
        "bne 1b\n\t"
        : "+r"(p), "+r"(n) : : "memory", "cc");
    return p;
}

#elif defined(__XTENSA__)

IPC_FN uint32_t ipc_alu_dep(uint32_t n, uint32_t x)
{
    __asm__ volatile(
        "1:\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %1, %1, -1\n\t"
        "bnez %1, 1b\n\t"
        : "+r"(x), "+r"(n));
    return x;
}

IPC_FN uint32_t ipc_alu_indep(uint32_t n, uint32_t seed)
{
    uint32_t a = seed, b = seed ^ 0x11111111u, c = seed ^ 0x22222222u;
    __asm__ volatile(
        "1:\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t"
        "addi %3, %3, -1\n\t"
        "bnez %3, 1b\n\t"
        : "+r"(a), "+r"(b), "+r"(c), "+r"(n));
    return a ^ b ^ c;
}

IPC_FN uint32_t ipc_mul_dep(uint32_t n, uint32_t x)
{
    const uint32_t m = 1664525u;
    __asm__ volatile(
        "1:\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "mull %0, %0, %2\n\t" "mull %0, %0, %2\n\t"
        "addi %1, %1, -1\n\t"
        "bnez %1, 1b\n\t"
        : "+r"(x), "+r"(n) : "r"(m));
    return x;
}

IPC_FN uint32_t ipc_mul_indep(uint32_t n, uint32_t seed)
{
    uint32_t a = seed, b = seed ^ 0x13579BDFu, c = seed ^ 0x2468ACE0u, d = seed ^ 0x0BADF00Du;
    const uint32_t m = 1664525u;
    __asm__ volatile(
        "1:\n\t"
        "mull %0, %0, %5\n\t" "mull %1, %1, %5\n\t" "mull %2, %2, %5\n\t" "mull %3, %3, %5\n\t"
        "mull %0, %0, %5\n\t" "mull %1, %1, %5\n\t" "mull %2, %2, %5\n\t" "mull %3, %3, %5\n\t"
        "mull %0, %0, %5\n\t" "mull %1, %1, %5\n\t" "mull %2, %2, %5\n\t" "mull %3, %3, %5\n\t"
        "mull %0, %0, %5\n\t" "mull %1, %1, %5\n\t" "mull %2, %2, %5\n\t" "mull %3, %3, %5\n\t"
        "addi %4, %4, -1\n\t"
        "bnez %4, 1b\n\t"
        : "+r"(a), "+r"(b), "+r"(c), "+r"(d), "+r"(n) : "r"(m));
    return a ^ b ^ c ^ d;
}

IPC_FN uint32_t ipc_load_dep(uint32_t n, uint32_t p)
{
    __asm__ volatile(
        "1:\n\t"
        "l32i %0, %0, 0\n\t" "l32i %0, %0, 0\n\t"
        "l32i %0, %0, 0\n\t" "l32i %0, %0, 0\n\t"
        "l32i %0, %0, 0\n\t" "l32i %0, %0, 0\n\t"
        "l32i %0, %0, 0\n\t" "l32i %0, %0, 0\n\t"
        "addi %1, %1, -1\n\t"
        "bnez %1, 1b\n\t"
        : "+r"(p), "+r"(n) : : "memory");
    return p;
}

#elif defined(__riscv)

IPC_FN uint32_t ipc_alu_dep(uint32_t n, uint32_t x)
{
    __asm__ volatile(
        "1:\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %0, %0, 1\n\t"
        "addi %1, %1, -1\n\t"
        "bnez %1, 1b\n\t"
        : "+r"(x), "+r"(n));
    return x;
}

IPC_FN uint32_t ipc_alu_indep(uint32_t n, uint32_t seed)
{
    uint32_t a = seed, b = seed ^ 0x11111111u, c = seed ^ 0x22222222u;
    __asm__ volatile(
        "1:\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t" "addi %1, %1, 1\n\t" "addi %2, %2, 1\n\t"
        "addi %0, %0, 1\n\t"
        "addi %3, %3, -1\n\t"
        "bnez %3, 1b\n\t"
        : "+r"(a), "+r"(b), "+r"(c), "+r"(n));
    return a ^ b ^ c;
}

IPC_FN uint32_t ipc_mul_dep(uint32_t n, uint32_t x)
{
    const uint32_t m = 1664525u;
    __asm__ volatile(
        "1:\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "mul %0, %0, %2\n\t" "mul %0, %0, %2\n\t"
        "addi %1, %1, -1\n\t"
        "bnez %1, 1b\n\t"
        : "+r"(x), "+r"(n) : "r"(m));
    return x;
}

IPC_FN uint32_t ipc_mul_indep(uint32_t n, uint32_t seed)
{
    uint32_t a = seed, b = seed ^ 0x13579BDFu, c = seed ^ 0x2468ACE0u, d = seed ^ 0x0BADF00Du;
    const uint32_t m = 1664525u;
    __asm__ volatile(
        "1:\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "mul %0, %0, %5\n\t" "mul %1, %1, %5\n\t" "mul %2, %2, %5\n\t" "mul %3, %3, %5\n\t"
        "addi %4, %4, -1\n\t"
        "bnez %4, 1b\n\t"
        : "+r"(a), "+r"(b), "+r"(c), "+r"(d), "+r"(n) : "r"(m));
    return a ^ b ^ c ^ d;
}

IPC_FN uint32_t ipc_load_dep(uint32_t n, uint32_t p)
{
    __asm__ volatile(
        "1:\n\t"
        "lw %0, 0(%0)\n\t" "lw %0, 0(%0)\n\t"
        "lw %0, 0(%0)\n\t" "lw %0, 0(%0)\n\t"
        "lw %0, 0(%0)\n\t" "lw %0, 0(%0)\n\t"
        "lw %0, 0(%0)\n\t" "lw %0, 0(%0)\n\t"
        "addi %1, %1, -1\n\t"
        "bnez %1, 1b\n\t"
        : "+r"(p), "+r"(n) : : "memory");
    return p;
}

#else
#error "Unsupported ISA"
#endif
