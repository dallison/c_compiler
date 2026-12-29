#include "bpf_interpreter.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../libc/include/davecc_guest_syscalls.h"
#include "elf.h"
#include "posix_host.h"

// call imm used by libc's syscall().  Not a kernel helper.
#define BPF_HOST_SYSCALL 2147483647

void BPFInterpreterInit(BPFInterpreter* interp) {
  memset(interp, 0, sizeof(*interp));
  interp->stack = calloc(1, BPF_INTERP_STACK);
}

void BPFInterpreterDestruct(BPFInterpreter* interp) {
  free(interp->stack);
  for (int i = 0; i < interp->depth; i++) {
    free(interp->frames[i].stack);
  }
}

uint64_t BpfHostRead(uint64_t addr, int size) {
  uint64_t value = 0;
  memcpy(&value, (const void*)(uintptr_t)addr, (size_t)size);
  return value;
}

static void WriteGuest(uint64_t addr, uint64_t value, int size) {
  memcpy((void*)(uintptr_t)addr, &value, (size_t)size);
}

void BpfHostTrace(uint64_t pc, BpfInsn insn) {
  fprintf(stderr, "pc=%" PRIx64 " code=%02x dst=r%d src=r%d off=%d imm=%d\n",
          pc, insn.code, insn.dst_reg, insn.src_reg, insn.off, insn.imm);
}

void BpfHostStepLimit(uint64_t pc) {
  fprintf(stderr, "eBPF interpreter exceeded step limit at 0x%" PRIx64 "\n",
          pc);
}

void BpfHostUnsupportedAlu(uint8_t op) {
  fprintf(stderr, "unsupported ALU op 0x%x\n", op);
}

static int SizeFromCode(uint8_t code) {
  switch (BPF_SIZE(code)) {
    case BPF_B:
      return 1;
    case BPF_H:
      return 2;
    case BPF_W:
      return 4;
    default:
      return 8;
  }
}

bool BpfHostMemory(BPFInterpreter* interp, BpfInsn insn) {
  uint8_t cls = BPF_CLASS(insn.code);
  int size = SizeFromCode(insn.code);
  if (cls == BPF_LDX) {
    uint64_t addr = interp->r[insn.src_reg] + (int64_t)insn.off;
    interp->r[insn.dst_reg] = BpfHostRead(addr, size);
    return true;
  }
  if (cls == BPF_STX || cls == BPF_ST) {
    uint64_t addr = interp->r[insn.dst_reg] + (int64_t)insn.off;
    uint64_t value =
        cls == BPF_STX ? interp->r[insn.src_reg] : (uint64_t)(int64_t)insn.imm;
    WriteGuest(addr, value, size);
    return true;
  }
  fprintf(stderr, "unsupported BPF_LD encoding 0x%x\n", insn.code);
  return false;
}

static void* BpfGuestPtr(void* context, uint64_t guest, size_t size) {
  (void)context;
  if (guest == 0) {
    return NULL;
  }
  void* mapped = DaveHostMappingFind(guest, size == 0 ? 1 : size);
  if (mapped != NULL) {
    return mapped;
  }
  return (void*)(uintptr_t)guest;
}

static int64_t BpfHostSyscall(BPFInterpreter* interp) {
  int64_t number = (int64_t)interp->r[1];
  uint64_t a0 = interp->r[2];
  uint64_t a1 = interp->r[3];
  uint64_t a2 = interp->r[4];
  uint64_t a3 = interp->r[5];
  if (number >= DAVE_SYS_MMAP && number <= DAVE_SYS_UNAME) {
    return DaveHostPosixSyscall((int)number, 8, 64, BpfGuestPtr, interp, a0, a1,
                                a2, a3, 0, 0);
  }
  switch (number) {
    case DAVE_SYS_OPEN:
      return open((const char*)(uintptr_t)a0, (int)a1, (mode_t)a2);
    case DAVE_SYS_CLOSE:
      return close((int)a0);
    case DAVE_SYS_WRITE:
      return write((int)a0, (const void*)(uintptr_t)a1, (size_t)a2);
    case DAVE_SYS_READ:
      return read((int)a0, (void*)(uintptr_t)a1, (size_t)a2);
    case DAVE_SYS_LSEEK:
      return lseek((int)a0, (off_t)a1, (int)a2);
    case DAVE_SYS_ABORT:
      interp->exit_code = 134;
      interp->running = false;
      return 0;
    case DAVE_SYS_EXIT:
    case DAVE_SYS_EXIT_CLEAN:
      interp->exit_code = (int)a0;
      interp->running = false;
      return 0;
    case DAVE_SYS_TIME:
      return (int64_t)time(NULL);
    case DAVE_SYS_CLOCK:
    case DAVE_SYS_MONOTONIC_TIME:
    case DAVE_SYS_REALTIME_TIME: {
      struct timespec now;
      clockid_t clock_id =
          number == DAVE_SYS_REALTIME_TIME ? CLOCK_REALTIME : CLOCK_MONOTONIC;
      if (clock_gettime(clock_id, &now) != 0) {
        return -1;
      }
      return (int64_t)now.tv_sec * 1000000000ll + now.tv_nsec;
    }
    default:
      fprintf(stderr, "unsupported eBPF syscall %" PRId64 "\n", number);
      return -ENOSYS;
  }
}

static bool PushFrame(BPFInterpreter* interp, uint64_t ret_pc) {
  if (interp->depth >= BPF_INTERP_MAX_FRAMES) {
    fprintf(stderr, "eBPF call stack overflow\n");
    return false;
  }
  BPFCallFrame* frame = &interp->frames[interp->depth];
  frame->ret_pc = ret_pc;
  frame->r6 = interp->r[6];
  frame->r7 = interp->r[7];
  frame->r8 = interp->r[8];
  frame->r9 = interp->r[9];
  frame->fp = interp->r[10];
  frame->stack = calloc(1, BPF_INTERP_STACK);
  if (frame->stack == NULL) {
    return false;
  }
  interp->depth++;
  interp->r[10] = (uint64_t)(uintptr_t)(frame->stack + BPF_INTERP_STACK);
  return true;
}

static bool PopFrame(BPFInterpreter* interp) {
  if (interp->depth <= 0) {
    return false;
  }
  BPFCallFrame* frame = &interp->frames[--interp->depth];
  interp->pc = frame->ret_pc;
  interp->r[6] = frame->r6;
  interp->r[7] = frame->r7;
  interp->r[8] = frame->r8;
  interp->r[9] = frame->r9;
  interp->r[10] = frame->fp;
  free(frame->stack);
  frame->stack = NULL;
  return true;
}

bool BpfHostCallOrExit(BPFInterpreter* interp, BpfInsn insn) {
  if (BPF_ALU_OP(insn.code) == BPF_EXIT) {
    if (interp->depth != 0) return PopFrame(interp);
    interp->running = false;
    interp->exit_code = (int)(uint32_t)interp->r[0];
    return true;
  }
  uint64_t next = interp->pc + BPF_INSN_SIZE;
  if ((insn.code & BPF_X) == 0 && insn.src_reg != BPF_PSEUDO_CALL &&
      insn.imm == BPF_HOST_SYSCALL) {
    interp->r[0] = (uint64_t)BpfHostSyscall(interp);
    interp->pc = next;
    return true;
  }
  uint64_t target;
  if (insn.code & BPF_X) {
    target = interp->r[insn.dst_reg];
  } else if (insn.src_reg == BPF_PSEUDO_CALL) {
    target = next + (int64_t)insn.imm * BPF_INSN_SIZE;
  } else {
    fprintf(stderr, "unsupported eBPF helper call %d\n", insn.imm);
    return false;
  }
  if (target == 0 || (target % BPF_INSN_SIZE) != 0) {
    fprintf(stderr, "invalid eBPF call target 0x%" PRIx64 "\n", target);
    return false;
  }
  if (!PushFrame(interp, next)) return false;
  interp->pc = target;
  return true;
}

int BPFInterpreterRun(BPFInterpreter* interp, Loader* loader, uint64_t entry) {
  if (!interp->stack) return 1;
  interp->loader = loader;
  memset(interp->r, 0, sizeof(interp->r));
  interp->pc = entry;
  interp->r[10] = (uint64_t)(uintptr_t)(interp->stack + BPF_INTERP_STACK);
  interp->running = true;
  interp->exit_code = 0;
  interp->depth = 0;

  return BpfRunHost(interp) ? interp->exit_code : 1;
}
