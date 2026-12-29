#ifndef bpf_interpreter_h
#define bpf_interpreter_h

#include <stdbool.h>
#include <stdint.h>
#include "bpf_insn.h"
#include "loader.h"

#define BPF_INTERP_MAX_FRAMES 128
#define BPF_INTERP_STACK 65536

typedef struct {
  uint64_t ret_pc;
  uint64_t r6;
  uint64_t r7;
  uint64_t r8;
  uint64_t r9;
  uint64_t fp;
  char* stack;
} BPFCallFrame;

typedef struct BPFInterpreter {
  Loader* loader;
  uint64_t r[BPF_NUM_REGS];
  uint64_t pc;
  char* stack;
  BPFCallFrame frames[BPF_INTERP_MAX_FRAMES];
  int depth;
  bool running;
  bool trace;
  int exit_code;
  int32_t symbol_resolver_code[1];
} BPFInterpreter;

void BPFInterpreterInit(BPFInterpreter* interp);
void BPFInterpreterDestruct(BPFInterpreter* interp);
int BPFInterpreterRun(BPFInterpreter* interp, Loader* loader, uint64_t entry);

// Private interface between the shared execution loop and the ELF adapter.
bool BpfRunHost(BPFInterpreter* host);
uint64_t BpfHostRead(uint64_t addr, int size);
bool BpfHostMemory(BPFInterpreter* host, BpfInsn insn);
bool BpfHostCallOrExit(BPFInterpreter* host, BpfInsn insn);
void BpfHostTrace(uint64_t pc, BpfInsn insn);
void BpfHostStepLimit(uint64_t pc);
void BpfHostUnsupportedAlu(uint8_t op);

#endif
