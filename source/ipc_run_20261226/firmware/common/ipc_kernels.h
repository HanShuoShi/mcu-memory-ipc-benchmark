#ifndef IPC_KERNELS_H
#define IPC_KERNELS_H

#include <stdint.h>

/*
 * Each function executes a fixed, hand-written assembly loop.  The second
 * argument is a seed for ALU/MUL kernels and a pointer for the load kernel.
 * "instr_per_iter" excludes the C call/prologue/epilogue; at 20,000 loop
 * iterations that overhead is below 0.1% of the executed instruction stream.
 */
uint32_t ipc_alu_dep(uint32_t iters, uint32_t seed);
uint32_t ipc_alu_indep(uint32_t iters, uint32_t seed);
uint32_t ipc_mul_dep(uint32_t iters, uint32_t seed);
uint32_t ipc_mul_indep(uint32_t iters, uint32_t seed);
uint32_t ipc_load_dep(uint32_t iters, uint32_t address);

#define IPC_ALU_DEP_INSNS       18u
#define IPC_ALU_INDEP_INSNS     18u
#define IPC_MUL_DEP_INSNS       18u
#define IPC_MUL_INDEP_INSNS     18u
#define IPC_LOAD_DEP_INSNS      10u

#endif
