//
//  disassembler_aarch64.c
//  c_compiler
//

#include "disassembler_internal.h"

#include <inttypes.h>
#include <stdio.h>

static const char* CondName(int cond) {
  static const char* names[] = {
      "eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc",
      "hi", "ls", "ge", "lt", "gt", "le", "al", "nv",
  };
  return names[cond & 15];
}

static const char* InvertedCondName(int cond) {
  if ((cond & 14) == 14) {
    return CondName(cond);
  }
  return CondName(cond ^ 1);
}

static const char* XReg(int reg, bool width64, bool sp_ok) {
  static char bufs[4][8];
  static int index = 0;
  char* buf = bufs[index++ & 3];
  if (reg == 31) {
    snprintf(buf, 8, "%s", sp_ok ? "sp" : (width64 ? "xzr" : "wzr"));
  } else {
    snprintf(buf, 8, "%c%d", width64 ? 'x' : 'w', reg);
  }
  return buf;
}

static const char* VReg(int reg, int size) {
  static char bufs[4][8];
  static int index = 0;
  char* buf = bufs[index++ & 3];
  snprintf(buf, 8, "%c%d", size == 8 ? 'd' : 's', reg);
  return buf;
}

static int64_t DecodeAArch64Branch26(uint32_t inst) {
  return DAsmSignExtend(inst & 0x03ffffffu, 26) << 2;
}

static int64_t DecodeAArch64Branch19(uint32_t inst) {
  return DAsmSignExtend((inst >> 5) & 0x7ffffu, 19) << 2;
}

static int64_t DecodeAArch64ADR(uint32_t inst) {
  uint32_t immlo = (inst >> 29) & 0x3;
  uint32_t immhi = (inst >> 5) & 0x7ffff;
  return DAsmSignExtend((immhi << 2) | immlo, 21);
}

static const char* FPReg(int reg, int scale_log2) {
  static char bufs[4][8];
  static int index = 0;
  char* buf = bufs[index++ & 3];
  snprintf(buf, 8, "%c%d", "bhsdq"[scale_log2], reg);
  return buf;
}

// The mnemonic (`ldr`, `strh`, `ldrsw`, ...), transfer register and access
// size of a single-register load/store from its size, V and opc fields.
// `unscaled` selects the ldur/stur spelling.  False for unallocated
// encodings and prfm.
static bool LoadStoreRegisterForm(uint32_t inst, bool unscaled, char* name,
                                  size_t name_len, const char** reg,
                                  int* scale_log2) {
  int size = (inst >> 30) & 3;
  bool v = ((inst >> 26) & 1) != 0;
  int opc = (inst >> 22) & 3;
  int rt = inst & 0x1f;
  const char* base = (opc & 1) != 0 ? "ld" : "st";
  const char* kind = unscaled ? "ur" : "r";
  if (v) {
    if (opc >= 2 && size != 0) {
      return false;
    }
    *scale_log2 = opc >= 2 ? 4 : size;
    snprintf(name, name_len, "%s%s", base, kind);
    *reg = FPReg(rt, *scale_log2);
    return true;
  }
  static const char* const kSuffix[] = {"b", "h", "", ""};
  *scale_log2 = size;
  if (opc <= 1) {
    snprintf(name, name_len, "%s%s%s", base, kind, kSuffix[size]);
    *reg = XReg(rt, size == 3, false);
    return true;
  }
  // opc 2 sign-extends to X (size 3 is prfm); opc 3 to W (bytes/halves only).
  if (size == 3 || (opc == 3 && size == 2)) {
    return false;
  }
  static const char* const kSigned[] = {"sb", "sh", "sw"};
  snprintf(name, name_len, "ld%s%s", kind, kSigned[size]);
  *reg = XReg(rt, opc == 2, false);
  return true;
}

// LDR/STR (immediate, unscaled, pre/post-indexed, register) and LDR
// (literal).
static bool DisassembleLoadStoreRegister(uint32_t inst, uint64_t address,
                                         DAsmInstruction* out) {
  char name[16];
  const char* reg = NULL;
  int scale_log2 = 0;
  int rn = (inst >> 5) & 0x1f;
  if ((inst & 0x3b000000u) == 0x18000000u) {
    int opc = (inst >> 30) & 3;
    bool v = ((inst >> 26) & 1) != 0;
    int rt = inst & 0x1f;
    uint64_t target = address + DecodeAArch64Branch19(inst);
    if (v && opc < 3) {
      reg = FPReg(rt, opc + 2);
      snprintf(name, sizeof(name), "ldr");
    } else if (!v && opc < 3) {
      reg = XReg(rt, opc != 0, false);
      snprintf(name, sizeof(name), "%s", opc == 2 ? "ldrsw" : "ldr");
    } else {
      return false;
    }
    DAsmFormat(out, "%s %s, 0x%" PRIx64, name, reg, target);
    DAsmSetTarget(out, target);
    return true;
  }
  if ((inst & 0x3b000000u) == 0x39000000u) {
    if (!LoadStoreRegisterForm(inst, false, name, sizeof(name), &reg,
                               &scale_log2)) {
      return false;
    }
    int imm = (int)((inst >> 10) & 0xfff) << scale_log2;
    DAsmFormat(out, "%s %s, [%s, #%d]", name, reg, XReg(rn, true, true), imm);
    return true;
  }
  if ((inst & 0x3b200000u) != 0x38000000u &&
      (inst & 0x3b200c00u) != 0x38200800u) {
    return false;
  }
  int mode = (inst >> 10) & 3;
  if ((inst & 0x00200000u) != 0) {
    // Register offset.
    if (!LoadStoreRegisterForm(inst, false, name, sizeof(name), &reg,
                               &scale_log2)) {
      return false;
    }
    int rm = (inst >> 16) & 0x1f;
    int option = (inst >> 13) & 7;
    bool shifted = ((inst >> 12) & 1) != 0;
    const char* extend = option == 2   ? "uxtw"
                         : option == 3 ? "lsl"
                         : option == 6 ? "sxtw"
                         : option == 7 ? "sxtx"
                                       : NULL;
    if (extend == NULL) {
      return false;
    }
    const char* index = XReg(rm, (option & 1) != 0, false);
    if (shifted) {
      DAsmFormat(out, "%s %s, [%s, %s, %s #%d]", name, reg,
                 XReg(rn, true, true), index, extend, scale_log2);
    } else if (option == 3) {
      DAsmFormat(out, "%s %s, [%s, %s]", name, reg, XReg(rn, true, true),
                 index);
    } else {
      DAsmFormat(out, "%s %s, [%s, %s, %s]", name, reg, XReg(rn, true, true),
                 index, extend);
    }
    return true;
  }
  if (mode == 2) {
    return false;  // ldtr/sttr
  }
  if (!LoadStoreRegisterForm(inst, mode == 0, name, sizeof(name), &reg,
                             &scale_log2)) {
    return false;
  }
  int imm = (int)DAsmSignExtend((inst >> 12) & 0x1ff, 9);
  if (mode == 1) {
    DAsmFormat(out, "%s %s, [%s], #%d", name, reg, XReg(rn, true, true), imm);
  } else {
    DAsmFormat(out, "%s %s, [%s, #%d]%s", name, reg, XReg(rn, true, true),
               imm, mode == 3 ? "!" : "");
  }
  return true;
}

// HINT space: nop, yield, wfe, wfi, sev, sevl, bti and the PAC hints.
static bool DisassembleHint(uint32_t inst, DAsmInstruction* out) {
  if ((inst & 0xfffff01fu) != 0xd503201fu) {
    return false;
  }
  int imm = (inst >> 5) & 0x7f;
  static const char* const kNames[] = {"nop", "yield", "wfe", "wfi", "sev",
                                       "sevl"};
  if (imm < 6) {
    DAsmFormat(out, "%s", kNames[imm]);
  } else if (imm == 25) {
    DAsmFormat(out, "paciasp");
  } else if (imm == 29) {
    DAsmFormat(out, "autiasp");
  } else if ((imm & ~6) == 32) {
    static const char* const kBti[] = {"bti", "bti c", "bti j", "bti jc"};
    DAsmFormat(out, "%s", kBti[(imm >> 1) & 3]);
  } else {
    DAsmFormat(out, "hint #%d", imm);
  }
  return true;
}

// The value of a logical immediate from its N, immr and imms fields (the
// ARM ARM's DecodeBitMasks). Returns false for a reserved encoding.
static bool DecodeLogicalImmediate(unsigned n, unsigned immr, unsigned imms,
                                   bool is64, uint64_t* value) {
  if (!is64 && n != 0) {
    return false;
  }
  // The element size is set by the highest bit of N:NOT(imms).
  unsigned combined = (n << 6) | (~imms & 0x3fu);
  int len = -1;
  for (int b = 6; b >= 1; b--) {
    if ((combined >> b) & 1) {
      len = b;
      break;
    }
  }
  if (len < 0) {
    return false;
  }
  unsigned esize = 1u << len;
  unsigned levels = esize - 1;
  unsigned s = imms & levels;
  unsigned r = immr & levels;
  if (s == levels) {
    return false;  // all ones in an element is not an immediate
  }
  uint64_t emask = esize == 64 ? ~0ull : (1ull << esize) - 1;
  uint64_t welem = (1ull << (s + 1)) - 1;
  uint64_t elem = r == 0 ? welem
                         : (((welem >> r) | (welem << (esize - r))) & emask);
  unsigned width = is64 ? 64 : 32;
  uint64_t v = elem;
  for (unsigned e = esize; e < width; e *= 2) {
    v |= v << e;
  }
  *value = is64 ? v : (v & 0xffffffffull);
  return true;
}

bool DAsmDisassembleAArch64(const void* bytes, size_t length, uint64_t address,
                            DAsmInstruction* out) {
  if (length < 4) {
    return false;
  }
  uint32_t inst = DAsmRead32LE(bytes);
  DAsmInitInstruction(out, bytes, length, address, 4);

  if ((inst & 0x7c000000u) == 0x14000000u) {
    bool link = (inst & 0x80000000u) != 0;
    uint64_t target = address + DecodeAArch64Branch26(inst);
    DAsmFormat(out, "%s 0x%" PRIx64, link ? "bl" : "b", target);
    DAsmSetTarget(out, target);
    return true;
  }
  if ((inst & 0x1f000000u) == 0x10000000u) {
    bool page = (inst >> 31) != 0;
    uint64_t base = page ? (address & ~0xfffULL) : address;
    int64_t offset = DecodeAArch64ADR(inst);
    if (page) {
      offset <<= 12;
    }
    uint64_t target = base + offset;
    DAsmFormat(out, "%s %s, 0x%" PRIx64, page ? "adrp" : "adr",
               XReg(inst & 0x1f, true, false), target);
    DAsmSetTarget(out, target);
    return true;
  }
  if ((inst & 0xff000010u) == 0x54000000u) {
    uint64_t target = address + DecodeAArch64Branch19(inst);
    DAsmFormat(out, "b.%s 0x%" PRIx64, CondName(inst & 0xf), target);
    DAsmSetTarget(out, target);
    return true;
  }
  if ((inst & 0x7e000000u) == 0x34000000u) {
    bool sf = (inst >> 31) != 0;
    bool nonzero = ((inst >> 24) & 1) != 0;
    int rt = inst & 0x1f;
    uint64_t target = address + DecodeAArch64Branch19(inst);
    DAsmFormat(out, "%s %s, 0x%" PRIx64, nonzero ? "cbnz" : "cbz",
               XReg(rt, sf, false), target);
    DAsmSetTarget(out, target);
    return true;
  }
  if ((inst & 0x7e000000u) == 0x36000000u) {
    bool nonzero = ((inst >> 24) & 1) != 0;
    // The tested bit is b5:b40, where b5 is bit 31 and b40 is bits 23:19.
    int bit = (int)(((inst >> 31) & 1) << 5) | (int)((inst >> 19) & 0x1f);
    int rt = inst & 0x1f;
    int64_t off = DAsmSignExtend((inst >> 5) & 0x3fff, 14) << 2;
    uint64_t target = address + off;
    DAsmFormat(out, "%s %s, #%d, 0x%" PRIx64, nonzero ? "tbnz" : "tbz",
               XReg(rt, bit >= 32, false), bit, target);
    DAsmSetTarget(out, target);
    return true;
  }
  if ((inst & 0xfffffc1fu) == 0xd65f0000u) {
    int rn = (inst >> 5) & 0x1f;
    if (rn == 30) {
      DAsmFormat(out, "ret");
    } else {
      DAsmFormat(out, "ret %s", XReg(rn, true, false));
    }
    return true;
  }
  if (inst == 0xd69f03e0u) {
    DAsmFormat(out, "eret");
    return true;
  }
  if ((inst & 0xfffffc1fu) == 0xd61f0000u ||
      (inst & 0xfffffc1fu) == 0xd63f0000u) {
    DAsmFormat(out, "%s %s", (inst & 0x00200000u) ? "blr" : "br",
               XReg((inst >> 5) & 0x1f, true, false));
    return true;
  }
  /* MRS (L=1) / MSR (L=0) system-register access. */
  if ((inst & 0xfff00000u) == 0xd5300000u ||
      (inst & 0xfff00000u) == 0xd5100000u) {
    bool is_mrs = (inst & 0x00200000u) != 0;
    int rt = inst & 0x1f;
    int op0 = (inst >> 19) & 0x3;
    int op1 = (inst >> 16) & 0x7;
    int crn = (inst >> 12) & 0xf;
    int crm = (inst >> 8) & 0xf;
    int op2 = (inst >> 5) & 0x7;
    struct {
      const char* name;
      int op0;
      int op1;
      int crn;
      int crm;
      int op2;
    } const kSysRegs[] = {
        {"nzcv", 3, 3, 4, 2, 0},
        {"daif", 3, 3, 4, 2, 1},
        {"fpcr", 3, 3, 4, 4, 0},
        {"fpsr", 3, 3, 4, 4, 1},
        {"tpidr_el0", 3, 3, 13, 0, 2},
        {"tpidrro_el0", 3, 3, 13, 0, 3},
        {"tpidr_el1", 3, 0, 13, 0, 4},
        {"cntfrq_el0", 3, 3, 14, 0, 0},
        {"cntpct_el0", 3, 3, 14, 0, 1},
        {"cntvct_el0", 3, 3, 14, 0, 2},
        {"sctlr_el1", 3, 0, 1, 0, 0},
        {"ttbr0_el1", 3, 0, 2, 0, 0},
        {"ttbr1_el1", 3, 0, 2, 0, 1},
        {"tcr_el1", 3, 0, 2, 0, 2},
        {"vbar_el1", 3, 0, 12, 0, 0},
        {"esr_el1", 3, 0, 5, 2, 0},
        {"far_el1", 3, 0, 6, 0, 0},
        {"elr_el1", 3, 0, 4, 0, 1},
        {"spsr_el1", 3, 0, 4, 0, 0},
    };
    const char* reg_name = NULL;
    for (size_t i = 0; i < sizeof(kSysRegs) / sizeof(kSysRegs[0]); i++) {
      if (kSysRegs[i].op0 == op0 && kSysRegs[i].op1 == op1 &&
          kSysRegs[i].crn == crn && kSysRegs[i].crm == crm &&
          kSysRegs[i].op2 == op2) {
        reg_name = kSysRegs[i].name;
        break;
      }
    }
    char syn[32];
    if (reg_name == NULL) {
      snprintf(syn, sizeof(syn), "s%d_%d_c%d_c%d_%d", op0, op1, crn, crm, op2);
      reg_name = syn;
    }
    if (is_mrs) {
      DAsmFormat(out, "mrs %s, %s", XReg(rt, true, false), reg_name);
    } else {
      DAsmFormat(out, "msr %s, %s", reg_name, XReg(rt, true, false));
    }
    return true;
  }
  if ((inst & 0xfffff09fu) == 0xd503309fu && ((inst >> 5) & 3) != 3) {
    static const char* const kOptions[16] = {
        NULL, "oshld", "oshst", "osh", NULL, "nshld", "nshst", "nsh",
        NULL, "ishld", "ishst", "ish", NULL, "ld",    "st",    "sy",
    };
    static const char* const kOps[] = {"dsb", "dmb", "isb"};
    int op = (inst >> 5) & 3;
    int option = (inst >> 8) & 0xf;
    const char* name = op == 2 ? (option == 15 ? "sy" : NULL)
                               : kOptions[option];
    if (name != NULL) {
      DAsmFormat(out, "%s %s", kOps[op], name);
    } else {
      DAsmFormat(out, "%s #0x%x", kOps[op], option);
    }
    return true;
  }
  // SYS (L=0, op0=1): tlbi / ic aliases used by bare-metal bring-up.
  if ((inst & 0xfff80000u) == 0xd5080000u) {
    int op1 = (inst >> 16) & 7;
    int crn = (inst >> 12) & 0xf;
    int crm = (inst >> 8) & 0xf;
    int op2 = (inst >> 5) & 7;
    int rt = inst & 0x1f;
    struct {
      const char* mnemonic;
      const char* op;
      int op1;
      int crn;
      int crm;
      int op2;
      bool needs_xt;
    } const kSys[] = {
        {"tlbi", "vmalle1", 0, 8, 7, 0, false},
        {"tlbi", "vae1", 0, 8, 7, 1, true},
        {"tlbi", "aside1", 0, 8, 7, 2, true},
        {"tlbi", "vaae1", 0, 8, 7, 3, true},
        {"tlbi", "vale1", 0, 8, 7, 5, true},
        {"tlbi", "vaale1", 0, 8, 7, 7, true},
        {"tlbi", "vmalle1is", 0, 8, 3, 0, false},
        {"tlbi", "vae1is", 0, 8, 3, 1, true},
        {"tlbi", "aside1is", 0, 8, 3, 2, true},
        {"tlbi", "vaae1is", 0, 8, 3, 3, true},
        {"tlbi", "vale1is", 0, 8, 3, 5, true},
        {"tlbi", "vaale1is", 0, 8, 3, 7, true},
        {"tlbi", "alle1", 4, 8, 7, 4, false},
        {"tlbi", "alle1is", 4, 8, 3, 4, false},
        {"ic", "ialluis", 0, 7, 1, 0, false},
        {"ic", "iallu", 0, 7, 5, 0, false},
        {"ic", "ivau", 3, 7, 5, 1, true},
        {"dc", "zva", 3, 7, 4, 1, true},
        {"dc", "ivac", 0, 7, 6, 1, true},
        {"dc", "isw", 0, 7, 6, 2, true},
        {"dc", "cvac", 3, 7, 10, 1, true},
        {"dc", "csw", 0, 7, 10, 2, true},
        {"dc", "cvau", 3, 7, 11, 1, true},
        {"dc", "cvap", 3, 7, 12, 1, true},
        {"dc", "cvadp", 3, 7, 13, 1, true},
        {"dc", "civac", 3, 7, 14, 1, true},
        {"dc", "cisw", 0, 7, 14, 2, true},
    };
    for (int i = 0; i < (int)(sizeof(kSys) / sizeof(kSys[0])); i++) {
      if (kSys[i].op1 == op1 && kSys[i].crn == crn && kSys[i].crm == crm &&
          kSys[i].op2 == op2) {
        if (kSys[i].needs_xt) {
          if (rt == 31) {
            break;
          }
          DAsmFormat(out, "%s %s, %s", kSys[i].mnemonic, kSys[i].op,
                     XReg(rt, true, false));
        } else if (rt == 31) {
          DAsmFormat(out, "%s %s", kSys[i].mnemonic, kSys[i].op);
        } else {
          break;
        }
        return true;
      }
    }
    /* Fall back to raw SYS encoding. */
    if (rt == 31) {
      DAsmFormat(out, "sys #%d, c%d, c%d, #%d", op1, crn, crm, op2);
    } else {
      DAsmFormat(out, "sys #%d, c%d, c%d, #%d, %s", op1, crn, crm, op2,
                 XReg(rt, true, false));
    }
    return true;
  }
  if ((inst & 0xffe0001fu) == 0xd4200000u ||
      (inst & 0xffe0001fu) == 0xd4400000u) {
    DAsmFormat(out, "%s #0x%x", (inst & 0x00400000u) != 0 ? "hlt" : "brk",
               (inst >> 5) & 0xffff);
    return true;
  }
  if ((inst & 0xffff0000u) == 0) {
    DAsmFormat(out, "udf #%d", inst & 0xffff);
    return true;
  }
  if ((inst & 0xfffff0ffu) == 0xd503305fu) {
    DAsmFormat(out, "clrex");
    return true;
  }
  if ((inst & 0x3ffffc00u) == 0x085f7c00u ||
      (inst & 0x3ffffc00u) == 0x085ffc00u) {
    int size = (inst >> 30) & 3;
    bool acquire = (inst & 0x8000u) != 0;
    int rn = (inst >> 5) & 0x1f;
    int rt = inst & 0x1f;
    const char* suffix = size == 0 ? "b" : size == 1 ? "h" : "";
    DAsmFormat(out, "%s%s %s, [%s]", acquire ? "ldaxr" : "ldxr",
               suffix, XReg(rt, size == 3, false), XReg(rn, true, true));
    return true;
  }
  if ((inst & 0x3fe0fc00u) == 0x08007c00u ||
      (inst & 0x3fe0fc00u) == 0x0800fc00u) {
    int size = (inst >> 30) & 3;
    bool release = (inst & 0x8000u) != 0;
    int rs = (inst >> 16) & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rt = inst & 0x1f;
    const char* suffix = size == 0 ? "b" : size == 1 ? "h" : "";
    DAsmFormat(out, "%s%s %s, %s, [%s]", release ? "stlxr" : "stxr",
               suffix, XReg(rs, false, false), XReg(rt, size == 3, false),
               XReg(rn, true, true));
    return true;
  }
  if ((inst & 0x3ffffc00u) == 0x08dffc00u ||
      (inst & 0x3ffffc00u) == 0x089ffc00u) {
    int size = (inst >> 30) & 3;
    bool load = (inst & 0x00400000u) != 0;
    int rn = (inst >> 5) & 0x1f;
    int rt = inst & 0x1f;
    const char* suffix = size == 0 ? "b" : size == 1 ? "h" : "";
    DAsmFormat(out, "%s%s %s, [%s]", load ? "ldar" : "stlr", suffix,
               XReg(rt, size == 3, false), XReg(rn, true, true));
    return true;
  }
  if ((inst & 0x1f000000u) == 0x11000000u) {
    bool sf = (inst >> 31) != 0;
    bool sub = (inst >> 30) & 1;
    bool set_flags = (inst >> 29) & 1;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int imm = (inst >> 10) & 0xfff;
    if (((inst >> 22) & 1) != 0) {
      imm <<= 12;
    }
    const char* op = sub ? (set_flags ? "subs" : "sub")
                         : (set_flags ? "adds" : "add");
    if (set_flags && rd == 31) {
      op = sub ? "cmp" : "cmn";
      DAsmFormat(out, "%s %s, #%d", op, XReg(rn, sf, true), imm);
    } else {
      DAsmFormat(out, "%s %s, %s, #%d", op, XReg(rd, sf, true),
                 XReg(rn, sf, true), imm);
    }
    return true;
  }
  if ((inst & 0x1f800000u) == 0x12800000u) {
    bool sf = (inst >> 31) != 0;
    int opc = (inst >> 29) & 3;
    int hw = (inst >> 21) & 3;
    int imm = (inst >> 5) & 0xffff;
    int rd = inst & 0x1f;
    const char* op = opc == 0 ? "movn" : (opc == 2 ? "movz" : "movk");
    DAsmFormat(out, "%s %s, #0x%x, lsl #%d", op, XReg(rd, sf, false), imm,
               hw * 16);
    return true;
  }
  if ((inst & 0x1f200000u) == 0x0b200000u) {
    bool sf = (inst >> 31) != 0;
    bool sub = (inst >> 30) & 1;
    bool set_flags = (inst >> 29) & 1;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rm = (inst >> 16) & 0x1f;
    int option = (inst >> 13) & 7;
    int amount = (inst >> 10) & 7;
    static const char* extends[] = {"uxtb", "uxth", "uxtw", "uxtx",
                                    "sxtb", "sxth", "sxtw", "sxtx"};
    bool rm64 = option == 3 || option == 7;
    const char* op = sub ? (set_flags ? "subs" : "sub")
                         : (set_flags ? "adds" : "add");
    if (set_flags && rd == 31) {
      if (amount == 0) {
        DAsmFormat(out, "%s %s, %s, %s", sub ? "cmp" : "cmn",
                   XReg(rn, sf, true), XReg(rm, rm64, false), extends[option]);
      } else {
        DAsmFormat(out, "%s %s, %s, %s #%d", sub ? "cmp" : "cmn",
                   XReg(rn, sf, true), XReg(rm, rm64, false), extends[option],
                   amount);
      }
    } else if (amount == 0) {
      DAsmFormat(out, "%s %s, %s, %s, %s", op, XReg(rd, sf, !set_flags),
                 XReg(rn, sf, true), XReg(rm, rm64, false), extends[option]);
    } else {
      DAsmFormat(out, "%s %s, %s, %s, %s #%d", op, XReg(rd, sf, !set_flags),
                 XReg(rn, sf, true), XReg(rm, rm64, false), extends[option],
                 amount);
    }
    return true;
  }
  if ((inst & 0x1f200000u) == 0x0b000000u) {
    bool sf = (inst >> 31) != 0;
    bool sub = (inst >> 30) & 1;
    bool set_flags = (inst >> 29) & 1;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rm = (inst >> 16) & 0x1f;
    int shift = (inst >> 22) & 3;
    int amount = (inst >> 10) & 0x3f;
    static const char* shifts[] = {"lsl", "lsr", "asr", "ror"};
    const char* op = sub ? (set_flags ? "subs" : "sub")
                         : (set_flags ? "adds" : "add");
    if (set_flags && rd == 31) {
      DAsmFormat(out, "%s %s, %s, %s #%d", sub ? "cmp" : "cmn",
                 XReg(rn, sf, false), XReg(rm, sf, false), shifts[shift],
                 amount);
    } else {
      DAsmFormat(out, "%s %s, %s, %s, %s #%d", op,
                 XReg(rd, sf, false), XReg(rn, sf, false),
                 XReg(rm, sf, false), shifts[shift], amount);
    }
    return true;
  }
  if ((inst & 0x7fe0fc00u) == 0x1a000000u ||
      (inst & 0x7fe0fc00u) == 0x3a000000u ||
      (inst & 0x7fe0fc00u) == 0x5a000000u ||
      (inst & 0x7fe0fc00u) == 0x7a000000u) {
    bool sf = (inst >> 31) != 0;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rm = (inst >> 16) & 0x1f;
    int op = (inst >> 29) & 3;
    static const char* names[] = {"adc", "adcs", "sbc", "sbcs"};
    DAsmFormat(out, "%s %s, %s, %s", names[op], XReg(rd, sf, false),
               XReg(rn, sf, false), XReg(rm, sf, false));
    return true;
  }
  if ((inst & 0x1f000000u) == 0x0a000000u) {
    bool sf = (inst >> 31) != 0;
    int opc = (inst >> 29) & 3;
    int n = (inst >> 21) & 1;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rm = (inst >> 16) & 0x1f;
    int shift = (inst >> 22) & 3;
    int amount = (inst >> 10) & 0x3f;
    static const char* shifts[] = {"lsl", "lsr", "asr", "ror"};
    const char* base[] = {"and", "orr", "eor", "ands"};
    const char* op = base[opc];
    if (n && opc == 0) op = "bic";
    if (n && opc == 1) op = "orn";
    if (n && opc == 2) op = "eon";
    if (n && opc == 3) op = "bics";
    if (shift != 0 || amount != 0) {
      DAsmFormat(out, "%s %s, %s, %s, %s #%d", op, XReg(rd, sf, false),
                 XReg(rn, sf, false), XReg(rm, sf, false), shifts[shift],
                 amount);
    } else {
      DAsmFormat(out, "%s %s, %s, %s", op, XReg(rd, sf, false),
                 XReg(rn, sf, false), XReg(rm, sf, false));
    }
    return true;
  }
  if ((inst & 0x1f800000u) == 0x13000000u && ((inst >> 29) & 3) != 3) {
    bool sf = (inst >> 31) != 0;
    int opc = (inst >> 29) & 3;
    int immr = (inst >> 16) & 0x3f;
    int imms = (inst >> 10) & 0x3f;
    int rn = (inst >> 5) & 0x1f;
    int rd = inst & 0x1f;
    // Print the preferred alias, as the architecture manual and objdump do.
    int width = sf ? 64 : 32;
    if (opc != 1 && imms == width - 1) {
      DAsmFormat(out, "%s %s, %s, #%d", opc == 0 ? "asr" : "lsr",
                 XReg(rd, sf, false), XReg(rn, sf, false), immr);
      return true;
    }
    if (opc == 2 && imms + 1 == immr) {
      DAsmFormat(out, "lsl %s, %s, #%d", XReg(rd, sf, false),
                 XReg(rn, sf, false), width - 1 - imms);
      return true;
    }
    if (imms < immr) {
      static const char* insert[] = {"sbfiz", "bfi", "ubfiz"};
      DAsmFormat(out, "%s %s, %s, #%d, #%d", insert[opc], XReg(rd, sf, false),
                 XReg(rn, sf, false), (width - immr) & (width - 1), imms + 1);
      return true;
    }
    if (opc != 1 && immr == 0 && (imms == 7 || imms == 15 || imms == 31) &&
        (opc == 0 ? (imms != 31 || sf) : !sf && imms != 31)) {
      static const char suffix[] = {'b', 'h', 'w'};
      DAsmFormat(out, "%cxt%c %s, %s", opc == 0 ? 's' : 'u',
                 suffix[imms == 7 ? 0 : imms == 15 ? 1 : 2],
                 XReg(rd, sf, false), XReg(rn, false, false));
      return true;
    }
    static const char* extract[] = {"sbfx", "bfxil", "ubfx"};
    DAsmFormat(out, "%s %s, %s, #%d, #%d", extract[opc], XReg(rd, sf, false),
               XReg(rn, sf, false), immr, imms - immr + 1);
    return true;
  }
  if ((inst & 0x1f800000u) == 0x12000000u) {
    bool sf = (inst >> 31) != 0;
    int opc = (inst >> 29) & 3;
    int n = (inst >> 22) & 1;
    int immr = (inst >> 16) & 0x3f;
    int imms = (inst >> 10) & 0x3f;
    int rn = (inst >> 5) & 0x1f;
    int rd = inst & 0x1f;
    static const char* names[] = {"and", "orr", "eor", "ands"};
    uint64_t value = 0;
    if (!DecodeLogicalImmediate(n, immr, imms, sf, &value)) {
      DAsmUnknownInstruction(out, ".word 0x%08" PRIx64, inst);
      return true;
    }
    DAsmFormat(out, "%s %s, %s, #0x%" PRIx64, names[opc],
               XReg(rd, sf, false), XReg(rn, sf, false), value);
    return true;
  }
  if ((inst & 0x1fe00000u) == 0x1a800000u) {
    bool sf = (inst >> 31) != 0;
    int op = (inst >> 30) & 1;
    int rm = (inst >> 16) & 0x1f;
    int cond = (inst >> 12) & 0xf;
    int op2 = (inst >> 10) & 1;
    int rn = (inst >> 5) & 0x1f;
    int rd = inst & 0x1f;
    if (rn == 31 && rm == 31 && op == 0 && op2 == 1) {
      DAsmFormat(out, "cset %s, %s", XReg(rd, sf, false),
                 InvertedCondName(cond));
    } else if (rn == 31 && rm == 31 && op == 1 && op2 == 0) {
      DAsmFormat(out, "csetm %s, %s", XReg(rd, sf, false),
                 InvertedCondName(cond));
    } else {
      const char* name = op == 0 ? (op2 == 0 ? "csel" : "csinc")
                                 : (op2 == 0 ? "csinv" : "csneg");
      DAsmFormat(out, "%s %s, %s, %s, %s", name, XReg(rd, sf, false),
                 XReg(rn, sf, false), XReg(rm, sf, false), CondName(cond));
    }
    return true;
  }
  if ((inst & 0x3e000000u) == 0x28000000u &&
      ((inst >> 26) & 1) == 0) {
    int opc = (inst >> 30) & 3;
    int mode = (inst >> 23) & 3;
    bool load = ((inst >> 22) & 1) != 0;
    int imm7 = (int)DAsmSignExtend((inst >> 15) & 0x7f, 7);
    int rt2 = (inst >> 10) & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rt = inst & 0x1f;
    bool is_64 = opc == 2;
    bool reg_width_64 = is_64 || (load && opc == 1);
    int scale = is_64 ? 8 : 4;
    const char* op = load ? (opc == 1 ? "ldpsw" : "ldp") : "stp";
    if (opc != 3 && mode >= 1) {
      if (mode == 1) {
        DAsmFormat(out, "%s %s, %s, [%s], #%d", op,
                   XReg(rt, reg_width_64, false),
                   XReg(rt2, reg_width_64, false), XReg(rn, true, true),
                   imm7 * scale);
      } else {
        DAsmFormat(out, "%s %s, %s, [%s, #%d]%s", op,
                   XReg(rt, reg_width_64, false),
                   XReg(rt2, reg_width_64, false), XReg(rn, true, true),
                   imm7 * scale, mode == 3 ? "!" : "");
      }
      return true;
    }
  }
  if (DisassembleLoadStoreRegister(inst, address, out)) {
    return true;
  }
  if ((inst & 0x7fe00000u) == 0x1ac00000u) {
    bool sf = (inst >> 31) != 0;
    int rm = (inst >> 16) & 0x1f;
    int op = (inst >> 10) & 0x3f;
    int rn = (inst >> 5) & 0x1f;
    int rd = inst & 0x1f;
    const char* name = NULL;
    if (op == 2) name = "udiv";
    if (op == 3) name = "sdiv";
    if (op == 8) name = "lslv";
    if (op == 9) name = "lsrv";
    if (op == 10) name = "asrv";
    if (op == 11) name = "rorv";
    if (op >= 16 && op <= 23) {
      /* CRC32 / CRC32C: Rd/Rn are W; Rm is X iff sz==3; sf must match. */
      int sz = op & 3;
      if ((sz == 3) == sf) {
        static const char* const crc_names[] = {
            "crc32b",  "crc32h",  "crc32w",  "crc32x",
            "crc32cb", "crc32ch", "crc32cw", "crc32cx"};
        DAsmFormat(out, "%s %s, %s, %s", crc_names[op - 16],
                   XReg(rd, false, false), XReg(rn, false, false),
                   XReg(rm, sz == 3, false));
        return true;
      }
    }
    if (name != NULL) {
      DAsmFormat(out, "%s %s, %s, %s", name, XReg(rd, sf, false),
                 XReg(rn, sf, false), XReg(rm, sf, false));
      return true;
    }
  }
  if ((inst & 0x7fff0000u) == 0x5ac00000u) {
    bool sf = (inst >> 31) != 0;
    int op = (inst >> 10) & 0x3f;
    int rn = (inst >> 5) & 0x1f;
    int rd = inst & 0x1f;
    const char* name = NULL;
    if (op == 0) name = "rbit";
    if (op == 1) name = "rev16";
    if (op == 2) name = sf ? "rev32" : "rev";
    if (op == 3 && sf) name = "rev";
    if (op == 4) name = "clz";
    if (op == 5) name = "cls";
    if (name != NULL) {
      DAsmFormat(out, "%s %s, %s", name, XReg(rd, sf, false),
                 XReg(rn, sf, false));
      return true;
    }
  }
  if ((inst & 0xffe0001cu) == 0xd4000000u) {
    unsigned op = inst & 3u;
    unsigned imm = (inst >> 5) & 0xffffu;
    if (op == 1u) {
      DAsmFormat(out, "svc #%u", imm);
      return true;
    }
    if (op == 2u) {
      DAsmFormat(out, "hvc #%u", imm);
      return true;
    }
    if (op == 3u) {
      DAsmFormat(out, "smc #%u", imm);
      return true;
    }
  }
  if ((inst & 0x1f000000u) == 0x1b000000u) {
    bool sf = (inst >> 31) != 0;
    int op54 = (inst >> 21) & 7;
    int rm = (inst >> 16) & 0x1f;
    int o0 = (inst >> 15) & 1;
    int ra = (inst >> 10) & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rd = inst & 0x1f;
    if (op54 == 0) {
      if (ra == 31) {
        DAsmFormat(out, "%s %s, %s, %s", o0 ? "mneg" : "mul",
                   XReg(rd, sf, false), XReg(rn, sf, false),
                   XReg(rm, sf, false));
      } else {
        DAsmFormat(out, "%s %s, %s, %s, %s", o0 ? "msub" : "madd",
                   XReg(rd, sf, false), XReg(rn, sf, false),
                   XReg(rm, sf, false), XReg(ra, sf, false));
      }
      return true;
    }
    if (sf && ra == 31 && (op54 == 1 || op54 == 5)) {
      DAsmFormat(out, "%s %s, %s, %s", op54 == 1 ? "smull" : "umull",
                 XReg(rd, true, false), XReg(rn, false, false),
                 XReg(rm, false, false));
      return true;
    }
    if (sf && ra == 31 && (op54 == 2 || op54 == 6)) {
      DAsmFormat(out, "%s %s, %s, %s", op54 == 2 ? "smulh" : "umulh",
                 XReg(rd, true, false), XReg(rn, true, false),
                 XReg(rm, true, false));
      return true;
    }
  }
  if ((inst & 0x1f000000u) == 0x1e000000u) {
    int type = (inst >> 22) & 3;
    int opcode = (inst >> 10) & 0x3f;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    int rm = (inst >> 16) & 0x1f;
    const char* op = NULL;
    if (opcode == 2) op = "fmul";
    if (opcode == 6) op = "fdiv";
    if (opcode == 10) op = "fadd";
    if (opcode == 14) op = "fsub";
    if (opcode == 18) op = "fmax";
    if (opcode == 22) op = "fmin";
    if (op != NULL) {
      DAsmFormat(out, "%s %s, %s, %s", op, VReg(rd, type == 1 ? 8 : 4),
                 VReg(rn, type == 1 ? 8 : 4), VReg(rm, type == 1 ? 8 : 4));
      return true;
    }
  }
  if ((inst & 0xfffffc00u) == 0x9e670000u ||
      (inst & 0xfffffc00u) == 0x1e270000u) {
    bool width64 = (inst & 0x80000000u) != 0;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    DAsmFormat(out, "fmov %s, %s", VReg(rd, width64 ? 8 : 4),
               XReg(rn, width64, false));
    return true;
  }
  if ((inst & 0xfffffc00u) == 0x9e660000u ||
      (inst & 0xfffffc00u) == 0x1e260000u) {
    bool width64 = (inst & 0x80000000u) != 0;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    DAsmFormat(out, "fmov %s, %s", XReg(rd, width64, false),
               VReg(rn, width64 ? 8 : 4));
    return true;
  }
  if ((inst & 0xffbffc00u) == 0x1e204000u) {
    bool width64 = ((inst >> 22) & 1) != 0;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    DAsmFormat(out, "fmov %s, %s", VReg(rd, width64 ? 8 : 4),
               VReg(rn, width64 ? 8 : 4));
    return true;
  }
  if ((inst & 0xffbffc00u) == 0x1e214000u) {
    bool width64 = ((inst >> 22) & 1) != 0;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    DAsmFormat(out, "fneg %s, %s", VReg(rd, width64 ? 8 : 4),
               VReg(rn, width64 ? 8 : 4));
    return true;
  }
  if ((inst & 0xffa0fc1fu) == 0x1e202000u) {
    bool width64 = ((inst >> 22) & 1) != 0;
    int rn = (inst >> 5) & 0x1f;
    int rm = (inst >> 16) & 0x1f;
    DAsmFormat(out, "fcmp %s, %s", VReg(rn, width64 ? 8 : 4),
               VReg(rm, width64 ? 8 : 4));
    return true;
  }
  if ((inst & 0x7f22fc00u) == 0x1e200000u) {
    bool int64 = (inst >> 31) != 0;
    bool fp64 = ((inst >> 22) & 1) != 0;
    // Bits 20:19 are the rounding mode and bits 18:16 the operation: 0 and 1
    // round by the mode (signed and unsigned), 4 and 5 round to nearest with
    // ties away (only in mode 0).
    int rmode = (inst >> 19) & 3;
    int opcode = (inst >> 16) & 7;
    bool unsigned_convert = (opcode & 1) != 0;
    static const char* const by_mode[4][2] = {
        {"fcvtns", "fcvtnu"},
        {"fcvtps", "fcvtpu"},
        {"fcvtms", "fcvtmu"},
        {"fcvtzs", "fcvtzu"},
    };
    const char* name = NULL;
    if (opcode == 0 || opcode == 1) {
      name = by_mode[rmode][unsigned_convert ? 1 : 0];
    } else if (rmode == 0 && opcode == 4) {
      name = "fcvtas";
    } else if (rmode == 0 && opcode == 5) {
      name = "fcvtau";
    }
    if (name == NULL) {
      DAsmUnknownInstruction(out, ".word 0x%08" PRIx64, inst);
      return true;
    }
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    DAsmFormat(out, "%s %s, %s", name, XReg(rd, int64, false),
               VReg(rn, fp64 ? 8 : 4));
    return true;
  }
  if ((inst & 0x7f22fc00u) == 0x1e220000u) {
    bool int64 = (inst >> 31) != 0;
    bool fp64 = ((inst >> 22) & 1) != 0;
    bool unsigned_convert = ((inst >> 16) & 1) != 0;
    int rd = inst & 0x1f;
    int rn = (inst >> 5) & 0x1f;
    DAsmFormat(out, "%s %s, %s", unsigned_convert ? "ucvtf" : "scvtf",
               VReg(rd, fp64 ? 8 : 4), XReg(rn, int64, false));
    return true;
  }

  if (DisassembleHint(inst, out)) {
    return true;
  }

  DAsmUnknownInstruction(out, ".word 0x%08" PRIx64, inst);
  return true;
}
