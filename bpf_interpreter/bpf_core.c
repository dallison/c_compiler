#include "bpf_core.h"
#include "bpf_insn.h"

// Only the CLI build can fetch guest addresses, trace or make calls.
struct BPFInterpreter;
#ifdef BPF_ENABLE_HOST
#include "bpf_interpreter.h"
#endif

typedef struct {
  const uint64_t* insns;
  uint32_t count;
  const uint8_t* context;
  uint32_t context_size;
  uint32_t scratch[16];
  uint32_t initialized;
} Filter;

static bool Writable(uint8_t reg) { return reg != 1 && reg != 10; }

// r1 and r10 are address-space selectors, never pointers in the register file.
static bool FilterMemory(Filter* filter, uint64_t* r, BpfInsn insn) {
  bool load = insn.code == (BPF_LDX | BPF_MEM | BPF_W);
  if ((!load && insn.code != (BPF_STX | BPF_MEM | BPF_W)) || insn.imm != 0 ||
      insn.off % 4 != 0 || (load && !Writable(insn.dst_reg))) {
    return false;
  }
  if (load && insn.src_reg == 1) {
    if (insn.off < 0 || (uint32_t)insn.off + 4 > filter->context_size) {
      return false;
    }
    const uint8_t* p = filter->context + insn.off;
    r[insn.dst_reg] = (uint32_t)p[0] | (uint32_t)p[1] << 8 |
                      (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    return true;
  }
  if ((load ? insn.src_reg : insn.dst_reg) != 10 || insn.off < -64 ||
      insn.off > -4) {
    return false;
  }
  unsigned index = (insn.off + 64) / 4;
  if (load) {
    if (!(filter->initialized & (1u << index))) return false;
    r[insn.dst_reg] = filter->scratch[index];
  } else {
    filter->scratch[index] = (uint32_t)r[insn.src_reg];
    filter->initialized |= 1u << index;
  }
  return true;
}

static bool ValidSource(BpfInsn insn) {
  return BPF_SRC(insn.code) == BPF_X ? insn.imm == 0 : insn.src_reg == 0;
}

static bool FilterAlu(BpfInsn insn) {
  if (BPF_CLASS(insn.code) != BPF_ALU || !Writable(insn.dst_reg) ||
      insn.off != 0 || !ValidSource(insn)) {
    return false;
  }
  // NEG is unary and has neither an immediate nor a source register.
  return BPF_ALU_OP(insn.code) != BPF_NEG ||
         (BPF_SRC(insn.code) == BPF_K && insn.imm == 0);
}

static bool FilterJump(BpfInsn insn, uint32_t remaining) {
  if (insn.code == (BPF_JMP | BPF_EXIT)) {
    return insn.dst_reg == 0 && insn.src_reg == 0 && insn.off == 0 &&
           insn.imm == 0;
  }
  if (insn.off < 0 || (uint32_t)insn.off >= remaining) return false;
  if (insn.code == (BPF_JMP | BPF_JA)) {
    return insn.dst_reg == 0 && insn.src_reg == 0 && insn.imm == 0;
  }
  uint8_t op = BPF_ALU_OP(insn.code);
  return BPF_CLASS(insn.code) == BPF_JMP32 && ValidSource(insn) &&
         (op == BPF_JEQ || op == BPF_JNE || op == BPF_JGT || op == BPF_JGE ||
          op == BPF_JSET);
}

static bool Alu(uint8_t op, uint64_t* reg, uint64_t src, bool is64) {
  uint64_t dst = *reg;
  if (!is64) {
    dst = (uint32_t)dst;
    src = (uint32_t)src;
  }
  unsigned shift = src & (is64 ? 63 : 31);
  switch (op) {
    case BPF_ADD:
      dst += src;
      break;
    case BPF_SUB:
      dst -= src;
      break;
    case BPF_MUL:
      dst *= src;
      break;
    case BPF_DIV:
      dst = src == 0 ? 0 : dst / src;
      break;
    case BPF_OR:
      dst |= src;
      break;
    case BPF_AND:
      dst &= src;
      break;
    case BPF_LSH:
      dst <<= shift;
      break;
    case BPF_RSH:
      dst >>= shift;
      break;
    case BPF_NEG:
      dst = 0 - dst;
      break;
    case BPF_MOD:
      if (src != 0) dst %= src;
      break;
    case BPF_XOR:
      dst ^= src;
      break;
    case BPF_MOV:
      dst = src;
      break;
    case BPF_ARSH:
      dst = is64 ? (int64_t)dst >> shift : (int32_t)dst >> shift;
      break;
    default:
      return false;
  }
  *reg = is64 ? dst : (uint32_t)dst;
  return true;
}

static bool JumpTaken(uint8_t op, uint64_t dst, uint64_t src) {
  switch (op) {
    case BPF_JA:
      return true;
    case BPF_JEQ:
      return dst == src;
    case BPF_JGT:
      return dst > src;
    case BPF_JGE:
      return dst >= src;
    case BPF_JSET:
      return (dst & src) != 0;
    case BPF_JNE:
      return dst != src;
    case BPF_JSGT:
      return (int64_t)dst > (int64_t)src;
    case BPF_JSGE:
      return (int64_t)dst >= (int64_t)src;
    case BPF_JLT:
      return dst < src;
    case BPF_JLE:
      return dst <= src;
    case BPF_JSLT:
      return (int64_t)dst < (int64_t)src;
    case BPF_JSLE:
      return (int64_t)dst <= (int64_t)src;
    default:
      return false;
  }
}

// PC is a byte offset in a filter and a guest address in an ELF program.
static bool Run(uint64_t* r, uint64_t* pc, uint32_t budget, Filter* filter,
                struct BPFInterpreter* host) {
  (void)host;
  for (uint32_t step = 0; step < budget; ++step) {
    uint64_t word;
    if (filter) {
      uint64_t index = *pc / BPF_INSN_SIZE;
      if (index >= filter->count) return false;
      word = filter->insns[index];
    } else {
#ifdef BPF_ENABLE_HOST
      word = BpfHostRead(*pc, BPF_INSN_SIZE);
#else
      return false;
#endif
    }
    BpfInsn insn = BpfDecodeInsn(word);
#ifdef BPF_ENABLE_HOST
    if (host && host->trace) BpfHostTrace(*pc, insn);
#endif
    if (insn.dst_reg >= BPF_NUM_REGS || insn.src_reg >= BPF_NUM_REGS) {
      return false;
    }
    uint8_t cls = BPF_CLASS(insn.code);
    uint8_t op = BPF_ALU_OP(insn.code);
    uint64_t src = BPF_SRC(insn.code) == BPF_X ? r[insn.src_reg]
                                               : (uint64_t)(int64_t)insn.imm;
    uint64_t next = *pc + BPF_INSN_SIZE;
    if (cls == BPF_ALU || cls == BPF_ALU64) {
      if (filter && !FilterAlu(insn)) return false;
      if (!Alu(op, &r[insn.dst_reg], src, cls == BPF_ALU64)) {
        if (filter) return false;
#ifdef BPF_ENABLE_HOST
        BpfHostUnsupportedAlu(op);
        if (cls == BPF_ALU) r[insn.dst_reg] = (uint32_t)r[insn.dst_reg];
#endif
      }
    } else if (cls == BPF_JMP || cls == BPF_JMP32) {
      if (filter) {
        uint32_t remaining = filter->count - (uint32_t)(next / BPF_INSN_SIZE);
        if (!FilterJump(insn, remaining)) return false;
        if (op == BPF_EXIT) return true;
      }
#ifdef BPF_ENABLE_HOST
      if (host && (op == BPF_CALL || op == BPF_EXIT)) {
        if (!BpfHostCallOrExit(host, insn)) return false;
        if (!host->running) return true;
        continue;
      }
      // gotol carries a 32-bit instruction delta in imm.
      if (host && cls == BPF_JMP32 && op == BPF_JA) {
        *pc = next + (int64_t)insn.imm * BPF_INSN_SIZE;
        continue;
      }
#endif
      uint64_t dst = r[insn.dst_reg];
      if (cls == BPF_JMP32) {
        src = (uint32_t)src;
        dst = (uint32_t)dst;
      }
      if (JumpTaken(op, dst, src)) next += (int64_t)insn.off * BPF_INSN_SIZE;
    } else if (filter) {
      if (!FilterMemory(filter, r, insn)) return false;
#ifdef BPF_ENABLE_HOST
    } else if (insn.code == (BPF_LD | BPF_IMM | BPF_DW)) {
      BpfInsn high = BpfDecodeInsn(BpfHostRead(next, BPF_INSN_SIZE));
      r[insn.dst_reg] =
          (uint32_t)insn.imm | ((uint64_t)(uint32_t)high.imm << 32);
      next += BPF_INSN_SIZE;
    } else if (!BpfHostMemory(host, insn)) {
      return false;
#endif
    }
    *pc = next;
  }
#ifdef BPF_ENABLE_HOST
  if (host) BpfHostStepLimit(*pc);
#endif
  return false;
}

bool BpfRunFilter(const uint64_t* insns, uint32_t count, const void* context,
                  uint32_t context_size, uint32_t* verdict) {
  if (!insns || !count || (!context && context_size) || !verdict) return false;
  Filter filter = {insns, count, (const uint8_t*)context, context_size, {0}, 0};
  uint64_t r[BPF_NUM_REGS] = {0};
  uint64_t pc = 0;
  if (!Run(r, &pc, count, &filter, 0)) return false;
  *verdict = (uint32_t)r[0];
  return true;
}

#ifdef BPF_ENABLE_HOST
bool BpfRunHost(BPFInterpreter* host) {
  return Run(host->r, &host->pc, 100000000, 0, host);
}
#endif
