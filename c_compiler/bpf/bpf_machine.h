//
//  bpf_machine.h
//  c_compiler
//
//  Linux eBPF instruction encoding and ABI.
//

#ifndef bpf_machine_h
#define bpf_machine_h

#include "../../bpf_interpreter/bpf_insn.h"

#define BPF_REG_0 0
#define BPF_REG_1 1
#define BPF_REG_2 2
#define BPF_REG_3 3
#define BPF_REG_4 4
#define BPF_REG_5 5
#define BPF_REG_6 6
#define BPF_REG_7 7
#define BPF_REG_8 8
#define BPF_REG_9 9
#define BPF_REG_10 10

#define BPF_REG_FP BPF_REG_10
#define BPF_REG_RETURN BPF_REG_0
#define BPF_FIRST_ARG_REG BPF_REG_1
#define BPF_LAST_ARG_REG BPF_REG_5
#define BPF_NUM_ARG_REGS 5
#define BPF_FIRST_SAVED_REG BPF_REG_6
#define BPF_LAST_SAVED_REG BPF_REG_9
#define BPF_NUM_SAVED_REGS 4
// One word between the callee-saved registers (r10-8 .. r10-32) and the
// locals.  A memory offset that does not fit in imm16 is added in a register
// parked here, which itself is always imm16-addressable.
#define BPF_WIDE_MEM_SLOT (-(BPF_NUM_SAVED_REGS * 8 + 8))
#define BPF_WIDE_MEM_BYTES 8

#define BPF_MAX_STACK 8192
#define BPF_KERNEL_STACK 512

#endif /* bpf_machine_h */
