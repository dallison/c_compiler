//
//  g->_codegen.c
//  c_compiler
//
//  Created by David Allison on 7/20/22.
//  Copyright © 2022 David Allison. All rights reserved.
//

#include "aarch64_codegen.h"
#include "aarch64_emitter.h"
#include "aarch64_optimize.h"
#include <assert.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include "compiler.h"
#include "debug.h"
#include "member_pointer.h"
#include "type_special_member.h"

#include "target_basic_block.h"
#include "target_debug_ranges.h"

static void LowerVariables(AARCH64Generator* g, Generator* gen);
static bool StrictAlign(void);
static bool NeedsByteAccess(AARCH64Generator* g, IRNode* mem_node,
                            IRNode* addr_node, AARCH64Opcode opcode, int size);
static TargetInstruction* LoadSmallAggregate(AARCH64Generator* g,
                                             TargetInstruction* addr,
                                             size_t size);

static void Trap() {}
static void TrapLower(String* name) {
  if (StringEqual(name, "")) {
    Trap();
  }
}

const char* AARCH64OpcodeName(int op) {
  switch (op) {
  case AARCH64_OP(save): return "save";
  case AARCH64_OP(restore): return "restore";

  case AARCH64_OP(symbol): return "symbol";   // Static symbol.
  case AARCH64_OP(literal): return "literal";  // String literal.
  case AARCH64_OP(tmp): return "tmp";

  // Constants.
  case AARCH64_OP(const8): return "const8";
  case AARCH64_OP(const16): return "const16";
  case AARCH64_OP(const32): return "const32";
  case AARCH64_OP(const64): return "const64";
  case AARCH64_OP(constf): return "constf";
  case AARCH64_OP(constd): return "constd";

  case AARCH64_OP(mv): return "mv";
  case AARCH64_OP(fmv_s): return "fmv_s";
  case AARCH64_OP(fmv_d): return "fmv_d";

  case AARCH64_OP(movc): return "movc";
  case AARCH64_OP(movfc): return "movfc";
  case AARCH64_OP(movdc): return "movdc";
  case AARCH64_OP(movxc): return "movxc";

  case AARCH64_OP(ret): return "ret";

  case AARCH64_OP(label): return "label";

  case AARCH64_OP(fp): return "fp";  // Frame pointer pseudo operation.
  case AARCH64_OP(sp): return "sp";  // Stack pointer pseudo operation.
  case AARCH64_OP(tp): return "tp";  // Thread pointer pseudo operation.

  // Function result registers.
  case AARCH64_OP(resulti): return "resulti";
  case AARCH64_OP(resulti1): return "resulti1";
  case AARCH64_OP(resultf): return "resultf";
  case AARCH64_OP(resultd): return "resultd";

  case AARCH64_OP(structreturn): return "structreturn";  // Struct return address.

  case AARCH64_OP(asm): return "asm";

  case AARCH64_OP(loc): return "loc";
  case AARCH64_OP(named_label): return "named_label";
  case AARCH64_OP(ivarreg): return "ivarreg";
  case AARCH64_OP(fvarreg): return "fvarreg";
  
  // End of TargetOpcode enumeration.

  // Now follow the actual AARCH64v8 64 instruction directly from the
  // specifications.

  case AARCH64_OP(adc): return "adc";
  case AARCH64_OP(add): return "add";
  case AARCH64_OP(adcs): return "adcs";
  case AARCH64_OP(adds): return "adds";
  case AARCH64_OP(adr): return "adr";
  case AARCH64_OP(adrp): return "adrp";
  case AARCH64_OP(gotaddr): return "gotaddr";
  case AARCH64_OP(tlsgd): return "tlsgd";
  case AARCH64_OP(cmn): return "cmn";
  case AARCH64_OP(cmp): return "cmp";
  case AARCH64_OP(madd): return "madd";
  case AARCH64_OP(mneg): return "mneg";
  case AARCH64_OP(msub): return "msub";
  case AARCH64_OP(mul): return "mul";
  case AARCH64_OP(neg): return "neg";
  case AARCH64_OP(ngc): return "ngc";
  case AARCH64_OP(sbc): return "sbc";
  case AARCH64_OP(negs): return "negs";
  case AARCH64_OP(ngcs): return "ngcs";
  case AARCH64_OP(sbcs): return "sbcs";
    case AARCH64_OP(sdiv): return "sdiv";
    case AARCH64_OP(smod): return "smod";
  case AARCH64_OP(smaddl): return "smaddl";
  case AARCH64_OP(smnegl): return "smnegl";
  case AARCH64_OP(smsubl): return "smsubl";
  case AARCH64_OP(smulh): return "smulh";
  case AARCH64_OP(smull): return "smull";
  case AARCH64_OP(sub): return "sub";
  case AARCH64_OP(subs): return "subs";
    case AARCH64_OP(udiv): return "udiv";
    case AARCH64_OP(umod): return "umod";
  case AARCH64_OP(umaddl): return "umaddl";
  case AARCH64_OP(umnegl): return "umnegl";
  case AARCH64_OP(umsubl): return "umsubl";
  case AARCH64_OP(umulh): return "umulh";
    case AARCH64_OP(umull): return "umull";
    case AARCH64_OP(eor): return "eor";

  case AARCH64_OP(bfi): return "bfi";
  case AARCH64_OP(bfxil): return "bfxil";
  case AARCH64_OP(cls): return "cls";
  case AARCH64_OP(clz): return "clz";
  case AARCH64_OP(extr): return "extr";
  case AARCH64_OP(rbit): return "rbit";
  case AARCH64_OP(rev): return "rev";
  case AARCH64_OP(rev16): return "rev16";
  case AARCH64_OP(rev32): return "rev32";
  case AARCH64_OP(sbfiz): return "sbfiz";
  case AARCH64_OP(ubfiz): return "ubfiz";
  case AARCH64_OP(sbfx): return "sbfx";
  case AARCH64_OP(ubfx): return "ubfx";
  case AARCH64_OP(sbxt): return "sbxt";
  case AARCH64_OP(sbxtb): return "sbxtb";
  case AARCH64_OP(sbxth): return "sbxth";
  case AARCH64_OP(ubxt): return "ubxt";
  case AARCH64_OP(ubxtb): return "ubxtb";
  case AARCH64_OP(ubxth): return "ubxth";
  case AARCH64_OP(sxtb): return "sxtb";
  case AARCH64_OP(sxth): return "sxth";
  case AARCH64_OP(sxtw): return "sxtw";

  case AARCH64_OP(and): return "and";
  case AARCH64_OP(ands): return "ands";
  case AARCH64_OP(asr): return "asr";
  case AARCH64_OP(asrv): return "asrv";
  case AARCH64_OP(bic): return "bic";
  case AARCH64_OP(bics): return "bics";
  case AARCH64_OP(eon): return "eon";
  case AARCH64_OP(eons): return "eons";
  case AARCH64_OP(lsl): return "lsl";
  case AARCH64_OP(lslv): return "lslv";
  case AARCH64_OP(lsr): return "lsr";
  case AARCH64_OP(lsrv): return "lsrv";
  case AARCH64_OP(mov): return "mov";
  case AARCH64_OP(movk): return "movk";
  case AARCH64_OP(movn): return "movn";
  case AARCH64_OP(movz): return "movz";
  case AARCH64_OP(mvn): return "mvn";
  case AARCH64_OP(orn): return "orn";
  case AARCH64_OP(orr): return "orr";
  case AARCH64_OP(ror): return "ror";
  case AARCH64_OP(rorv): return "rorv";
  case AARCH64_OP(tst): return "tst";

  case AARCH64_OP(b): return "b";
  case AARCH64_OP(bl): return "bl";
  case AARCH64_OP(blr): return "blr";
  case AARCH64_OP(br): return "br";
  case AARCH64_OP(cbnz): return "cbnz";
  case AARCH64_OP(cbz): return "cbz";
  case AARCH64_OP(tbnz): return "tbnz";
  case AARCH64_OP(tbz): return "tbz";
  
    case AARCH64_OP(eq): return "eq";
    case AARCH64_OP(ne): return "ne";
    case AARCH64_OP(cs): return "cs";
    case AARCH64_OP(hs): return "hs";
    case AARCH64_OP(cc): return "cc";
    case AARCH64_OP(lo): return "lo";
    case AARCH64_OP(mi): return "mi";
    case AARCH64_OP(pl): return "pl";
    case AARCH64_OP(vs): return "vs";
    case AARCH64_OP(vc): return "vc";
    case AARCH64_OP(hi): return "hi";
    case AARCH64_OP(ls): return "ls";
    case AARCH64_OP(ge): return "ge";
    case AARCH64_OP(lt): return "lt";
    case AARCH64_OP(gt): return "gt";
    case AARCH64_OP(le): return "le";
    case AARCH64_OP(al): return "al";
      
  case AARCH64_OP(ccmn): return "ccmn";
  case AARCH64_OP(ccmp): return "ccmp";
  case AARCH64_OP(cinc): return "cinc";
  case AARCH64_OP(cinv): return "cinv";
  case AARCH64_OP(cneg): return "cneg";
  case AARCH64_OP(csel): return "csel";
  case AARCH64_OP(cset): return "cset";
  case AARCH64_OP(csetm): return "csetm";
  case AARCH64_OP(csinc): return "csinc";
  case AARCH64_OP(csinv): return "csinv";
  case AARCH64_OP(csneg): return "csneg";
  
  case AARCH64_OP(ldp): return "ldp";
  case AARCH64_OP(ldpsw): return "ldpsw";
  case AARCH64_OP(ldr): return "ldr";
  case AARCH64_OP(ldur): return "ldur";
  case AARCH64_OP(ldrb): return "ldrb";
  case AARCH64_OP(ldrh): return "ldrh";
  case AARCH64_OP(ldurb): return "ldurb";
  case AARCH64_OP(ldurh): return "ldurh";
  case AARCH64_OP(ldrsb): return "ldrsb";
  case AARCH64_OP(ldrsh): return "ldrsh";
  case AARCH64_OP(ldursb): return "ldursb";
  case AARCH64_OP(ldursh): return "ldursh";
  case AARCH64_OP(ldursw): return "ldursw";
  case AARCH64_OP(prfm): return "prfm";
  case AARCH64_OP(stp): return "stp";
  case AARCH64_OP(str): return "str";
  case AARCH64_OP(stur): return "stur";
  case AARCH64_OP(strb): return "strb";
  case AARCH64_OP(strh): return "strh";
  case AARCH64_OP(sturb): return "sturb";
  case AARCH64_OP(sturh): return "sturh";

  case AARCH64_OP(ldxr): return "ldxr";
  case AARCH64_OP(ldaxr): return "ldaxr";
  case AARCH64_OP(stxr): return "stxr";
  case AARCH64_OP(stlxr): return "stlxr";
  case AARCH64_OP(ldar): return "ldar";
  case AARCH64_OP(stlr): return "stlr";
  case AARCH64_OP(dmb): return "dmb";
  case AARCH64_OP(clrex): return "clrex";

  case AARCH64_OP(atomic_load): return "atomic_load";
  case AARCH64_OP(atomic_store): return "atomic_store";
  case AARCH64_OP(atomic_fetch_add): return "atomic_fetch_add";
  case AARCH64_OP(atomic_fetch_sub): return "atomic_fetch_sub";
  case AARCH64_OP(atomic_add_fetch): return "atomic_add_fetch";
  case AARCH64_OP(atomic_sub_fetch): return "atomic_sub_fetch";
  case AARCH64_OP(atomic_exchange): return "atomic_exchange";
  case AARCH64_OP(atomic_compare_exchange_bool):
    return "atomic_compare_exchange_bool";
  case AARCH64_OP(atomic_compare_exchange_val):
    return "atomic_compare_exchange_val";
  case AARCH64_OP(atomic_compare_exchange_n):
    return "atomic_compare_exchange_n";
  case AARCH64_OP(atomic_fence): return "atomic_fence";

  case AARCH64_OP(fldr): return "fldr";
  case AARCH64_OP(fstr): return "fstr";
  case AARCH64_OP(fadd): return "fadd";
  case AARCH64_OP(fsub): return "fsub";
  case AARCH64_OP(fmul): return "fmul";
  case AARCH64_OP(fdiv): return "fdiv";
  case AARCH64_OP(fsqrt): return "fsqrt";
  case AARCH64_OP(fmin): return "fmin";
  case AARCH64_OP(fmax): return "fmax";
  case AARCH64_OP(fcvtns): return "fcvtns";
  case AARCH64_OP(fcvtnu): return "fcvtnu";
  case AARCH64_OP(fcvtzs): return "fcvtzs";
  case AARCH64_OP(fcvtzu): return "fcvtzu";
    case AARCH64_OP(fcvtsd): return "fcvtsd";
    case AARCH64_OP(fcvtds): return "fcvtds";
  case AARCH64_OP(fmov): return "fmov";
  case AARCH64_OP(fcmp): return "fcmp";
  case AARCH64_OP(scvtf): return "scvtf";
  case AARCH64_OP(ucvtf): return "ucvtf";
    case AARCH64_OP(fneg): return "fneg";
    case AARCH64_OP(fcvt): return "fcvt";
    case AARCH64_OP(vadd): return "vadd";
    case AARCH64_OP(vsub): return "vsub";
    case AARCH64_OP(vand): return "vand";
    case AARCH64_OP(vorr): return "vorr";
    case AARCH64_OP(veor): return "veor";
    case AARCH64_OP(vcmeq): return "vcmeq";
    case AARCH64_OP(vcmgt): return "vcmgt";
    case AARCH64_OP(vcmge): return "vcmge";
    case AARCH64_OP(vcmhi): return "vcmhi";
    case AARCH64_OP(vcmhs): return "vcmhs";
    case AARCH64_OP(vfadd): return "vfadd";
    case AARCH64_OP(vfsub): return "vfsub";
    case AARCH64_OP(vfmul): return "vfmul";
    case AARCH64_OP(vfdiv): return "vfdiv";

  case AARCH64_OP(xxx): return "xxx";
    case AARCH64_OP(not): return "not";
    case AARCH64_OP(nop): return "nop";

    case AARCH64_OP(oplsl): return "oplsl";

  case AARCH64_OP(nrvoval): return "nrvoval";
  
  // Argument Registers
  // int
  case AARCH64_OP(r0): return "r0";
  case AARCH64_OP(r1): return "r1";
  case AARCH64_OP(r2): return "r2";
  case AARCH64_OP(r3): return "r3";
  case AARCH64_OP(r4): return "r4";
  case AARCH64_OP(r5): return "r5";
  case AARCH64_OP(r6): return "r6";
    case AARCH64_OP(r7): return "r7";
    case AARCH64_OP(r8): return "r8";
    case AARCH64_OP(r9): return "r9";

  case AARCH64_OP(d0): return "d0";
  case AARCH64_OP(d1): return "d1";
  case AARCH64_OP(d2): return "d2";
  case AARCH64_OP(d3): return "d3";
  case AARCH64_OP(d4): return "d4";
  case AARCH64_OP(d5): return "d5";
  case AARCH64_OP(d6): return "d6";
  case AARCH64_OP(d7): return "d7";

  case AARCH64_OP(zr): return "zr";
  case AARCH64_OP(lr): return "lr";
  case AARCH64_OP(xr): return "xr";

  case AARCH64_OP(regarg): return "regarg";  // Holder for reg args.
  
  // Spill and reload.
  case AARCH64_OP(spill): return "spill";
  case AARCH64_OP(reload): return "reload";
    default: return "unknown AARCH64 instruction";
  }
}

bool AARCH64IsExpression(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(label):
    case AARCH64_OP(asm):
    case AARCH64_OP(b):
    case AARCH64_OP(bl):
    case AARCH64_OP(blr):
    case AARCH64_OP(br):
    case AARCH64_OP(cbnz):
    case AARCH64_OP(cbz):
    case AARCH64_OP(tbnz):
    case AARCH64_OP(tbz):
    case AARCH64_OP(ret):
    case AARCH64_OP(save):
    case AARCH64_OP(restore):
    case AARCH64_OP(stp):
    case AARCH64_OP(str):
    case AARCH64_OP(stur):
    case AARCH64_OP(strb):
    case AARCH64_OP(strh):
    case AARCH64_OP(sturb):
    case AARCH64_OP(sturh):
    case AARCH64_OP(stlr):
    case AARCH64_OP(dmb):
    case AARCH64_OP(clrex):
    case AARCH64_OP(atomic_store):
    case AARCH64_OP(atomic_fence):
    case AARCH64_OP(loc):
    case AARCH64_OP(named_label):
    case AARCH64_OP(regarg):
    case AARCH64_OP(nrvoval):
    case AARCH64_OP(symbol):
    case AARCH64_OP(spill):
    case AARCH64_OP(eq):
    case AARCH64_OP(ne):
    case AARCH64_OP(cs):
    case AARCH64_OP(hs):
    case AARCH64_OP(cc):
    case AARCH64_OP(lo):
    case AARCH64_OP(mi):
    case AARCH64_OP(pl):
    case AARCH64_OP(vs):
    case AARCH64_OP(vc):
    case AARCH64_OP(hi):
    case AARCH64_OP(ls):
    case AARCH64_OP(ge):
    case AARCH64_OP(lt):
    case AARCH64_OP(gt):
    case AARCH64_OP(le):
    case AARCH64_OP(al):
    case AARCH64_OP(oplsl):
      return false;
    default:
      return !AARCH64IsFixedRegister(inst) && !AARCH64IsConst(inst);
  }
}

bool AARCH64GeneratesOutput(TargetInstruction* inst) {
  if (AARCH64IsFixedRegister(inst)) {
    return false;
  }
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(ivarreg):
    case AARCH64_OP(fvarreg):
    case AARCH64_OP(resulti):
    case AARCH64_OP(resulti1):
    case AARCH64_OP(resultf):
    case AARCH64_OP(resultd):
      return false;
    default:
      return AARCH64IsExpression(inst) && !AARCH64IsSymbol(inst) && !AARCH64IsConst(inst);
  }
}

bool AARCH64IsLoad(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(ldp):
    case AARCH64_OP(ldpsw):
    case AARCH64_OP(ldr):
    case AARCH64_OP(ldur):
    case AARCH64_OP(ldrb):
    case AARCH64_OP(ldrh):
    case AARCH64_OP(ldurb):
    case AARCH64_OP(ldurh):
    case AARCH64_OP(ldrsb):
    case AARCH64_OP(ldrsh):
    case AARCH64_OP(ldursb):
    case AARCH64_OP(ldursh):
    case AARCH64_OP(ldursw):
      return true;
    default:
      return false;
  }
}

// Number of low bytes outside which `inst`'s result is known to be zero, or 8
// when nothing is known.  A result routed into a destination register can be
// overwritten through it, so only plain values qualify.
static int KnownZeroExtendedBytes(TargetInstruction* inst) {
  if (inst == NULL) {
    return 8;
  }
  // cset/csetm always write 0/1; the dest-tmp check below would otherwise
  // forget that and emit a redundant uxtb on bool→int widenings.
  if ((AARCH64Opcode)inst->opcode == AARCH64_OP(cset) ||
      (AARCH64Opcode)inst->opcode == AARCH64_OP(csetm)) {
    return 1;
  }
  // A plain move preserves the source's known zero-extension (cset→mov→uxtb
  // was the remaining BBC bool widening waste).
  if (((AARCH64Opcode)inst->opcode == AARCH64_OP(mov) ||
       (AARCH64Opcode)inst->opcode == AARCH64_OP(mv)) &&
      inst->operand[0] != NULL && !TargetIsConst(inst->operand[0])) {
    return KnownZeroExtendedBytes(inst->operand[0]);
  }
  // and with 0xff / 0xffff clears the upper bytes.
  if ((AARCH64Opcode)inst->opcode == AARCH64_OP(and) &&
      inst->operand[1] != NULL && TargetIsConst(inst->operand[1])) {
    int64_t mask = TargetIntValue(inst->operand[1]);
    if (mask == 0xff) {
      return 1;
    }
    if (mask == 0xffff) {
      return 2;
    }
  }
  // Bitwise ops on two narrow values stay narrow (ldrb|ldrb → still a byte).
  if (((AARCH64Opcode)inst->opcode == AARCH64_OP(orr) ||
       (AARCH64Opcode)inst->opcode == AARCH64_OP(and) ||
       (AARCH64Opcode)inst->opcode == AARCH64_OP(eor)) &&
      inst->operand[0] != NULL && inst->operand[1] != NULL &&
      inst->operand[2] == NULL) {
    int left = KnownZeroExtendedBytes(inst->operand[0]);
    int right = KnownZeroExtendedBytes(inst->operand[1]);
    if (left < 8 && right < 8) {
      return left > right ? left : right;
    }
  }
  if (inst->dest != NULL) {
    return 8;
  }
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(zr):
    case AARCH64_OP(ldrb):
    case AARCH64_OP(ldurb):
      return 1;
    case AARCH64_OP(ldrh):
    case AARCH64_OP(ldurh):
      return 2;
    case AARCH64_OP(ivarreg): {
      // Narrow integral formals arrive caller-extended to 32 bits (Apple
      // ARM64 ABI; matches clang on Linux AArch64 too).  Skipping the
      // redundant uxtb after loadu8 of such an arg is a BBC hot-path win.
      TargetSymbol* sym = (TargetSymbol*)inst;
      if (sym->symbol != NULL && sym->symbol->flags.is_argument &&
          sym->symbol->type != NULL && TypeIsIntegral(sym->symbol->type) &&
          !TypeIsSigned(sym->symbol->type)) {
        int size = sym->symbol->type->size;
        if (size > 0 && size < 4) {
          return size;
        }
      }
      return 8;
    }
    case AARCH64_OP(ubfx): {
      TargetInstruction* lsb = inst->operand[1];
      TargetInstruction* width = inst->operand[2];
      if (lsb != NULL && width != NULL && TargetIsConst(lsb) &&
          TargetIsConst(width) && TargetIntValue(lsb) == 0 &&
          TargetIntValue(width) > 0 && TargetIntValue(width) <= 64) {
        return (int)((TargetIntValue(width) + 7) / 8);
      }
      return 8;
    }
    default:
      return 8;
  }
}

// Whether |inst| architecturally writes a 32-bit W register (which hardware-
// zeroes bits [63:32]) without routing through a destination pseudo or an
// elidable move.
static bool ClearsUpperHalf(TargetInstruction* inst) {
  if (inst == NULL || inst->dest != NULL || !AARCH64GeneratesOutput(inst) ||
      AARCH64IsCall(inst) || AARCH64IsSignedLoad(inst) ||
      GetRegisterSize(inst) != kSize32Bit) {
    return false;
  }
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(tmp):
    case AARCH64_OP(structreturn):
    case AARCH64_OP(literal):
    case AARCH64_OP(asm):
    case AARCH64_OP(mov):
    case AARCH64_OP(mv):
    case AARCH64_OP(fmov):
    case AARCH64_OP(fmv_s):
    case AARCH64_OP(fmv_d):
    case AARCH64_OP(reload):
    case AARCH64_OP(sxtw):
      return false;
    default:
      return true;
  }
}

bool AARCH64IsSignedLoad(TargetInstruction* inst) {
  // Only the sign-extending loads leave a sign-extended value in the
  // destination register.  Plain ldr/ldur/ldrb/ldrh zero-extend (writing a
  // w-register clears the upper 32 bits), so a value loaded by them still needs
  // an explicit sign-extension when widened.
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(ldpsw):
    case AARCH64_OP(ldrsb):
    case AARCH64_OP(ldrsh):
    case AARCH64_OP(ldursb):
    case AARCH64_OP(ldursh):
    case AARCH64_OP(ldursw):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsStore(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(stp):
    case AARCH64_OP(str):
    case AARCH64_OP(stur):
    case AARCH64_OP(strb):
    case AARCH64_OP(strh):
    case AARCH64_OP(sturb):
    case AARCH64_OP(sturh):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsIntConst(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(const32):
    case AARCH64_OP(const8):
    case AARCH64_OP(const16):
    case AARCH64_OP(const64):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsConst(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(const32):
    case AARCH64_OP(const8):
    case AARCH64_OP(const16):
    case AARCH64_OP(const64):
    case AARCH64_OP(constf):
    case AARCH64_OP(constd):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsFloatingPoint(TargetInstruction* inst) {
  if ((AARCH64Opcode)inst->opcode < AARCH64_OP(fldr) ||
      (AARCH64Opcode)inst->opcode > AARCH64_OP(vcmhs)) {
    return false;
  }
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(fvarreg):
    case AARCH64_OP(constf):
    case AARCH64_OP(constd):
    case AARCH64_OP(fmv_s):
    case AARCH64_OP(fmv_d):
       return true;
    default:
      return false;
  }
}

bool AARCH64IsSymbol(TargetInstruction* inst) {
  return (AARCH64Opcode)((int)inst->opcode == (int)AARCH64_OP(symbol));
}

bool AARCH64IsCall(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(bl):
    case AARCH64_OP(blr):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsArgRegister(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(r0):
    case AARCH64_OP(r1):
    case AARCH64_OP(r2):
    case AARCH64_OP(r3):
    case AARCH64_OP(r4):
    case AARCH64_OP(r5):
    case AARCH64_OP(r6):
    case AARCH64_OP(r7):
      return true;
    default:
      return false;
  }
}
 
bool AARCH64IsVarRegister(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
  case AARCH64_OP(ivarreg):
  case AARCH64_OP(fvarreg):
      return true;
  default:
    return false;
  }
}

bool AARCH64IsFixedRegister(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(r0):
    case AARCH64_OP(r1):
    case AARCH64_OP(r2):
    case AARCH64_OP(r3):
    case AARCH64_OP(r4):
    case AARCH64_OP(r5):
    case AARCH64_OP(r6):
    case AARCH64_OP(r7):
    case AARCH64_OP(r8):
    case AARCH64_OP(fp):
    case AARCH64_OP(sp):
    case AARCH64_OP(lr):
    case AARCH64_OP(xr):
    case AARCH64_OP(zr):
    case AARCH64_OP(r9):

      // Calls always return in z0 (or fa0?).
    case AARCH64_OP(bl):
    case AARCH64_OP(blr):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsResult(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
     case AARCH64_OP(resulti):
     case AARCH64_OP(resulti1):
      case AARCH64_OP(resultf):
      case AARCH64_OP(resultd):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsBranch(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(b):
    case AARCH64_OP(br):
    case AARCH64_OP(cbz):
    case AARCH64_OP(cbnz):
    case AARCH64_OP(tbz):
    case AARCH64_OP(tbnz):
      return true;
    default:
      return false;
  }
}

bool AARCH64IsConditionalBranch(TargetInstruction* inst) {
  switch ((AARCH64Opcode)inst->opcode) {
    case AARCH64_OP(b):
      // AL condition means unconditional.
      return ((int)inst->operand[0]->opcode != (int)AARCH64_OP(al));
 
    case AARCH64_OP(br):
      return false;

    case AARCH64_OP(cbz):
    case AARCH64_OP(cbnz):
    case AARCH64_OP(tbz):
    case AARCH64_OP(tbnz):
      return true;
      
    default:
      return false;
  }
}

bool AARCH64IsSpill(TargetInstruction* inst) {
  return (AARCH64Opcode)((int)inst->opcode == (int)AARCH64_OP(spill));
}

bool AARCH64IsLabel(TargetInstruction* inst) {
  return (AARCH64Opcode)((int)inst->opcode == (int)AARCH64_OP(label));
}

bool AARCH64IsReturn(TargetInstruction* inst) {
  return (AARCH64Opcode)((int)inst->opcode == (int)AARCH64_OP(ret));
}

int64_t AARCH64IntValue(TargetInstruction* inst) {
  if (inst->opcode == (TargetOpcode)AARCH64_OP(r0)) {
    return 0;
  }
  return ((TargetConstant*)inst)->value.ivalue;
}

// Is the value small enough to be encoded in an immediate field?
// TODO: there are many sizes of immediate fields.  This is wrong->base.
bool AARCH64IsPossibleImmediate(int64_t value) {
  // Check for 12 bit signed immediate.
  if (value < 0) {
    return value >= -2048;
  }
  return value < 2048;
}

// add/sub take an unsigned 12-bit immediate, optionally shifted left by 12;
// the sign picks between add and sub.
static bool IsAddSubImmediate(int64_t value) {
  if (value == INT64_MIN) {
    return false;
  }
  uint64_t magnitude = (uint64_t)(value < 0 ? -value : value);
  return magnitude <= 0xfff ||
         ((magnitude & 0xfff) == 0 && magnitude <= 0xfff000);
}

// True when `offset` can be used directly as the immediate of a load/store.
// The unscaled forms the codegen emits for frame access (ldur/stur and the
// byte/half variants) take a *signed 9-bit* byte offset, i.e. -256..255.  This
// is much narrower than AARCH64IsPossibleImmediate (which models the 12-bit
// add/sub immediate), so it must NOT be used to decide whether a memory access
// offset is encodable: an offset such as -320 fits the 12-bit add range but is
// silently truncated to 9 bits by the assembler (-320 & 0x1ff == +192),
// redirecting the access into the caller's frame.  Anything outside this window
// must have its effective address materialized into a register first.
static bool AARCH64LoadStoreImmInRange(int32_t offset) {
  return offset >= -256 && offset <= 255;
}

// True when `value` can be represented as an AArch64 logical (bitmask)
// immediate for an operation of the given width.  Only such values may be used
// with the AND/ORR/EOR immediate forms; anything else must be materialized in a
// register.  This mirrors AARCH64EncodeLogicalImmediate in the assembler.
static bool AARCH64IsMaskRun(uint64_t v) {
  return v != 0 && ((v + 1) & v) == 0;
}
static bool AARCH64IsShiftedMaskRun(uint64_t v) {
  return v != 0 && AARCH64IsMaskRun((v - 1) | v);
}
bool AARCH64IsLogicalImmediate(int64_t value, bool is64) {
  uint64_t imm = (uint64_t)value;
  unsigned reg_size = is64 ? 64 : 32;
  if (reg_size != 64) {
    imm &= 0xffffffffULL;
  }
  uint64_t all_ones = reg_size == 64 ? ~0ULL : 0xffffffffULL;
  if (imm == 0 || imm == all_ones) {
    return false;
  }
  unsigned size = reg_size;
  do {
    size /= 2;
    uint64_t mask = (1ULL << size) - 1;
    if ((imm & mask) != ((imm >> size) & mask)) {
      size *= 2;
      break;
    }
  } while (size > 2);
  uint64_t mask = (~0ULL) >> (64 - size);
  imm &= mask;
  if (AARCH64IsShiftedMaskRun(imm)) {
    return true;
  }
  imm |= ~mask;
  return AARCH64IsShiftedMaskRun(~imm);
}

// The size of the data an instruction operates on is 32 or 64 bits.
int GetRegisterSize(TargetInstruction* inst) {
  return (inst->flags >> 16) & 3;
}

// Set instrution size with 1 == 64 bit.
TargetInstruction* SetInstructionSize(TargetInstruction* inst, int size) {
  inst->flags = (inst->flags & ~(3<<16)) | (size << 16);
  return inst;
}

static bool TypeUsesAArch64FpArgReg(TypeRecord* type);
static bool TypePassedAsAArch64Aggregate(TypeRecord* type);

// Copy size from operand.
TargetInstruction* CopyInstructionSize(TargetInstruction* inst, int op) {
  if (inst->operand[op] == NULL) {
    return inst;
  }
  inst->flags = (inst->flags & ~(3<<16)) | ((inst->operand[op]->flags & (3 << 16)));
  return inst;
}

TargetInstruction* CopyOrSetInstructionSize(IRNode* node, TargetInstruction* inst) {
  // Size the instruction by the IR node's own result type.  Copying the size
  // from operand 0 (the previous behaviour for non-leaf nodes) is wrong
  // whenever the result is wider than that operand: e.g. assembling a 64-bit
  // value by shifting a byte left by 56, or computing a pointer offset from a
  // 32-bit index.  In those cases the operation would be emitted at the narrow
  // operand width, dropping high bits or using an out-of-range shift amount.
  if (node->type != NULL) {
    int size = kSize32Bit;
    bool address_operation =
        node->opcode == IR_OP(adda) || node->opcode == IR_OP(suba) ||
        node->opcode == IR_OP(mova) || node->opcode == IR_OP(nota) ||
        node->opcode == IR_OP(addressof);
    // Struct/union-typed nodes denote an aggregate, which in this ABI is
    // referenced by address; size them as 64-bit pointers (e.g. forming
    // &local to copy a struct argument by value).  Distinct long double
    // and GNU __int128 are the same: 16-byte memory objects passed by
    // hidden pointer.
    if (address_operation || node->type->size == 8 ||
        TypeIsLong(node->type) || TypeIsLongLong(node->type) ||
        TypeIsPointerOrArray(node->type) || TypeIsFunction(node->type) ||
        TypeUsesFloat64Representation(node->type) ||
        TypeIsStructOrUnion(node->type) || TypeIsVector(node->type) ||
        TypeUsesLongDoubleRepresentation(node->type) ||
        TypeIsInt128(node->type) ||
        TypeIsMemberPointerAggregate(node->type)) {
      size = kSize64Bit;
    }
    // A 16-bit narrowing sign-extend is lsl/asr #48 in a 64-bit register.
    // Later Materialize of a parent that aliases that instruction must not
    // shrink it to 32-bit: SBFM Wd with immr=48 is not a legal encoding.
    if (size == kSize32Bit &&
        ((int)inst->opcode == (int)AARCH64_OP(lsl) ||
         (int)inst->opcode == (int)AARCH64_OP(lsr) ||
         (int)inst->opcode == (int)AARCH64_OP(asr) ||
         (int)inst->opcode == (int)AARCH64_OP(ror)) &&
        inst->operand[1] != NULL && TargetIsConst(inst->operand[1]) &&
        AARCH64IntValue(inst->operand[1]) > 31) {
      size = kSize64Bit;
    }
    // Likewise, do not shrink a 64-bit logical immediate instruction (such as
    // `and x, x, #0xffffffff` aliased by a narrowing cast to int) to 32-bit
    // when the truncated immediate is not a legal 32-bit AArch64 bitmask
    // immediate (e.g. all-ones or all-zeros at 32 bits).
    if (size == kSize32Bit && inst->operand[1] != NULL &&
        TargetIsConst(inst->operand[1])) {
      int op = (int)inst->opcode;
      bool is_logical = op == (int)AARCH64_OP(and) ||
                        op == (int)AARCH64_OP(orr) ||
                        op == (int)AARCH64_OP(eor) ||
                        op == (int)AARCH64_OP(ands) ||
                        op == (int)AARCH64_OP(tst);
      bool is_inv_logical = op == (int)AARCH64_OP(bic) ||
                            op == (int)AARCH64_OP(orn) ||
                            op == (int)AARCH64_OP(eon) ||
                            op == (int)AARCH64_OP(bics);
      if (is_logical || is_inv_logical) {
        int64_t imm = AARCH64IntValue(inst->operand[1]);
        int64_t enc_imm = is_inv_logical ? ~imm : imm;
        if (!AARCH64IsLogicalImmediate(enc_imm, false)) {
          size = kSize64Bit;
        }
      }
    }
    SetInstructionSize(inst, size);
  } else if (node->inputs.length > 0) {
    // No result type to consult; fall back to the first operand's width.
    CopyInstructionSize(inst, 0);
  } else {
    SetInstructionSize(inst, kSize32Bit);
  }
  return inst;
}

TargetInstruction* AARCH64GetBranchTarget(TargetInstruction* inst) {
  if (((int)inst->opcode == (int)AARCH64_OP(br))) {
    return inst->operand[0];
  }
  if (((int)inst->opcode == (int)AARCH64_OP(tbz)) ||
      ((int)inst->opcode == (int)AARCH64_OP(tbnz))) {
    return inst->operand[2];
  }
  return inst->operand[1];
}

bool AARCH64IsJumpableEntry(TargetInstruction* inst) {
  return inst->opcode == (TargetOpcode)AARCH64_OP(b) && ((int)inst->operand[0]->opcode == (int)AARCH64_OP(al));
}

static bool HasLoweredNode(IRNode* node) {
  return node->data.ptr != NULL;
}

static TargetVirtuals virtuals = {
  .opcode_name = AARCH64OpcodeName,
  .is_branch = AARCH64IsBranch,
  .is_call = AARCH64IsCall,
  .is_return = AARCH64IsReturn,
  .is_spill = AARCH64IsSpill,
  .is_label = AARCH64IsLabel,
  .is_floating_point = AARCH64IsFloatingPoint,
  .is_conditional_branch = AARCH64IsConditionalBranch,
  .is_fixed_register = AARCH64IsFixedRegister,
  .is_const = AARCH64IsConst,
  .is_symbol = AARCH64IsSymbol,
  .is_expression = AARCH64IsExpression,
  .is_table_entry = AARCH64IsJumpableEntry,
  .get_branch_target = AARCH64GetBranchTarget,
  .calls_may_stay_in_block = true,
};

void AARCH64GeneratorInit(AARCH64Generator* g, Generator* gen) {
  TargetGeneratorInit(&g->base, gen, &virtuals);

  g->num_int_arg_regs = 0;
  g->num_fp_arg_regs = 0;
  g->varargs_save_offset = 0;
  g->num_int_reg_vars = 0;
  g->num_fp_reg_vars = 0;
  g->struct_return_reg = -1;
  g->struct_return_spill_offset = 0;
  g->not_leaf = false;
  g->moves_sp = false;
  g->calls_move_sp = false;
  g->zero = NULL;
  g->tmp = NULL;
  g->lsl = NULL;
  g->struct_return_argument_register = NULL;

  memset(g->int_argument_registers, 0, sizeof(g->int_argument_registers));
  memset(g->fp_argument_registers, 0, sizeof(g->fp_argument_registers));
  VectorInit(&g->var_regs);
  VectorInit(&g->saved_regs);
  VectorInit(&g->offsets);
  VectorInit(&g->exception_ranges);
  VectorInit(&g->exception_typeinfos);

  MapInitForInt64Keys(&g->conditions);
  AARCH64RegisterAllocatorInit(&g->register_allocator, g);
}

AARCH64Generator* NewAARCH64Generator(Generator* gen) {
  AARCH64Generator* g = malloc(sizeof(AARCH64Generator));
  AARCH64GeneratorInit(g, gen);
  return g;
}

void AARCH64GeneratorDestruct(AARCH64Generator* g) {
  TargetGeneratorDestruct(&g->base);
  VectorDestructWithContents(&g->var_regs, NULL, /*free_element=*/true);
  VectorDestructWithContents(&g->saved_regs, NULL, /*free_element=*/true);
  VectorDestructWithContents(&g->offsets, NULL, /*free_element=*/true);
  VectorDestructWithContents(&g->exception_ranges, NULL,
                             /*free_element=*/true);
  VectorDestruct(&g->exception_typeinfos);
  MapDestruct(&g->conditions);
  AARCH64RegisterAllocatorDestruct(&g->register_allocator);
}

static void ResolveExceptionRanges(AARCH64Generator* g, Generator* gen) {
  for (size_t i = 0; i < gen->exception_typeinfos.length; i++) {
    VectorAppend(&g->exception_typeinfos, gen->exception_typeinfos.value.p[i]);
  }
  for (size_t i = 0; i < gen->exception_ranges.length; i++) {
    ExceptionHandlerRange* ir_range = gen->exception_ranges.value.p[i];
    TargetInstruction* try_start = ir_range->try_start->data.ptr;
    TargetInstruction* try_end = ir_range->try_end->data.ptr;
    TargetInstruction* catch_label = ir_range->catch_label->data.ptr;
    if (try_start == NULL || try_end == NULL || catch_label == NULL) {
      continue;
    }
    try_start->flags |= TARGET_INST_KEEP_UNREACHABLE;
    try_end->flags |= TARGET_INST_KEEP_UNREACHABLE;
    catch_label->flags |=
        TARGET_INST_KEEP_UNREACHABLE | TARGET_INST_EXCEPTION_LANDING;
    TargetRecordExceptionEdge(&g->base, try_start, try_end, catch_label);
    AARCH64ExceptionRange* range = malloc(sizeof(AARCH64ExceptionRange));
    range->try_start = try_start;
    range->try_end = try_end;
    range->catch_label = catch_label;
    range->catch_typeinfo = ir_range->catch_typeinfo;
    range->is_cleanup = ir_range->is_cleanup;
    VectorAppend(&g->exception_ranges, range);
  }
  for (size_t i = 0; i < gen->exception_keep_labels.length; i++) {
    IRNode* label = gen->exception_keep_labels.value.p[i];
    TargetInstruction* target_label = label->data.ptr;
    if (target_label != NULL) {
      target_label->flags |= TARGET_INST_KEEP_UNREACHABLE;
    }
  }
}

void AARCH64GeneratorDelete(AARCH64Generator* g) {
  AARCH64GeneratorDestruct(g);
  free(g);
}

static SavedArgumentRegister* NewSavedArgumentRegister(int reg_num,
                                                       int base_reg_num,
                                                       int offset,
                                                       bool is_fp) {
  SavedArgumentRegister* reg = malloc(sizeof(SavedArgumentRegister));
  reg->base_reg_num = base_reg_num;
  reg->reg_num = reg_num;
  reg->offset = offset;
  reg->is_fp = is_fp;
  return reg;
}

static COMPILER_UNUSED void SavedArgumentRegisterDelete(SavedArgumentRegister* reg) {
  free(reg);
}

// Some static utility functions that map to generic target functions.
static TargetInstruction* NewInstruction1(AARCH64Opcode opcode,
                                          TargetInstruction* op1) {
  return TargetNewInstruction1((TargetOpcode)opcode, op1);
}

static TargetInstruction* NewInstruction2(AARCH64Opcode opcode,
                                          TargetInstruction* op1,
                                          TargetInstruction* op2) {
  return TargetNewInstruction2((TargetOpcode)opcode, op1, op2);
}

static COMPILER_UNUSED TargetInstruction* NewInstruction3(AARCH64Opcode opcode,
                                          TargetInstruction* op1,
                                          TargetInstruction* op2,
                                          TargetInstruction* op3) {
  return TargetNewInstruction3((TargetOpcode)opcode, op1, op2, op3);
}

static TargetInstruction* NewInstruction4(AARCH64Opcode opcode,
                                          TargetInstruction* op1,
                                          TargetInstruction* op2,
                                          TargetInstruction* op3,
                                          TargetInstruction* op4) {
  return TargetNewInstruction4((TargetOpcode)opcode, op1, op2, op3, op4);
}

static TargetInstruction* Emit(AARCH64Generator* g, TargetInstruction* inst) {
  return TargetEmit(&g->base, inst);
}

static COMPILER_UNUSED TargetInstruction* EmitBefore(AARCH64Generator* g, TargetInstruction* inst,
                                     TargetInstruction* pos) {
  return TargetEmitBefore(&g->base, inst, pos);
}

static COMPILER_UNUSED TargetInstruction* EmitAfter(AARCH64Generator* g, TargetInstruction* inst,
                                    TargetInstruction* pos) {
  return TargetEmitAfter(&g->base, inst, pos);
}

static COMPILER_UNUSED TargetInstruction* EmitConstant(AARCH64Generator* g, TargetInstruction* c) {
  return TargetEmitConstant(&g->base, c);
}

static COMPILER_UNUSED TargetInstruction* EmitSymbol(AARCH64Generator* g, TargetInstruction* c) {
  return TargetEmitSymbol(&g->base, c);
}

static COMPILER_UNUSED TargetInstruction* FramePointer(AARCH64Generator* g) {
  return SetInstructionSize(TargetFramePointer(&g->base), kSize64Bit);
}

static COMPILER_UNUSED TargetInstruction* StackPointer(AARCH64Generator* g) {
  return SetInstructionSize(TargetStackPointer(&g->base), kSize64Bit);
}

static TargetInstruction* GetLoweredNode(IRNode* node) {
  return TargetGetLoweredNode(node);
}

static TargetInstruction* SetLoweredNode(IRNode* node,
                                         TargetInstruction* inst) {
  return TargetSetLoweredNode(node, inst);
}

static TargetInstruction* GetIntConstant(AARCH64Generator* g, IRNode* node,
                                         TargetType type, int64_t value) {
  return SetInstructionSize(TargetGetIntConstant(&g->base, node, type, value),
                            type == kTargetType64Bit ? kSize64Bit : kSize32Bit);
}

static COMPILER_UNUSED TargetInstruction* GetFloatingPointConstant(AARCH64Generator* g,
                                                   IRNode* node,
                                                   TargetType type,
                                                   double value) {
  return TargetGetFloatingPointConstant(&g->base, node, type, value);
}

static TargetInstruction* GetSymbol(AARCH64Generator* g, IRNode* node,
                                    Symbol* symbol) {
  return TargetGetSymbol(&g->base, node, symbol);
}

static TargetInstruction* NewInstruction(AARCH64Opcode opcode) {
  return TargetNewInstruction((TargetOpcode)opcode);
}

static TargetInstruction* Condition(AARCH64Generator* g, AARCH64Opcode cond, int size);
static TargetInstruction* EmitBranch(AARCH64Generator* g, AARCH64Opcode cond,
                                     IRNode* target_node) {
  TargetInstruction* bra = Emit(g, NewInstruction1(AARCH64_OP(b), Condition(g, cond, 0)));
  if (target_node->data.ptr == NULL) {
    VectorAppend(&g->base.fixups, NewBranchFixup(bra, target_node, 1));
  } else {
    bra->operand[1] = target_node->data.ptr;
    TargetAddUser(target_node->data.ptr, bra);
  }
  return bra;
}

static COMPILER_UNUSED TargetInstruction* EmitLabelReference(AARCH64Generator* g,
                                             TargetInstruction* label,
                                             IRNode* target_node) {
  Emit(g, label);
  if (target_node->data.ptr == NULL) {
    VectorAppend(&g->base.fixups, NewBranchFixup(label, target_node, 1));
  } else {
    label->operand[1] = target_node->data.ptr;
    TargetAddUser(label, target_node->data.ptr);
  }
  return label;
}

static TargetInstruction* ZeroReg(AARCH64Generator* g) {
  if (g->zero == NULL) {
    g->zero = Emit(g, NewInstruction(AARCH64_OP(zr)));
  }
  return g->zero;
}

static TargetInstruction* StructReturnArgumentRegister(AARCH64Generator* g) {
  if (g->struct_return_argument_register == NULL) {
    g->struct_return_argument_register =
        Emit(g, SetInstructionSize(NewInstruction(AARCH64_OP(xr)),
                                   kSize64Bit));
  }
  return g->struct_return_argument_register;
}

static TargetInstruction* ZeroImm(AARCH64Generator* g) {
  return GetIntConstant(g, NULL, kTargetType64Bit, 0);
}

static TargetInstruction* Tmp(AARCH64Generator* g) {
  if (g->tmp == NULL) {
    g->tmp = Emit(g, NewInstruction(AARCH64_OP(r9)));
  }
  return g->tmp;
}

static TargetInstruction* lsl(AARCH64Generator* g) {
  if (g->lsl == NULL) {
    g->lsl = Emit(g, NewInstruction(AARCH64_OP(oplsl)));
  }
  return g->lsl;
}


static TargetInstruction* movi(AARCH64Generator* g, int size, TargetInstruction* src) {
  TargetInstruction* inst = Emit(g, NewInstruction1(AARCH64_OP(mov), src));
  SetInstructionSize(inst, size);
  return inst;
}

static TargetInstruction* Condition(AARCH64Generator* g, AARCH64Opcode cond, int size) {
  MapKeyType k = {.w = ((int64_t)cond << 1) | (size & 1)};
  TargetInstruction* inst = MapFind(&g->conditions, k);
  if (inst != NULL) {
    return inst;
  }
  inst =  EmitConstant(g, NewInstruction(cond));
  MapKeyValue kv = {.key = k, .value.p = inst};
  MapInsert(&g->conditions, kv);
  return inst;
}

TargetInstruction* AARCH64AlwaysCondition(AARCH64Generator* g) {
  return Condition(g, AARCH64_OP(al), 0);
}

static TargetInstruction* IntArgumentRegister(AARCH64Generator* g, int argnum) {
  if (g->int_argument_registers[argnum] == NULL) {
    // Allocate instruction for argument register and emit it.  The argument
    // registers have to be contiguous in value from x0..x7.
    g->int_argument_registers[argnum] =
        EmitSymbol(g, NewInstruction(AARCH64_OP(r0) + argnum));
  }
  return g->int_argument_registers[argnum];
}


static TargetInstruction* FloatingPointArgumentRegister(AARCH64Generator* g,
                                                        int argnum) {
  if (g->fp_argument_registers[argnum] == NULL) {
    // Allocate instruction for argument register and emit it.  The argument
    // registers have to be contiguous in value from a0..a7.
    g->fp_argument_registers[argnum] =
        EmitSymbol(g, NewInstruction(AARCH64_OP(d0) + argnum));
  }
  return g->fp_argument_registers[argnum];
}

// Outgoing call arguments must use a *fresh* argument-register pseudo for each
// call rather than the cached one returned by Int/FloatingPointArgumentRegister.
// The cached pseudos persist across basic blocks, but the register allocator
// resets each physical register's owner at every block boundary.  When a cached
// pseudo already has a physical register assigned, the destination-allocation
// path skips re-allocation and never re-establishes ownership, so inside a loop
// body the argument register looks free and a temporary (e.g. a pointer
// post-increment's reload) steals it, clobbering an argument that was already
// set up.  A fresh pseudo per call has its ownership and use-count tracked
// correctly within the block where the call lives.
static TargetInstruction* FreshIntArgumentRegister(AARCH64Generator* g,
                                                   int argnum) {
  return EmitSymbol(g, NewInstruction(AARCH64_OP(r0) + argnum));
}

static TargetInstruction* FreshFpArgumentRegister(AARCH64Generator* g,
                                                  int argnum) {
  return EmitSymbol(g, NewInstruction(AARCH64_OP(d0) + argnum));
}

static TargetInstruction* IntVariableRegister(AARCH64Generator* g, int varnum, Symbol* sym) {
  for (size_t i = 0; i < g->var_regs.length; i++) {
    RegisterVariable* var = g->var_regs.value.p[i];
    if (!var->is_fp && var->varnum == varnum) {
      return var->inst;
    }
  }
  RegisterVariable* var = calloc(1, sizeof(RegisterVariable));
  var->varnum = varnum;
  TargetSymbol* inst = malloc(sizeof(TargetSymbol));
  TargetInitInstruction(&inst->base, TARGET_OP(ivarreg));
  inst->symbol = sym;
  var->inst = &inst->base;
  var->is_fp = false;
  VectorAppend(&g->var_regs, var);
  return EmitSymbol(g, var->inst);
}


static TargetInstruction* FloatingPointVariableRegister(AARCH64Generator* g, int varnum, Symbol* sym) {
  for (size_t i = 0; i < g->var_regs.length; i++) {
    RegisterVariable* var = g->var_regs.value.p[i];
    if (var->is_fp && var->varnum == varnum) {
      return var->inst;
    }
  }
  RegisterVariable* var = calloc(1, sizeof(RegisterVariable));
  var->varnum = varnum;
  TargetSymbol* inst = malloc(sizeof(TargetSymbol));
  TargetInitInstruction(&inst->base, TARGET_OP(fvarreg));
  inst->symbol = sym;
  var->inst = &inst->base;
  // Register-resident variables have no load instruction to carry their
  // precision. Conversions read the source width from this register, not
  // the result width (e.g. fcvtzs x0, s8 for float -> long).
  if (sym != NULL && sym->type != NULL) {
    SetInstructionSize(var->inst, TypeUsesFloat64Representation(sym->type)
                                      ? kSize64Bit : kSize32Bit);
  }
  var->is_fp = true;
  VectorAppend(&g->var_regs, var);
  return EmitSymbol(g, var->inst);
}

// Add immediate to the src.  If it fits in 12 bits we can use an addi
// instruction, otherwise load the immediate and use an add instruction.
//
// A value such as 0x4c10 fits in two 12-bit chunks but not one.  Emitting
// `add sp, sp, xN` for that case is wrong: the shifted-register encoding
// treats register 31 as XZR, so the instruction becomes `add xzr, xzr, xN`
// and the stack adjustment is dropped.  The by-value copy that follows then
// writes over the callee-saved registers at [sp].
static TargetInstruction* AddImmediate(AARCH64Generator* g, TargetInstruction* src,
                                       int64_t immed) {
  if (immed == 0) {
    return src;
  }
  if (!IsAddSubImmediate(immed) && immed != INT64_MIN) {
    uint64_t magnitude = (uint64_t)(immed < 0 ? -immed : immed);
    if (magnitude > 0xfff && magnitude <= 0xffffff) {
      int64_t sign = immed < 0 ? -1 : 1;
      int64_t hi = (int64_t)(magnitude & ~0xfffULL) * sign;
      int64_t lo = (int64_t)(magnitude & 0xfffULL) * sign;
      TargetInstruction* mid = AddImmediate(g, src, hi);
      return AddImmediate(g, mid, lo);
    }
  }
  TargetInstruction* immed_inst =
      GetIntConstant(g, NULL, kTargetType64Bit, immed);
  if (IsAddSubImmediate(immed)) {
    return Emit(g, CopyInstructionSize(NewInstruction2(AARCH64_OP(add), src, immed_inst), 0));
  }
  // Huge constants still need a register add.  That form cannot name SP, so
  // copy SP through a general register and move the result back.
  if ((AARCH64Opcode)src->opcode == AARCH64_OP(sp)) {
    TargetInstruction* movi =
        Emit(g, SetInstructionSize(
                    NewInstruction1(AARCH64_OP(mov), immed_inst), kSize64Bit));
    TargetInstruction* current_sp = Emit(
        g, CopyInstructionSize(NewInstruction1(AARCH64_OP(mov), src), 0));
    TargetInstruction* sum = Emit(
        g, SetInstructionSize(
               NewInstruction2(AARCH64_OP(add), current_sp, movi), kSize64Bit));
    TargetInstruction* set_sp = Emit(
        g, CopyInstructionSize(NewInstruction1(AARCH64_OP(mov), sum), 0));
    set_sp->dest = src;
    return set_sp;
  }
  TargetInstruction* movi =
      Emit(g, SetInstructionSize(
                  NewInstruction1(AARCH64_OP(mov), immed_inst), kSize64Bit));
  return Emit(g, SetInstructionSize(
                     NewInstruction2(AARCH64_OP(add), src, movi), kSize64Bit));
}

// An instruction that has not been emitted yet will follow everything that has.
static bool NothingEmittedAfter(AARCH64Generator* g, TargetInstruction* inst) {
  TargetInstruction* last = TargetLastInstruction(&g->base);
  if (TargetNext(inst) == NULL && TargetPrev(inst) == NULL && last != inst) {
    return true;
  }
  for (; last != NULL; last = TargetPrev(last)) {
    if (last == inst) {
      return true;
    }
    if ((AARCH64Opcode)last->opcode != AARCH64_OP(loc)) {
      return false;
    }
  }
  return false;
}

static TargetInstruction* SetDestOrMove(AARCH64Generator* g,
                                        TargetInstruction* from,
                                        TargetInstruction* to,
                                        AARCH64Opcode mov_opcode) {
  // Retargeting an earlier instruction would occupy |to| across everything
  // emitted since, which the allocator still treats as free to use it.
  bool can_set_dest = from->dest == NULL && AARCH64GeneratesOutput(from) &&
                      NothingEmittedAfter(g, from);

  if (can_set_dest) {
    TargetSetDest(from, to);
    return from;
  }
  if (mov_opcode == AARCH64_OP(mov) && AARCH64HasFloatResult(from)) {
    mov_opcode = AARCH64_OP(fmov);
  }
  // Preserve the source's width: an unsized mov is printed/encoded as 64-bit
  // and turns a 32-bit value into an extra w→x copy when written to a varreg.
  TargetInstruction* move = Emit(
      g, CopyInstructionSize(NewInstruction1(mov_opcode, from), 0));
  if (GetRegisterSize(to) == 0 && GetRegisterSize(move) != 0) {
    SetInstructionSize(to, GetRegisterSize(move));
  }
  move->dest = to;
  return to;
}

// Hold an indirect-call target in a fresh virtual across argument evaluation.
// Pinning it to x9 here is unsafe: a nested indirect call in an argument
// (`fprintfptr(..., (*f)(24))`) also uses x9 and would overwrite the outer
// target.
static TargetInstruction* HoldCallTarget(AARCH64Generator* g,
                                         TargetInstruction* from) {
  TargetInstruction* hold = Emit(g, NewInstruction(AARCH64_OP(tmp)));
  // Keep the hold out of x0..x7: those are written while it is still live.
  // Without this, register pressure in e.g. std::format puts the callback
  // in x3 and the fourth argument overwrites it, so blr jumps to a stack
  // address.
  hold->flags |= AARCH64_INST_AVOID_ARG_REGS;
  TargetInstruction* mv =
      Emit(g, CopyInstructionSize(NewInstruction1(AARCH64_OP(mov), from), 0));
  mv->flags |= AARCH64_INST_AVOID_ARG_REGS;
  mv->dest = hold;
  return hold;
}

// Move a held call target into x9 immediately before blr/br.  x9 is not an
// argument register, so this cannot collide with x0..x7, and nested calls
// have already finished using x9.  Always emit a real move so the hold's
// destination is not redirected onto x9 from the start of its live range.
static TargetInstruction* PinCallTargetToX9(AARCH64Generator* g,
                                            TargetInstruction* hold) {
  TargetInstruction* pin =
      Emit(g, CopyInstructionSize(NewInstruction1(AARCH64_OP(mov), hold), 0));
  pin->dest = Tmp(g);
  return Tmp(g);
}

static TargetInstruction* LowerExpression(AARCH64Generator* g, IRNode* node);
static TargetInstruction* LowerIRNode(AARCH64Generator* g, Generator* gen,
                                      IRNode* node);

// If the IR node writes its result into a destination tmp (the "-> $n"
// annotation, used to merge the results of && / || / ?: into one location),
// return the lowered instruction for that destination so the caller can route
// the result there.  Returns NULL when there is no destination.
static TargetInstruction* GetDestInstruction(AARCH64Generator* g, IRNode* node) {
  if (node->dest == NULL) {
    return NULL;
  }
  if (node->dest->data.ptr == NULL) {
    LowerExpression(g, node->dest);
  }
  return GetLoweredNode(node->dest);
}

static TargetInstruction* SetDestOrMoveToArgReg(AARCH64Generator* g,
                                                IRNode* from_node,
                                                TargetInstruction* from,
                                                TargetInstruction* to,
                                                AARCH64Opcode rmov_opcode) {
  // Look at all uses of from_node and make sure they are all in the
  // same basic block as from_node itself.
  bool candidate = true;
  for (size_t i = 0; i < from_node->outputs.length; i++) {
    IRNode* user = from_node->outputs.value.p[i];
    if (user->block != from_node->block) {
      candidate = false;
      break;
    }
  }
  // Only pin the producer's result directly into the (caller-saved) argument
  // register when that result is consumed solely by this argument.  IR basic
  // blocks are not split by calls, so a value with another use later in the
  // same IR block -- after an intervening call that clobbers the argument
  // registers -- would read the wrong value.  This happens when GVN merges a
  // value feeding a call argument with one feeding a later assignment (e.g. the
  // `(float)'a'` conversion shared by `floatfunc('a')` and `float f = 'a'`).
  // The argument node is usually a `pusharg` wrapper, so look through it to the
  // value actually producing the register.  With more than one user, keep the
  // value in its own register (which the allocator can preserve) and emit an
  // explicit move into the argument register instead.
  IRNode* value_node = from_node;
  if (value_node != NULL && (int)value_node->opcode == (int)IR_OP(pusharg) &&
      value_node->inputs.length > 0) {
    value_node = value_node->inputs.value.p[0];
  }
  if (value_node != NULL && value_node->outputs.length > 1) {
    candidate = false;
  }
  // Only redirect the producer's destination straight into the argument
  // register when the producer is the most recently emitted instruction.
  // Arguments are moved into their registers in reverse order, so a preceding
  // argument's value (e.g. a call result still living in x0) may already have
  // been moved out by an instruction emitted *after* this producer.  Giving an
  // older producer an argument register as its destination would place that
  // (clobbering) write before the move that consumes the register's previous
  // value; emit an explicit move at the current position instead.
  if (candidate && TargetNext(from) == NULL) {
    return SetDestOrMove(g, from, to, rmov_opcode);
  }
  // Always write the argument register as a destination rather than as
  // operand[0] of a two-operand `mov rN, src`.  The two-operand form does not
  // go through the dest-assignment path, so the allocator never re-claims
  // ownership of rN after the pre-pass (owners are cleared at each block).
  // The next argument's reload then sees xN as free and steals it --
  // `string::operator[](this, i)` got the string pointer in both x0 and x1
  // (`__pattern_[current]` in regex __validate of `{n,m}`, and `$N` in
  // __format).
  TargetInstruction* move = Emit(
      g, CopyOrSetInstructionSize(from_node,
                                  NewInstruction1(rmov_opcode, from)));
  move->dest = to;
  return to;
}

static TargetInstruction* AddValue(AARCH64Generator* g, TargetInstruction* src,
                                   TargetInstruction* value) {
  if (TargetIsConst(value)) {
    return AddImmediate(g, src, TargetIntValue(value));
  }

  if (((int)value->opcode == (int)AARCH64_OP(zr))) {
    return src;
  }
  return Emit(g, NewInstruction2(AARCH64_OP(add), src, value));
}

// Calculate the offset from the frame pointer to a local variable in the stack.
static int LocalVariableOffset(AARCH64Generator* g, int32_t var_offset) {
  return var_offset - g->base.stack_frame_size -
      AARCH64_STACK_FRAME_HEADER_SIZE;
}

static TargetInstruction* PagedOffsetFrom(AARCH64Generator* g, TargetInstruction* src,
                                          int32_t offset, int32_t* page_offset) {
  // Offset is not in range.  Need to calculate an offset in a register.
  //
  // We calculate a page offset.  The addi instruction
  // has a 12 bit signed immediate that can be added to an offset
  // calculated from the src.
  int page;
  if (offset < 0) {
    page = -(-offset & ~0xfff);
  } else {
    page = offset & ~0xfff;
  }
  // Do not cache this calculation globally.  The source is not necessarily the
  // frame pointer, and a calculation emitted in one control-flow branch may not
  // dominate a later use (a switch arm that first touches a large local is the
  // usual case).  Keeping one page value live across a large function also
  // forces every unrelated block to preserve or spill it.
  TargetInstruction* page_inst = AddImmediate(g, src, page);
  *page_offset = offset - page;
  return page_inst;
}

// Returns either an integer constant or an instruction to calculate an
// offset from the src.
static TargetInstruction* OffsetFrom(AARCH64Generator* g, TargetInstruction* src,
                                     int32_t offset) {
  if (IsAddSubImmediate(offset)) {
    return AddImmediate(g, src, offset);
  }
  int page_offset;
  TargetInstruction* page_inst = PagedOffsetFrom(g, src, offset, &page_offset);
  if (page_offset == 0) {
    return page_inst;
  }
  return AddImmediate(g, page_inst, page_offset);
}

static AARCH64Opcode UnscaledLoadOpcode(AARCH64Opcode opcode) {
  switch (opcode) {
    case AARCH64_OP(ldrb): return AARCH64_OP(ldurb);
    case AARCH64_OP(ldrh): return AARCH64_OP(ldurh);
    case AARCH64_OP(ldrsb): return AARCH64_OP(ldursb);
    case AARCH64_OP(ldrsh): return AARCH64_OP(ldursh);
    case AARCH64_OP(ldr): return AARCH64_OP(ldur);
    default: return opcode;
  }
}

static AARCH64Opcode UnscaledStoreOpcode(AARCH64Opcode opcode) {
  switch (opcode) {
    case AARCH64_OP(strb): return AARCH64_OP(sturb);
    case AARCH64_OP(strh): return AARCH64_OP(sturh);
    case AARCH64_OP(str): return AARCH64_OP(stur);
    default: return opcode;
  }
}

static int LoadStoreOpcodeScale(AARCH64Opcode opcode, int size) {
  switch (opcode) {
    case AARCH64_OP(ldrb):
    case AARCH64_OP(ldurb):
    case AARCH64_OP(ldrsb):
    case AARCH64_OP(ldursb):
    case AARCH64_OP(strb):
    case AARCH64_OP(sturb):
      return 1;
    case AARCH64_OP(ldrh):
    case AARCH64_OP(ldurh):
    case AARCH64_OP(ldrsh):
    case AARCH64_OP(ldursh):
    case AARCH64_OP(strh):
    case AARCH64_OP(sturh):
      return 2;
    default:
      return size == kSize32Bit ? 4 : 8;
  }
}

static TargetInstruction* LoadImmediateSized(AARCH64Generator* g,
                                             AARCH64Opcode opcode,
                                             TargetInstruction* base,
                                             int32_t offset, int size) {
  int scale = LoadStoreOpcodeScale(opcode, size);
  if (offset >= 0 && (offset & (scale - 1)) == 0 && offset / scale <= 0xfff) {
    return Emit(g, SetInstructionSize(
                       NewInstruction2(
                           opcode, base,
                           GetIntConstant(g, NULL, kTargetType32Bit, offset)),
                       size));
  }
  if (AARCH64LoadStoreImmInRange(offset)) {
    return Emit(g, SetInstructionSize(
                       NewInstruction2(
                           UnscaledLoadOpcode(opcode), base,
                           GetIntConstant(g, NULL, kTargetType32Bit, offset)),
                       size));
  }
  TargetInstruction* addr = OffsetFrom(g, base, offset);
  return Emit(g, SetInstructionSize(
                     NewInstruction2(
                         opcode, addr,
                         GetIntConstant(g, NULL, kTargetType32Bit, 0)),
                     size));
}

static COMPILER_UNUSED TargetInstruction* LoadImmediate(AARCH64Generator* g, AARCH64Opcode opcode,
                                          TargetInstruction* base, int32_t offset) {
  int size = opcode == AARCH64_OP(ldrb) || opcode == AARCH64_OP(ldrh) ||
                     opcode == AARCH64_OP(ldurb) || opcode == AARCH64_OP(ldurh)
                 ? kSize32Bit
                 : kSize64Bit;
  return LoadImmediateSized(g, opcode, base, offset, size);
}

static TargetInstruction* StoreImmediateSized(AARCH64Generator* g,
                                              AARCH64Opcode opcode,
                                              TargetInstruction* value,
                                              TargetInstruction* base,
                                              int32_t offset, int size) {
  int scale = LoadStoreOpcodeScale(opcode, size);
  if (offset >= 0 && (offset & (scale - 1)) == 0 && offset / scale <= 0xfff) {
    return Emit(g, SetInstructionSize(
                       NewInstruction3(
                           opcode, value, base,
                           GetIntConstant(g, NULL, kTargetType32Bit, offset)),
                       size));
  }
  if (AARCH64LoadStoreImmInRange(offset)) {
    return Emit(g, SetInstructionSize(
                       NewInstruction3(
                           UnscaledStoreOpcode(opcode), value, base,
                           GetIntConstant(g, NULL, kTargetType32Bit, offset)),
                       size));
  }
  // The offset does not fit any single-instruction immediate; fold it into the
  // base address and store at offset 0.
  TargetInstruction* addr = OffsetFrom(g, base, offset);
  return Emit(g, SetInstructionSize(
                     NewInstruction3(
                         opcode, value, addr,
                         GetIntConstant(g, NULL, kTargetType32Bit, 0)),
                     size));
}

static TargetInstruction* StoreImmediate(AARCH64Generator* g, AARCH64Opcode opcode,
                                         TargetInstruction* value, TargetInstruction* base, int32_t offset) {
  int size = opcode == AARCH64_OP(strb) || opcode == AARCH64_OP(strh) ||
                     opcode == AARCH64_OP(sturb) || opcode == AARCH64_OP(sturh)
                 ? kSize32Bit
                 : kSize64Bit;
  return StoreImmediateSized(g, opcode, value, base, offset, size);
}

// Like SetDestOrMove for a fixed argument register of a helper call.  An
// address computed earlier (e.g. a call argument's temporary) may be followed
// by other calls before this one; writing the argument register at the
// producer would leave it clobbered by those calls.
static TargetInstruction* SetDestOrMoveToHelperArg(AARCH64Generator* g,
                                                   TargetInstruction* from,
                                                   TargetInstruction* to) {
  if (TargetNext(from) == NULL) {
    return SetDestOrMove(g, from, to, AARCH64_OP(mov));
  }
  TargetInstruction* move = Emit(g, NewInstruction1(AARCH64_OP(mov), from));
  move->dest = to;
  return to;
}

// The same DaveOS binaries can run under SCTLR.A. Neither an aggregate
// copy (e.g. a string initializer) nor a raw memory builtin guarantees
// even halfword alignment. Use the alignment-aware runtime on that ABI.
static bool RequireAlignedMemoryOps(void) {
  return compiler && CompilerTargetTripleIsDaveOS(&compiler->target_triple);
}

static TargetInstruction* Memcpy(AARCH64Generator* g, TargetInstruction* dest_addr,
                                 TargetInstruction* src_addr, int length,
                                 int src_offset, int dest_offset, bool count_as_call) {
  if (length <= 64 && (length <= 1 || !RequireAlignedMemoryOps())) {
    TargetInstruction* result = dest_addr;
    int rem = length;
    while (rem >= 8) {
      TargetInstruction* load =
          LoadImmediateSized(g, AARCH64_OP(ldr), src_addr, src_offset, kSize64Bit);
      result = StoreImmediateSized(g, AARCH64_OP(str), load, dest_addr,
                                   dest_offset, kSize64Bit);
      src_offset += 8;
      dest_offset += 8;
      rem -= 8;
    }
    if (rem >= 4) {
      TargetInstruction* load =
          LoadImmediateSized(g, AARCH64_OP(ldr), src_addr, src_offset, kSize32Bit);
      result = StoreImmediateSized(g, AARCH64_OP(str), load, dest_addr,
                                   dest_offset, kSize32Bit);
      src_offset += 4;
      dest_offset += 4;
      rem -= 4;
    }
    if (rem >= 2) {
      TargetInstruction* load =
          LoadImmediateSized(g, AARCH64_OP(ldrh), src_addr, src_offset, kSize32Bit);
      result = StoreImmediateSized(g, AARCH64_OP(strh), load, dest_addr,
                                   dest_offset, kSize32Bit);
      src_offset += 2;
      dest_offset += 2;
      rem -= 2;
    }
    if (rem >= 1) {
      TargetInstruction* load =
          LoadImmediateSized(g, AARCH64_OP(ldrb), src_addr, src_offset, kSize32Bit);
      result = StoreImmediateSized(g, AARCH64_OP(strb), load, dest_addr,
                                   dest_offset, kSize32Bit);
    }
    if (count_as_call) {
      g->base.num_calls--;
    }
    return result;
  }
  // TODO: generate a loop for intermediate lengths?

  // Length in a2.
  TargetInstruction* size = Emit(
      g, NewInstruction1(AARCH64_OP(mov),
                          GetIntConstant(g, NULL, kTargetType32Bit, length)));
  TargetInstruction* arg2 = SetDestOrMove(g, size, IntArgumentRegister(g, 2),
                                           AARCH64_OP(mov));
  // Source in a1.
  if (src_offset != 0) {
    src_addr = OffsetFrom(g, src_addr, src_offset);
  }
  TargetInstruction* arg1 =
      SetDestOrMoveToHelperArg(g, src_addr, IntArgumentRegister(g, 1));

  // Dest in a0.
  if (dest_offset != 0) {
    dest_addr = OffsetFrom(g, dest_addr, dest_offset);
  }
  TargetInstruction* arg0 =
      SetDestOrMoveToHelperArg(g, dest_addr, IntArgumentRegister(g, 0));

  // We need to keep the arguments alive until the point of the call.  This
  // is done using a AARCH64_OP(regarg) instruction sequence.  See BuildArgList for
  // details on the regarg instruction.
  TargetInstruction* regarg =
      Emit(g, NewInstruction2(AARCH64_OP(regarg), NULL, arg2));
  regarg = Emit(g, NewInstruction2(AARCH64_OP(regarg), regarg, arg1));
  regarg = Emit(g, NewInstruction2(AARCH64_OP(regarg), regarg, arg0));

  TargetInstruction* memcpy = GetSymbol(g, NULL, g->base.memcpy);
  return Emit(g, NewInstruction2(AARCH64_OP(bl), memcpy, regarg));
}

static TargetInstruction* EmitMemsetStores(AARCH64Generator* g,
                                           TargetInstruction* dest_addr,
                                           TargetInstruction* fill,
                                           int length, int offset) {
  TargetInstruction* result = dest_addr;
  if (length <= 0) {
    return result;
  }
  if (StrictAlign()) {
    for (int i = 0; i < length; i++) {
      result = StoreImmediateSized(g, AARCH64_OP(strb), fill, dest_addr,
                                   offset + i, kSize32Bit);
    }
    return result;
  }
  if (length >= 16 &&
      ((offset & 7) != 0 || offset < -512 || offset + length - 16 > 504)) {
    dest_addr = OffsetFrom(g, dest_addr, offset);
    offset = 0;
  }
  int rem = length;
  while (rem >= 16) {
    result = Emit(g, SetInstructionSize(
                         NewInstruction4(
                             AARCH64_OP(stp), fill, fill, dest_addr,
                             GetIntConstant(g, NULL, kTargetType32Bit, offset)),
                         kSize64Bit));
    offset += 16;
    rem -= 16;
  }
  if (rem >= 8) {
    result = StoreImmediateSized(g, AARCH64_OP(str), fill, dest_addr, offset,
                                 kSize64Bit);
    offset += 8;
    rem -= 8;
  }
  if (rem >= 4) {
    result = StoreImmediateSized(g, AARCH64_OP(str), fill, dest_addr, offset,
                                 kSize32Bit);
    offset += 4;
    rem -= 4;
  }
  if (rem >= 2) {
    result = StoreImmediateSized(g, AARCH64_OP(strh), fill, dest_addr, offset,
                                 kSize32Bit);
    offset += 2;
    rem -= 2;
  }
  if (rem >= 1) {
    result = StoreImmediateSized(g, AARCH64_OP(strb), fill, dest_addr, offset,
                                 kSize32Bit);
  }
  return result;
}

static TargetInstruction* Memzero(AARCH64Generator* g, TargetInstruction* dest_addr,
                                  int length, int offset) {
  if (length <= 128) {
    TargetInstruction* fill = length > 0 ? ZeroReg(g) : NULL;
    TargetInstruction* result = dest_addr;
    // Small initializers must also work in freestanding startup objects.
    // The frame pointer is 16-byte aligned; an arbitrary pointer isn't.
    if (RequireAlignedMemoryOps() &&
        (dest_addr->opcode != (TargetOpcode)AARCH64_OP(fp) || (offset & 7))) {
      for (int i = 0; i < length; ++i) {
        result = StoreImmediateSized(g, AARCH64_OP(strb), fill, dest_addr,
                                     offset + i, kSize32Bit);
      }
    } else {
      result = EmitMemsetStores(g, dest_addr, fill, length, offset);
    }
    g->base.num_calls--;
    return result;
  }

  // Third parameter to memset is the length.
  TargetInstruction* size = Emit(
      g, NewInstruction1(AARCH64_OP(mov),
                          GetIntConstant(g, NULL, kTargetType32Bit, length)));
  TargetInstruction* arg2 = SetDestOrMove(g, size, IntArgumentRegister(g, 2), AARCH64_OP(mov));

  // Second arg is zero.
  TargetInstruction* arg1 = Emit(
      g, NewInstruction1(AARCH64_OP(mov), ZeroReg(g)));
  arg1->dest = IntArgumentRegister(g, 1);

  // First arg is the address.  The short (inline-store) path above threads the
  // variable's frame offset into each store; the memset path must likewise add
  // the offset to the base address, otherwise memset clears memory at the bare
  // frame pointer instead of at the variable (corrupting the saved frame
  // record / caller's frame).
  if (offset != 0) {
    dest_addr = OffsetFrom(g, dest_addr, offset);
  }
  TargetInstruction* arg0 =
      SetDestOrMoveToHelperArg(g, dest_addr, IntArgumentRegister(g, 0));

  // We need to keep the arguments alive until the point of the call.  This
  // is done using a AARCH64_OP(regarg) instruction sequence.  See BuildArgList for
  // details on the regarg instruction.
  TargetInstruction* regarg =
      Emit(g, NewInstruction2(AARCH64_OP(regarg), NULL, arg2));
  regarg = Emit(g, NewInstruction2(AARCH64_OP(regarg), regarg, arg1));
  regarg = Emit(g, NewInstruction2(AARCH64_OP(regarg), regarg, arg0));

  TargetInstruction* memset = GetSymbol(g, NULL, g->base.memset);
  return Emit(g, NewInstruction2(AARCH64_OP(bl), memset, regarg));
}

static AARCH64Opcode IR2RV(IROpcode op, bool is_unsigned) {
  switch (op) {
    case IR_OP(addi):
      return AARCH64_OP(add);
    case IR_OP(addf):
      return AARCH64_OP(fadd);
    case IR_OP(addd):
      return AARCH64_OP(fadd);
    case IR_OP(adda):
      return AARCH64_OP(add);

    case IR_OP(subi):
      return AARCH64_OP(sub);
    case IR_OP(subf):
      return AARCH64_OP(fsub);
    case IR_OP(subd):
      return AARCH64_OP(fsub);
    case IR_OP(suba):
      return AARCH64_OP(sub);

    case IR_OP(muli):
      return AARCH64_OP(mul);
    case IR_OP(mulf):
      return AARCH64_OP(fmul);
    case IR_OP(muld):
      return AARCH64_OP(fmul);

    case IR_OP(divi):
      return is_unsigned ? AARCH64_OP(udiv) : AARCH64_OP(sdiv);
    case IR_OP(divf):
      return AARCH64_OP(fdiv);
    case IR_OP(divd):
      return AARCH64_OP(fdiv);

    case IR_OP(modi):
      return is_unsigned ? AARCH64_OP(umod) : AARCH64_OP(smod);

    case IR_OP(lsri):
      return AARCH64_OP(lsr);
    case IR_OP(asri):
      return AARCH64_OP(asr);
    case IR_OP(lsli):
      return AARCH64_OP(lsl);
    case IR_OP(rotli):
    case IR_OP(rotri):
      return AARCH64_OP(ror);
    case IR_OP(clzi):
    case IR_OP(ctzi):
      return AARCH64_OP(clz);

    case IR_OP(ori):
      return AARCH64_OP(orr);
    case IR_OP(andi):
      return AARCH64_OP(and);
    case IR_OP(xori):
      return AARCH64_OP(eor);

    case IR_OP(noti):
      return AARCH64_OP(mvn);
    case IR_OP(nota):
      return AARCH64_OP(mvn);
    case IR_OP(onescomp):
      return AARCH64_OP(mvn);
    case IR_OP(negi):
      return AARCH64_OP(neg);
    case IR_OP(negf):
      return AARCH64_OP(fneg);
    case IR_OP(negd):
      return AARCH64_OP(fneg);

    case IR_OP(i2f):
      return AARCH64_OP(scvtf);
    case IR_OP(i2d):
      return AARCH64_OP(scvtf);
    case IR_OP(f2d):
      return AARCH64_OP(fcvtsd);
    case IR_OP(d2f):
      return AARCH64_OP(fcvtds);
    case IR_OP(f2i):
      return is_unsigned ? AARCH64_OP(fcvtzu) : AARCH64_OP(fcvtzs);
    case IR_OP(d2i):
      return is_unsigned ? AARCH64_OP(fcvtzu) : AARCH64_OP(fcvtzs);

    case IR_OP(movi):
      return AARCH64_OP(mov);
    case IR_OP(movf):
      return AARCH64_OP(fmov);
    case IR_OP(movd):
      return AARCH64_OP(fmov);
    case IR_OP(mova):
      return AARCH64_OP(mov);
    case IR_OP(tmp):
      return AARCH64_OP(tmp);
    default:
      assert(false);
      return 0;
  }
}

static bool UseRegisterForVariable(AARCH64Generator* g, IRNode* var_node) {
  if (OptLevel0()) {
    // When not optimizing, all variables are on the stack.
    return false;
  }
  // A normal object whose address is taken needs stable stack storage.  A
  // reference is already represented by an address, however, so taking the
  // address of its referent only reads that pointer value and does not require
  // a home slot for the reference itself.
  IRVariable* var = (IRVariable*)var_node;
  if (TypeIsVolatile(var->symbol->type)) {
    return false;
  }
  if (var->symbol->flags.address_taken &&
      !TypeIsReference(var->symbol->type)) {
    return false;
  }

  // No references?  No point in putting it in a register.
  if (var->base.outputs.length == 0) {
    return false;
  }
  return true;
}

// Static varaibles have an address calculated by the linker so at this
// point they are unknown.  We need to load their address into a register.  This
// is done using a la or lla pseudo-instruction.
static TargetInstruction* LoadStaticVariableAddress(AARCH64Generator* g,
                                                    IRNode* node) {
  IRVariable* var = (IRVariable*)node;
  // Do not reuse node->data.ptr here. A static variable can also flow through
  // argument lowering, which may redirect that lowered value to an argument
  // register. The relocation must always name the variable's symbol.
  TargetInstruction* sym = GetSymbol(g, NULL, var->symbol);

  // A symbol that another image can define has no address the code can compute:
  // position-independent code has to read it out of the GOT, which is the only
  // place the loader can write it.  Computing it from the PC instead resolves to
  // whatever this image reserved for the name, which for an imported object is
  // nothing at all, and the program reads 0.
  bool externally_visible = !var->symbol->flags.is_local &&
                            !StorageIs(var->symbol->storage, STO(static));
  if (compiler->pic && externally_visible) {
    return Emit(g, SetInstructionSize(
                       NewInstruction1(AARCH64_OP(gotaddr), sym), kSize64Bit));
  }

  // Otherwise the address is materialized with an adrp/add pair.  The linker
  // places the code and data segments far apart (well beyond adr's +/-1MB
  // range), so a single PC-relative adr cannot reach data symbols.  adrp
  // computes the 4KB page (R_AARCH64_ADR_PREL_PG_HI21, +/-4GB range) and the
  // add fills in the low 12 bits (R_AARCH64_ADD_ABS_LO12_NC).
  TargetInstruction* page =
      Emit(g, SetInstructionSize(NewInstruction1(AARCH64_OP(adrp), sym),
                                 kSize64Bit));
  TargetInstruction* addr =
      Emit(g, SetInstructionSize(NewInstruction2(AARCH64_OP(add), page, sym),
                                 kSize64Bit));
  addr->flags |= AARCH64_LO_RELOC;
  return addr;
}

static struct {
  bool (*type_func)(TypeRecord*);
  AARCH64Opcode load;
} load_opcodes[] = {
    {TypeIsInt, AARCH64_OP(ldr)},
    {TypeIsShort, AARCH64_OP(ldrh)},
    {TypeIsChar8, AARCH64_OP(ldurb)},
    {TypeIsChar, AARCH64_OP(ldrb)},
    {TypeIsLong, AARCH64_OP(ldr)},
    {TypeIsLongLong, AARCH64_OP(ldr)},
    {TypeIsUnsignedInt, AARCH64_OP(ldur)},
    {TypeIsUnsignedShort, AARCH64_OP(ldurh)},
    {TypeIsUnsignedChar, AARCH64_OP(ldurb)},
    {TypeUsesFloat32Representation, AARCH64_OP(fldr)},
    {TypeUsesFloat64Representation, AARCH64_OP(fldr)},
    {TypeIsBool, AARCH64_OP(ldrb)},
    {TypeIsPointerOrArray, AARCH64_OP(ldr)},
    {TypeIsFunction, AARCH64_OP(ldr)},
    {NULL, 0},
};

static COMPILER_UNUSED TargetInstruction* LoadVariableValue(AARCH64Generator* g, IRNode* node,
                                            TargetInstruction* addr,
                                            TargetInstruction* offset) {
  AARCH64Opcode opcode = AARCH64_OP(ldr);
  for (size_t i = 0; load_opcodes[i].type_func != NULL; i++) {
    if (load_opcodes[i].type_func(node->type)) {
      opcode = load_opcodes[i].load;
      break;
    }
  }
  assert(opcode != 0);
  return Emit(g, NewInstruction2(opcode, addr, offset));
}

static TargetInstruction* MoveImmediate(AARCH64Generator* g, TargetInstruction* src, int size) {
  uint64_t value = TargetIntValue(src);
  return movi(g, size, GetIntConstant(g, NULL,
                                                     kTargetType64Bit, value));
}

static TargetInstruction* TlsGetAddrCall(AARCH64Generator* g, IRNode* node) {
  IRVariable* variable = (IRVariable*)node;
  TargetInstruction* symbol = GetSymbol(g, node, variable->symbol);
  TargetInstruction* index = Emit(
      g, SetInstructionSize(NewInstruction1(AARCH64_OP(tlsgd), symbol),
                            kSize64Bit));
  g->not_leaf = true;
  g->base.num_calls++;
  /* Mach-O tlsgd materializes the TLV descriptor.  __tlv_get_addr takes that
   * descriptor in x0 and returns the thread's address in x0.  The thunk
   * itself is the descriptor's first word and must not overwrite x0. */
  if (compiler != NULL && compiler->native_object) {
    TargetInstruction* arg0 =
        SetDestOrMove(g, index, IntArgumentRegister(g, 0), AARCH64_OP(mov));
    TargetInstruction* thunk = Emit(
        g, SetInstructionSize(NewInstruction2(AARCH64_OP(ldr), arg0, ZeroImm(g)),
                              kSize64Bit));
    TargetInstruction* pinned = PinCallTargetToX9(g, thunk);
    TargetInstruction* regarg =
        Emit(g, NewInstruction2(AARCH64_OP(regarg), NULL, arg0));
    return Emit(g, NewInstruction2(AARCH64_OP(blr), pinned, regarg));
  }
  TargetInstruction* arg0 =
      SetDestOrMove(g, index, IntArgumentRegister(g, 0), AARCH64_OP(mov));
  TargetInstruction* regarg =
      Emit(g, NewInstruction2(AARCH64_OP(regarg), NULL, arg0));
  TargetInstruction* fn = GetSymbol(g, NULL, g->base.__tls_get_addr);
  return Emit(g, NewInstruction2(AARCH64_OP(bl), fn, regarg));
}

static TargetInstruction* GetTlsVariableAddress(AARCH64Generator* g,
                                                IRNode* node) {
  if (compiler->tls_model != TLS(local_exec)) {
    return TlsGetAddrCall(g, node);
  }

  IRVariable* variable = (IRVariable*)node;
  TargetInstruction* symbol = GetSymbol(g, node, variable->symbol);
  // TPIDR_EL0 is read into an ordinary allocatable register.  Do not reuse a
  // function-wide cached value here: later code may legally clobber that
  // register before another TLS access (for example, strtoll's second errno
  // assignment on its overflow path).
  TargetInstruction* thread_pointer =
      Emit(g, NewInstruction(AARCH64_OP(tp)));
  TargetInstruction* high =
      Emit(g, NewInstruction2(AARCH64_OP(add), thread_pointer, symbol));
  high->flags |= AARCH64_TPREL_HI_RELOC;
  TargetInstruction* low =
      Emit(g, NewInstruction2(AARCH64_OP(add), high, symbol));
  low->flags |= AARCH64_TPREL_LO_RELOC;
  return low;
}

// Materialize a value into a register.  This loads a constant into a register
// or returns the instruction associated with the node if it's
// already in a register.
static TargetInstruction* Materialize1(AARCH64Generator* g, IRNode* node) {
  if (IRIsThreadVariable(node)) {
    return GetTlsVariableAddress(g, node);
  }

  if (IRIsConst(node)) {
    switch (node->opcode) {
      case IR_OP(const8):
      case IR_OP(const16):
      case IR_OP(const32):
         if (IRIsZero(node)) {
          return ZeroReg(g);
        } else {
          return MoveImmediate(g, GetLoweredNode(node), kSize32Bit);
        }
        
      case IR_OP(const64):
      case IR_OP(consta):
        if (IRIsZero(node)) {
         return ZeroReg(g);
       } else {
         return MoveImmediate(g, GetLoweredNode(node), kSize64Bit);
       }
        
      case IR_OP(constf): {
        // The constant's fvalue field is always in double precision; round it
        // to single precision and materialize the 32-bit single bit pattern in
        // a general register, then bit-cast it into a single (s) FP register.
        double dvalue = ((IRConstant*)node)->value.fvalue;
        float fvalue = (float)dvalue;
        uint32_t bits;
        memcpy(&bits, &fvalue, sizeof(bits));
        TargetInstruction* c;
        if (bits == 0) {
          c = ZeroReg(g);
        } else {
          c = MoveImmediate(g, GetIntConstant(g, NULL, kTargetType32Bit, (int64_t)bits), kSize32Bit);
        }
        // fmov Sd, Wn reinterprets the integer bit pattern as a single; fcvt
        // is an FP-to-FP precision conversion and cannot take a general
        // register source.
        return Emit(g, SetInstructionSize(NewInstruction1(AARCH64_OP(fmov), c),
                                          kSize32Bit));
      }
      case IR_OP(constd): {
        double value = ((IRConstant*)node)->value.fvalue;
        int64_t bits = *(int64_t*)(&value);
        TargetInstruction* c;
        if (bits == 0) {
          c = ZeroReg(g);
        } else {
          c = MoveImmediate(g, GetIntConstant(g, NULL, kTargetType64Bit, bits), kSize64Bit);

        }
        // fmov Dd, Xn reinterprets the integer bit pattern as a double; fcvt
        // is an FP-to-FP precision conversion and cannot take a general
        // register source.
        return Emit(g, SetInstructionSize(NewInstruction1(AARCH64_OP(fmov), c),
                                          kSize64Bit));
      }
      default:
        assert(false);
    }
  }
  if (IRIsAutoVariable(node)) {
    IRVariable* var = (IRVariable*)node;
    if (TypeIsVLAObject(node->type)) {
      IRNode* addr = var->symbol->value.other;
      return GetLoweredNode(addr);
    } else {
      int32_t var_offset = node->data.ivalue;
      if (AARCH64_IS_REG_VAR(var_offset)) {
        // Variable is in a register.
        int var_num = var_offset & ~AARCH64_REG_VAR;
        if (TypeUsesHardwareFloatRegister(node->type)) {
          return FloatingPointVariableRegister(g, var_num, var->symbol);
        } else {
          return IntVariableRegister(g, var_num, var->symbol);
        }
      }

      // Auto variable is in the stack frame.  These are accessed through
      // the frame pointer with a negative offset.
      TargetInstruction* addr = FramePointer(g);
      return OffsetFrom(g, addr, LocalVariableOffset(g, var_offset));
    }
  } else if (IRIsArgument(node)) {
    int32_t var_offset = node->data.ivalue;
    // A struct/union larger than 8 bytes was passed by reference: the register
    // or frame slot holds a pointer to the caller's copy, which *is* the
    // address of the parameter.
    bool by_ref_struct =
        TypePassedAsAArch64Aggregate(node->type) && node->type->size > 8;
    if (AARCH64_IS_REG_VAR(var_offset)) {
      // Argument is in a register.
      IRVariable* var = (IRVariable*)node;
      int var_num = var_offset & ~AARCH64_REG_VAR;
      if (TypeUsesHardwareFloatRegister(node->type)) {
        return FloatingPointVariableRegister(g, var_num, var->symbol);
      } else {
        // For a by-reference struct the register already holds the pointer.
        return IntVariableRegister(g, var_num, var->symbol);
      }
    } else if (by_ref_struct) {
      // Load the pointer from the frame slot; that pointer is the address.
      TargetInstruction* slot = OffsetFrom(g, FramePointer(g), var_offset);
      return Emit(g, SetInstructionSize(
                         NewInstruction2(AARCH64_OP(ldr), slot, ZeroImm(g)),
                         kSize64Bit));
    } else {
      // Argument is on the stack.
      TargetInstruction* addr = FramePointer(g);
      return OffsetFrom(g, addr, var_offset);
    }
  } else if (IRIsStaticVariable(node)) {
    // The address of static variables need to be moved into a register.

    return LoadStaticVariableAddress(g, node);
  }

  // Node is not a variable, it must be an already-lowered expression.
  return GetLoweredNode(node);
}

// True when Materialize1 returns the *address* of a memory-resident object
// rather than a value held in a register.  Such an address is always a 64-bit
// pointer, so its width must not be reduced to the (possibly narrower) object
// type by CopyOrSetInstructionSize.
static bool MaterializesToAddress(IRNode* node) {
  if (IRIsThreadVariable(node)) {
    return true;
  }

  if (IRIsStaticVariable(node)) {
    return true;
  }
  if (IRIsAutoVariable(node) || IRIsArgument(node)) {
    if (TypeIsVLAObject(node->type)) {
      return true;
    }
    int32_t var_offset = node->data.ivalue;
    return !AARCH64_IS_REG_VAR(var_offset);
  }
  return false;
}

static TargetInstruction* Materialize(AARCH64Generator* g, IRNode* node) {
  TargetInstruction* inst = Materialize1(g, node);
  if (MaterializesToAddress(node)) {
    // The instruction already carries the correct 64-bit pointer width.
    return inst;
  }
  if (node->opcode == IR_OP(signextendi) ||
      node->opcode == IR_OP(zeroextendi)) {
    // LowerSignExtend / LowerZeroExtend have already sized the result (sxtw,
    // UBFX, or a 64-bit shift pair) to the width required by the operation.
    // A narrowing extend's IR type is the narrow result; resizing here would
    // emit an out-of-range shift (e.g. asr w, w, #48).
    return inst;
  }
  if (node->opcode == IR_OP(cast) || node->opcode == IR_OP(pusharg)) {
    // Both wrappers share their input's instruction. Resizing it here can
    // truncate a value still live after a call, e.g. f((int)wide); use(wide).
    // LowerCall sizes the outgoing argument copy separately.
    return inst;
  }
  if (IRIsLoadOnly(node)) {
    // A load instruction is already sized correctly by LowerLoad according to
    // the loaded type (e.g. load32 -> 32-bit, load64/loada -> 64-bit).  Running
    // CopyOrSetInstructionSize here would instead copy the size of the load's
    // address operand (always a 64-bit pointer), widening a narrow load to 64
    // bits.  That makes the load read 8 bytes from a 4-byte object, so when the
    // value is then used as an address offset (e.g. mul-by-1 index scaling for
    // a char array) the garbage high bits corrupt the computed address.
    return inst;
  }
  return CopyOrSetInstructionSize(node, inst);
}

static void ApplyFixups(AARCH64Generator* g, IRNode* label_node) {
  TargetApplyFixups(&g->base, label_node);
}

static bool IsPowerOf2(int64_t v) {
  return v != 0 && (v & (v - 1)) == 0;
}

// Given a number that is a power of 2, what is the log (base 2) of it.
static int64_t Log2(int64_t v) {
  static const int MultiplyDeBruijnBitPosition2[32] =
  {
    0, 1, 28, 2, 29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4, 8,
    31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6, 11, 5, 10, 9
  };
  return MultiplyDeBruijnBitPosition2[(uint32_t)(v * 0x077CB531U) >> 27];
}

// Count the number of 1 bits in the integer up to maxbits in length.
static int PopulationCount(uint64_t x) {
  int c = 0;
  for (; x != 0; x &= x - 1) {
      c++;
  }
  return c;
}

// It's worth multiplying by a constant using shifts and adds
// if the number of shift and add instructions is less than the number of
// cycles it takes for the mul instruction.
//
// Since this is a 64 bit processor, that's
// 8 cycles to multiply two 64 bit numbers.  Each 1-bit in the constant
// causes the emission of a shift instruction and these need to be added
// together.  Therefore the number of instructions for a n bits is
// n + (n - 1) = 2n-1.  However for bit 0 we don't do the shift but instead
// use the input value directly.
//
// Let's assume that both a slli and an add instruction take 1 cycle.
static TargetInstruction* MultiplyByConstant(AARCH64Generator* g,
                                             IRNode* node,
                                             IRNode* variable,
                                             IRConstant* constant) {
  int size = (node->type != NULL && node->type->size > 4) ? kSize64Bit
                                                          : kSize32Bit;
  int width_bits = size == kSize64Bit ? 64 : 32;
  int64_t value = size == kSize32Bit ? (int64_t)(int32_t)constant->value.ivalue
                                     : constant->value.ivalue;
  if (value <= 1) {
    return NULL;
  }
  uint64_t uval = size == kSize32Bit ? (uint64_t)(uint32_t)value
                                     : (uint64_t)value;
  int tz = 0;
  while ((uval & 1) == 0) {
    tz++;
    uval >>= 1;
  }
  if (uval == 1) {
    if (tz <= 0 || tz >= width_bits) {
      return NULL;
    }
    return SetInstructionSize(
        NewInstruction2(AARCH64_OP(lsl), Materialize(g, variable),
                        GetIntConstant(g, NULL, kTargetType32Bit, tz)),
        size);
  }
  // `((1 << a) + 1) << tz`: emit `add sum, x, x, lsl #a` (via CombineShiftedAdds)
  // optionally followed by `lsl res, sum, #tz`.  `input` is never used after
  // `sum`, avoiding two simultaneously live shifted terms of `input`.
  if (PopulationCount((int64_t)uval) == 2) {
    uint64_t hi = uval - 1;
    if (!IsPowerOf2((int64_t)hi)) {
      return NULL;
    }
    int a = Log2((int64_t)hi);
    if (a <= 0 || a >= width_bits || tz >= width_bits) {
      return NULL;
    }
    TargetInstruction* input = Materialize(g, variable);
    TargetInstruction* shifted = Emit(
        g, SetInstructionSize(
               NewInstruction2(AARCH64_OP(lsl), input,
                               GetIntConstant(g, NULL, kTargetType32Bit, a)),
               size));
    TargetInstruction* sum = SetInstructionSize(
        NewInstruction2(AARCH64_OP(add), input, shifted), size);
    if (tz == 0) {
      return sum;
    }
    sum = Emit(g, sum);
    return SetInstructionSize(
        NewInstruction2(AARCH64_OP(lsl), sum,
                        GetIntConstant(g, NULL, kTargetType32Bit, tz)),
        size);
  }
  return NULL;
}

static TargetInstruction* LowerModulo(AARCH64Generator* g, IRNode* node,
                                      AARCH64Opcode div_opcode) {
  IRNode* op1 = node->inputs.value.p[0];
  IRNode* op2 = node->inputs.value.p[1];
  TargetInstruction* lhs = Materialize(g, op1);
  TargetInstruction* rhs = Materialize(g, op2);
  int size = node->type->size > 4 ? kSize64Bit : kSize32Bit;
  /*
   * Keep the dividend in its own vreg across the divide. msub's Ra must still
   * hold the original lhs when the remainder is formed (lhs - quot*rhs). If
   * RA reuses the dividend's physreg as the udiv dest or drops its last-use
   * at the divide, Ra can become a stale register and `%` yields garbage
   * (seen in co::MakeTimer: timerfd deadlines collapsed to "now").
   */
  TargetInstruction* lhs_hold = movi(g, size, lhs);
  TargetInstruction* quotient_tmp = Emit(g, NewInstruction(AARCH64_OP(tmp)));
  // The divide takes the width of the operation, not of `lhs`: an int
  // argument arrives in a 64-bit register whose upper half is undefined.
  TargetInstruction* divide =
      Emit(g, SetInstructionSize(NewInstruction2(div_opcode, lhs_hold, rhs),
                                 size));
  divide->dest = quotient_tmp;
  return NewInstruction3(AARCH64_OP(msub), quotient_tmp, rhs, lhs_hold);
}


// The condition true exactly when `cond` is false, or `al` if there is none.
static AARCH64Opcode InverseCondition(AARCH64Opcode cond) {
  switch (cond) {
    case AARCH64_OP(eq): return AARCH64_OP(ne);
    case AARCH64_OP(ne): return AARCH64_OP(eq);
    case AARCH64_OP(cs): return AARCH64_OP(cc);
    case AARCH64_OP(hs): return AARCH64_OP(lo);
    case AARCH64_OP(cc): return AARCH64_OP(cs);
    case AARCH64_OP(lo): return AARCH64_OP(hs);
    case AARCH64_OP(mi): return AARCH64_OP(pl);
    case AARCH64_OP(pl): return AARCH64_OP(mi);
    case AARCH64_OP(vs): return AARCH64_OP(vc);
    case AARCH64_OP(vc): return AARCH64_OP(vs);
    case AARCH64_OP(hi): return AARCH64_OP(ls);
    case AARCH64_OP(ls): return AARCH64_OP(hi);
    case AARCH64_OP(ge): return AARCH64_OP(lt);
    case AARCH64_OP(lt): return AARCH64_OP(ge);
    case AARCH64_OP(gt): return AARCH64_OP(le);
    case AARCH64_OP(le): return AARCH64_OP(gt);
    default: return AARCH64_OP(al);
  }
}

// The condition that tests `b OP a` after `cmp b, a` when `cond` tested
// `a OP b` after `cmp a, b`.
static AARCH64Opcode SwappedOperandsCondition(AARCH64Opcode cond) {
  switch (cond) {
    case AARCH64_OP(lt): return AARCH64_OP(gt);
    case AARCH64_OP(gt): return AARCH64_OP(lt);
    case AARCH64_OP(le): return AARCH64_OP(ge);
    case AARCH64_OP(ge): return AARCH64_OP(le);
    case AARCH64_OP(lo): return AARCH64_OP(hi);
    case AARCH64_OP(hi): return AARCH64_OP(lo);
    case AARCH64_OP(ls): return AARCH64_OP(hs);
    case AARCH64_OP(hs): return AARCH64_OP(ls);
    default: return cond;
  }
}

static TargetInstruction* LowerExpression(AARCH64Generator* g, IRNode* node) {
  // If we have already lowered the IR node, return it.
  if (node->data.ptr != NULL) {
    return node->data.ptr;
  }

  // Logical NOT (!x).  This is distinct from one's-complement (~x): the result
  // is 1 when the operand is zero and 0 otherwise.  Materialize it as
  // "cmp x, #0 ; cset rd, eq" rather than the bitwise mvn used by onescomp.
  if (node->opcode == IR_OP(noti) || node->opcode == IR_OP(nota)) {
    IRNode* op = node->inputs.value.p[0];
    int compare_size = (op->type->size > 4) ? kSize64Bit : kSize32Bit;
    int result_size = (node->type->size > 4) ? kSize64Bit : kSize32Bit;
    TargetInstruction* value = Materialize(g, op);
    // `!` of a comparison just computed for it alone is the inverse
    // condition on the flags that comparison set.
    AARCH64Opcode inverse = AARCH64_OP(al);
    if ((AARCH64Opcode)(int)value->opcode == AARCH64_OP(cset) &&
        value->dest == NULL && op->outputs.length == 1 &&
        TargetLastInstruction(&g->base) == value) {
      inverse = InverseCondition(
          (AARCH64Opcode)(int)value->operand[0]->opcode);
    }
    if (inverse != AARCH64_OP(al)) {
      TargetInstruction* result = SetInstructionSize(
          NewInstruction1(AARCH64_OP(cset),
                          Condition(g, inverse, result_size)),
          result_size);
      result->flags |= kAARCH64ComparisonGenerated;
      Emit(g, result);
      TargetInstruction* dest = GetDestInstruction(g, node);
      if (dest != NULL) {
        result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
      }
      return SetLoweredNode(node, result);
    }
    // The immediate form of cmp reads register 31 as sp, so a zero operand
    // (a constant such as a `false` template argument) compares against zr.
    TargetInstruction* zero =
        (AARCH64Opcode)(int)value->opcode == AARCH64_OP(zr)
            ? value
            : GetIntConstant(g, NULL, kTargetType32Bit, 0);
    Emit(g, SetInstructionSize(NewInstruction2(AARCH64_OP(cmp), value, zero),
                               compare_size));
    TargetInstruction* result = SetInstructionSize(
        NewInstruction1(AARCH64_OP(cset),
                        Condition(g, AARCH64_OP(eq), result_size)),
        result_size);
    result->flags |= kAARCH64ComparisonGenerated;
    Emit(g, result);
    TargetInstruction* dest = GetDestInstruction(g, node);
    if (dest != NULL) {
      result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
    }
    return SetLoweredNode(node, result);
  }

  if (node->opcode == IR_OP(rotli) || node->opcode == IR_OP(rotri) ||
      node->opcode == IR_OP(clzi) || node->opcode == IR_OP(ctzi)) {
    IRNode* input = node->inputs.value.p[0];
    int size = ((node->flags & kIRBitWidth64) != 0 ||
                (node->type != NULL && node->type->size > 4))
                   ? kSize64Bit
                   : kSize32Bit;
    TargetInstruction* source = Materialize(g, input);
    TargetInstruction* result;
    if (node->opcode == IR_OP(clzi)) {
      result = SetInstructionSize(NewInstruction1(AARCH64_OP(clz), source), size);
    } else if (node->opcode == IR_OP(ctzi)) {
      TargetInstruction* reversed = Emit(
          g, SetInstructionSize(NewInstruction1(AARCH64_OP(rbit), source), size));
      result =
          SetInstructionSize(NewInstruction1(AARCH64_OP(clz), reversed), size);
    } else {
      TargetInstruction* amount = Materialize(g, node->inputs.value.p[1]);
      if (node->opcode == IR_OP(rotli)) {
        amount = Emit(g, SetInstructionSize(
                             NewInstruction1(AARCH64_OP(neg), amount), size));
      }
      result = SetInstructionSize(
          NewInstruction2(AARCH64_OP(rorv), source, amount), size);
    }
    Emit(g, result);
    TargetInstruction* dest = GetDestInstruction(g, node);
    if (dest != NULL) {
      result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
    }
    return SetLoweredNode(node, result);
  }

  AARCH64Opcode opcode = IR2RV(node->opcode, TypeIsUnsigned(node->type));
  if (node->opcode == IR_OP(i2f) || node->opcode == IR_OP(i2d)) {
    TypeRecord* from = ((IRNode*)node->inputs.value.p[0])->type;
    if (from != NULL && TypeIsUnsigned(from)) {
      opcode = AARCH64_OP(ucvtf);
    }
  }
  assert(node->inputs.length <= 2);
  TargetInstruction* inst = NULL;
  bool ref_counts_ok =
      false;  // True if we don't need to update operand ref counts.
  bool swapped_add_operands = false;
  
  // Do some strength reduction if we can.
  switch (opcode) {
    default:
      // All others are handled below.
      break;
    case AARCH64_OP(add): {
      // We have an add with constant instruction.  Use it if we can.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op1) && IRIsConst(op2)) {
        uint64_t value =
            (uint64_t)((IRConstant*)op1)->value.ivalue +
            (uint64_t)((IRConstant*)op2)->value.ivalue;
        inst = NewInstruction1(
            AARCH64_OP(mov),
            GetIntConstant(g, NULL,
                           (node->opcode == IR_OP(adda) ||
                            node->opcode == IR_OP(suba) ||
                            (node->type != NULL && node->type->size > 4))
                               ? kTargetType64Bit
                               : kTargetType32Bit,
                           (int64_t)value));
        break;
      }
      // Adds are commutative so we can have a const as first or
      // second operand.
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        if (IsAddSubImmediate(c)) {
          TargetInstruction* lhs = Materialize(g, op1);
          if ((AARCH64Opcode)(int)lhs->opcode == AARCH64_OP(zr)) {
            inst = NewInstruction1(AARCH64_OP(mov), GetLoweredNode(op2));
          } else {
            inst = (TargetInstruction*)NewInstruction(AARCH64_OP(add));
            inst->operand[0] = lhs;
            inst->operand[1] = GetLoweredNode(op2);
          }
        }
      } else if (IRIsConst(op1)) {
        int64_t c = ((IRConstant*)op1)->value.ivalue;
        if (IsAddSubImmediate(c)) {
          TargetInstruction* rhs = Materialize(g, op2);
          if ((AARCH64Opcode)(int)rhs->opcode == AARCH64_OP(zr)) {
            inst = NewInstruction1(AARCH64_OP(mov), GetLoweredNode(op1));
          } else {
            inst = (TargetInstruction*)NewInstruction(AARCH64_OP(add));
            inst->operand[0] = rhs;
            inst->operand[1] = GetLoweredNode(op1);
            swapped_add_operands = true;
          }
        }
      }
      break;
    }

    case AARCH64_OP(sub): {
      // A subtract immediate can be done using an addi with the negative of the
      // immediate.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op1) && IRIsConst(op2)) {
        uint64_t value =
            (uint64_t)((IRConstant*)op1)->value.ivalue -
            (uint64_t)((IRConstant*)op2)->value.ivalue;
        inst = NewInstruction1(
            AARCH64_OP(mov),
            GetIntConstant(g, NULL,
                           (node->opcode == IR_OP(adda) ||
                            node->opcode == IR_OP(suba) ||
                            (node->type != NULL && node->type->size > 4))
                               ? kTargetType64Bit
                               : kTargetType32Bit,
                           (int64_t)value));
      } else if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        if (IsAddSubImmediate(c)) {
          TargetInstruction* lhs = Materialize(g, op1);
          if ((AARCH64Opcode)(int)lhs->opcode == AARCH64_OP(zr)) {
            inst = NewInstruction1(
                AARCH64_OP(mov),
                GetIntConstant(g, NULL,
                               (node->opcode == IR_OP(adda) ||
                                node->opcode == IR_OP(suba) ||
                                (node->type != NULL && node->type->size > 4))
                                   ? kTargetType64Bit
                                   : kTargetType32Bit,
                               (int64_t)(0 - (uint64_t)c)));
          } else {
            inst = (TargetInstruction*)NewInstruction(AARCH64_OP(sub));
            inst->operand[0] = lhs;
            inst->operand[1] =
                GetIntConstant(g, NULL, kTargetType32Bit, c);
          }
        }
      }
    }
      break;
    case AARCH64_OP(lsl):
    case AARCH64_OP(lsr):
    case AARCH64_OP(asr): {
      // There are constant shift operations.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        // TODO: what about a shift out of range?
        if (c == 0) {
          // A shift of 0 is a mv.
          inst = NewInstruction(AARCH64_OP(mov));
          inst->operand[0] = Materialize(g, op1);
        } else {
          switch (opcode) {
            case AARCH64_OP(lsl):
              opcode = AARCH64_OP(lsl);
              break;
            case AARCH64_OP(lsr):
              opcode = AARCH64_OP(lsr);
              break;
            case AARCH64_OP(asr):
              opcode = AARCH64_OP(asr);
              break;
            default:
              break;
          }
          inst = (TargetInstruction*)NewInstruction(opcode);
          inst->operand[0] = Materialize(g, op1);
          inst->operand[1] = GetLoweredNode(op2);
        }
      } else {
        AARCH64Opcode var_opcode = opcode;
        switch (opcode) {
          case AARCH64_OP(lsl):
            var_opcode = AARCH64_OP(lslv);
            break;
          case AARCH64_OP(lsr):
            var_opcode = AARCH64_OP(lsrv);
            break;
          case AARCH64_OP(asr):
            var_opcode = AARCH64_OP(asrv);
            break;
          default:
            break;
        }
        inst = NewInstruction2(var_opcode, Materialize(g, op1), Materialize(g, op2));
      }
      break;
    }
    case AARCH64_OP(mul): {
      // If we are multiplying by a constant we can use shifts and
      // adds.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op1) || IRIsConst(op2)) {
        if (IRIsConst(op1) && IRIsConst(op2)) {
          int64_t prod = (int64_t)((uint64_t)((IRConstant*)op1)->value.ivalue *
                                   (uint64_t)((IRConstant*)op2)->value.ivalue);
          inst = NewInstruction1(
              AARCH64_OP(mov),
              GetIntConstant(g, NULL,
                             (node->type != NULL && node->type->size > 4)
                                 ? kTargetType64Bit
                                 : kTargetType32Bit,
                             prod));
          ref_counts_ok = true;
          break;
        }
        // One is constant, put it on the right of the slli instruction.
        if (IRIsConst(op1)) {
          int64_t c = ((IRConstant*)op1)->value.ivalue;
          if (c == 0) {
            // Multiply by zero is zero
            inst = ZeroReg(g);
          } else if (c == 1) {
            // Multiply by 1 is a mv.
            inst = NewInstruction(AARCH64_OP(mov));
            inst->operand[0] = Materialize(g, op2);
          } else if (c == -1) {
            inst = NewInstruction1(AARCH64_OP(neg), Materialize(g, op2));
            ref_counts_ok = true;
          } else {
            inst = MultiplyByConstant(g, node, op2, (IRConstant*)op1);
            if (inst == NULL) {
              break;
            }
            ref_counts_ok = true;
          }
        } else {
          int64_t c = ((IRConstant*)op2)->value.ivalue;
          if (c == 0) {
            // Multiply by zero is zero
            inst = ZeroReg(g);
          } else if (c == 1) {
            // Multiply by 1 is a mv.
            inst = NewInstruction(AARCH64_OP(mov));
            inst->operand[0] = Materialize(g, op1);
          } else if (c == -1) {
            inst = NewInstruction1(AARCH64_OP(neg), Materialize(g, op1));
            ref_counts_ok = true;
          } else {
            inst = MultiplyByConstant(g, node, op1, (IRConstant*)op2);
            if (inst == NULL) {
              break;
            }
            ref_counts_ok = true;
          }
        }
      }
      break;
    }
    case AARCH64_OP(udiv):
    case AARCH64_OP(sdiv): {
      // If we are dividing by a constant power of 2 we can use a shift.
      // TODO: other constants can be done too.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        // TODO: can we give an error on division by zero here?
        if (c == 1) {
          // Division by 1 is a mv.
          inst = NewInstruction(AARCH64_OP(mov));
          inst->operand[0] = Materialize(g, op1);
        } else if (TypeIsUnsigned(node->type) && IsPowerOf2(c) && c < 64) {
          // An arithmetic shift would round a negative dividend toward
          // negative infinity rather than zero, so only unsigned division
          // becomes a shift.
          c = Log2(c);
          inst =
              NewInstruction2(AARCH64_OP(lsr), Materialize(g, op1),
                              GetIntConstant(g, NULL, kTargetType32Bit, c));
          ref_counts_ok = true;
        } else if (!TypeIsUnsigned(node->type) && c > 1 && IsPowerOf2(c) &&
                   node->type != NULL &&
                   (node->type->size == 4 || node->type->size == 8)) {
          int width_bits = node->type->size == 8 ? 64 : 32;
          int size = node->type->size == 8 ? kSize64Bit : kSize32Bit;
          int k = Log2(c);
          if (k >= 1 && k < width_bits) {
            TargetInstruction* lhs = Materialize(g, op1);
            TargetInstruction* bias;
            if (k == 1) {
              bias = Emit(g, SetInstructionSize(
                                 NewInstruction2(
                                     AARCH64_OP(lsr), lhs,
                                     GetIntConstant(g, NULL, kTargetType32Bit,
                                                    width_bits - 1)),
                                 size));
            } else {
              TargetInstruction* sign = Emit(
                  g, SetInstructionSize(
                         NewInstruction2(
                             AARCH64_OP(asr), lhs,
                             GetIntConstant(g, NULL, kTargetType32Bit,
                                            width_bits - 1)),
                         size));
              bias = Emit(g, SetInstructionSize(
                                 NewInstruction2(
                                     AARCH64_OP(lsr), sign,
                                     GetIntConstant(g, NULL, kTargetType32Bit,
                                                    width_bits - k)),
                                 size));
            }
            TargetInstruction* sum = Emit(
                g, SetInstructionSize(
                       NewInstruction2(AARCH64_OP(add), lhs, bias), size));
            inst = SetInstructionSize(
                NewInstruction2(AARCH64_OP(asr), sum,
                                GetIntConstant(g, NULL, kTargetType32Bit, k)),
                size);
            ref_counts_ok = true;
          }
        }
      }

      break;
    }

    case AARCH64_OP(umod):
    case AARCH64_OP(smod): {
      // If we are moding an unsigned value by a constant power of 2 we can use
      // an AND. Signed modulo needs truncation toward zero, so use div/msub.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        // TODO: can we give an error on division by zero here?
        if (opcode == AARCH64_OP(umod) && IsPowerOf2(c) &&
            AARCH64IsLogicalImmediate(c - 1, node->type->size > 4)) {
          int64_t mask = c - 1;
          inst =
                 NewInstruction2(AARCH64_OP(and), Materialize(g, op1),
                                 GetIntConstant(g, NULL, kTargetType32Bit, mask));
          ref_counts_ok = true;
        }
      }
      if (inst == NULL) {
        inst = LowerModulo(g, node, opcode == AARCH64_OP(umod) ? AARCH64_OP(udiv) : AARCH64_OP(sdiv));
        ref_counts_ok = true;
      }
      break;
    }
      
    case AARCH64_OP(and): {
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        int mask_bytes = c == 0xff ? 1 : c == 0xffff ? 2 : 0;
        if (c == 0) {
          // Anding with zero is zero.
          inst = ZeroReg(g);
        } else if (mask_bytes != 0 && node->dest == NULL && op1->type != NULL &&
                   op1->type->size == node->type->size &&
                   KnownZeroExtendedBytes(Materialize(g, op1)) <= mask_bytes) {
          // The mask cannot clear anything.
          inst = GetLoweredNode(op1);
        } else if (AARCH64IsLogicalImmediate(c, node->type->size > 4)) {
          inst = (TargetInstruction*)NewInstruction(AARCH64_OP(and));
          inst->operand[0] = Materialize(g, op1);
          inst->operand[1] = GetLoweredNode(op2);
        }
      }
      break;
    }

    case AARCH64_OP(orr): {
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        if (c == 0) {
          // ORing with zero is nop.
          inst = GetLoweredNode(op1);
        } else if (AARCH64IsLogicalImmediate(c, node->type->size > 4)) {
          inst = (TargetInstruction*)NewInstruction(AARCH64_OP(orr));
          inst->operand[0] = Materialize(g, op1);
          inst->operand[1] = GetLoweredNode(op2);
        }
        break;
      }
      // `ori(x, lsli(y, n))` → `orr x, y, lsl #n` using the shared oplsl
      // marker (same form as scaled address adds).  Avoids a separate lsl
      // for Z-flag merges without inventing mid-block oplsl markers.
      IRNode* shift_op = NULL;
      IRNode* base_op = NULL;
      if (op2->opcode == IR_OP(lsli) && op2->dest == NULL &&
          op2->inputs.length >= 2 && IRIsIntConst(op2->inputs.value.p[1])) {
        shift_op = op2;
        base_op = op1;
      } else if (op1->opcode == IR_OP(lsli) && op1->dest == NULL &&
                 op1->inputs.length >= 2 && IRIsIntConst(op1->inputs.value.p[1])) {
        shift_op = op1;
        base_op = op2;
      }
      if (shift_op != NULL && !IRIsConst(base_op)) {
        int64_t amount = IRIntConstValue(shift_op->inputs.value.p[1]);
        int width = (node->type != NULL && node->type->size > 4) ? 64 : 32;
        if (amount > 0 && amount < width && shift_op->outputs.length == 1) {
          inst = (TargetInstruction*)NewInstruction4(
              AARCH64_OP(orr), Materialize(g, base_op),
              Materialize(g, shift_op->inputs.value.p[0]), lsl(g),
              GetIntConstant(g, NULL, kTargetType32Bit, amount));
          ref_counts_ok = true;
        }
      }
      break;
    }
  }

  if (inst == NULL) {
    inst = (TargetInstruction*)NewInstruction(opcode);
    for (size_t i = 0; i < node->inputs.length; i++) {
      IRNode* input = node->inputs.value.p[i];
      inst->operand[i] = Materialize(g, input);
    }
  }

  // AArch64 register-form address arithmetic is performed in X registers.
  // A 32-bit integer is only the low W view of its 64-bit register.  Widen
  // variable 32-bit offsets explicitly before 64-bit pointer arithmetic.
  if ((node->opcode == IR_OP(adda) || node->opcode == IR_OP(suba)) &&
      node->inputs.length == 2 &&
      inst->opcode != (TargetOpcode)AARCH64_OP(mov)) {
    for (int i = 0; i < 2; i++) {
      IRNode* offset = node->inputs.value.p[i];
      if (IRIsConst(offset) || offset->type == NULL ||
          !TypeIsIntegral(offset->type) || offset->type->size != 4) {
        continue;
      }
      int offset_op = swapped_add_operands ? (1 - i) : i;
      TargetInstruction* off_inst = inst->operand[offset_op];
      if (off_inst == NULL || TargetIsConst(off_inst)) {
        continue;
      }
      int zero_bytes = KnownZeroExtendedBytes(off_inst);
      if (!TypeIsUnsigned(offset->type)) {
        // uint16_t indices promote to signed int but are still non-negative;
        // ldrh/zero-extend (< 4 bytes) already clear bit 31, so sxtw is
        // redundant.  A 4-byte zero-extension leaves bit 31 intact and still
        // needs sxtw when reinterpreted as signed.
        if (zero_bytes >= 4) {
          inst->operand[offset_op] =
              Emit(g, SetInstructionSize(
                          NewInstruction1(AARCH64_OP(sxtw), off_inst),
                          kSize64Bit));
        }
      } else if (zero_bytes > 4 && !ClearsUpperHalf(off_inst)) {
        inst->operand[offset_op] =
            Emit(g, SetInstructionSize(
                        NewInstruction3(
                            AARCH64_OP(ubfx), off_inst,
                            GetIntConstant(g, NULL, kTargetType32Bit, 0),
                            GetIntConstant(g, NULL, kTargetType32Bit, 32)),
                        kSize64Bit));
      }
    }
  }

  // A 32-bit integer narrowed from a 64-bit value is only the low W view of
  // that register, and the conversion reads the X register; extend it so the
  // upper half is ignored.
  if ((node->opcode == IR_OP(i2f) || node->opcode == IR_OP(i2d)) &&
      node->inputs.length == 1) {
    TypeRecord* from = ((IRNode*)node->inputs.value.p[0])->type;
    if (from != NULL && TypeIsIntegral(from) && from->size == 4 &&
        inst->operand[0] != NULL && !TargetIsConst(inst->operand[0])) {
      TargetInstruction* extended =
          TypeIsUnsigned(from)
              ? NewInstruction2(AARCH64_OP(and), inst->operand[0],
                                GetIntConstant(g, NULL, kTargetType64Bit,
                                               0xffffffffLL))
              : NewInstruction1(AARCH64_OP(sxtw), inst->operand[0]);
      inst->operand[0] = Emit(g, SetInstructionSize(extended, kSize64Bit));
    }
  }

  // A `tmp` merge slot (used for ?: / && / ||) carries no register class in its
  // opcode, so mark it floating-point when its value is, ensuring the allocator
  // routes the producing instruction's result through an FP register.
  if (opcode == AARCH64_OP(tmp) && TypeUsesHardwareFloatRegister(node->type)) {
    inst->flags |= AARCH64_INST_FP;
  }

  CopyOrSetInstructionSize(node, inst);
  if (!ref_counts_ok) {
    TargetUpdateOperandUsers(inst);
  }
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (dest != NULL && inst != NULL) {
    AARCH64Opcode mov_opcode = TypeUsesHardwareFloatRegister(node->type)
                                   ? (node->type->size > 4 ? AARCH64_OP(fmv_d)
                                                           : AARCH64_OP(fmv_s))
                                   : AARCH64_OP(mov);
    inst = SetDestOrMove(g, inst, dest, mov_opcode);
  }
  SetLoweredNode(node, inst);
  return Emit(g, inst);
}

static TargetInstruction* LowerComparison(AARCH64Generator* g, IRNode* node) {
  // Check if any the outputs of the node are not branches.  If all
  // the uses are branches we defer the generation of the comparison
  // to the branch.
  //
  bool is_expression = node->dest != NULL;
  for (size_t i = 0; !is_expression && i < node->outputs.length; i++) {
    IRNode* output = node->outputs.value.p[i];
    if (!IRIsConditionalBranch(output)) {
      is_expression = true;
      break;
    }
  }
  if (!is_expression) {
    return NULL;
  }
  // Size is the size of the inputs.  They will all be the same.
  IRNode* op1 = node->inputs.value.p[0];
  bool is_unsigned = IRComparisonIsUnsigned(node);

  IRNode* lhs = node->inputs.value.p[0];
  IRNode* rhs = node->inputs.value.p[1];
  int compare_size = kSize32Bit;
  if (op1->type->size > 4) {
    compare_size = kSize64Bit;
  }
  int result_size = kSize32Bit;
  if (node->type->size > 4) {
    result_size = kSize64Bit;
  }
  TargetInstruction* result = NULL;
  bool is_fp = TypeUsesHardwareFloatRegister(op1->type);
  TargetInstruction* cmp_lhs;
  TargetInstruction* cmp_rhs;
  bool swapped_operands = false;
  // Prefer cmp #imm for integer compares that produce a cset (range checks
  // in WriteByte), matching CompareAndBranch.
  if (!is_fp && IRIsConstant(rhs) &&
      AARCH64IsPossibleImmediate(IRIntConstValue(rhs))) {
    cmp_lhs = Materialize(g, lhs);
    cmp_rhs = GetIntConstant(g, NULL,
                             compare_size == kSize64Bit ? kTargetType64Bit
                                                        : kTargetType32Bit,
                             IRIntConstValue(rhs));
  } else if (!is_fp && IRIsConstant(lhs) &&
             AARCH64IsPossibleImmediate(IRIntConstValue(lhs))) {
    cmp_lhs = Materialize(g, rhs);
    cmp_rhs = GetIntConstant(g, NULL,
                             compare_size == kSize64Bit ? kTargetType64Bit
                                                        : kTargetType32Bit,
                             IRIntConstValue(lhs));
    swapped_operands = true;
  } else {
    cmp_lhs = Materialize(g, lhs);
    cmp_rhs = Materialize(g, rhs);
  }
#define CMP_SET(cond)                                                       \
  do {                                                                      \
    AARCH64Opcode use_cond =                                                \
        swapped_operands ? SwappedOperandsCondition(cond) : (cond);         \
    Emit(g, SetInstructionSize(                                             \
                NewInstruction2(is_fp ? AARCH64_OP(fcmp) : AARCH64_OP(cmp), \
                                cmp_lhs, cmp_rhs),                          \
                compare_size));                                             \
    result = SetInstructionSize(                                            \
        NewInstruction1(AARCH64_OP(cset),                                   \
                        Condition(g, use_cond, result_size)),               \
        result_size);                                                       \
  } while (0)
  switch (node->opcode) {
    case IR_OP(cmpeqi):
    case IR_OP(cmpeqa):
    case IR_OP(cmpeqf):
    case IR_OP(cmpeqd):
      CMP_SET(AARCH64_OP(eq));
      break;
    case IR_OP(cmpnei):
    case IR_OP(cmpnea):
    case IR_OP(cmpnef):
    case IR_OP(cmpned):
      CMP_SET(AARCH64_OP(ne));
      break;
    case IR_OP(cmplti):
    case IR_OP(cmplta):
      CMP_SET(is_unsigned ? AARCH64_OP(lo) : AARCH64_OP(lt));
      break;
    case IR_OP(cmpltf):
    case IR_OP(cmpltd):
      CMP_SET(AARCH64_OP(lt));
      break;
    case IR_OP(cmplei):
    case IR_OP(cmplea):
      CMP_SET(is_unsigned ? AARCH64_OP(ls) : AARCH64_OP(le));
      break;
    case IR_OP(cmplef):
    case IR_OP(cmpled):
      CMP_SET(AARCH64_OP(le));
      break;
    case IR_OP(cmpgti):
    case IR_OP(cmpgta):
      CMP_SET(is_unsigned ? AARCH64_OP(hi) : AARCH64_OP(gt));
      break;
    case IR_OP(cmpgtf):
    case IR_OP(cmpgtd):
      CMP_SET(AARCH64_OP(gt));
      break;
    case IR_OP(cmpgei):
    case IR_OP(cmpgea):
      CMP_SET(is_unsigned ? AARCH64_OP(hs) : AARCH64_OP(ge));
      break;
    case IR_OP(cmpgef):
    case IR_OP(cmpged):
      CMP_SET(AARCH64_OP(ge));
      break;
    default:
      abort();
  }
#undef CMP_SET
  // Mark result as having comparison generated.
  if (result != NULL) {
    result->flags |= kAARCH64ComparisonGenerated;
  }
  Emit(g, result);
  // If the comparison result is consumed via a destination tmp (e.g. it is an
  // operand of a && / || / ?: that is materialized into a value), route the
  // cset there so the merged result lands in the destination's register.
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (dest != NULL && result != NULL) {
    result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
  }
  return SetLoweredNode(node, result);
}

// Emit one compare (cmp / fcmp) and a cset of `cond`, yielding a 0/1 value.
static TargetInstruction* ThreeWayRelation(AARCH64Generator* g, IRNode* lhs,
                                           IRNode* rhs, TypeRecord* op_type,
                                           AARCH64Opcode cond, bool is_fp,
                                           int compare_size, int result_size) {
  Emit(g, SetInstructionSize(
              NewInstruction2(is_fp ? AARCH64_OP(fcmp) : AARCH64_OP(cmp),
                              Materialize(g, lhs), Materialize(g, rhs)),
              compare_size));
  TargetInstruction* set = SetInstructionSize(
      NewInstruction1(AARCH64_OP(cset), Condition(g, cond, result_size)),
      result_size);
  set->flags |= kAARCH64ComparisonGenerated;
  return Emit(g, set);
}

// Lower a three-way comparison to an integer -1/0/1 (and 2 = unordered for
// floating point).  Compute the "less" and "greater" relations as 0/1 booleans
// and subtract; for floating point also detect the unordered case (V flag,
// cset vs) and add 2.
static TargetInstruction* LowerThreeWay(AARCH64Generator* g, IRNode* node) {
  IRNode* lhs = node->inputs.value.p[0];
  IRNode* rhs = node->inputs.value.p[1];
  TypeRecord* op_type = lhs->type;
  bool is_fp =
      node->opcode == IR_OP(cmp3wayf) || node->opcode == IR_OP(cmp3wayd);
  bool is_unsigned =
      node->opcode == IR_OP(cmp3wayu) || node->opcode == IR_OP(cmp3waya);
  int compare_size = op_type->size > 4 ? kSize64Bit : kSize32Bit;
  int result_size = node->type->size > 4 ? kSize64Bit : kSize32Bit;

  // Floating point uses `mi` (N set) for less and `gt` for greater so an
  // unordered (NaN) result makes neither true; integers use the usual
  // signed/unsigned ordering conditions.
  AARCH64Opcode lt_cond =
      is_fp ? AARCH64_OP(mi) : (is_unsigned ? AARCH64_OP(lo) : AARCH64_OP(lt));
  AARCH64Opcode gt_cond =
      is_fp ? AARCH64_OP(gt) : (is_unsigned ? AARCH64_OP(hi) : AARCH64_OP(gt));

  TargetInstruction* gt = ThreeWayRelation(g, lhs, rhs, op_type, gt_cond, is_fp,
                                           compare_size, result_size);
  TargetInstruction* lt = ThreeWayRelation(g, lhs, rhs, op_type, lt_cond, is_fp,
                                           compare_size, result_size);
  TargetInstruction* result = Emit(
      g, SetInstructionSize(NewInstruction2(AARCH64_OP(sub), gt, lt),
                            result_size));
  if (is_fp) {
    TargetInstruction* unord = ThreeWayRelation(
        g, lhs, rhs, op_type, AARCH64_OP(vs), is_fp, compare_size, result_size);
    TargetInstruction* twice = Emit(
        g, SetInstructionSize(NewInstruction2(AARCH64_OP(add), unord, unord),
                              result_size));
    result = Emit(g, SetInstructionSize(
                         NewInstruction2(AARCH64_OP(add), result, twice),
                         result_size));
  }
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (dest != NULL) {
    result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
  }
  return SetLoweredNode(node, result);
}

static void GetAddressAndOffsetFrom(AARCH64Generator* g,
                                 TargetInstruction* addr,
                                 int offset,
                                 TargetInstruction** addr_inst,
                                 TargetInstruction** offset_inst) {
  if (AARCH64LoadStoreImmInRange(offset)) {
    *addr_inst = addr;
    *offset_inst = GetIntConstant(g, NULL, kTargetType32Bit, offset);
    return;
  }
  // The offset is too large for a load/store immediate (9-bit signed for the
  // unscaled forms used for frame access); materialize the full effective
  // address and use a zero offset.
  *addr_inst = OffsetFrom(g, addr, offset);
  *offset_inst = GetIntConstant(g, NULL, kTargetType32Bit, 0);
}

static bool GetRegAndOffset(AARCH64Generator* g, IRNode* addr_node,
                            TargetInstruction** addr,
                            TargetInstruction** offset,
                            TargetInstruction** scale) {
  *scale = NULL;
  if (IRIsThreadVariable(addr_node)) {
    *addr = GetTlsVariableAddress(g, addr_node);
    *offset = ZeroImm(g);
    return true;
  }

  if (IRIsAutoVariable(addr_node)) {
    IRVariable* var = (IRVariable*)addr_node;
    if (TypeIsVLAObject(var->symbol->type)) {
      IRNode* vla_addr = var->symbol->value.other;
      *addr = GetLoweredNode(vla_addr);
      *offset = ZeroImm(g);
      return false;
    }
    if ((addr_node->flags & kIRNrvoMarker) != 0 &&
        AARCH64_IS_REG_VAR(addr_node->data.ivalue)) {
      // NRVO variable aliased to the hidden struct-return pointer.
      // Register-returned aggregates keep the named local in a stack slot.
      int reg = addr_node->data.ivalue & ~AARCH64_REG_VAR;
      *addr = IntVariableRegister(g, reg, var->symbol);
      *offset = ZeroImm(g);
     return true;
    }
    int32_t var_offset = addr_node->data.ivalue;
    if (AARCH64_IS_REG_VAR(var_offset)) {
      // Variable is in a register.
      int var_num = var_offset & ~AARCH64_REG_VAR;
      if (TypeUsesHardwareFloatRegister(addr_node->type)) {
        *addr = FloatingPointVariableRegister(g, var_num, var->symbol);
      } else {
        *addr = IntVariableRegister(g, var_num, var->symbol);
      }
      *offset = NULL;
      return false;
    }

    // Auto variable is in the stack frame.  These are accessed through
    // the frame pointer with a negative offset.
    GetAddressAndOffsetFrom(g, FramePointer(g), LocalVariableOffset(g, var_offset),
                            addr, offset);
  } else if (IRIsArgument(addr_node)) {
    int32_t var_offset = addr_node->data.ivalue;
    IRVariable* var = (IRVariable*)addr_node;
    // A struct/union larger than 8 bytes was passed by reference: the slot (or
    // register) holds a *pointer* to the caller's copy, which is the address of
    // the parameter.  Dereference it so callers see the struct's address.
    bool by_ref_struct =
        TypePassedAsAArch64Aggregate(addr_node->type) && addr_node->type->size > 8;
    if (AARCH64_IS_REG_VAR(var_offset)) {
      // Argument is in a register.
      int var_num = var_offset & ~AARCH64_REG_VAR;
      if (TypeUsesHardwareFloatRegister(addr_node->type)) {
        *addr = FloatingPointVariableRegister(g, var_num, var->symbol);
      } else {
        *addr = IntVariableRegister(g, var_num, var->symbol);
      }
      if (by_ref_struct) {
        // The register holds the pointer; use it directly as the base address.
        *offset = ZeroImm(g);
        return true;
      }
      *offset = NULL;
      return false;
    } else if (by_ref_struct) {
      // Load the pointer from its frame slot and use it as the base address.
      TargetInstruction* slot_addr;
      TargetInstruction* slot_off;
      GetAddressAndOffsetFrom(g, FramePointer(g), var_offset, &slot_addr,
                              &slot_off);
      *addr = Emit(g, SetInstructionSize(
                          NewInstruction2(AARCH64_OP(ldr), slot_addr, slot_off),
                          kSize64Bit));
      *offset = ZeroImm(g);
      return true;
    } else {
      GetAddressAndOffsetFrom(g, FramePointer(g), var_offset,
                              addr, offset);
     }
  } else if (IRIsStaticVariable(addr_node)) {
    // The address of static variables need to be moved into a register.

    *addr = LoadStaticVariableAddress(g, addr_node);
    *offset = ZeroImm(g);
  } else {
    // All others have a calculated address.
    *addr = GetLoweredNode(addr_node);
    *offset = ZeroImm(g);
    assert(addr != NULL);
  }
  return true;
}

static bool StrictAlign(void) {
  return compiler != NULL &&
         CompilerTargetTripleIsDaveOS(&compiler->target_triple);
}

static int AlignOfOffset(int align, int offset) {
  if (align < 1) {
    align = 1;
  }
  while (align > 1 && (offset & (align - 1)) != 0) {
    align >>= 1;
  }
  return align;
}

static int AddressAlignment(AARCH64Generator* g, IRNode* addr_node) {
  if (!StrictAlign() || addr_node == NULL) {
    return 16;
  }
  if (IRIsAutoVariable(addr_node) || IRIsArgument(addr_node)) {
    IRVariable* var = (IRVariable*)addr_node;
    int off = addr_node->data.ivalue;
    if (IRIsAutoVariable(addr_node)) {
      off = LocalVariableOffset(g, off);
    }
    int align = 1;
    if (var->symbol != NULL && var->symbol->type != NULL) {
      align = TypeRecordAlignment(var->symbol->type);
      int forced = SymbolAlignment(var->symbol);
      if (forced > align) {
        align = forced;
      }
    }
    return AlignOfOffset(align, off);
  }
  if (IRIsStaticVariable(addr_node) || IRIsThreadVariable(addr_node)) {
    Symbol* symbol = IRGetVariableSymbol(addr_node);
    int align = 1;
    if (symbol != NULL && symbol->type != NULL) {
      align = TypeRecordAlignment(symbol->type);
      int forced = SymbolAlignment(symbol);
      if (forced > align) {
        align = forced;
      }
    }
    return align > 0 ? align : 1;
  }
  return 1;
}

static int AccessBytes(AARCH64Opcode opcode, int size) {
  if (opcode == AARCH64_OP(ldrb) || opcode == AARCH64_OP(strb) ||
      opcode == AARCH64_OP(ldrsb) || opcode == AARCH64_OP(ldurb) ||
      opcode == AARCH64_OP(sturb)) {
    return 1;
  }
  if (opcode == AARCH64_OP(ldrh) || opcode == AARCH64_OP(strh) ||
      opcode == AARCH64_OP(ldrsh) || opcode == AARCH64_OP(ldurh) ||
      opcode == AARCH64_OP(sturh)) {
    return 2;
  }
  if (opcode == AARCH64_OP(fldr) || opcode == AARCH64_OP(fstr)) {
    return size == kSize64Bit ? 8 : 4;
  }
  return size == kSize64Bit ? 8 : 4;
}

static TargetInstruction* ByteAddress(AARCH64Generator* g,
                                      TargetInstruction* addr,
                                      TargetInstruction* offset) {
  if (offset == NULL) {
    return addr;
  }
  if (AARCH64IsIntConst(offset) && TargetIntValue(offset) == 0) {
    return addr;
  }
  if (AARCH64IsIntConst(offset)) {
    return OffsetFrom(g, addr, (int)TargetIntValue(offset));
  }
  return AddValue(g, addr, offset);
}

static TargetInstruction* UnalignedLoad(AARCH64Generator* g,
                                        TargetInstruction* addr,
                                        TargetInstruction* offset,
                                        AARCH64Opcode opcode, int size) {
  int bytes = AccessBytes(opcode, size);
  TargetInstruction* base = ByteAddress(g, addr, offset);
  int width = bytes == 8 ? kSize64Bit : kSize32Bit;
  TargetInstruction* result =
      LoadImmediateSized(g, AARCH64_OP(ldrb), base, 0, kSize32Bit);
  for (int i = 1; i < bytes; i++) {
    TargetInstruction* piece =
        LoadImmediateSized(g, AARCH64_OP(ldrb), base, i, kSize32Bit);
    if (width == kSize64Bit) {
      // ldrb zero-extends into W.  Sign-extending that byte would smear a
      // value >= 0x80 through the upper bits of the reconstructed word.
      piece = Emit(g, SetInstructionSize(
                          NewInstruction3(
                              AARCH64_OP(ubfx), piece,
                              GetIntConstant(g, NULL, kTargetType32Bit, 0),
                              GetIntConstant(g, NULL, kTargetType32Bit, 32)),
                          kSize64Bit));
    }
    piece = Emit(g, SetInstructionSize(
                        NewInstruction2(
                            AARCH64_OP(lsl), piece,
                            GetIntConstant(g, NULL, kTargetType32Bit, i * 8)),
                        width));
    result = Emit(g, SetInstructionSize(
                         NewInstruction2(AARCH64_OP(orr), result, piece),
                         width));
  }
  if (opcode == AARCH64_OP(ldrsb)) {
    result = Emit(g, SetInstructionSize(
                         NewInstruction1(AARCH64_OP(sxtb), result), width));
  } else if (opcode == AARCH64_OP(ldrsh)) {
    result = Emit(g, SetInstructionSize(
                         NewInstruction1(AARCH64_OP(sxth), result), width));
  } else if (opcode == AARCH64_OP(fldr)) {
    TargetInstruction* bits = result;
    result = Emit(g, SetInstructionSize(
                         NewInstruction1(AARCH64_OP(fmov), bits), size));
  }
  return result;
}

static TargetInstruction* UnalignedStore(AARCH64Generator* g,
                                         TargetInstruction* src,
                                         TargetInstruction* addr,
                                         TargetInstruction* offset,
                                         AARCH64Opcode opcode, int size) {
  int bytes = AccessBytes(opcode, size);
  TargetInstruction* base = ByteAddress(g, addr, offset);
  TargetInstruction* value = src;
  int width = bytes == 8 ? kSize64Bit : kSize32Bit;
  if (opcode == AARCH64_OP(fstr)) {
    // fmov with an FP source keeps an FP destination.  The byte stores need
    // the IEEE bits in a general register.
    value = Emit(g, SetInstructionSize(
                        NewInstruction1(AARCH64_OP(fmov), src), width));
    value->flags |= AARCH64_INST_INT_RESULT;
    value->flags &= ~AARCH64_INST_FP;
  }
  TargetInstruction* result = NULL;
  for (int i = 0; i < bytes; i++) {
    TargetInstruction* piece = value;
    if (i != 0) {
      piece = Emit(g, SetInstructionSize(
                          NewInstruction2(
                              AARCH64_OP(lsr), value,
                              GetIntConstant(g, NULL, kTargetType32Bit, i * 8)),
                          width));
    }
    result = StoreImmediateSized(g, AARCH64_OP(strb), piece, base, i,
                                 kSize32Bit);
  }
  return result;
}

static TargetInstruction* LoadSmallAggregate(AARCH64Generator* g,
                                             TargetInstruction* addr,
                                             size_t size) {
  TargetInstruction* zero = GetIntConstant(g, NULL, kTargetType32Bit, 0);
  if (size <= 1) {
    return Emit(g, SetInstructionSize(
                       NewInstruction2(AARCH64_OP(ldrb), addr, zero),
                       kSize32Bit));
  }
  if (size == 2) {
    return Emit(g, SetInstructionSize(
                       NewInstruction2(AARCH64_OP(ldrh), addr, zero),
                       kSize32Bit));
  }
  if (size == 4) {
    return Emit(g, SetInstructionSize(
                       NewInstruction2(AARCH64_OP(ldr), addr, zero),
                       kSize32Bit));
  }
  if (size == 8) {
    return Emit(g, SetInstructionSize(
                       NewInstruction2(AARCH64_OP(ldr), addr, zero),
                       kSize64Bit));
  }
  TargetInstruction* result =
      LoadImmediateSized(g, AARCH64_OP(ldrb), addr, 0, kSize32Bit);
  int width = size > 4 ? kSize64Bit : kSize32Bit;
  for (size_t i = 1; i < size; i++) {
    TargetInstruction* piece =
        LoadImmediateSized(g, AARCH64_OP(ldrb), addr, (int)i, kSize32Bit);
    if (width == kSize64Bit) {
      piece = Emit(g, SetInstructionSize(
                          NewInstruction3(
                              AARCH64_OP(ubfx), piece,
                              GetIntConstant(g, NULL, kTargetType32Bit, 0),
                              GetIntConstant(g, NULL, kTargetType32Bit, 32)),
                          kSize64Bit));
    }
    piece = Emit(g, SetInstructionSize(
                        NewInstruction2(
                            AARCH64_OP(lsl), piece,
                            GetIntConstant(g, NULL, kTargetType32Bit,
                                           (int)i * 8)),
                        width));
    result = Emit(g, SetInstructionSize(
                         NewInstruction2(AARCH64_OP(orr), result, piece),
                         width));
  }
  return result;
}

static TargetInstruction* Load(AARCH64Generator* g, IRNode* mem_node,
                               IRNode* addr_node, AARCH64Opcode opcode, int size) {
  TargetInstruction* addr;
  TargetInstruction* offset;
  TargetInstruction* scale;
  bool on_stack = GetRegAndOffset(g, addr_node, &addr, &offset, &scale);

  if (!on_stack) {
    return addr;
  }

  if (NeedsByteAccess(g, mem_node, addr_node, opcode, size)) {
    return UnalignedLoad(g, addr, offset, opcode, size);
  }

  TargetInstruction* result = Emit(g, SetInstructionSize(NewInstruction2(opcode, addr, offset), size));

#if 0
  TargetInstruction* result = NULL;
  if ((AARCH64Opcode)((int)addr->opcode == (int)AARCH64_OP(add)) && TargetIsZero(offset)) {
    // If the address is calculated using an addi instruction we can
    // combine the immediate from the addi with the load.
    // The addi instruction will no longer be used and will be eliminated
    // during the optimization pass.
    TargetInstruction* src = addr->operand[0];
    TargetInstruction* immed = addr->operand[1];
    assert(src != NULL);
    assert(immed != NULL);
    assert(TargetIsConst(immed));
    result = Emit(g, SetInstructionSize(NewInstruction2(opcode, src, immed), size));
  }
  if (result == NULL) {
    result = Emit(g, SetInstructionSize(NewInstruction2(opcode, addr, offset), size));
  }
#endif
  return result;
}

static TargetInstruction* LowerLoad(AARCH64Generator* g, IRNode* node) {
  AARCH64Opcode opcode;
  assert(node->inputs.length == 1);
  IRNode* addr_node = node->inputs.value.p[0];
  
  int size = kSize32Bit;
  switch (node->opcode) {
    case IR_OP(load32):
      opcode = AARCH64_OP(ldr);
      break;
    case IR_OP(load8):
      opcode = AARCH64_OP(ldrsb);
      break;
    case IR_OP(load64):
      opcode = AARCH64_OP(ldr);
      size = kSize64Bit;
      break;
    case IR_OP(load16):
      opcode = AARCH64_OP(ldrsh);
      break;
    case IR_OP(loadu32):
      opcode = AARCH64_OP(ldr);
      break;
    case IR_OP(loadu8):
      opcode = AARCH64_OP(ldrb);
      break;
    case IR_OP(loadu16):
      opcode = AARCH64_OP(ldrh);
      break;
    case IR_OP(loadf):
      opcode = AARCH64_OP(fldr);
      break;
    case IR_OP(loadd):
      opcode = AARCH64_OP(fldr);
      size = kSize64Bit;
      break;
    case IR_OP(loada):
      opcode = AARCH64_OP(ldr);
      size = kSize64Bit;
      /* Empty and small aggregates are not pointer-width objects.
       * `std::unexpect` is one byte and can sit at an odd address. */
      if (node->type != NULL &&
          (TypeIsStructOrUnion(node->type) || TypeIsArray(node->type)) &&
          node->type->size > 0 && node->type->size < 8 &&
          (addr_node->type == NULL || !TypeIsReference(addr_node->type))) {
        /* A reference slot holds a pointer. Returning `T&` retypes that
         * loada to T, but the load still has to read the whole pointer.
         * Narrowing it to T's size makes `std::move` of an empty object
         * return one byte of the address. */
        if (node->type->size == 1) {
          opcode = AARCH64_OP(ldrb);
          size = kSize32Bit;
        } else if (node->type->size == 2) {
          opcode = AARCH64_OP(ldrh);
          size = kSize32Bit;
        } else if (node->type->size <= 4) {
          opcode = AARCH64_OP(ldr);
          size = kSize32Bit;
        }
      }
      break;
    default:
      assert(false);
      COMPILER_UNREACHABLE();
  }

  TargetInstruction* result = Load(g, node, addr_node, opcode, size);
  AARCH64Opcode mov_opcode = TypeUsesHardwareFloatRegister(node->type)
                                 ? (node->type->size > 4 ? AARCH64_OP(fmv_d)
                                                         : AARCH64_OP(fmv_s))
                                 : AARCH64_OP(mov);
  if (AARCH64IsVarRegister(result) &&
      IRLoadedVariableRedefinedBeforeUse(node)) {
    result = Emit(g, SetInstructionSize(NewInstruction1(mov_opcode, result),
                                        size));
  }
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (dest != NULL) {
    result = SetDestOrMove(g, result, dest, mov_opcode);
  }
  return SetLoweredNode(node, result);
}

// |src_shared| says the stored value has users other than this store.
static TargetInstruction* Store(AARCH64Generator* g, IRNode* mem_node,
                                IRNode* addr_node, TargetInstruction* src, AARCH64Opcode opcode, int size,
                                bool src_shared) {
  TargetInstruction* addr;
  TargetInstruction* offset;
  TargetInstruction* scale;
  bool on_stack = GetRegAndOffset(g, addr_node, &addr, &offset, &scale);
  // addr is a register.
  // if the variable is in memory offset will be an integer constant
  // containing the offset.  Otherwise it is NULL.

  // If we are not on the stack, move the src to the dest.
  if (!on_stack) {
    AARCH64Opcode opcode = TypeUsesHardwareFloatRegister(addr_node->type) ? AARCH64_OP(fmov) : AARCH64_OP(mov);
    // Computing the value straight into the variable's register is only safe
    // when nothing between that instruction and here reads the variable, and
    // nothing later reads the value after the variable has changed.
    if (src != addr && (src_shared || !NothingEmittedAfter(g, src))) {
      TargetInstruction* move = Emit(
          g, SetInstructionSize(NewInstruction1(opcode, src), size));
      // Keep the variable's register at the stored width so later copies
      // from it are not emitted as unsized (64-bit) moves.
      if (GetRegisterSize(addr) == 0) {
        SetInstructionSize(addr, size);
      }
      move->dest = addr;
      return addr;
    }
    TargetInstruction* result = SetDestOrMove(g, src, addr, opcode);
    if (result != NULL && GetRegisterSize(result) == 0) {
      SetInstructionSize(result, size);
    }
    return result;
  }

  if (NeedsByteAccess(g, mem_node, addr_node, opcode, size)) {
    return UnalignedStore(g, src, addr, offset, opcode, size);
  }

  return Emit(g, SetInstructionSize(NewInstruction4(opcode, src, addr, offset, scale), size));
}

static TargetInstruction* Compare(AARCH64Generator* g, TargetInstruction* lhs, TargetInstruction* rhs,
                                  bool is_floating_point, int size) {
  return Emit(g, SetInstructionSize(NewInstruction2(is_floating_point ? AARCH64_OP(fcmp) : AARCH64_OP(cmp), lhs, rhs), size));
}

static TargetInstruction* CompareImmediate(AARCH64Generator* g, TargetInstruction* lhs, TargetInstruction* rhs, int size) {
  return Emit(g, SetInstructionSize(NewInstruction2(AARCH64_OP(cmp), lhs, rhs), size));
}

static TargetInstruction* EmitCompareZeroBranch(
    AARCH64Generator* g, AARCH64Opcode opcode, TargetInstruction* value,
    IRNode* target_node, int size) {
  TargetInstruction* branch =
      Emit(g, SetInstructionSize(NewInstruction1(opcode, value), size));
  if (target_node->data.ptr == NULL) {
    VectorAppend(&g->base.fixups, NewBranchFixup(branch, target_node, 1));
  } else {
    branch->operand[1] = target_node->data.ptr;
    TargetAddUser(target_node->data.ptr, branch);
  }
  return branch;
}

// Match getbit(word, pos, 1) used as a 0/1 bit test.  |branch_if_set| is true
// when the branch should fire if that bit is 1.  The getbit/cmp nodes may
// already be lowered (ubfx/cset); we still read the IR shape and branch on
// the underlying word so the earlier ubfx/cmp become dead.
//
// Prefer tst + b.eq/ne over tbz/tbnz: Mach-O has no BRANCH14 reloc, and
// local test-branch fixups were binding the wrong label.
static bool MatchBitTestBranch(IRNode* input, bool reverse, IRNode** word_out,
                               int* bit_out, bool* branch_if_set_out) {
  if (input == NULL) {
    return false;
  }
  IRNode* getbit = NULL;
  bool want_set = true;
  if (input->opcode == IR_OP(getbit)) {
    getbit = input;
    want_set = true;
  } else if ((input->opcode == IR_OP(cmpeqi) || input->opcode == IR_OP(cmpnei)) &&
             input->inputs.length >= 2) {
    IRNode* lhs = input->inputs.value.p[0];
    IRNode* rhs = input->inputs.value.p[1];
    int64_t imm = 0;
    IRNode* other = NULL;
    if (IRIsIntConst(rhs)) {
      imm = IRIntConstValue(rhs);
      other = lhs;
    } else if (IRIsIntConst(lhs)) {
      imm = IRIntConstValue(lhs);
      other = rhs;
    } else {
      return false;
    }
    if (other == NULL || other->opcode != IR_OP(getbit)) {
      return false;
    }
    getbit = other;
    if (input->opcode == IR_OP(cmpeqi)) {
      if (imm == 0) {
        want_set = false;
      } else if (imm == 1) {
        want_set = true;
      } else {
        return false;
      }
    } else {
      // cmpnei
      if (imm == 0) {
        want_set = true;
      } else {
        return false;
      }
    }
  } else {
    return false;
  }
  if (getbit->inputs.length < 3 || !IRIsIntConst(getbit->inputs.value.p[1]) ||
      !IRIsIntConst(getbit->inputs.value.p[2])) {
    return false;
  }
  int bit = (int)IRIntConstValue(getbit->inputs.value.p[1]);
  int width = (int)IRIntConstValue(getbit->inputs.value.p[2]);
  if (width != 1 || bit < 0 || bit > 63) {
    return false;
  }
  *word_out = getbit->inputs.value.p[0];
  *bit_out = bit;
  *branch_if_set_out = reverse ? !want_set : want_set;
  return true;
}

static void CompareEqualZero(AARCH64Generator* g, IRNode* value_node,
                             IRNode* target_node, int size) {
  EmitCompareZeroBranch(g, AARCH64_OP(cbz), Materialize(g, value_node),
                        target_node, size);
}

static void CompareNotEqualZero(AARCH64Generator* g, IRNode* value_node,
                             IRNode* target_node, int size) {
  EmitCompareZeroBranch(g, AARCH64_OP(cbnz), Materialize(g, value_node),
                        target_node, size);
}

enum ComparisonOp {
  kCompEqual,
  kCompNotEqual,
  kCompLess,
  kCompGreater,
  kCompLessEq,
  kCompGreaterEq,
};

struct Comparison {
  enum ComparisonOp comparison;
  AARCH64Opcode signed_forward;
  AARCH64Opcode signed_reverse;
  AARCH64Opcode unsigned_forward;
  AARCH64Opcode unsigned_reverse;
} comparisons[] = {
  {kCompEqual, AARCH64_OP(eq), AARCH64_OP(ne), AARCH64_OP(eq), AARCH64_OP(ne)},
  {kCompNotEqual, AARCH64_OP(ne), AARCH64_OP(eq), AARCH64_OP(ne), AARCH64_OP(eq)},
  {kCompLess, AARCH64_OP(lt), AARCH64_OP(ge), AARCH64_OP(lo), AARCH64_OP(hs)},
  {kCompGreater, AARCH64_OP(gt), AARCH64_OP(le), AARCH64_OP(hi), AARCH64_OP(ls)},
  {kCompLessEq, AARCH64_OP(le), AARCH64_OP(gt), AARCH64_OP(ls), AARCH64_OP(hi)},
  {kCompGreaterEq, AARCH64_OP(ge), AARCH64_OP(lt), AARCH64_OP(hs), AARCH64_OP(lo)},
};

#define NUM_COMPARISONS (sizeof(comparisons) / sizeof(comparisons[0]))

static AARCH64Opcode GetComparison(enum ComparisonOp op, bool is_unsigned, bool reverse) {
  for (int i = 0; i < NUM_COMPARISONS; i++) {
    struct Comparison* c = &comparisons[i];
    if (c->comparison == op) {
      if (is_unsigned) {
        if (reverse) {
          return c->unsigned_reverse;
        }
        return c->unsigned_forward;
      } else if (reverse) {
        return c->signed_reverse;
      }
      return c->signed_forward;
    }
  }
  abort();
}

struct ToComparisonOp {
  IROpcode op;
  enum ComparisonOp forward_comparison;
  enum ComparisonOp inverted_comparison;
} comparison_ops[] = {
  {IR_OP(cmpeqi), kCompEqual, kCompEqual},
  {IR_OP(cmpeqa), kCompEqual, kCompEqual},
  {IR_OP(cmpeqf), kCompEqual, kCompEqual},
  {IR_OP(cmpeqd), kCompEqual, kCompEqual},
  
  {IR_OP(cmpnei), kCompNotEqual, kCompNotEqual},
  {IR_OP(cmpnea), kCompNotEqual, kCompNotEqual},
  {IR_OP(cmpnef), kCompNotEqual, kCompNotEqual},
  {IR_OP(cmpned), kCompNotEqual, kCompNotEqual},

  {IR_OP(cmplti), kCompLess, kCompGreater},
  {IR_OP(cmplta), kCompLess, kCompGreater},
  {IR_OP(cmpltf), kCompLess, kCompGreater},
  {IR_OP(cmpltd), kCompLess, kCompGreater},
  
  {IR_OP(cmpgti), kCompGreater, kCompLess},
  {IR_OP(cmpgta), kCompGreater, kCompLess},
  {IR_OP(cmpgtf), kCompGreater, kCompLess},
  {IR_OP(cmpgtd), kCompGreater, kCompLess},

  {IR_OP(cmplei), kCompLessEq, kCompGreaterEq},
  {IR_OP(cmplea), kCompLessEq, kCompGreaterEq},
  {IR_OP(cmplef), kCompLessEq, kCompGreaterEq},
  {IR_OP(cmpled), kCompLessEq, kCompGreaterEq},
  
  {IR_OP(cmpgei), kCompGreaterEq, kCompLessEq},
  {IR_OP(cmpgea), kCompGreaterEq, kCompLessEq},
  {IR_OP(cmpgef), kCompGreaterEq, kCompLessEq},
  {IR_OP(cmpged), kCompGreaterEq, kCompLessEq},
};

#define NUM_COMPARISONS_OPS (sizeof(comparison_ops) / sizeof(comparison_ops[0]))

static enum ComparisonOp ToComparisonOp(IROpcode op, bool invert) {
  for (int i = 0; i < NUM_COMPARISONS_OPS; i++) {
    struct ToComparisonOp* c = &comparison_ops[i];
    if (c->op == op) {
      return invert ? c->inverted_comparison : c->forward_comparison;
    }
  }
  abort();
}

// Compares 2 nodes.  Branches to target.
static TargetInstruction* CompareAndBranch(AARCH64Generator* g,
                                           IRNode* lhs_node,
                                           IRNode* rhs_node,
                                           IRNode* target_node,
                                           bool is_unsigned,
                                           bool reverse,
                                           IROpcode op) {
  bool is_floating_point = false;
  switch (op) {
    case IR_OP(cmpeqf):
    case IR_OP(cmpeqd):
    case IR_OP(cmpnef):
    case IR_OP(cmpned):
    case IR_OP(cmpltf):
    case IR_OP(cmpltd):
    case IR_OP(cmpgtf):
    case IR_OP(cmpgtd):
    case IR_OP(cmplef):
    case IR_OP(cmpled):
    case IR_OP(cmpgef):
    case IR_OP(cmpged):
      is_floating_point = true;
      break;
    default:
      break;
  }
  
  int size = kSize32Bit;
  if (lhs_node->type->size > 4) {
    size = kSize64Bit;
  }
  TargetInstruction* lhs = NULL;
  TargetInstruction* rhs = NULL;
  bool constant_compare = false;
  bool inverted_comparison = false;

  // Floating point comparison doesn't have an immediate variant.
  if (!is_floating_point) {
    if (IRIsConstant(rhs_node)) {
      int64_t v = IRIntConstValue(rhs_node);
      constant_compare = AARCH64IsPossibleImmediate(v);
    } else if (IRIsConstant(lhs_node)) {
      int64_t v = IRIntConstValue(lhs_node);
      constant_compare = AARCH64IsPossibleImmediate(v);
      if (constant_compare) {
        // Comparison with constant on left. Invert comparison.
        inverted_comparison = true;
      }
    }
  }
  
  if (constant_compare) {
    // Keep the immediate as a const operand so cmp encodes `#imm` instead of
    // materializing a mov+cmp-reg pair (BBC switch range checks, flag tests).
    IRNode* reg_node = inverted_comparison ? rhs_node : lhs_node;
    IRNode* imm_node = inverted_comparison ? lhs_node : rhs_node;
    lhs = Materialize(g, reg_node);
    rhs = GetIntConstant(g, NULL,
                         size == kSize64Bit ? kTargetType64Bit
                                            : kTargetType32Bit,
                         IRIntConstValue(imm_node));
    CompareImmediate(g, lhs, rhs, size);
  } else {
    lhs = Materialize(g, lhs_node);
    rhs = Materialize(g, rhs_node);
    Compare(g, lhs, rhs, is_floating_point, size);
  }
  
  enum ComparisonOp comp_op = ToComparisonOp(op, inverted_comparison);
  AARCH64Opcode cond = GetComparison(comp_op, is_unsigned, reverse);
  return EmitBranch(g, cond, target_node);
}

static bool StoreaAddressIsVariable(IRNode* addr) {
  if (addr == NULL) {
    return false;
  }
  switch (addr->opcode) {
    case IR_OP(localvar):
    case IR_OP(argument):
    case IR_OP(tempvar):
    case IR_OP(staticvar):
    case IR_OP(externvar):
    case IR_OP(ssavar):
      return true;
    default:
      return false;
  }
}

/* storea address operands are not uniform. A variable node is typed as the
 * destination object (`S* p` is a pointer). A computed address is typed as a
 * pointer to that object. */
static TypeRecord* StoreaDestinationType(IRNode* addr) {
  if (addr == NULL || addr->type == NULL) {
    return NULL;
  }
  if (StoreaAddressIsVariable(addr)) {
    return addr->type;
  }
  if ((TypeIsPointer(addr->type) || TypeIsReference(addr->type)) &&
      addr->type->next != NULL) {
    return addr->type->next;
  }
  return addr->type;
}

static bool TypeIsPointerLike(TypeRecord* type) {
  return TypeIsPointer(type) || TypeIsReference(type);
}

static TargetInstruction* LowerStore(AARCH64Generator* g, IRNode* node) {
  AARCH64Opcode opcode;
  assert(node->inputs.length == 2);

  // Address to store to is the first operand of the store IR node.
  IRNode* addr_node = node->inputs.value.p[0];

  // Value to store is in second input.
  IRNode* src_node = node->inputs.value.p[1];

  int size = kSize32Bit;
  
  // Work out store opcode.
  switch (node->opcode) {
    case IR_OP(store32):
      opcode = AARCH64_OP(str);
      break;
    case IR_OP(store8):
      opcode = AARCH64_OP(strb);
      break;
    case IR_OP(store64):
      opcode = AARCH64_OP(str);
      size = kSize64Bit;
      break;
    case IR_OP(store16):
      opcode = AARCH64_OP(strh);
      break;
    case IR_OP(storef):
      opcode = AARCH64_OP(fstr);
      break;
    case IR_OP(stored):
      opcode = AARCH64_OP(fstr);
      size = kSize64Bit;
      break;
    case IR_OP(storea):
      opcode = AARCH64_OP(str);
      size = kSize64Bit;
      /* Pointers and arrays share storea. A pointer store is always 8 bytes,
       * even when the pointee is a small struct or the source is a decayed
       * array. Narrow only when the destination object itself is a small
       * aggregate. */
      {
        TypeRecord* dest_type = StoreaDestinationType(addr_node);
        TypeRecord* src_type = src_node->type;
        if (!TypeIsPointerLike(dest_type) && !TypeIsPointerLike(src_type)) {
          TypeRecord* narrow = NULL;
          if (dest_type != NULL &&
              (TypeIsStructOrUnion(dest_type) || TypeIsArray(dest_type))) {
            narrow = dest_type;
          } else if (src_type != NULL &&
                     (TypeIsStructOrUnion(src_type) || TypeIsArray(src_type))) {
            narrow = src_type;
          }
          if (narrow != NULL && narrow->size > 0 && narrow->size < 8) {
            if (narrow->size == 1) {
              opcode = AARCH64_OP(strb);
              size = kSize32Bit;
            } else if (narrow->size == 2) {
              opcode = AARCH64_OP(strh);
              size = kSize32Bit;
            } else if (narrow->size <= 4) {
              opcode = AARCH64_OP(str);
              size = kSize32Bit;
            }
          }
        }
      }
      break;
    default:
      assert(false);
      COMPILER_UNREACHABLE();
  }
  TargetInstruction* src = Materialize(g, src_node);
  TargetInstruction* stored = Store(g, node, addr_node, src, opcode, size,
      src_node->outputs.length > 1);
  if (node->outputs.length > 0 && !TypeUsesHardwareFloatRegister(addr_node->type)) {
    // `return value += amount;` reads the assignment's value, which the IR
    // spells as a use of the store.  A store to memory produces no value of its
    // own, so hand on what was stored.  Left as the store instruction this
    // picks up whatever register the allocator happened to give the store,
    // which holds nothing in particular -- the address, as it turns out.
    return SetLoweredNode(node, src);
  }
  return SetLoweredNode(node, stored);
}

// If the branch comes from a comparison node we combine the comparison
// with the branch.  If it comes from another node we generate an equality
// comparison of that node with zero.
static TargetInstruction* LowerConditionalBranch(AARCH64Generator* g,
                                                 IRNode* node) {
  bool reverse = node->opcode == IR_OP(bfalse);

  // CFG cleanup can detach the target from a branch in an unreachable block
  // while leaving the dead instruction in the linear IR list.
  if (node->inputs.length < 2) {
    return Emit(g, NewInstruction(AARCH64_OP(nop)));
  }
  assert(node->inputs.length == 2);
  IRNode* expr = node->inputs.value.p[0];
  IRNode* target_node = node->inputs.value.p[1];
  IRNode* input = node->inputs.value.p[0];

  // Single-bit flag tests (`if (flags.bits.z == 1)`) → tst + b.eq/ne instead
  // of ubfx+cmp+b.cc (BBC conditional branches).  Avoid tbz/tbnz: Mach-O has
  // no BRANCH14 reloc for local labels.
  {
    IRNode* bit_word = NULL;
    int bit = 0;
    bool branch_if_set = false;
    if (MatchBitTestBranch(input, reverse, &bit_word, &bit, &branch_if_set)) {
      int size = (bit_word->type != NULL && bit_word->type->size > 4) || bit >= 32
                     ? kSize64Bit
                     : kSize32Bit;
      uint64_t mask = UINT64_C(1) << bit;
      Emit(g, SetInstructionSize(
                  NewInstruction2(
                      AARCH64_OP(tst), Materialize(g, bit_word),
                      GetIntConstant(g, NULL, kTargetType32Bit, (int64_t)mask)),
                  size));
      EmitBranch(g, branch_if_set ? AARCH64_OP(ne) : AARCH64_OP(eq),
                 target_node);
      return NULL;
    }
  }

  // A boolean conversion is represented as (value == 0) or (value != 0).
  // Branch directly on the original integer/address value so the target can
  // use cbz/cbnz instead of materializing or re-testing the boolean.
  if (!HasLoweredNode(input) &&
      (input->opcode == IR_OP(cmpeqi) || input->opcode == IR_OP(cmpeqa) ||
       input->opcode == IR_OP(cmpnei) || input->opcode == IR_OP(cmpnea))) {
    IRNode* value = NULL;
    if (IRIsConst(input->inputs.value.p[1]) &&
        IRIntConstValue(input->inputs.value.p[1]) == 0) {
      value = input->inputs.value.p[0];
    } else if (IRIsConst(input->inputs.value.p[0]) &&
               IRIntConstValue(input->inputs.value.p[0]) == 0) {
      value = input->inputs.value.p[1];
    }
    if (value != NULL) {
      bool comparison_is_equal =
          input->opcode == IR_OP(cmpeqi) || input->opcode == IR_OP(cmpeqa);
      bool branch_when_zero =
          comparison_is_equal != (node->opcode == IR_OP(bfalse));
      int size = value->type->size > 4 ? kSize64Bit : kSize32Bit;
      EmitCompareZeroBranch(g,
                            branch_when_zero ? AARCH64_OP(cbz)
                                             : AARCH64_OP(cbnz),
                            Materialize(g, value), target_node, size);
      return NULL;
    }
  }

  // Check if the branch comes from a comparison.  If not, we compare with
  // zero.  If the compare was already lowered to a cset for a value use,
  // branch on that 0/1 (peephole may still turn cset+cbz into b.cc when
  // NZCV is intact); do not re-emit a second cmp.
  bool compare_with_zero = !IRIsComparison(input);
  if (!compare_with_zero && HasLoweredNode(input)) {
    TargetInstruction* comp = GetLoweredNode(input);
    compare_with_zero = (comp->flags & kAARCH64ComparisonGenerated) != 0;
  }
  if (compare_with_zero) {
    int size = kSize32Bit;
    if (expr->type->size > 4) {
      size = kSize64Bit;
    }
    if (IRIsConst(input)) {
      // Compare constant.
      // If constant is zero, BRA is comparing false
      // otherwise, BRA is comparing true.
      int64_t cval = IRIntConstValue(input);
      if (cval == 0) {
        if (node->opcode == IR_OP(bfalse)) {
          EmitBranch(g, AARCH64_OP(al), target_node);
        }
      } else {
        if (node->opcode == IR_OP(btrue)) {
          EmitBranch(g, AARCH64_OP(al), target_node);
        }
      }
   } else {
      // Generate equality comparison with zero.
      if (reverse) {
        CompareEqualZero(g, expr, target_node, size);
      } else {
        CompareNotEqualZero(g, expr, target_node, size);
      }
    }
    return NULL;
  }
  IRNode* lhs = input->inputs.value.p[0];
  IRNode* rhs = input->inputs.value.p[1];
  bool is_unsigned = IRComparisonIsUnsigned(input);
  return CompareAndBranch(g, lhs, rhs, target_node, is_unsigned, reverse, expr->opcode);
}

static TargetInstruction* LowerBranch(AARCH64Generator* g, IRNode* node) {
  if (node->inputs.length == 0) {
    return NULL;
  }
  IRNode* target_node = node->inputs.value.p[0];

  // A return jump must branch to the shared epilogue: even a function that
  // looks like a leaf here (no calls, zero stack-frame size) may still need to
  // restore callee-saved registers and deallocate its frame in the epilogue.
  // Register usage is not known until after register allocation, so emitting a
  // bare `ret` here would skip a restore that turns out to be required and
  // leave the caller's frame pointer / callee-saved registers clobbered.

  // Normal branch or return branch.
  TargetInstruction* inst =
      (TargetInstruction*)Emit(g, NewInstruction1(AARCH64_OP(b), Condition(g, AARCH64_OP(al), 0)));

  TargetInstruction* target = target_node->data.ptr;
  if (target == NULL) {
    // Forward branch, add fixup for target label.
    VectorAppend(&g->base.fixups, NewBranchFixup(inst, target_node, 1));
  } else {
    inst->operand[1] = target;
    TargetAddUser(target, inst);
  }
  return inst;
}

static TargetInstruction* LowerLabel(AARCH64Generator* g, IRNode* label) {
  TargetInstruction* inst =  Emit(g, NewInstruction(AARCH64_OP(label)));
  label->data.ptr = inst;
  if (IRIsAddressTakenLabel(label)) {
    inst->flags |= AARCH64_EXPORTED_LABEL | TARGET_INST_KEEP_UNREACHABLE;
    TargetRecordIndirectJumpTarget(&g->base, inst, (Symbol*)label->aux);
  }
  ApplyFixups(g, label);
  return inst;
}

static TargetInstruction* LowerNamedLabel(AARCH64Generator* g, IRNode* label) {
  IRNamedLabel* n = (IRNamedLabel*)label;
  TargetInstruction* inst =  Emit(g, TargetNewNamedLabel(n->name));
  label->data.ptr = inst;
  return inst;
}

static TargetInstruction* LowerResult(AARCH64Generator* g, IRNode* node) {
  assert(node->inputs.length == 1);
  if (node->opcode == IR_OP(resultv)) {
    TargetInstruction* address = Materialize(g, node->inputs.value.p[0]);
    TargetInstruction* load = Emit(
        g, SetInstructionSize(
               NewInstruction2(
                   AARCH64_OP(fldr), address,
                   GetIntConstant(g, NULL, kTargetType32Bit, 0)),
               kSize64Bit));
    TargetInstruction* result_reg =
        EmitSymbol(g, NewInstruction(AARCH64_OP(resultd)));
    load->dest = result_reg;
    return SetLoweredNode(node, load);
  }
  AARCH64Opcode result_reg_opcode, opcode;
  switch (node->opcode) {
    case IR_OP(resulti):
    case IR_OP(resulta):
      result_reg_opcode = AARCH64_OP(resulti);
      opcode = AARCH64_OP(mov);
      break;
    case IR_OP(resultf):
      result_reg_opcode = AARCH64_OP(resultf);
      opcode = AARCH64_OP(fmov);
      break;
    case IR_OP(resultd):
      result_reg_opcode = AARCH64_OP(resultd);
      opcode = AARCH64_OP(fmov);
      break;
    default:
      assert(false);
      COMPILER_UNREACHABLE();
  }
  TargetInstruction* result = Materialize(g, node->inputs.value.p[0]);
  TargetInstruction* result_reg = EmitSymbol(g, NewInstruction(result_reg_opcode));
  if (result->opcode == (TargetOpcode)AARCH64_OP(b) ||
      result->opcode == (TargetOpcode)AARCH64_OP(br)) {
    return SetLoweredNode(node, result_reg);
  }
  // Always write the ABI return register here, at the resulti/resulta
  // instruction.  Redirecting the producer into x0/d0 places that write at the
  // producer, which may sit before a later call that clobbers the return
  // register.  any::__initialize's placement-new pointer was dest-shared into
  // x0, Manager::table() then overwrote it, and emplace returned the ops table
  // instead of the constructed object.
  TargetInstruction* move =
      Emit(g, CopyInstructionSize(NewInstruction1(opcode, result), 0));
  move->dest = result_reg;
  return SetLoweredNode(node, result_reg);
}

static TargetInstruction* LoadAggregateRegister(AARCH64Generator* g,
                                               TargetInstruction* address,
                                               int offset, int nbytes,
                                               TypeRecord* type) {
  // The ABI slot is eight bytes, but the object need not be that large
  // or that aligned (e.g. an empty C++ tag or a struct of two ints).
  bool wide = !RequireAlignedMemoryOps() || TypeRecordAlignment(type) >= nbytes;
  if (nbytes == 8 && wide) {
    return LoadImmediateSized(g, AARCH64_OP(ldr), address, offset, kSize64Bit);
  }
  if (nbytes == 4 && wide) {
    return LoadImmediateSized(g, AARCH64_OP(ldr), address, offset, kSize32Bit);
  }
  if (nbytes == 2 && wide) {
    return LoadImmediateSized(g, AARCH64_OP(ldrh), address, offset, kSize32Bit);
  }
  if (nbytes == 1) {
    return LoadImmediateSized(g, AARCH64_OP(ldrb), address, offset, kSize32Bit);
  }
  if (nbytes == 0) {
    return Emit(g, NewInstruction1(AARCH64_OP(mov), ZeroReg(g)));
  }
  TargetInstruction* value = NULL;
  for (int i = 0; i < nbytes; i++) {
    TargetInstruction* byte = LoadImmediateSized(
        g, AARCH64_OP(ldrb), address, offset + i, kSize32Bit);
    if (i != 0) {
      byte = Emit(g, SetInstructionSize(
                         NewInstruction2(
                             AARCH64_OP(lsl), byte,
                             GetIntConstant(g, NULL, kTargetType32Bit, i * 8)),
                         kSize64Bit));
    }
    if (value == NULL) {
      value = byte;
    } else {
      value = Emit(g, SetInstructionSize(
                          NewInstruction2(AARCH64_OP(orr), value, byte),
                          kSize64Bit));
    }
  }
  return value;
}

static void StoreAggregateRegister(AARCH64Generator* g,
                                   TargetInstruction* value,
                                   TargetInstruction* address, int offset,
                                   int nbytes, TypeRecord* type) {
  bool wide = !RequireAlignedMemoryOps() || TypeRecordAlignment(type) >= nbytes;
  if (nbytes == 8 && wide) {
    StoreImmediateSized(g, AARCH64_OP(str), value, address, offset, kSize64Bit);
    return;
  }
  if (nbytes == 4 && wide) {
    StoreImmediateSized(g, AARCH64_OP(str), value, address, offset, kSize32Bit);
    return;
  }
  if (nbytes == 2 && wide) {
    StoreImmediateSized(g, AARCH64_OP(strh), value, address, offset, kSize32Bit);
    return;
  }
  if (nbytes == 1) {
    StoreImmediateSized(g, AARCH64_OP(strb), value, address, offset, kSize32Bit);
    return;
  }
  for (int i = 0; i < nbytes; i++) {
    TargetInstruction* byte = value;
    if (i != 0) {
      byte = Emit(g, SetInstructionSize(
                         NewInstruction2(
                             AARCH64_OP(lsr), value,
                             GetIntConstant(g, NULL, kTargetType32Bit, i * 8)),
                         kSize64Bit));
    }
    StoreImmediateSized(g, AARCH64_OP(strb), byte, address, offset + i,
                        kSize32Bit);
  }
}

static TargetInstruction* LowerAggregateResult(AARCH64Generator* g,
                                               IRNode* node) {
  assert(node->inputs.length == 1);
  TargetInstruction* address = Materialize(g, node->inputs.value.p[0]);
  int size = node->type != NULL ? node->type->size : 0;
  if (size <= 0 && node->inputs.value.p[0] != NULL) {
    TypeRecord* addr_type = ((IRNode*)node->inputs.value.p[0])->type;
    if (TypeIsPointer(addr_type) && addr_type->next != NULL) {
      size = addr_type->next->size;
    }
  }
  assert(size > 0 && size <= 16);
  int first = size > 8 ? 8 : size;
  TargetInstruction* lo = LoadAggregateRegister(g, address, 0, first, node->type);
  TargetInstruction* result_reg =
      EmitSymbol(g, NewInstruction(AARCH64_OP(resulti)));
  TargetInstruction* move =
      Emit(g, CopyInstructionSize(NewInstruction1(AARCH64_OP(mov), lo), 0));
  move->dest = result_reg;
  if (size > 8) {
    TargetInstruction* hi = LoadAggregateRegister(g, address, 8, size - 8, node->type);
    TargetInstruction* result_hi =
        EmitSymbol(g, NewInstruction(AARCH64_OP(resulti1)));
    TargetInstruction* move_hi =
        Emit(g, CopyInstructionSize(NewInstruction1(AARCH64_OP(mov), hi), 0));
    move_hi->dest = result_hi;
  }
  return SetLoweredNode(node, result_reg);
}

static TargetInstruction* LowerCaptureAggregateResult(AARCH64Generator* g,
                                                      IRNode* node) {
  assert(node->inputs.length == 2);
  TargetInstruction* destination = Materialize(g, node->inputs.value.p[0]);
  TargetInstruction* call = Materialize(g, node->inputs.value.p[1]);
  int size = node->type != NULL ? node->type->size : 0;
  assert(size > 0 && size <= 16);
  int first = size > 8 ? 8 : size;
  StoreAggregateRegister(g, call, destination, 0, first, node->type);
  TargetInstruction* last = call;
  if (size > 8) {
    call->flags |= AARCH64_INST_PAIR_RETURN;
    TargetInstruction* hi = EmitSymbol(g, NewInstruction(AARCH64_OP(r1)));
    StoreAggregateRegister(g, hi, destination, 8, size - 8, node->type);
    last = hi;
  }
  return SetLoweredNode(node, last);
}

static TargetInstruction* LowerCaptureVectorResult(AARCH64Generator* g,
                                                   IRNode* node) {
  assert(node->inputs.length == 2);
  TargetInstruction* destination = Materialize(g, node->inputs.value.p[0]);
  TargetInstruction* call = Materialize(g, node->inputs.value.p[1]);
  call->flags |= AARCH64_INST_FP_RETURN;
  return SetLoweredNode(
      node, Emit(g, SetInstructionSize(
                        NewInstruction3(
                            AARCH64_OP(fstr), call, destination,
                            GetIntConstant(g, NULL, kTargetType32Bit, 0)),
                        kSize64Bit)));
}

static TargetInstruction* SetSimdArrangement(TargetInstruction* inst,
                                             int vector_bytes, int elem_bytes) {
  int elem_log = elem_bytes <= 1 ? 0 : elem_bytes == 2 ? 1 : elem_bytes == 4 ? 2 : 3;
  inst->flags = (inst->flags & ~AARCH64_SIMD_ELEM_MASK) |
                (elem_log << AARCH64_SIMD_ELEM_SHIFT);
  return SetInstructionSize(
      inst, vector_bytes == 16 ? kSize128Bit : kSize64Bit);
}

static TargetInstruction* LowerVectorOperation(AARCH64Generator* g,
                                               IRNode* node) {
  assert(node->inputs.length == 3);
  TypeRecord* vector_type = (TypeRecord*)node->aux;
  if (!TypeIsVector(vector_type)) {
    vector_type = ((IRNode*)node->inputs.value.p[0])->type;
    if (TypeIsPointer(vector_type)) {
      vector_type = vector_type->next;
    }
  }
  assert(TypeIsVector(vector_type));
  TypeRecord* element = TypeVectorElement(vector_type);
  assert(element != NULL);
  bool is_float = TypeUsesFloat32Representation(element) ||
                  TypeUsesFloat64Representation(element);

  AARCH64Opcode opcode;
  bool swap_operands = false;
  switch (node->opcode) {
    case IR_OP(vadd):
      opcode = is_float ? AARCH64_OP(vfadd) : AARCH64_OP(vadd);
      break;
    case IR_OP(vsub):
      opcode = is_float ? AARCH64_OP(vfsub) : AARCH64_OP(vsub);
      break;
    case IR_OP(vmul): opcode = AARCH64_OP(vfmul); break;
    case IR_OP(vdiv): opcode = AARCH64_OP(vfdiv); break;
    case IR_OP(vand): opcode = AARCH64_OP(vand); break;
    case IR_OP(vor): opcode = AARCH64_OP(vorr); break;
    case IR_OP(vxor): opcode = AARCH64_OP(veor); break;
    case IR_OP(vcmpeq): opcode = AARCH64_OP(vcmeq); break;
    case IR_OP(vcmpgt): opcode = AARCH64_OP(vcmgt); break;
    case IR_OP(vcmpge): opcode = AARCH64_OP(vcmge); break;
    case IR_OP(vcmplt):
      opcode = AARCH64_OP(vcmgt);
      swap_operands = true;
      break;
    case IR_OP(vcmple):
      opcode = AARCH64_OP(vcmge);
      swap_operands = true;
      break;
    case IR_OP(vcmpgtu): opcode = AARCH64_OP(vcmhi); break;
    case IR_OP(vcmpgeu): opcode = AARCH64_OP(vcmhs); break;
    case IR_OP(vcmpltu):
      opcode = AARCH64_OP(vcmhi);
      swap_operands = true;
      break;
    case IR_OP(vcmpleu):
      opcode = AARCH64_OP(vcmhs);
      swap_operands = true;
      break;
    default:
      assert(false);
      COMPILER_UNREACHABLE();
  }

  int vec_size = vector_type->size == 16 ? kSize128Bit : kSize64Bit;
  TargetInstruction* destination = Materialize(g, node->inputs.value.p[0]);
  TargetInstruction* left_address = Materialize(g, node->inputs.value.p[1]);
  TargetInstruction* right_address = Materialize(g, node->inputs.value.p[2]);
  TargetInstruction* left = Emit(
      g, SetInstructionSize(
             NewInstruction2(
                 AARCH64_OP(fldr), left_address,
                 GetIntConstant(g, NULL, kTargetType32Bit, 0)),
             vec_size));
  TargetInstruction* right = Emit(
      g, SetInstructionSize(
             NewInstruction2(
                 AARCH64_OP(fldr), right_address,
                 GetIntConstant(g, NULL, kTargetType32Bit, 0)),
             vec_size));
  if (swap_operands) {
    TargetInstruction* temporary = left;
    left = right;
    right = temporary;
  }
  TargetInstruction* operation = Emit(
      g, SetSimdArrangement(NewInstruction2(opcode, left, right),
                            vector_type->size, element->size));
  TargetInstruction* store = Emit(
      g, SetInstructionSize(
             NewInstruction3(
                 AARCH64_OP(fstr), operation, destination,
                 GetIntConstant(g, NULL, kTargetType32Bit, 0)),
             vec_size));
  return SetLoweredNode(node, store);
}

static bool AsmClobberHitsRegister(AsmASTNode* node, int reg) {
  if (node == NULL) {
    return false;
  }
  for (size_t i = 0; i < node->clobbers.length; i++) {
    String* clobber = node->clobbers.value.p[i];
    if (clobber == NULL || clobber->value == NULL || clobber->length < 2) {
      continue;
    }
    char kind = clobber->value[0];
    if (kind != 'x' && kind != 'w') {
      continue;
    }
    char* end = NULL;
    long num = strtol(clobber->value + 1, &end, 10);
    if (end != clobber->value + 1 && *end == '\0' && num == reg) {
      return true;
    }
  }
  return false;
}

// Operand registers must stay out of the asm clobber list.  The template is
// allowed to overwrite a clobbered register, so an operand placed there is lost.
static int AllocateAsmRegister(AsmASTNode* node, unsigned* used) {
  static const int order[] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0,
                              10, 11, 12, 13, 14, 15};
  for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
    int reg = order[i];
    if ((*used & (1u << reg)) == 0 && !AsmClobberHitsRegister(node, reg)) {
      *used |= 1u << reg;
      return reg;
    }
  }
  return 9;
}

static TargetInstruction* LowerAsm(AARCH64Generator* g, IRNode* node) {
  g->moves_sp = true;
  // The first argument is a literal containing the assembly language.
  IRConstant* id_node = node->inputs.value.p[0];
  TargetInstruction* literal =
      Emit(g, TargetNewLiteral((int)id_node->value.ivalue));

  AsmASTNode* asm_node = node->aux;
  if (asm_node == NULL ||
      (asm_node->outputs.length == 0 && asm_node->inputs.length == 0 &&
       asm_node->clobbers.length == 0 && asm_node->labels.length == 0)) {
    TargetInstruction* result = Emit(g, NewInstruction1(AARCH64_OP(asm), literal));

    SetLoweredNode(node, result);
    return result;
  }

  if (asm_node->outputs.length + asm_node->inputs.length > AARCH64_MAX_ASM_OPERANDS) {
    assert(false);
  }

  AARCH64AsmInstruction* asm_inst = malloc(sizeof(AARCH64AsmInstruction));
  TargetInitInstruction(&asm_inst->base, (TargetOpcode)AARCH64_OP(asm));
  asm_inst->base.flags |= AARCH64_INST_EXTENDED_ASM;
  asm_inst->base.operand[0] = literal;
  asm_inst->asm_node = asm_node;
  asm_inst->num_operands = (int)(asm_node->outputs.length + asm_node->inputs.length);
  memset(asm_inst->immediates, 0, sizeof(asm_inst->immediates));
  memset(asm_inst->immediate_values, 0, sizeof(asm_inst->immediate_values));

  size_t ir_index = 1;
  int operand_index = 0;
  unsigned used_regs = 0;
  TargetInstruction* output_regs[AARCH64_MAX_ASM_OPERANDS] = {0};
  bool memory_output[AARCH64_MAX_ASM_OPERANDS] = {0};
  for (size_t i = 0; i < asm_node->outputs.length; i++, operand_index++) {
    AsmOperand* operand = asm_node->outputs.value.p[i];
    IRNode* addr_node = node->inputs.value.p[ir_index++];
    int reg_num = AllocateAsmRegister(asm_node, &used_regs);
    TargetInstruction* reg =
        EmitSymbol(g, NewInstruction((AARCH64Opcode)(AARCH64_OP(r0) + reg_num)));
    asm_inst->reg_nums[operand_index] = reg_num;
    asm_inst->is_fp[operand_index] = false;
    asm_inst->sizes[operand_index] = operand->expr->type->size <= 4 ? kSize32Bit : kSize64Bit;
    output_regs[i] = reg;
    memory_output[i] = AsmOperandUsesMemory(operand);
    if (memory_output[i]) {
      // The register holds the operand address.  The template names the
      // memory with [reg], and the object may be wider than one register.
      asm_inst->sizes[operand_index] = kSize64Bit;
      SetDestOrMove(g, Materialize(g, addr_node), reg, AARCH64_OP(mov));
    } else if (operand->is_readwrite) {
      TargetInstruction* loaded = Load(g, node, addr_node, AARCH64_OP(ldr),
                                       asm_inst->sizes[operand_index]);
      SetDestOrMove(g, loaded, reg, AARCH64_OP(mov));
    }
  }

  for (size_t i = 0; i < asm_node->inputs.length; i++, operand_index++) {
    AsmOperand* operand = asm_node->inputs.value.p[i];
    IRNode* input_node = node->inputs.value.p[ir_index++];
    int reg_num = AllocateAsmRegister(asm_node, &used_regs);
    TargetInstruction* reg =
        EmitSymbol(g, NewInstruction((AARCH64Opcode)(AARCH64_OP(r0) + reg_num)));
    asm_inst->reg_nums[operand_index] = reg_num;
    asm_inst->is_fp[operand_index] = false;
    asm_inst->sizes[operand_index] = operand->expr->type->size <= 4 ? kSize32Bit : kSize64Bit;
    if (strchr(operand->constraint.value, 'i') != NULL && IRIsIntConst(input_node)) {
      asm_inst->reg_nums[operand_index] = INT_MIN;
      asm_inst->immediate_values[operand_index] = IRIntConstValue(input_node);
      used_regs &= ~(1u << reg_num);
      continue;
    }
    if (AsmOperandUsesMemory(operand)) {
      asm_inst->sizes[operand_index] = kSize64Bit;
    }
    SetDestOrMove(g, Materialize(g, input_node), reg, AARCH64_OP(mov));
  }

  TargetInstruction* result = Emit(g, &asm_inst->base);
  for (size_t i = 0; i < asm_node->outputs.length; i++) {
    AsmOperand* operand = asm_node->outputs.value.p[i];
    if (memory_output[i]) {
      continue;
    }
    IRNode* addr_node = node->inputs.value.p[1 + i];
    Store(g, node, addr_node, output_regs[i], AARCH64_OP(str),
          operand->expr->type->size <= 4 ? kSize32Bit : kSize64Bit, false);
  }

  SetLoweredNode(node, result);
  return result;
}

// A literal reference is an add of the literal offset (the first input
// to the literalref node) to the 'literal' with the given id.  This will
// be assembled as a reference to a symbol with the name .str.%d.
static TargetInstruction* LowerLiteralReference(AARCH64Generator* g, IRNode* node) {
  IRConstant* id_node = node->inputs.value.p[0];
  TargetInstruction* literal =
      Emit(g, SetInstructionSize(TargetNewLiteral((int)id_node->value.ivalue), kSize64Bit));

  // adr reaches ±1MB.  A large image puts .rodata farther away than that,
  // so take the page with adrp and the low 12 bits with add, the same pair
  // used for static symbols.
  TargetInstruction* page = Emit(
      g, SetInstructionSize(NewInstruction1(AARCH64_OP(adrp), literal),
                            kSize64Bit));
  TargetInstruction* result = Emit(
      g, SetInstructionSize(NewInstruction2(AARCH64_OP(add), page, literal),
                            kSize64Bit));
  result->flags |= AARCH64_LO_RELOC;

  // Route the result into a destination tmp when this literalref is a ?: / && /
  // || branch (the "-> $n" annotation); otherwise the merge tmp is never
  // written and the value is read uninitialized.
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (dest != NULL) {
    result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
  }

  SetLoweredNode(node, result);
  return result;
}

static TargetInstruction* LowerAddressOf(AARCH64Generator* g, IRNode* node) {
  TargetInstruction* src = Materialize(g, node->inputs.value.p[0]);
  return SetLoweredNode(node, src);
}

static TargetInstruction* LowerZeroExtend(AARCH64Generator* g, IRNode* node) {
  IRNode* src = node->inputs.value.p[0];
  TargetInstruction* value = Materialize(g, src);
  // The second IR operand is the bit-difference (diff*8), not a usable mask, so
  // derive the mask from the operand types: a zero extension keeps the low
  // min(src,dest) bytes of value and clears the rest.  Using the constant
  // operand directly (e.g. 24 for a char->int extension) produces a wrong mask.
  int dest_size = node->type != NULL ? node->type->size : 0;
  int src_size = src->type != NULL ? src->type->size : dest_size;
  // A zero-size source (e.g. incomplete array type leaking onto IR) is not a
  // real width — fall back to the destination so we never emit UBFX #0,#0,
  // which encodes as the illegal W-form width 64.
  if (src_size <= 0) {
    src_size = dest_size;
  }
  int keep_bytes = src_size < dest_size ? src_size : dest_size;
  if (keep_bytes <= 0 || keep_bytes >= 8) {
    // Nothing to mask, or the value already occupies the full register.
    SetLoweredNode(node, value);
    return value;
  }
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (KnownZeroExtendedBytes(value) <= keep_bytes) {
    if (dest != NULL) {
      value = SetDestOrMove(g, value, dest, AARCH64_OP(mov));
    }
    SetLoweredNode(node, value);
    return value;
  }
  int size = dest_size > 4 ? kSize64Bit : kSize32Bit;
  int width_bits = keep_bytes * 8;
  int max_width = size == kSize64Bit ? 64 : 32;
  if (width_bits > max_width) {
    width_bits = max_width;
  }
  // UBFX with a zero lsb is the architectural zero-extension operation.  It
  // replaces the previous mask-materialization plus AND sequence.  Width must
  // be in 1..register-width or the encoding is UNDEFINED.
  value = Emit(g, SetInstructionSize(
                      NewInstruction3(
                          AARCH64_OP(ubfx), value,
                          GetIntConstant(g, NULL, kTargetType32Bit, 0),
                          GetIntConstant(g, NULL, kTargetType32Bit, width_bits)),
                      size));
  if (dest != NULL) {
    value = SetDestOrMove(g, value, dest, AARCH64_OP(mov));
  }
  SetLoweredNode(node, value);
  return value;
}

// A post-increment/decrement node may carry a third input: a separate load of
// the old value whose result the surrounding expression still consumes.  When
// the lvalue lives in a register (a register variable), that load aliases the
// variable's register, which the in-place update is about to overwrite.  Copy
// the old value into a fresh temporary and redirect the load's remaining uses
// to it so they observe the pre-update value.
static void PreserveInPlaceOldValue(AARCH64Generator* g, IRNode* node, int size) {
  if (node->inputs.length <= 2) {
    return;
  }
  IRNode* old_load = node->inputs.value.p[2];
  if (old_load == NULL || !HasLoweredNode(old_load)) {
    return;
  }
  TargetInstruction* old = GetLoweredNode(old_load);
  if (old == NULL || !AARCH64IsVarRegister(old)) {
    return;
  }
  AARCH64Opcode copy_op =
      TypeUsesHardwareFloatRegister(node->type) ? AARCH64_OP(fmov) : AARCH64_OP(mov);
  TargetInstruction* saved =
      Emit(g, SetInstructionSize(NewInstruction1(copy_op, old), size));
  // SetLoweredNode is intentionally write-once; the load already has its
  // lowered value (the variable register).  Overwrite it directly so the load's
  // remaining consumers observe the preserved copy instead of the register that
  // the in-place update is about to clobber.
  old_load->data.ptr = saved;
}

static bool TypeOrPointeeIsVolatile(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  if (TypeIsVolatile(type)) {
    return true;
  }
  return (TypeIsPointer(type) || TypeIsReference(type)) && type->next != NULL &&
         TypeIsVolatile(type->next);
}

static bool AddressPointsToVolatile(IRNode* addr_node) {
  for (int depth = 0; addr_node != NULL && depth < 8; depth++) {
    if (TypeOrPointeeIsVolatile(addr_node->type)) {
      return true;
    }
    if ((addr_node->opcode == IR_OP(adda) || addr_node->opcode == IR_OP(suba) ||
         addr_node->opcode == IR_OP(cast)) &&
        addr_node->inputs.length >= 1) {
      addr_node = addr_node->inputs.value.p[0];
      continue;
    }
    break;
  }
  return false;
}

// SCTLR.A faults a wide load or store whose address is not naturally aligned.
// Volatile MMIO stays wide: device registers are aligned, and a byte access
// can change the device side effect.
static bool NeedsByteAccess(AARCH64Generator* g, IRNode* mem_node,
                            IRNode* addr_node, AARCH64Opcode opcode, int size) {
  if (!StrictAlign()) {
    return false;
  }
  if (mem_node != NULL && TypeIsVolatile(mem_node->type)) {
    return false;
  }
  if (AddressPointsToVolatile(addr_node)) {
    return false;
  }
  int bytes = AccessBytes(opcode, size);
  return bytes > 1 && AddressAlignment(g, addr_node) < bytes;
}

static TargetInstruction* ReuseAdjacentPostIncOldLoad(IRNode* node,
                                                      IRNode* addr_node,
                                                      int size) {
  if (node->inputs.length <= 2 || node->outputs.length != 0 ||
      (node->type != NULL && TypeIsVolatile(node->type)) ||
      AddressPointsToVolatile(addr_node)) {
    return NULL;
  }
  IRNode* old_load = node->inputs.value.p[2];
  if (old_load == NULL || IRPrev(node) != old_load ||
      old_load->block != node->block || old_load->dest != NULL ||
      !IRIsLoadOnly(old_load) || old_load->inputs.length != 1 ||
      old_load->inputs.value.p[0] != addr_node ||
      (old_load->type != NULL && TypeIsVolatile(old_load->type)) ||
      (old_load->type != NULL && node->type != NULL &&
       TypeUsesHardwareFloatRegister(old_load->type) !=
           TypeUsesHardwareFloatRegister(node->type)) ||
      !HasLoweredNode(old_load)) {
    return NULL;
  }
  TargetInstruction* old = GetLoweredNode(old_load);
  if (old == NULL || old->dest != NULL || AARCH64IsVarRegister(old) ||
      AARCH64IsConst(old) || AARCH64IsFixedRegister(old) ||
      GetRegisterSize(old) != size) {
    return NULL;
  }
  return old;
}

static TargetInstruction* LowerInc(AARCH64Generator* g, IRNode* node) {
  IRNode* addr_node = node->inputs.value.p[0];
  AARCH64Opcode ld_opcode;
  AARCH64Opcode st_opcode;
  int size = kSize32Bit;
  switch (node->opcode) {
    case IR_OP(inc8):
      ld_opcode = AARCH64_OP(ldrb);
      st_opcode = AARCH64_OP(strb);
      break;
    case IR_OP(uinc8):
      ld_opcode = AARCH64_OP(ldurb);
      st_opcode = AARCH64_OP(strb);
      break;
    case IR_OP(inc16):
      ld_opcode = AARCH64_OP(ldrh);
      st_opcode = AARCH64_OP(strh);
      break;
    case IR_OP(uinc16):
      ld_opcode = AARCH64_OP(ldurh);
      st_opcode = AARCH64_OP(strh);
      break;
   case IR_OP(inc32):
      ld_opcode = AARCH64_OP(ldr);
      st_opcode = AARCH64_OP(str);
      break;
    case IR_OP(uinc32):
       ld_opcode = AARCH64_OP(ldur);
       st_opcode = AARCH64_OP(str);
       break;
    case IR_OP(inc64):
    case IR_OP(uinc64):
    case IR_OP(inca):
      ld_opcode = AARCH64_OP(ldr);
      st_opcode = AARCH64_OP(str);
      size = kSize64Bit;
     break;
    case IR_OP(incf):
      ld_opcode = AARCH64_OP(fldr);
      st_opcode = AARCH64_OP(fstr);
     break;
    case IR_OP(incd):
      ld_opcode = AARCH64_OP(fldr);
      st_opcode = AARCH64_OP(fstr);
      size = kSize64Bit;
     break;
    default:
      abort();
  }
  TargetInstruction* load = ReuseAdjacentPostIncOldLoad(node, addr_node, size);
  if (load == NULL) {
    load = Load(g, node, addr_node, ld_opcode, size);
  }
  PreserveInPlaceOldValue(g, node, size);
  TargetInstruction* inc;
  IRNode* amount_node = node->inputs.value.p[1];
  TargetInstruction* amount = GetLoweredNode(amount_node);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    amount = Materialize(g, amount_node);
    inc =  Emit(g, SetInstructionSize(NewInstruction2(AARCH64_OP(fadd), load, amount), size));
  } else  {
    inc =  AddImmediate(g, load, AARCH64IntValue(amount));
  }
  Store(g, node, addr_node, inc, st_opcode, size, false);
  return SetLoweredNode(node, inc);
}


static TargetInstruction* LowerDec(AARCH64Generator* g, IRNode* node) {
  IRNode* addr_node = node->inputs.value.p[0];
  AARCH64Opcode ld_opcode;
  AARCH64Opcode st_opcode;
  int size = kSize32Bit;

  switch (node->opcode) {
    case IR_OP(dec8):
      ld_opcode = AARCH64_OP(ldrb);
      st_opcode = AARCH64_OP(strb);
      break;
    case IR_OP(udec8):
      ld_opcode = AARCH64_OP(ldurb);
      st_opcode = AARCH64_OP(strb);
      break;
    case IR_OP(dec16):
      ld_opcode = AARCH64_OP(ldrh);
      st_opcode = AARCH64_OP(strh);
      break;
    case IR_OP(udec16):
      ld_opcode = AARCH64_OP(ldurh);
      st_opcode = AARCH64_OP(strh);
      break;
   case IR_OP(dec32):
      ld_opcode = AARCH64_OP(ldr);
      st_opcode = AARCH64_OP(str);
      break;
    case IR_OP(udec32):
       ld_opcode = AARCH64_OP(ldur);
       st_opcode = AARCH64_OP(str);
       break;
    case IR_OP(dec64):
    case IR_OP(udec64):
    case IR_OP(deca):
      ld_opcode = AARCH64_OP(ldr);
      st_opcode = AARCH64_OP(str);
      size = kSize64Bit;
     break;
    case IR_OP(decf):
      ld_opcode = AARCH64_OP(fldr);
      st_opcode = AARCH64_OP(fstr);
     break;
    case IR_OP(decd):
      ld_opcode = AARCH64_OP(fldr);
      st_opcode = AARCH64_OP(fstr);
      size = kSize64Bit;
     break;
    default:
      abort();
  }
  TargetInstruction* load = ReuseAdjacentPostIncOldLoad(node, addr_node, size);
  if (load == NULL) {
    load = Load(g, node, addr_node, ld_opcode, size);
  }
  PreserveInPlaceOldValue(g, node, size);
  TargetInstruction* inc;
  IRNode* amount_node = node->inputs.value.p[1];
  TargetInstruction* amount = GetLoweredNode(amount_node);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    amount = Materialize(g, amount_node);
    inc =  Emit(g, SetInstructionSize(NewInstruction2(AARCH64_OP(fsub), load, amount), size));
  } else  {
    inc =  AddImmediate(g, load, -AARCH64IntValue(amount));
  }
  Store(g, node, addr_node, inc, st_opcode, size, false);
  return SetLoweredNode(node, inc);
}

static TargetInstruction* LowerGetBitField(AARCH64Generator* g, IRNode* node) {
  TargetInstruction* value = Materialize(g, node->inputs.value.p[0]);
  int bit_pos = (int)IRIntConstValue(node->inputs.value.p[1]);
  int bit_size = (int)IRIntConstValue(node->inputs.value.p[2]);
  int size = (node->type != NULL && node->type->size > 4) || bit_pos + bit_size > 32
                 ? kSize64Bit
                 : kSize32Bit;
  if (TypeIsUnsigned(node->type)) {
    // UBFX extracts an unsigned bitfield in one instruction.  A plain AND is
    // enough when the field already sits at bit 0.
    TargetInstruction* result;
    if (bit_pos == 0) {
      uint64_t mask = bit_size == 64 ? UINT64_C(~0) : (UINT64_C(1) << bit_size) - 1;
      result = Emit(g, SetInstructionSize(
                           NewInstruction2(AARCH64_OP(and), value,
                                           GetIntConstant(g, NULL, kTargetType32Bit, mask)),
                           size));
    } else {
      result = Emit(g, SetInstructionSize(
                           NewInstruction3(AARCH64_OP(ubfx), value,
                                           GetIntConstant(g, NULL, kTargetType32Bit, bit_pos),
                                           GetIntConstant(g, NULL, kTargetType32Bit, bit_size)),
                           size));
    }
    SetLoweredNode(node, result);
    return result;
  }
  TargetInstruction* result = Emit(
      g, SetInstructionSize(
             NewInstruction3(AARCH64_OP(sbfx), value,
                             GetIntConstant(g, NULL, kTargetType32Bit, bit_pos),
                             GetIntConstant(g, NULL, kTargetType32Bit, bit_size)),
             size));
  SetLoweredNode(node, result);
  return result;
}

// Peel zeroextend wrappers from a setbit value.
static IRNode* PeelZeroExtends(IRNode* node) {
  while (node != NULL && node->opcode == IR_OP(zeroextendi) &&
         node->inputs.length >= 1) {
    node = node->inputs.value.p[0];
  }
  return node;
}

// `flags.bit = (x & (1<<pos)) != 0` already has the field in place as
// `x & (1<<pos)`.  Return that andi so we can ORR it directly and skip
// cmp/cset/ubfiz (BBC N/sign flag).
static IRNode* MatchAlignedBitTest(IRNode* input, int bit_pos, int bit_size) {
  if (bit_size != 1 || bit_pos < 0 || bit_pos >= 63) {
    return NULL;
  }
  IRNode* node = PeelZeroExtends(input);
  if (node == NULL || node->opcode != IR_OP(cmpnei) || node->inputs.length < 2) {
    return NULL;
  }
  IRNode* lhs = node->inputs.value.p[0];
  IRNode* rhs = node->inputs.value.p[1];
  if (!IRIsIntConst(rhs) || IRIntConstValue(rhs) != 0) {
    return NULL;
  }
  lhs = PeelZeroExtends(lhs);
  if (lhs == NULL || lhs->opcode != IR_OP(andi) || lhs->inputs.length < 2) {
    return NULL;
  }
  IRNode* and_lhs = lhs->inputs.value.p[0];
  IRNode* and_rhs = lhs->inputs.value.p[1];
  IRNode* mask_node = NULL;
  if (IRIsIntConst(and_rhs) && !IRIsIntConst(and_lhs)) {
    mask_node = and_rhs;
  } else if (IRIsIntConst(and_lhs) && !IRIsIntConst(and_rhs)) {
    mask_node = and_lhs;
  } else {
    return NULL;
  }
  if (IRIntConstValue(mask_node) != (int64_t)(UINT64_C(1) << bit_pos)) {
    return NULL;
  }
  return lhs;
}

// Insert |input|'s low |bit_size| bits into |output| at |bit_pos|.
// Constant 0/all-ones collapse to a single AND/ORR; the general case uses
// UBFIZ+AND+ORR (three ops) instead of the old LSL+AND+AND+ORR sequence.
static TargetInstruction* LowerSetBitField(AARCH64Generator* g, IRNode* node) {
  IRNode* output_node = node->inputs.value.p[0];
  IRNode* input_node = node->inputs.value.p[1];
  int bit_pos = (int)IRIntConstValue(node->inputs.value.p[2]);
  int bit_size = (int)IRIntConstValue(node->inputs.value.p[3]);
  uint64_t field_mask = bit_size == 64 ? UINT64_C(~0) : (UINT64_C(1) << bit_size) - 1;
  uint64_t mask = field_mask << bit_pos;
  int size = (bit_pos + bit_size > 32) ? kSize64Bit : kSize32Bit;

  TargetInstruction* output = Materialize(g, output_node);
  TargetInstruction* clear_mask =
      GetIntConstant(g, NULL, kTargetType32Bit, (int64_t)~mask);

  if (IRIsIntConst(input_node)) {
    uint64_t v = ((uint64_t)IRIntConstValue(input_node)) & field_mask;
    if (v == 0) {
      TargetInstruction* result = Emit(
          g, SetInstructionSize(NewInstruction2(AARCH64_OP(and), output, clear_mask),
                                size));
      SetLoweredNode(node, result);
      return result;
    }
    if (v == field_mask) {
      TargetInstruction* mask_op =
          GetIntConstant(g, NULL, kTargetType32Bit, (int64_t)mask);
      if (!AARCH64IsLogicalImmediate((int64_t)mask, size == kSize64Bit)) {
        mask_op = MoveImmediate(
            g, GetIntConstant(g, NULL,
                              size == kSize64Bit ? kTargetType64Bit
                                                 : kTargetType32Bit,
                              (int64_t)mask),
            size);
      }
      TargetInstruction* result = Emit(
          g, SetInstructionSize(NewInstruction2(AARCH64_OP(orr), output, mask_op),
                                size));
      SetLoweredNode(node, result);
      return result;
    }
    TargetInstruction* cleared = Emit(
        g, SetInstructionSize(NewInstruction2(AARCH64_OP(and), output, clear_mask),
                              size));
    int64_t shifted_v = (int64_t)(v << bit_pos);
    TargetInstruction* v_op =
        GetIntConstant(g, NULL, kTargetType32Bit, shifted_v);
    if (!AARCH64IsLogicalImmediate(shifted_v, size == kSize64Bit)) {
      v_op = MoveImmediate(
          g, GetIntConstant(g, NULL,
                            size == kSize64Bit ? kTargetType64Bit
                                               : kTargetType32Bit,
                            shifted_v),
          size);
    }
    TargetInstruction* result = Emit(
        g, SetInstructionSize(NewInstruction2(AARCH64_OP(orr), cleared, v_op),
                              size));
    SetLoweredNode(node, result);
    return result;
  }

  IRNode* aligned_bits = MatchAlignedBitTest(input_node, bit_pos, bit_size);
  TargetInstruction* placed;
  if (aligned_bits != NULL) {
    // `(x & (1<<pos)) != 0` into bit |pos|: the and already isolates the field.
    placed = Materialize(g, aligned_bits);
  } else {
    TargetInstruction* input = Materialize(g, input_node);
    if (bit_pos == 0) {
      placed = Emit(g, SetInstructionSize(
                           NewInstruction2(AARCH64_OP(and), input,
                                           GetIntConstant(g, NULL, kTargetType32Bit,
                                                          (int64_t)field_mask)),
                           size));
    } else {
      // UBFIZ zeroes the destination and inserts the low |bit_size| bits of
      // |input| at |bit_pos|, so a following AND/ORR merges with |output|.
      placed = Emit(g, SetInstructionSize(
                           NewInstruction3(AARCH64_OP(ubfiz), input,
                                           GetIntConstant(g, NULL, kTargetType32Bit,
                                                          bit_pos),
                                           GetIntConstant(g, NULL, kTargetType32Bit,
                                                          bit_size)),
                           size));
    }
  }
  TargetInstruction* cleared = Emit(
      g, SetInstructionSize(NewInstruction2(AARCH64_OP(and), output, clear_mask),
                            size));
  TargetInstruction* result = Emit(
      g, SetInstructionSize(NewInstruction2(AARCH64_OP(orr), placed, cleared), size));
  SetLoweredNode(node, result);
  return result;
}

static TargetInstruction* LowerSignExtend(AARCH64Generator* g, IRNode* node) {
  TargetInstruction* value = Materialize(g, node->inputs.value.p[0]);
  TargetInstruction* result;
  // diff is (to_size - from_size) * 8: positive when widening, negative when
  // narrowing, and (in either case) the magnitude is the shift amount needed to
  // sign-extend the value held in a register.  Note that unlike RISC-V (whose
  // word loads sign-extend), an AArch64 `ldr w` zero-extends, so a widening
  // sign-extend must actually emit code here.
  IRConstant* diff_value = node->inputs.value.p[1];
  int64_t diff = diff_value->value.ivalue;
  // A signed byte or halfword load into a W register sign-extends only to 32
  // bits; widening it to 64 bits still needs SXTW.
  bool load_extends_to_64 =
      GetRegisterSize(value) == kSize64Bit ||
      value->opcode == (TargetOpcode)AARCH64_OP(ldursw) ||
      value->opcode == (TargetOpcode)AARCH64_OP(ldpsw);
  bool widens_to_64 = node->type != NULL && node->type->size > 4 && diff > 0;
  if (diff == 0 || (AARCH64IsSignedLoad(value) &&
                    (load_extends_to_64 || !widens_to_64))) {
    // Already sign-extended by the load, or no width change at all.
    result = value;
  } else if (diff == 32 || AARCH64IsSignedLoad(value)) {
    // 32-bit value widened to 64 bits: a plain mov would zero-extend (writing a
    // w-register clears the upper 32 bits), turning negative ints into large
    // positives; sxtw performs the arithmetic widening.
    result = Emit(g, SetInstructionSize(NewInstruction1(AARCH64_OP(sxtw), value),
                                        kSize64Bit));
  } else if (diff == -32) {
    // Truncation to a 32-bit result is represented by the low W view of the
    // source.  A later signed widening emits SXTW when a 64-bit representation
    // is required.
    result = value;
  } else {
    int64_t shift = diff < 0 ? -diff : diff;
    // The shift/extend runs in a register as wide as the *larger* of the source
    // and destination types: widening fills the (wider) destination, narrowing
    // shifts within the (wider) source.  shift == abs(diff) is always strictly
    // less than that width, so it is a legal shift amount.
    int to_bits = (node->type != NULL ? (int)node->type->size : 4) * 8;
    int from_bits = to_bits - (int)diff;
    int wide_bits = to_bits > from_bits ? to_bits : from_bits;
    int size = wide_bits > 32 ? kSize64Bit : kSize32Bit;
    TargetInstruction* immed = GetIntConstant(g, NULL, kTargetType32Bit, shift);
    TargetInstruction* lsl = Emit(
        g, SetInstructionSize(NewInstruction2(AARCH64_OP(lsl), value, immed), size));
    result = Emit(
        g, SetInstructionSize(NewInstruction2(AARCH64_OP(asr), lsl, immed), size));
  }
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (dest != NULL) {
    if (diff < 0) {
      // A narrowing conversion may feed a fixed W argument/result register.
      // Keep the extension/truncation instruction in its required wider
      // register width and copy only its low destination-width bits afterward;
      // redirecting the instruction itself to the W register can make a legal
      // 64-bit SXTW/shift sequence impossible to encode.
      int dest_size = node->type != NULL && node->type->size > 4
                          ? kSize64Bit
                          : kSize32Bit;
      TargetInstruction* move =
          Emit(g, SetInstructionSize(
                      NewInstruction1(AARCH64_OP(mov), result), dest_size));
      move->dest = dest;
      result = move;
    } else {
      result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
    }
  }
  SetLoweredNode(node, result);
  return result;
}

static TargetInstruction* LowerAlign(AARCH64Generator* g, IRNode* node) {
  TargetInstruction* value = Materialize(g, node->inputs.value.p[0]);
  IRConstant* align = node->inputs.value.p[1];

  TargetInstruction* immed = GetIntConstant(g, NULL, kTargetType32Bit, align->value.ivalue - 1);
  TargetInstruction* inv_immed = GetIntConstant(g, NULL, kTargetType32Bit, ~(align->value.ivalue - 1));
  TargetInstruction* add = Emit(g, CopyInstructionSize(NewInstruction2(AARCH64_OP(add), value, immed), 0));
  TargetInstruction* and = Emit(g, CopyInstructionSize(NewInstruction2(AARCH64_OP(and), add, inv_immed), 0));

  SetLoweredNode(node, and);
  return and;
}

static TargetInstruction* PushArg(AARCH64Generator* g, IRNode* node,
                                  TargetInstruction* inst, size_t offset) {
  if (node->type == NULL) {
    // No type, use str instruction.
    return Emit(g, CopyInstructionSize(NewInstruction3(
                        AARCH64_OP(str), inst, StackPointer(g),
                        GetIntConstant(g, NULL, kTargetType64Bit, offset)), 0));
  }
  AARCH64Opcode opcode = AARCH64_OP(str);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    opcode = AARCH64_OP(fstr);
  }
  // Like a register argument, the stack copy has the argument's width,
  // not the producer's. A null pointer can share a 32-bit zero constant;
  // str wzr would leave the top half of its stack slot uninitialized.
  TargetInstruction* store = NewInstruction3(
      opcode, inst, StackPointer(g),
      GetIntConstant(g, NULL, kTargetType64Bit, offset));
  return Emit(g, CopyOrSetInstructionSize(node, store));
}

static TargetInstruction* PopArg(AARCH64Generator* g, IRNode* node, size_t offset) {
  // Incoming arguments passed on the stack live just above the saved
  // frame-pointer/link-register pair, i.e. at [x29, #16 + offset].  We must
  // address them relative to the frame pointer (not sp) because by the time
  // these loads execute the prologue has already lowered sp by the frame size.
  // Addressing through x29 requires a real stack frame, so this function can
  // no longer be treated as a frameless leaf.
  g->not_leaf = true;
  int64_t fp_offset = 16 + (int64_t)offset;
  if (node->type == NULL) {
    // No type, use ldr instruction.
    return Emit(g, CopyInstructionSize(NewInstruction2(
                        AARCH64_OP(ldr), FramePointer(g),
                        GetIntConstant(g, NULL, kTargetType64Bit, fp_offset)), 0));
  }
  AARCH64Opcode opcode = AARCH64_OP(ldr);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    opcode = AARCH64_OP(fldr);
  }
  TargetInstruction* load = NewInstruction2(
      opcode, FramePointer(g),
      GetIntConstant(g, NULL, kTargetType64Bit, fp_offset));
  return Emit(g, CopyOrSetInstructionSize(node, load));
}


static TargetInstruction* LowerMemcpy(AARCH64Generator* g, IRNode* node) {
  // The memcpy IR node's inputs are the same as those for the memcpy
  // function.  However, there are no load nodes for the desination
  // or source addresses.  If we can do the copy without using a call
  // to memcpy we will do that.

  assert(node->inputs.length == 3);
  assert(IRIsConst(node->inputs.value.p[2]));

  // Source address.
  IRNode* src_node = node->inputs.value.p[1];
  TargetInstruction* src_addr;
  TargetInstruction* src_offset;
  TargetInstruction* src_scale;
  int src_offset_value = 0;
  GetRegAndOffset(g, src_node, &src_addr, &src_offset, &src_scale);
  if (src_offset != NULL) {
    if (!AARCH64IsIntConst(src_offset)) {
      src_addr = AddValue(g, src_addr, src_offset);
      if (src_scale != NULL) {
        // TODO: reduce this to shifts if possible.
        src_addr = Emit(g, NewInstruction2(AARCH64_OP(mul), src_addr, src_offset));
      }
    } else {
      src_offset_value = (int)((TargetConstant*)src_offset)->value.ivalue;
      if (src_scale != NULL) {
        src_offset_value *= TargetIntValue(src_scale);
      }
    }
  }
  src_node->data.ptr = src_addr;

  // Destination address.
  IRNode* dest_node = node->inputs.value.p[0];
  TargetInstruction* dest_addr;
  TargetInstruction* dest_offset;
  TargetInstruction* dest_scale;
  int dest_offset_value = 0;
  GetRegAndOffset(g, dest_node, &dest_addr, &dest_offset, &dest_scale);

  if (dest_offset != NULL) {
    if (!AARCH64IsIntConst(dest_offset)) {
      // We have an address and register for the address, add them together.
      dest_addr = AddValue(g, dest_addr, dest_offset);
      if (dest_scale != NULL) {
        // TODO: reduce this to shifts if possible.
        dest_addr = Emit(g, NewInstruction2(AARCH64_OP(mul), dest_addr, dest_offset));
      }
   } else {
      dest_offset_value = (int)((TargetConstant*)dest_offset)->value.ivalue;
     if (dest_scale != NULL) {
       dest_offset_value *= TargetIntValue(dest_scale);
     }
   }
  }

  int length = (int)((IRConstant*)node->inputs.value.p[2])->value.ivalue;
  TargetInstruction* result = Memcpy(g, dest_addr, src_addr, length,
                                     src_offset_value, dest_offset_value, true);

  SetLoweredNode(node, result);
  return result;
}

static TargetInstruction* LowerMemzero(AARCH64Generator* g, IRNode* node) {
  // The memzero IR node has one input: the variable to zero.  We
  // emit this is as a call to memset using the size of the symbol unless
  // we can do it more efficiently.
  assert(node->inputs.length == 1);
  IRNode* addr_node = node->inputs.value.p[0];

  // Dest ddress.
  IRNode* dest_node = node->inputs.value.p[0];
  TargetInstruction* dest_addr;
  TargetInstruction* dest_offset;
  TargetInstruction* scale;
  int offset_value = 0;
  GetRegAndOffset(g, dest_node, &dest_addr, &dest_offset, &scale);

  if (dest_offset != NULL) {
    if (!AARCH64IsIntConst(dest_offset)) {
      // We have an address and register for the address, add them together.
      dest_addr = AddValue(g, dest_addr, dest_offset);
    } else {
      offset_value = (int)((TargetConstant*)dest_offset)->value.ivalue;
    }
  }
  dest_node->data.ptr = dest_addr;
  // Prefer the backing symbol's size, but fall back to the memzero node's type
  // when the destination is a symbol-less slot (e.g. an sret return location).
  Symbol* symbol = IRGetVariableSymbol(addr_node);
  int64_t zero_size = (symbol != NULL && symbol->type != NULL)
                          ? symbol->type->size
                          : (node->type != NULL ? node->type->size : 0);
  TargetInstruction* result =
      Memzero(g, dest_addr, zero_size, offset_value);

  SetLoweredNode(node, result);
  return result;
}

typedef enum {
  kArgLocationRegister,
  kArgLocationRegisterPair,
  kArgLocationPushed,
  kArgLocationPushedPair,
  kArgLocationPassedByReferenceInRegister,
  kArgLocationPassedByReferenceOnStack,
} ArgLocationType;

typedef struct {
  ArgLocationType type;
  union {
    TargetInstruction* reg;
    size_t offset;
  } location;
  size_t reference_offset;
  TargetInstruction* second_reg;
  size_t second_offset;
  // A by-reference argument that passes the argument object itself instead
  // of a copy in the outgoing struct area.
  bool object_address;
} ArgLocation;

static bool TypeUsesAArch64FpArgReg(TypeRecord* type) {
  return TypeUsesHardwareFloatRegister(type) ||
         (TypeIsVector(type) && TypeUsesNativeVectorABI(type));
}

static bool TypePassedAsAArch64Aggregate(TypeRecord* type) {
  return TypeIsStructOrUnion(type) ||
         TypeUsesLongDoubleRepresentation(type) ||
         TypeIsInt128(type) ||
         (TypeIsVector(type) && !TypeUsesNativeVectorABI(type));
}

static bool ArgPassedByObjectAddress(TypeRecord* type) {
  return TypePassedByObjectAddress(type);
}

static ArgLocation* NewArgLocationRegister(TargetInstruction* reg) {
  ArgLocation* loc = malloc(sizeof(ArgLocation));
  loc->type = kArgLocationRegister;
  loc->location.reg = reg;
  loc->reference_offset = 0;
  loc->second_reg = NULL;
  loc->second_offset = 0;
  loc->object_address = false;
  return loc;
}

static ArgLocation* NewArgLocationPushed(ArgLocationType type, size_t offset) {
  ArgLocation* loc = malloc(sizeof(ArgLocation));
  loc->type = type;
  loc->location.offset = offset;
  loc->reference_offset = 0;
  loc->second_reg = NULL;
  loc->second_offset = 0;
  loc->object_address = false;
  return loc;
}

static ArgLocation* NewArgLocationRegisterPair(TargetInstruction* first,
                                               TargetInstruction* second) {
  ArgLocation* loc = NewArgLocationRegister(first);
  loc->type = kArgLocationRegisterPair;
  loc->second_reg = second;
  return loc;
}

static ArgLocation* NewArgLocationPushedPair(size_t first_offset) {
  ArgLocation* loc =
      NewArgLocationPushed(kArgLocationPushedPair, first_offset);
  loc->second_offset = first_offset + 8;
  return loc;
}

static ArgLocation* NewArgLocationReferenceInRegister(TargetInstruction* reg,
                                                      size_t reference_offset) {
  ArgLocation* loc = malloc(sizeof(ArgLocation));
  loc->type = kArgLocationPassedByReferenceInRegister;
  loc->location.reg = reg;
  loc->reference_offset = reference_offset;
  loc->second_reg = NULL;
  loc->second_offset = 0;
  loc->object_address = false;
  return loc;
}

static ArgLocation* NewArgLocationReferenceOnStack(size_t offset,
                                                   size_t reference_offset) {
  ArgLocation* loc = malloc(sizeof(ArgLocation));
  loc->type = kArgLocationPassedByReferenceOnStack;
  loc->location.offset = offset;
  loc->reference_offset = reference_offset;
  loc->second_reg = NULL;
  loc->second_offset = 0;
  loc->object_address = false;
  return loc;
}

// Build a list of AARCH64_OP(regarg) instructions to hold the
// argument registers and allow their liveness to extend
// to the point of call.  Each instruction uses two operands:
// 0: the next regarg instruction.
// 1: the rmov instruction that assigns to the
//    argument register.
// This forms a linked list whose head is the second operand to the
// call instruction.
//
// The purpose of this list is to allow the register allocator to know
// that the registers used as arguments (a0..a7, fa0..fa7) are allocated
// until the call instruction executes, than can be freed.
static TargetInstruction* BuildArgList(AARCH64Generator* g, Vector* arg_locations) {
  TargetInstruction* result = NULL;
  // Find next -based argument and add it to the regargs instruction list.
  for (size_t i = 0; i < arg_locations->length; i++) {
    ArgLocation* loc = arg_locations->value.p[i];
    if (loc->type == kArgLocationRegister) {
      result =
          Emit(g, NewInstruction2(AARCH64_OP(regarg), result, loc->location.reg));
    } else if (loc->type == kArgLocationRegisterPair) {
      result =
          Emit(g, NewInstruction2(AARCH64_OP(regarg), result, loc->location.reg));
      result = Emit(
          g, NewInstruction2(AARCH64_OP(regarg), result, loc->second_reg));
    }
  }
  return result;
}

// AAPCS64 provides eight general-purpose argument registers (x0-x7) and eight
// SIMD/floating-point argument registers (v0-v7); x8 carries the indirect
// result address for an aggregate return.  Aggregate classification also
// depends on size and contents (including HFA/HVA rules):
// https://github.com/ARM-software/abi-aa/blob/main/aapcs64/aapcs64.rst
//
// This lowering implements the subset represented by ArgLocation: aggregates
// up to 8 bytes use one general-purpose register, member-pointer aggregates use
// a register pair, and larger aggregates are copied to caller-owned stack
// storage before their address is passed.  Ordinary 9-16-byte aggregate
// register pairs and HFA/HVA classification require extending ArgLocation and
// the corresponding callee argument reconstruction together.
//
static IRNode* UnwrapCallArg(IRNode* arg) {
  if (arg != NULL && arg->opcode == IR_OP(pusharg) && arg->inputs.length > 0) {
    return arg->inputs.value.p[0];
  }
  return arg;
}

static int64_t WrapIntegralToType(TypeRecord* type, uint64_t raw) {
  if (type == NULL || (!TypeIsIntegral(type) && !TypeIsPointer(type)) ||
      type->size <= 0 || type->size >= 8) {
    return (int64_t)raw;
  }
  int bits = (int)type->size * 8;
  uint64_t mask = (UINT64_C(1) << bits) - 1;
  uint64_t v = raw & mask;
  if (!TypeIsUnsigned(type) && !TypeIsPointer(type) &&
      (v & (UINT64_C(1) << (bits - 1))) != 0) {
    v |= ~mask;
  }
  return (int64_t)v;
}

static bool AddCandidateLength(int64_t vals[2], int* count, int64_t v) {
  for (int i = 0; i < *count; i++) {
    if (vals[i] == v) {
      return true;
    }
  }
  if (*count >= 2) {
    return false;
  }
  vals[(*count)++] = v;
  return true;
}

// Evaluates `expr` when it reduces to one or two compile-time constant lengths
// flowing only through compiler-synthesized `tempvar`s (e.g. `(cond ? 8 : 16) * 3`).
static bool TryEvalSmallLengths(IRNode* expr, int depth, int64_t vals[2],
                                int* count) {
  if (expr == NULL || depth > 8) {
    return false;
  }
  if (IRIsIntConst(expr)) {
    vals[0] = IRIntConstValue(expr);
    *count = 1;
    return true;
  }
  if (IRIsComparison(expr) || expr->opcode == IR_OP(noti)) {
    vals[0] = 0;
    vals[1] = 1;
    *count = 2;
    return true;
  }
  if (IRIsLoadOnly(expr) && expr->inputs.length == 1) {
    IRNode* var = expr->inputs.value.p[0];
    if (var == NULL ||
        (var->opcode != IR_OP(tempvar) && var->opcode != IR_OP(localvar)) ||
        var->type == NULL ||
        expr->type == NULL || var->type->size != expr->type->size) {
      return false;
    }
    Symbol* sym = ((IRVariable*)var)->symbol;
    if (sym == NULL || sym->flags.address_taken ||
        TypeIsVolatile(sym->type) || TypeIsArray(sym->type)) {
      return false;
    }
    int merged_count = 0;
    int64_t merged[2] = {0, 0};
    int store_count = 0;
    for (size_t i = 0; i < var->outputs.length; i++) {
      IRNode* u = var->outputs.value.p[i];
      if (IRIsLoadOnly(u) && u->inputs.length == 1 &&
          u->inputs.value.p[0] == var) {
        continue;
      }
      if (IRIsStoreOnly(u) && u->inputs.length == 2 &&
          u->inputs.value.p[0] == var && u->inputs.value.p[1] != var) {
        store_count++;
        if (store_count > 4) {
          return false;
        }
        int sub_n = 0;
        int64_t sub_v[2] = {0, 0};
        if (!TryEvalSmallLengths(u->inputs.value.p[1], depth + 1, sub_v,
                                 &sub_n)) {
          return false;
        }
        for (int k = 0; k < sub_n; k++) {
          int64_t wrapped = WrapIntegralToType(expr->type, (uint64_t)sub_v[k]);
          if (!AddCandidateLength(merged, &merged_count, wrapped)) {
            return false;
          }
        }
        continue;
      }
      return false;
    }
    if (merged_count == 0) {
      return false;
    }
    for (int i = 0; i < merged_count; i++) {
      vals[i] = merged[i];
    }
    *count = merged_count;
    return true;
  }
  if (expr->opcode == IR_OP(cast) && expr->inputs.length == 1) {
    if (expr->type == NULL ||
        (!TypeIsIntegral(expr->type) && !TypeIsPointer(expr->type))) {
      return false;
    }
    if (!TryEvalSmallLengths(expr->inputs.value.p[0], depth + 1, vals, count)) {
      return false;
    }
    for (int i = 0; i < *count; i++) {
      vals[i] = WrapIntegralToType(expr->type, (uint64_t)vals[i]);
    }
    if (*count == 2 && vals[0] == vals[1]) {
      *count = 1;
    }
    return true;
  }
  if (expr->opcode == IR_OP(signextendi) && expr->inputs.length >= 1) {
    IRNode* src = expr->inputs.value.p[0];
    if (src == NULL || src->type == NULL || !TypeIsIntegral(src->type) ||
        src->type->size <= 0 || src->type->size > 8) {
      return false;
    }
    if (!TryEvalSmallLengths(src, depth + 1, vals, count)) {
      return false;
    }
    int bits = (int)src->type->size * 8;
    for (int i = 0; i < *count; i++) {
      uint64_t u = (uint64_t)vals[i];
      if (bits < 64) {
        uint64_t mask = (UINT64_C(1) << bits) - 1;
        u &= mask;
        if ((u & (UINT64_C(1) << (bits - 1))) != 0) {
          u |= ~mask;
        }
      }
      vals[i] = WrapIntegralToType(expr->type, u);
    }
    if (*count == 2 && vals[0] == vals[1]) {
      *count = 1;
    }
    return true;
  }
  if (expr->opcode == IR_OP(zeroextendi) && expr->inputs.length == 2 &&
      IRIsIntConst(expr->inputs.value.p[1])) {
    IRNode* src = expr->inputs.value.p[0];
    if (src == NULL || src->type == NULL || expr->type == NULL) {
      return false;
    }
    if (!TryEvalSmallLengths(src, depth + 1, vals, count)) {
      return false;
    }
    uint64_t mask;
    if (src->type->size == expr->type->size) {
      mask = (uint64_t)IRIntConstValue(expr->inputs.value.p[1]);
    } else {
      int bits = (int)(src->type->size < expr->type->size ? src->type->size
                                                          : expr->type->size) *
                 8;
      mask = bits >= 64 ? UINT64_MAX : ((UINT64_C(1) << bits) - 1);
    }
    for (int i = 0; i < *count; i++) {
      vals[i] = WrapIntegralToType(expr->type, (uint64_t)vals[i] & mask);
    }
    if (*count == 2 && vals[0] == vals[1]) {
      *count = 1;
    }
    return true;
  }
  if ((expr->opcode == IR_OP(muli) || expr->opcode == IR_OP(addi) ||
       expr->opcode == IR_OP(subi) || expr->opcode == IR_OP(lsli) ||
       expr->opcode == IR_OP(xori)) &&
      expr->inputs.length == 2) {
    IRNode* lhs = expr->inputs.value.p[0];
    IRNode* rhs = expr->inputs.value.p[1];
    bool lhs_const = IRIsIntConst(lhs);
    bool rhs_const = IRIsIntConst(rhs);
    if (!lhs_const && !rhs_const) {
      return false;
    }
    int sub_n = 0;
    int64_t sub_v[2] = {0, 0};
    IRNode* var_side = rhs_const ? lhs : rhs;
    uint64_t c = (uint64_t)IRIntConstValue(rhs_const ? rhs : lhs);
    if (!TryEvalSmallLengths(var_side, depth + 1, sub_v, &sub_n)) {
      return false;
    }
    for (int i = 0; i < sub_n; i++) {
      uint64_t a = rhs_const ? (uint64_t)sub_v[i] : c;
      uint64_t b = rhs_const ? c : (uint64_t)sub_v[i];
      uint64_t r = 0;
      if (expr->opcode == IR_OP(muli)) {
        r = a * b;
      } else if (expr->opcode == IR_OP(addi)) {
        r = a + b;
      } else if (expr->opcode == IR_OP(subi)) {
        r = a - b;
      } else if (expr->opcode == IR_OP(xori)) {
        r = a ^ b;
      } else {
        if (b >= 64) {
          return false;
        }
        r = a << b;
      }
      vals[i] = WrapIntegralToType(expr->type, r);
    }
    *count = sub_n;
    if (*count == 2 && vals[0] == vals[1]) {
      *count = 1;
    }
    return true;
  }
  return false;
}

static TargetInstruction* TryLowerInlineMemCall(AARCH64Generator* g,
                                                IRNode* node) {
  if (!OptLevel1() || RequireAlignedMemoryOps() ||
      (node->flags & kIRStructReturnCall) != 0 ||
      node->inputs.length != 4) {
    return NULL;
  }
  TargetInstruction* target = GetLoweredNode(node->inputs.value.p[0]);
  if (target == NULL ||
      target->opcode != (TargetOpcode)AARCH64_OP(symbol)) {
    return NULL;
  }
  Symbol* sym = ((TargetSymbol*)target)->symbol;
  if (sym == NULL || sym->name.value == NULL || sym->flags.is_local ||
      StorageIs(sym->storage, STO(static)) || SymbolHasWeakBinding(sym)) {
    return NULL;
  }
  if (sym->type != NULL && TypeIsFunction(sym->type) &&
      (sym->type->info.function.varargs ||
       sym->type->info.function.body != NULL)) {
    return NULL;
  }
  const char* name = sym->name.value;
  bool is_memset =
      strcmp(name, "memset") == 0 || strcmp(name, "__builtin_memset") == 0;
  bool is_memcpy =
      strcmp(name, "memcpy") == 0 || strcmp(name, "__builtin_memcpy") == 0;
  if (!is_memset && !is_memcpy) {
    return NULL;
  }

  IRNode* arg0_ir = UnwrapCallArg(node->inputs.value.p[1]);
  IRNode* arg1_ir = UnwrapCallArg(node->inputs.value.p[2]);
  IRNode* arg2_ir = UnwrapCallArg(node->inputs.value.p[3]);
  if (arg0_ir == NULL || arg1_ir == NULL || arg2_ir == NULL ||
      arg0_ir->type == NULL || arg1_ir->type == NULL || arg2_ir->type == NULL ||
      !TypeIsPointer(arg0_ir->type) || !TypeIsIntegral(arg2_ir->type)) {
    return NULL;
  }

  TargetInstruction* dst_inst = GetLoweredNode(node->inputs.value.p[1]);
  if (dst_inst == NULL) {
    return NULL;
  }

  if (is_memcpy) {
    if (!TypeIsPointer(arg1_ir->type) || !IRIsIntConst(arg2_ir)) {
      return NULL;
    }
    int64_t len = IRIntConstValue(arg2_ir);
    if (len < 0 || len > 64) {
      return NULL;
    }
    TargetInstruction* src_inst = GetLoweredNode(node->inputs.value.p[2]);
    if (src_inst == NULL) {
      return NULL;
    }
    Memcpy(g, dst_inst, src_inst, (int)len, 0, 0, /*count_as_call=*/true);
    TargetInstruction* ret = dst_inst;
    if (node->dest != NULL) {
      TargetInstruction* dest = GetDestInstruction(g, node);
      if (dest != NULL) {
        ret = SetDestOrMove(g, ret, dest, AARCH64_OP(mov));
      }
    }
    return SetLoweredNode(node, ret);
  }

  if (!TypeIsIntegral(arg1_ir->type) || !IRIsIntConst(arg1_ir)) {
    return NULL;
  }
  uint8_t fill_byte = (uint8_t)(IRIntConstValue(arg1_ir) & 0xff);
  int64_t max_len = fill_byte == 0 ? 128 : 64;
  int64_t lengths[2] = {0, 0};
  int num_lengths = 0;
  if (!TryEvalSmallLengths(arg2_ir, 0, lengths, &num_lengths)) {
    return NULL;
  }
  for (int i = 0; i < num_lengths; i++) {
    if (lengths[i] < 0 || lengths[i] > max_len) {
      return NULL;
    }
  }

  TargetInstruction* fill = NULL;
  if (lengths[0] > 0 || (num_lengths == 2 && lengths[1] > 0)) {
    if (fill_byte == 0) {
      fill = ZeroReg(g);
    } else {
      uint64_t pat = (uint64_t)fill_byte * UINT64_C(0x0101010101010101);
      fill = MoveImmediate(
          g, GetIntConstant(g, NULL, kTargetType64Bit, (int64_t)pat),
          kSize64Bit);
    }
  }

  if (num_lengths == 1) {
    EmitMemsetStores(g, dst_inst, fill, (int)lengths[0], 0);
  } else {
    TargetInstruction* len_inst = GetLoweredNode(node->inputs.value.p[3]);
    if (len_inst == NULL) {
      return NULL;
    }
    // Keep the smaller length on the taken `b.eq` arm so the larger length is
    // straight-line fallthrough.
    int64_t v_branch = lengths[0] < lengths[1] ? lengths[0] : lengths[1];
    int64_t v_fall = lengths[0] < lengths[1] ? lengths[1] : lengths[0];
    if (v_branch > 4095) {
      return NULL;
    }
    int cmp_size = arg2_ir->type->size > 4 ? kSize64Bit : kSize32Bit;
    TargetInstruction* rhs = GetIntConstant(
        g, NULL, cmp_size == kSize64Bit ? kTargetType64Bit : kTargetType32Bit,
        v_branch);
    Emit(g, SetInstructionSize(
                NewInstruction2(AARCH64_OP(cmp), len_inst, rhs), cmp_size));
    TargetInstruction* lbl_branch = NewInstruction(AARCH64_OP(label));
    TargetInstruction* lbl_done = NewInstruction(AARCH64_OP(label));
    Emit(g, NewInstruction2(AARCH64_OP(b), Condition(g, AARCH64_OP(eq), 0),
                            lbl_branch));
    EmitMemsetStores(g, dst_inst, fill, (int)v_fall, 0);
    Emit(g, NewInstruction2(AARCH64_OP(b), Condition(g, AARCH64_OP(al), 0),
                            lbl_done));
    Emit(g, lbl_branch);
    EmitMemsetStores(g, dst_inst, fill, (int)v_branch, 0);
    Emit(g, lbl_done);
  }
  g->base.num_calls--;

  TargetInstruction* ret = dst_inst;
  if (node->dest != NULL) {
    TargetInstruction* dest = GetDestInstruction(g, node);
    if (dest != NULL) {
      ret = SetDestOrMove(g, ret, dest, AARCH64_OP(mov));
    }
  }
  return SetLoweredNode(node, ret);
}

bool AARCH64UsesDarwinVariadicABI(void) {
  return compiler != NULL && compiler->native_object;
}

// Variadic arguments follow the normal AAPCS64 rules: integer/pointer
// arguments in x0-x7, floating-point arguments in d0-d7, and the remainder on
// the stack.  The callee's prologue saves the unnamed argument registers into
// the GP and VR save areas that va_arg walks (see LowerBuiltinVaStart).
// On Darwin every unnamed argument takes 8-byte stack slots instead.
static TargetInstruction* LowerCall(AARCH64Generator* g, IRNode* node) {
  assert(node->inputs.length >= 1);
  TargetInstruction* inline_mem = TryLowerInlineMemCall(g, node);
  if (inline_mem != NULL) {
    return inline_mem;
  }
  size_t struct_area_size = 0;
  int next_int_arg_reg = 0;
  int next_fp_arg_reg = 0;
  size_t next_pushed_arg_offset = 0;
  Vector arg_locations;
  VectorInit(&arg_locations);
  bool has_hidden_struct_result = (node->flags & kIRStructReturnCall) != 0;
  TypeRecord* callee_type = ((IRNode*)node->inputs.value.p[0])->type;
  if (callee_type != NULL && TypeIsPointer(callee_type)) {
    callee_type = callee_type->next;
  }
  bool is_darwin_varargs_call =
      AARCH64UsesDarwinVariadicABI() && callee_type != NULL &&
      TypeIsFunction(callee_type) && callee_type->info.function.varargs;
  size_t first_variadic_input =
      (has_hidden_struct_result ? 2 : 1) +
      (is_darwin_varargs_call ? callee_type->info.function.prototype.length
                              : 0);

  // Phase 1:
  // Work out the locations for all arguments.  The first 8 go in argument
  // registers, split into integer and floating point sets.
  for (size_t i = 1; i < node->inputs.length; i++) {
    IRNode* arg_node = node->inputs.value.p[i];
    bool is_hidden_struct_result = i == 1 && has_hidden_struct_result;
    if (is_hidden_struct_result) {
      // The first synthetic operand of a call returning an aggregate is its
      // indirect-result address.  AAPCS64 assigns it to x8 regardless of the
      // source expression used for that address.
      VectorAppend(&arg_locations,
                   NewArgLocationRegister(StructReturnArgumentRegister(g)));
    } else if (is_darwin_varargs_call && i >= first_variadic_input) {
      // Same slots LowerBuiltinVaArg reads: a member pointer takes two, an
      // aggregate wider than 8 bytes is passed by reference, anything else
      // takes one.
      if (TypeIsMemberPointerAggregate(arg_node->type)) {
        VectorAppend(&arg_locations,
                     NewArgLocationPushedPair(next_pushed_arg_offset));
        next_pushed_arg_offset += 16;
      } else if (TypePassedAsAArch64Aggregate(arg_node->type) &&
                 arg_node->type->size > 8) {
        VectorAppend(&arg_locations,
                     NewArgLocationReferenceOnStack(next_pushed_arg_offset,
                                                    struct_area_size));
        next_pushed_arg_offset += 8;
        struct_area_size += arg_node->type->size;
      } else {
        VectorAppend(
            &arg_locations,
            NewArgLocationPushed(kArgLocationPushed, next_pushed_arg_offset));
        next_pushed_arg_offset += 8;
      }
    } else if (TypeIsMemberPointerAggregate(arg_node->type)) {
      if (next_int_arg_reg + 1 < AARCH64_NUM_INT_ARGS) {
        TargetInstruction* first =
            FreshIntArgumentRegister(g, next_int_arg_reg++);
        TargetInstruction* second =
            FreshIntArgumentRegister(g, next_int_arg_reg++);
        VectorAppend(&arg_locations,
                     NewArgLocationRegisterPair(first, second));
      } else {
        VectorAppend(&arg_locations,
                     NewArgLocationPushedPair(next_pushed_arg_offset));
        next_pushed_arg_offset += 16;
      }
    } else if (TypePassedAsAArch64Aggregate(arg_node->type)) {
      // Struct, union, or non-native vector that fits in a register is passed
      // in a register.  Wider values are copied and passed by reference.
      size_t struct_size = arg_node->type->size;
      if (struct_size <= 8) {
        if (next_int_arg_reg < AARCH64_NUM_INT_ARGS) {
          // Argument goes in an argument register.
          TargetInstruction* arg_reg =
              FreshIntArgumentRegister(g, next_int_arg_reg++);
          VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
        } else {
          // Need to push argument on to the stack.  But we do that in reverse
          // order so for now, we record that the arg location is on the stack.
          VectorAppend(
              &arg_locations,
              NewArgLocationPushed(kArgLocationPushed, next_pushed_arg_offset));
          next_pushed_arg_offset += 8;
        }
      } else {
        // The struct needs to be copied onto the stack and then its address
        // passed either in a register or on the stack.
        ArgLocation* loc;
        if (next_int_arg_reg < AARCH64_NUM_INT_ARGS) {
          // Argument goes in an argument register.
          TargetInstruction* arg_reg =
              FreshIntArgumentRegister(g, next_int_arg_reg++);
          loc = NewArgLocationReferenceInRegister(arg_reg, struct_area_size);
        } else {
          loc = NewArgLocationReferenceOnStack(next_pushed_arg_offset,
                                               struct_area_size);
          next_pushed_arg_offset += 8;
        }
        loc->object_address = ArgPassedByObjectAddress(arg_node->type);
        VectorAppend(&arg_locations, loc);
        if (!loc->object_address) {
          struct_area_size += struct_size;
        }
      }
    } else if (TypeUsesAArch64FpArgReg(arg_node->type)) {
      if (next_fp_arg_reg < AARCH64_NUM_FP_ARGS) {
        // Argument goes in an argument register.
        TargetInstruction* arg_reg =
            FreshFpArgumentRegister(g, next_fp_arg_reg++);
        VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
      } else {
        // Need to push argument on to the stack.  But we do that in reverse
        // order so for now, we record that the arg location is on the stack.
        VectorAppend(
            &arg_locations,
            NewArgLocationPushed(kArgLocationPushed, next_pushed_arg_offset));
        next_pushed_arg_offset += 8;
      }
    } else {
      if (next_int_arg_reg < AARCH64_NUM_INT_ARGS) {
        // Argument goes in an argument register.
        TargetInstruction* arg_reg =
            FreshIntArgumentRegister(g, next_int_arg_reg++);
        VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
      } else {
        // Need to push argument on to the stack.  But we do that in reverse
        // order so for now, we record that the arg location is on the stack.
        VectorAppend(
            &arg_locations,
            NewArgLocationPushed(kArgLocationPushed, next_pushed_arg_offset));
        next_pushed_arg_offset += 8;
      }
    }
  }

  // Phase 2:
  // Decrement the stack pointer to make space for the stack args.
  // AAPCS64 requires SP 16-byte aligned at every call; a single 8-byte
  // outgoing slot (`sub sp, #8`) faults on `str`/`stp` through SP (SIGBUS).
  size_t total_stack_size = struct_area_size + next_pushed_arg_offset;
  if ((total_stack_size & 15) != 0) {
    total_stack_size = (total_stack_size + 15) & ~(size_t)15;
  }
  if (total_stack_size > 0) {
    TargetInstruction* newsp =
        AddImmediate(g, StackPointer(g), -total_stack_size);
    TargetSetDest(newsp, StackPointer(g));
    g->calls_move_sp = true;
  }

  // Phase 3:
  // Struct and unions that are bigger than 8 bytes are copied onto the
  // stack and passed by reference.  We need to copy all of these onto the
  // stack before we push all other arguments
  for (size_t i = 1; i < node->inputs.length; i++) {
    ArgLocation* arg_location = arg_locations.value.p[i - 1];
    IRNode* arg_node = node->inputs.value.p[i];
    size_t size = arg_node->type->size;
    switch (arg_location->type) {
      case kArgLocationPassedByReferenceInRegister:
      case kArgLocationPassedByReferenceOnStack: {
        if (arg_location->object_address) {
          break;
        }
        TargetInstruction* arg = Materialize(g, arg_node);
        Memcpy(g, StackPointer(g), arg, (int)size, 0,
               (int)(arg_location->reference_offset + next_pushed_arg_offset), false);
        break;
      }
      default:
        break;
    }
  }

  // Phase 3.5:
  // For an indirect call, capture the target into a virtual *before* argument
  // registers are set up.  Pinning to x9 is deferred until just before blr:
  // nested calls in the arguments also use x9 as a scratch (see 00189.c).
  TargetInstruction* staged_target = NULL;
  {
    IRNode* target_node = node->inputs.value.p[0];
    TargetInstruction* a = GetLoweredNode(target_node);
    if (((int)a->opcode != (int)AARCH64_OP(symbol))) {
      staged_target = HoldCallTarget(g, a);
    }
  }

  // Capture register arguments before assigning any physical argument
  // registers. Argument expressions can themselves still reside in x0..x7
  // (especially forwarding calls such as gt(a, b) -> lt(b, a)); moving one
  // argument directly would otherwise destroy a later argument in a register
  // cycle.
  Vector staged_register_args;
  VectorInit(&staged_register_args);
  BitSet direct_register_args;
  BitSetInit(&direct_register_args);
  size_t register_locations = 0;
  for (size_t i = 1; i < node->inputs.length; i++) {
    VectorAppend(&staged_register_args, NULL);
    ArgLocationType type = ((ArgLocation*)arg_locations.value.p[i - 1])->type;
    if (type == kArgLocationRegister || type == kArgLocationRegisterPair ||
        type == kArgLocationPassedByReferenceInRegister) {
      register_locations++;
    }
  }
  for (size_t i = 1; i < node->inputs.length; i++) {
    ArgLocation* arg_location = arg_locations.value.p[i - 1];
    bool object_address_in_register =
        arg_location->type == kArgLocationPassedByReferenceInRegister &&
        arg_location->object_address;
    if (arg_location->type != kArgLocationRegister &&
        !object_address_in_register) {
      continue;
    }
    IRNode* arg_node = node->inputs.value.p[i];
    TargetInstruction* arg = Materialize(g, arg_node);
    if (object_address_in_register) {
      TargetInstruction* staged = Emit(g, NewInstruction(AARCH64_OP(tmp)));
      staged->flags |= AARCH64_INST_AVOID_ARG_REGS;
      TargetInstruction* move =
          Emit(g, NewInstruction1(AARCH64_OP(mov), arg));
      move->dest = staged;
      VectorSet(&staged_register_args, i - 1, staged);
      continue;
    }
    if (TypeIsVector(arg_node->type) && TypeUsesNativeVectorABI(arg_node->type)) {
      TargetInstruction* staged = Emit(
          g, SetInstructionSize(
                 NewInstruction2(
                     AARCH64_OP(fldr), arg,
                     GetIntConstant(g, NULL, kTargetType32Bit, 0)),
                 kSize64Bit));
      staged->flags |= AARCH64_INST_AVOID_ARG_REGS;
      VectorSet(&staged_register_args, i - 1, staged);
      continue;
    }
    bool fresh = false;
    if (TypePassedAsAArch64Aggregate(arg_node->type) && arg_node->type->size <= 8) {
      arg = LoadAggregateRegister(g, arg, 0, arg_node->type->size, arg_node->type);
      fresh = true;
    } else {
      // Lowering can hand several IR nodes the same instruction (a no-op
      // cast returns its operand's), so only a load used by this argument
      // alone is known to own its instruction.
      IRNode* value_node = arg_node;
      if ((int)value_node->opcode == (int)IR_OP(pusharg) &&
          value_node->inputs.length > 0) {
        value_node = value_node->inputs.value.p[0];
      }
      fresh = arg_node->outputs.length <= 1 &&
              value_node->outputs.length <= 1 && IRIsLoadOnly(value_node) &&
              value_node->data.ptr == arg && AARCH64IsLoad(arg) &&
              arg->dest == NULL && TargetLastInstruction(&g->base) == arg;
    }
    if (fresh) {
      // The value can be the staged value itself, or even be computed straight
      // into its argument register.
      arg->flags |= AARCH64_INST_AVOID_ARG_REGS;
      VectorSet(&staged_register_args, i - 1, arg);
      BitSetInsert(&direct_register_args, i - 1);
      continue;
    }
    // A lone register argument cannot clobber another argument, so it needs
    // no staging copy.
    if (register_locations == 1) {
      VectorSet(&staged_register_args, i - 1, arg);
      continue;
    }
    AARCH64Opcode move_opcode = TypeUsesHardwareFloatRegister(arg_node->type)
                                    ? AARCH64_OP(fmov)
                                    : AARCH64_OP(mov);
    TargetInstruction* staged = Emit(g, NewInstruction(AARCH64_OP(tmp)));
    // Staged outgoing args must not sit in x0..x7: reverse-order assignment
    // into the ABI registers would otherwise clobber a value still needed
    // for another argument (regex_match) or for an indirect-call hold.
    staged->flags |= AARCH64_INST_AVOID_ARG_REGS;
    // Size both the temp and the copy from the argument's IR type.  Copying
    // size from the unsized tmp leaves a 0-width move, which the printer and
    // encoder treat as 64-bit — turning `mov wT, wN` + `mov x1, xT` into an
    // extra zero-extend that blocks the adjacent move-chain peephole.
    CopyOrSetInstructionSize(arg_node, staged);
    TargetInstruction* move = Emit(
        g, CopyOrSetInstructionSize(arg_node,
                                    NewInstruction1(move_opcode, arg)));
    move->dest = staged;
    VectorSet(&staged_register_args, i - 1, staged);
  }

  // Phase 4:
  // Pass through all args, in reverse order, pushing those not passed in
  // registers and moving the register arguments into their argument
  // registers.
  //
  // TODO: figure out if we can just set the dest to the reg->base.
  for (size_t i = node->inputs.length - 1; i >= 1; i--) {
    IRNode* arg_node = node->inputs.value.p[i];
    ArgLocation* arg_location = arg_locations.value.p[i - 1];
    switch (arg_location->type) {
      case kArgLocationRegisterPair: {
        TargetInstruction* address = Materialize(g, arg_node);
        SetInstructionSize(address, kSize64Bit);
        TargetInstruction* first = Emit(
            g, SetInstructionSize(
                   NewInstruction2(
                       AARCH64_OP(ldr), address,
                       GetIntConstant(g, NULL, kTargetType32Bit, 0)),
                   kSize64Bit));
        TargetInstruction* second = Emit(
            g, SetInstructionSize(
                   NewInstruction2(
                       AARCH64_OP(ldr), address,
                       GetIntConstant(g, NULL, kTargetType32Bit, 8)),
                   kSize64Bit));
        SetDestOrMoveToArgReg(g, arg_node, first,
                              arg_location->location.reg, AARCH64_OP(mov));
        SetDestOrMoveToArgReg(g, arg_node, second, arg_location->second_reg,
                              AARCH64_OP(mov));
        break;
      }
      case kArgLocationPushedPair: {
        TargetInstruction* address = Materialize(g, arg_node);
        SetInstructionSize(address, kSize64Bit);
        TargetInstruction* first = Emit(
            g, SetInstructionSize(
                   NewInstruction2(
                       AARCH64_OP(ldr), address,
                       GetIntConstant(g, NULL, kTargetType32Bit, 0)),
                   kSize64Bit));
        TargetInstruction* second = Emit(
            g, SetInstructionSize(
                   NewInstruction2(
                       AARCH64_OP(ldr), address,
                       GetIntConstant(g, NULL, kTargetType32Bit, 8)),
                   kSize64Bit));
        StoreImmediate(g, AARCH64_OP(str), first, StackPointer(g),
                       (int32_t)arg_location->location.offset);
        StoreImmediate(g, AARCH64_OP(str), second, StackPointer(g),
                       (int32_t)arg_location->second_offset);
        break;
      }
      case kArgLocationPassedByReferenceInRegister: {
        // Struct passed by reference in a register.  The reference_offset
        // contains the offset from the to of the pushed args to the copied
        // struct.
        TargetInstruction* arg;
        if (arg_location->object_address) {
          arg = VectorGet(&staged_register_args, i - 1);
          assert(arg != NULL);
        } else {
          arg = AddImmediate(
              g, StackPointer(g),
              arg_location->reference_offset + next_pushed_arg_offset);
        }
        SetDestOrMoveToArgReg(g, arg_node, arg, arg_location->location.reg, AARCH64_OP(mov));
        break;
      }
      case kArgLocationPassedByReferenceOnStack: {
        // Struct passed by reference on the stack.
        TargetInstruction* arg =
            arg_location->object_address
                ? Materialize(g, arg_node)
                : AddImmediate(
                      g, StackPointer(g),
                      arg_location->reference_offset + next_pushed_arg_offset);
        PushArg(g, arg_node, arg, arg_location->location.offset);
        break;
      }
      case kArgLocationPushed: {
        TargetInstruction* arg = Materialize(g, arg_node);
        if (TypeIsVector(arg_node->type) && TypeUsesNativeVectorABI(arg_node->type)) {
          arg = Emit(g, SetInstructionSize(
                            NewInstruction2(
                                AARCH64_OP(ldr), arg,
                                GetIntConstant(g, NULL, kTargetType32Bit, 0)),
                            kSize64Bit));
        }
        if (TypePassedAsAArch64Aggregate(arg_node->type)) {
          size_t size = arg_node->type->size;
          if (size <= 8) {
            // A struct less than 8 bytes is passed directly on stack.  The
            // Materialize call will result in the address of the struct.  We
            // need to load it.
            arg = LoadAggregateRegister(g, arg, 0, size, arg_node->type);
          }
        }
        PushArg(g, arg_node, arg, arg_location->location.offset);
        break;
      }
      case kArgLocationRegister: {
        // Argument is in a register.
        TargetInstruction* arg =
            VectorGet(&staged_register_args, i - 1);
        assert(arg != NULL);
        AARCH64Opcode mov_opcode = AARCH64_OP(mov);
        if (TypeUsesAArch64FpArgReg(arg_node->type)) {
          mov_opcode = AARCH64_OP(fmov);
        }
        if (BitSetContains(&direct_register_args, i - 1)) {
          SetDestOrMoveToArgReg(g, arg_node, arg, arg_location->location.reg,
                                mov_opcode);
        } else {
          // Size from the argument type, not from the (possibly unsized)
          // staging temp: a 32-bit int must become `mov wN, ...` so the ABI
          // zero-extends in one instruction rather than via a w→x copy pair.
          TargetInstruction* move = Emit(
              g, CopyOrSetInstructionSize(
                     arg_node, NewInstruction1(mov_opcode, arg)));
          move->dest = arg_location->location.reg;
        }
        break;
      }
    }
  }

  // Finally emit the call instruction containing the address
  // to call, as its first operand and a linked list of regarg
  // pseudo-instructions as its second operand.  This list makes
  // the lifetime of the registers allocated for argument passing
  // extend to the call site, thus enabling the register allocator
  // to keep them from being used before the call.
  TargetInstruction* addr = GetLoweredNode(node->inputs.value.p[0]);
  AARCH64Opcode opcode;
  TargetInstruction* call;
  
  // If the node has been identified as a tail call by the IR
  // optimizer we might be able to convert it to a jump.
  //
  // Possible optimization: if the arguments don't contain an address in
  // the current stack frame we can allow tail calls when we have space
  // allocated on the stack.  I don't know how to detect that though.
  bool can_be_tail_call = (node->flags & kIRTailCall) != 0 &&
      total_stack_size == 0 && g->base.stack_frame_size == 0;

  if (can_be_tail_call) {
    // Tail call.
    // Add a restore instruction and replace the call with a jump.  Only a
    // direct call to a known function symbol can use the symbol-relative
    // branch; an indirect target (a function pointer in a register, a computed
    // address, or even a constant) must be materialized into a temp register
    // and reached with a register branch.
    if (((int)addr->opcode != (int)AARCH64_OP(symbol))) {
      // Indirect tail call.  The target was held in a virtual through argument
      // setup (including nested calls).  Pin it to x9 before restore: x9 is
      // caller-saved and restore must not overwrite the branch target.
      assert(staged_target != NULL);
      staged_target = PinCallTargetToX9(g, staged_target);
      BuildArgList(g, &arg_locations);
      Emit(g, NewInstruction(AARCH64_OP(restore)));
      call = Emit(g, NewInstruction1(AARCH64_OP(br), staged_target));
    } else {
      Emit(g, NewInstruction(AARCH64_OP(restore)));
      BuildArgList(g, &arg_locations);
      call = Emit(g, NewInstruction2(AARCH64_OP(b), Condition(g, AARCH64_OP(al), 0), addr));
    }
    g->base.num_calls--;
  } else {
    TargetInstruction* call_target = addr;
    if (staged_target != NULL) {
      opcode = AARCH64_OP(blr);
      call_target = staged_target;
    } else if (((int)addr->opcode == (int)AARCH64_OP(symbol))) {
      // Calling a symbol, use a regular 'call' instruction.
      opcode = TypeUsesHardwareFloatRegister(node->type) ? AARCH64_OP(bl) : AARCH64_OP(bl);
    } else {
      // Calling through a register, rcall.
      opcode = TypeUsesHardwareFloatRegister(node->type) ? AARCH64_OP(blr) : AARCH64_OP(blr);
    }
    call =
        Emit(g, NewInstruction2(opcode, call_target, BuildArgList(g, &arg_locations)));
    if (TypeUsesAArch64FpArgReg(node->type)) {
      // The value comes back in the floating-point return register (d0), not
      // x0; tell the register allocator so the result isn't read from x0.
      call->flags |= AARCH64_INST_FP_RETURN;
    }

    // Increment the stack pointer again to remove pushed args.
    if (total_stack_size > 0) {
      TargetInstruction* newsp =
          AddImmediate(g, StackPointer(g), total_stack_size);
      TargetSetDest(newsp, StackPointer(g));
    }
  }
  // If the call result feeds a merge destination (the "-> $n" annotation used
  // to funnel the two arms of &&/||/?: into one location), route the result
  // there.  Without this the call's return value (in x0) is dropped and the
  // merge slot keeps the other arm's stale value, e.g. `x || f()` yields x
  // instead of f()'s result.  bl/blr are not expressions, so SetDestOrMove
  // emits an explicit move rather than redirecting the call's x0 output.
  if (node->dest != NULL &&
      !TypeReturnedInAArch64IntegerRegisters(node->type)) {
    TargetInstruction* dest = GetDestInstruction(g, node);
    if (dest != NULL) {
      // A floating-point result returns in d0 and must be copied with fmov;
      // using the integer mov here corrupts the value.
      AARCH64Opcode mov_opcode = TypeUsesHardwareFloatRegister(node->type)
                                     ? AARCH64_OP(fmov)
                                     : AARCH64_OP(mov);
      call = SetDestOrMove(g, call, dest, mov_opcode);
    }
  }
  SetLoweredNode(node, call);

  VectorDestruct(&staged_register_args);
  BitSetDestruct(&direct_register_args);
  VectorDestructWithContents(&arg_locations, NULL, /*free_element=*/true);
  return call;
}

// A computed branch is used to branch to a dense switch table consisting
// of a sequence of 'b' instructions to the case labels.  Each instruction
// is 4 bytes long->base.  The instruction sequence for the computed branch is:
//
// entry: t0 = index into table.
// adr t1, 12                  - pc at start of table
// add t1, t1, t0, lsl #2      - address of jump instruction
// br t1
// // Table is here.
// b l1
// b l2
// ...
// b lx

static TargetInstruction* LowerComputedBranch(AARCH64Generator* g, IRNode* node) {
  assert(node->inputs.length == 1);
  IRNode* index = node->inputs.value.p[0];
  // A constant index must be a register so the scale (`lsl #2`) is applied.
  // An immediate add drops the shift and jumps into the middle of the table.
  TargetInstruction* value = Materialize(g, index);
  if (index->type != NULL && TypeIsIntegral(index->type) &&
      index->type->size <= 4 &&
      KnownZeroExtendedBytes(value) > 4 && !ClearsUpperHalf(value)) {
    value = Emit(g, SetInstructionSize(
                        NewInstruction3(
                            AARCH64_OP(ubfx), value,
                            GetIntConstant(g, NULL, kTargetType32Bit, 0),
                            GetIntConstant(g, NULL, kTargetType32Bit, 32)),
                        kSize64Bit));
  }

  TargetInstruction* adr =
      Emit(g, SetInstructionSize(NewInstruction1(AARCH64_OP(adr),
                               GetIntConstant(g, NULL, kTargetType32Bit, 12)), kSize64Bit));
  TargetInstruction* add = Emit(g, CopyInstructionSize(NewInstruction4(AARCH64_OP(add), adr, value, lsl(g),
                                                     GetIntConstant(g, NULL, kTargetType32Bit, 2)), 0));
  TargetInstruction* br =
      Emit(g, NewInstruction1(AARCH64_OP(br), add));
  br->flags |= TARGET_INST_TABLE_JUMP;
  SetLoweredNode(node, br);
  return br;

}

static TargetInstruction* LowerIndirectBranch(AARCH64Generator* g,
                                              IRNode* node) {
  assert(node->inputs.length == 1);
  TargetInstruction* target = Materialize(g, node->inputs.value.p[0]);
  TargetInstruction* br = Emit(g, NewInstruction1(AARCH64_OP(br), target));
  br->flags |= TARGET_INST_INDIRECT_JUMP;
  SetLoweredNode(node, br);
  return br;
}

// The first input is the address of the 'ap' variable.  The second is the
// address of the last function argument (ignored in RISC-V).  This
// simply stores the value of the frame pointer in the address passed
// in the first input.
// AAPCS64 va_list field byte offsets (see __builtin_va_list in compiler.c).
#define AARCH64_VA_STACK 0     // void*  next stack argument
#define AARCH64_VA_GR_TOP 8    // void*  one past the GP register save area
#define AARCH64_VA_VR_TOP 16   // void*  one past the VR register save area
#define AARCH64_VA_GR_OFFS 24  // int    negative offset from __gr_top
#define AARCH64_VA_VR_OFFS 28  // int    negative offset from __vr_top

// Return a single register holding the address of the va_list structure
// referenced by addr_node (which is &ap or *ap).  Field accesses then use small
// in-range immediate offsets 0..28 relative to it.
static TargetInstruction* VaListAddress(AARCH64Generator* g, IRNode* addr_node) {
  TargetInstruction* base;
  TargetInstruction* offset;
  TargetInstruction* scale;
  GetRegAndOffset(g, addr_node, &base, &offset, &scale);
  int off = (offset != NULL && TargetIsConst(offset)) ? AARCH64IntValue(offset) : 0;
  return (off == 0) ? base : AddImmediate(g, base, off);
}

static TargetInstruction* VaLoad(AARCH64Generator* g, TargetInstruction* ap,
                                 int field, int size) {
  return Emit(g, SetInstructionSize(
                     NewInstruction2(AARCH64_OP(ldr), ap,
                                     GetIntConstant(g, NULL, kTargetType32Bit, field)),
                     size));
}

static void VaStore(AARCH64Generator* g, TargetInstruction* value,
                    TargetInstruction* ap, int field, int size) {
  Emit(g, SetInstructionSize(
              NewInstruction3(AARCH64_OP(str), value, ap,
                              GetIntConstant(g, NULL, kTargetType32Bit, field)),
              size));
}

typedef struct {
  int gp;
  int fp;
  int stack;
} ArgumentUsage;

// Use the prototype, not the variable pool: even a completely unused named
// parameter occupies its ABI slot. Each pushed argument uses an 8-byte slot
// (two for a member-function pointer), just as in LowerCall.
static ArgumentUsage ArgumentPrefix(Vector* args, size_t count) {
  ArgumentUsage used = {0};
  for (size_t i = 0; i < count; ++i) {
    Symbol* arg = args->value.p[i];
    if (TypeUsesAArch64FpArgReg(arg->type)) {
      if (used.fp < AARCH64_NUM_FP_ARGS) {
        used.fp++;
      } else {
        used.stack += 8;
      }
    } else {
      int slots = TypeIsMemberPointerAggregate(arg->type) ? 2 : 1;
      if (used.gp + slots <= AARCH64_NUM_INT_ARGS) {
        used.gp += slots;
      } else {
        used.stack += slots * 8;
      }
    }
  }
  return used;
}

static int RegisterSaveAreaSize(AARCH64Generator* g) {
  if (!g->base.varargs || AARCH64UsesDarwinVariadicABI()) return 0;
  return (AARCH64_NUM_INT_ARGS - g->num_int_arg_regs) * 8 +
         (AARCH64_NUM_FP_ARGS - g->num_fp_arg_regs) * 16;
}

// Darwin va_start: the unnamed arguments follow the named stack arguments
// above the saved x29/x30 pair.
static TargetInstruction* LowerDarwinVaStart(AARCH64Generator* g,
                                             IRNode* node) {
  g->not_leaf = true;
  TargetInstruction* ap = VaListAddress(g, node->inputs.value.p[0]);
  TargetInstruction* x29 =
      Emit(g, SetInstructionSize(NewInstruction(AARCH64_OP(fp)), kSize64Bit));
  Vector* args = &compiler->current_function->info.function.prototype;
  int named_bytes = ArgumentPrefix(args, args->length).stack;
  VaStore(g, AddImmediate(g, x29, 16 + named_bytes), ap, 0, kSize64Bit);
  return SetLoweredNode(node, x29);
}

// Darwin va_arg reads the slots LowerCall writes for an unnamed argument.
static TargetInstruction* LowerDarwinVaArg(AARCH64Generator* g, IRNode* node) {
  TargetInstruction* ap = VaListAddress(g, node->inputs.value.p[0]);
  TargetInstruction* addr = VaLoad(g, ap, 0, kSize64Bit);
  bool is_aggregate = TypePassedAsAArch64Aggregate(node->type);
  int step = TypeIsMemberPointerAggregate(node->type) ? 16 : 8;
  VaStore(g, AddImmediate(g, addr, step), ap, 0, kSize64Bit);

  if (TypeIsMemberPointerAggregate(node->type) ||
      (is_aggregate && node->type->size <= 8)) {
    return SetLoweredNode(node, addr);
  }
  if (is_aggregate) {
    TargetInstruction* ptr = Emit(
        g, SetInstructionSize(
               NewInstruction2(AARCH64_OP(ldr), addr,
                               GetIntConstant(g, NULL, kTargetType64Bit, 0)),
               kSize64Bit));
    return SetLoweredNode(node, ptr);
  }
  AARCH64Opcode load_op = TypeUsesHardwareFloatRegister(node->type)
                              ? AARCH64_OP(fldr)
                              : AARCH64_OP(ldr);
  int load_size = (node->type->size > 4) ? kSize64Bit : kSize32Bit;
  TargetInstruction* result = Emit(
      g, SetInstructionSize(
             NewInstruction2(load_op, addr,
                             GetIntConstant(g, NULL, kTargetType32Bit, 0)),
             load_size));
  return SetLoweredNode(node, result);
}

// The GP and VR areas sit below x29. The caller's stack arguments start
// immediately above the saved x29/x30 pair, as in a non-variadic function.
static TargetInstruction* LowerBuiltinVaStart(AARCH64Generator* g, IRNode* node) {
  if (AARCH64UsesDarwinVariadicABI()) {
    return LowerDarwinVaStart(g, node);
  }
  TargetInstruction* ap = VaListAddress(g, node->inputs.value.p[0]);

  int gp_size = (AARCH64_NUM_INT_ARGS - g->num_int_arg_regs) * 8;
  if (gp_size < 0) gp_size = 0;
  int vr_size = (AARCH64_NUM_FP_ARGS - g->num_fp_arg_regs) * 16;
  if (vr_size < 0) vr_size = 0;

  TargetInstruction* x29 =
      Emit(g, SetInstructionSize(NewInstruction(AARCH64_OP(fp)), kSize64Bit));

  // Skip the named stack arguments as well as the frame record.
  Vector* args = &compiler->current_function->info.function.prototype;
  int stack = 16 + ArgumentPrefix(args, args->length).stack;
  VaStore(g, AddImmediate(g, x29, stack), ap, AARCH64_VA_STACK,
          kSize64Bit);
  int gp_top = g->varargs_save_offset + gp_size;
  VaStore(g, AddImmediate(g, x29, gp_top), ap, AARCH64_VA_GR_TOP, kSize64Bit);
  VaStore(g, AddImmediate(g, x29, gp_top + vr_size), ap, AARCH64_VA_VR_TOP,
          kSize64Bit);
  // __gr_offs = -gp_size, __vr_offs = -vr_size (negative until exhausted).
  VaStore(g,
          MoveImmediate(g, GetIntConstant(g, NULL, kTargetType32Bit, -gp_size),
                        kSize32Bit),
          ap, AARCH64_VA_GR_OFFS, kSize32Bit);
  VaStore(g,
          MoveImmediate(g, GetIntConstant(g, NULL, kTargetType32Bit, -vr_size),
                        kSize32Bit),
          ap, AARCH64_VA_VR_OFFS, kSize32Bit);
  return SetLoweredNode(node, x29);
}

// va_arg implements the AAPCS64 algorithm branchlessly with csel:
//   reg_offs = ap->__{gr,vr}_offs
//   addr     = (reg_offs >= 0) ? ap->__stack : ap->__{gr,vr}_top + reg_offs
//   ap->__{gr,vr}_offs += step  (8 for GP, 16 for VR)
//   ap->__stack        += (reg_offs >= 0) ? 8 : 0
//   result   = *addr
static TargetInstruction* LowerBuiltinVaArg(AARCH64Generator* g, IRNode* node) {
  if (AARCH64UsesDarwinVariadicABI()) {
    return LowerDarwinVaArg(g, node);
  }
  TargetInstruction* ap = VaListAddress(g, node->inputs.value.p[0]);
  bool is_fp = TypeUsesHardwareFloatRegister(node->type);
  int top_field = is_fp ? AARCH64_VA_VR_TOP : AARCH64_VA_GR_TOP;
  int offs_field = is_fp ? AARCH64_VA_VR_OFFS : AARCH64_VA_GR_OFFS;
  int step = is_fp ? 16 : 8;  // VR slots are 16 bytes, GP slots 8.

  TargetInstruction* reg_offs = VaLoad(g, ap, offs_field, kSize32Bit);
  TargetInstruction* reg_top = VaLoad(g, ap, top_field, kSize64Bit);
  TargetInstruction* reg_offs64 = Emit(
      g, SetInstructionSize(NewInstruction1(AARCH64_OP(sxtw), reg_offs), kSize64Bit));
  TargetInstruction* reg_addr = Emit(
      g, SetInstructionSize(NewInstruction2(AARCH64_OP(add), reg_top, reg_offs64),
                            kSize64Bit));
  TargetInstruction* stack = VaLoad(g, ap, AARCH64_VA_STACK, kSize64Bit);

  // Use the on-stack overflow area once the register save area is exhausted
  // (reg_offs has counted up to >= 0).
  Emit(g, SetInstructionSize(
              NewInstruction2(AARCH64_OP(cmp), reg_offs,
                              GetIntConstant(g, NULL, kTargetType32Bit, 0)),
              kSize32Bit));
  TargetInstruction* addr = Emit(
      g, SetInstructionSize(
             NewInstruction3(AARCH64_OP(csel), stack, reg_addr,
                             Condition(g, AARCH64_OP(ge), kSize64Bit)),
             kSize64Bit));

  // Advance the register offset (harmless if we used the stack: it only grows
  // further past zero) and the stack pointer (only when the stack was used).
  VaStore(g, AddImmediate(g, reg_offs, step), ap, offs_field, kSize32Bit);
  TargetInstruction* new_stack = AddImmediate(g, stack, 8);
  TargetInstruction* final_stack = Emit(
      g, SetInstructionSize(
             NewInstruction3(AARCH64_OP(csel), new_stack, stack,
                             Condition(g, AARCH64_OP(ge), kSize64Bit)),
             kSize64Bit));
  VaStore(g, final_stack, ap, AARCH64_VA_STACK, kSize64Bit);

  if (TypeIsStructOrUnion(node->type) ||
      TypeUsesLongDoubleRepresentation(node->type) ||
      TypeIsInt128(node->type)) {
    // Aggregates are referenced by address.  A struct/union that fits in a
    // single 8-byte general slot is passed by value, so the save-area slot
    // *is* the struct: its address is the slot address.  A larger aggregate is
    // passed by reference, so the slot holds a pointer to the caller's copy;
    // load that pointer and use it as the address.
    if (node->type->size <= 8) {
      return SetLoweredNode(node, addr);
    }
    TargetInstruction* ptr = Emit(
        g, SetInstructionSize(
               NewInstruction2(AARCH64_OP(ldr), addr,
                               GetIntConstant(g, NULL, kTargetType64Bit, 0)),
               kSize64Bit));
    return SetLoweredNode(node, ptr);
  }

  AARCH64Opcode load_op = is_fp ? AARCH64_OP(fldr) : AARCH64_OP(ldr);
  int load_size = (node->type->size > 4) ? kSize64Bit : kSize32Bit;
  TargetInstruction* result = Emit(
      g, SetInstructionSize(
             NewInstruction2(load_op, addr,
                             GetIntConstant(g, NULL, kTargetType32Bit, 0)),
             load_size));
  return SetLoweredNode(node, result);
}

static TargetInstruction* LowerBuiltinVaEnd(AARCH64Generator* g, IRNode* node) {
  // Nothing to do for va_end.
  return NULL;
}

static TargetInstruction* LowerBuiltinVaCopy(AARCH64Generator* g, IRNode* node) {
  // Copy the 32-byte va_list structure from src (input 1) to dst (input 0).
  TargetInstruction* dst = VaListAddress(g, node->inputs.value.p[0]);
  TargetInstruction* src = VaListAddress(g, node->inputs.value.p[1]);
  int va_list_size = AARCH64UsesDarwinVariadicABI() ? 8 : 32;
  for (int o = 0; o < va_list_size; o += 8) {
    VaStore(g, VaLoad(g, src, o, kSize64Bit), dst, o, kSize64Bit);
  }
  return NULL;
}

static TargetInstruction* LowerLocation(AARCH64Generator* g, IRNode* node) {
  IRLocation* loc = (IRLocation*)node;
  return SetLoweredNode(node, Emit(g, TargetNewLocation(loc)));
}

static TargetInstruction* LowerStackPointerOps(AARCH64Generator* g, IRNode* node) {
  if (node->opcode != IR_OP(savesp)) {
    g->moves_sp = true;
  }
  switch (node->opcode) {
    case IR_OP(decsp): {
      TargetInstruction* size = Materialize(g, node->inputs.value.p[0]);
      TargetInstruction* new_sp;
      if (TargetIsConst(size)) {
        int64_t s = AARCH64IntValue(size);
        new_sp = AddImmediate(g, StackPointer(g), -s);
      } else {
        // AArch64's shifted-register add/sub encoding treats register 31 as
        // XZR, not SP. Copy SP through a general register for a runtime-sized
        // decrement, then write the result back with the SP-capable move
        // encoding.
        TargetInstruction* current_sp = Emit(
            g, CopyInstructionSize(
                   NewInstruction1(AARCH64_OP(mov), StackPointer(g)), 0));
        new_sp = Emit(
            g, CopyInstructionSize(
                   NewInstruction2(AARCH64_OP(sub), current_sp, size), 0));
        TargetInstruction* set_sp = Emit(
            g, CopyInstructionSize(
                   NewInstruction1(AARCH64_OP(mov), new_sp), 0));
        set_sp->dest = StackPointer(g);
        return set_sp;
      }
      new_sp->dest = StackPointer(g);
      return new_sp;
    }
    case IR_OP(savesp): {
      // One operand, a temp to hold stack pointer.  The move has to reach the
      // instruction stream: without it the temp keeps whatever the register
      // happened to hold, which is where a variable-length array's base address
      // was coming from.
      TargetInstruction* tmp = Materialize(g, node->inputs.value.p[0]);
      TargetInstruction* mv = Emit(
          g, CopyInstructionSize(
                 NewInstruction1(AARCH64_OP(mov), StackPointer(g)), 0));
      mv->dest = tmp;
      return tmp;
    }
    case IR_OP(restoresp): {
      TargetInstruction* tmp = Materialize(g, node->inputs.value.p[0]);
      TargetInstruction* mv = Emit(
          g, CopyInstructionSize(NewInstruction1(AARCH64_OP(mov), tmp), 0));
      mv->dest = StackPointer(g);
      return mv->dest;
    }
    default:
      assert(false);
      return NULL;
  }
}

// The address of the saved x29/x30 pair, including in variadic functions.
static TargetInstruction* LowerFrameAddress(AARCH64Generator* g, IRNode* node) {
  g->not_leaf = true;
  TargetInstruction* tmp = Materialize(g, node->inputs.value.p[0]);
  TargetInstruction* fp =
      Emit(g, SetInstructionSize(NewInstruction(AARCH64_OP(fp)), kSize64Bit));
  TargetInstruction* value = Emit(
      g, SetInstructionSize(NewInstruction1(AARCH64_OP(mov), fp), kSize64Bit));
  value->dest = tmp;
  return tmp;
}

static int AtomicIRConstant(IRNode* node) {
  assert(node != NULL && IRIsConst(node));
  return (int)((IRConstant*)node)->value.ivalue;
}

static int AtomicAccessLog2(TypeRecord* type) {
  assert(type != NULL);
  switch (type->size) {
    case 1: return 0;
    case 2: return 1;
    case 4: return 2;
    case 8: return 3;
    default:
      assert(false && "AArch64 atomics require a 1/2/4/8-byte object");
      return 2;
  }
}

static TargetInstruction* AtomicAddress(AARCH64Generator* g,
                                        IRNode* addr_node) {
  TargetInstruction* base;
  TargetInstruction* offset;
  TargetInstruction* scale;
  GetRegAndOffset(g, addr_node, &base, &offset, &scale);
  int off =
      offset != NULL && TargetIsConst(offset) ? AARCH64IntValue(offset) : 0;
  return off == 0 ? base : AddImmediate(g, base, off);
}

static void SetAtomicMetadata(TargetInstruction* inst, TypeRecord* value_type,
                              int success_order, int failure_order,
                              bool weak) {
  inst->flags |= AtomicAccessLog2(value_type) << AARCH64_ATOMIC_SIZE_SHIFT;
  inst->flags |= success_order << AARCH64_ATOMIC_ORDER_SHIFT;
  inst->flags |= failure_order << AARCH64_ATOMIC_FAILURE_ORDER_SHIFT;
  if (weak) {
    inst->flags |= AARCH64_ATOMIC_WEAK;
  }
}

static TargetInstruction* FinishAtomicValue(AARCH64Generator* g, IRNode* node,
                                             TargetInstruction* inst) {
  CopyOrSetInstructionSize(node, inst);
  Emit(g, inst);
  TargetInstruction* dest = GetDestInstruction(g, node);
  if (dest != NULL) {
    inst = SetDestOrMove(g, inst, dest, AARCH64_OP(mov));
  }
  return SetLoweredNode(node, inst);
}

static TargetInstruction* LowerAtomic(AARCH64Generator* g, IRNode* node) {
  if (node->opcode == IR_OP(atomic_fence)) {
    TargetInstruction* inst = NewInstruction(AARCH64_OP(atomic_fence));
    SetAtomicMetadata(inst, NewTypeRecordWithSize(kTypeInt, kQualPlain),
                      AtomicIRConstant(node->inputs.value.p[0]), 0, false);
    Emit(g, inst);
    return SetLoweredNode(node, inst);
  }

  IRNode* addr_node = node->inputs.value.p[0];
  TypeRecord* value_type = addr_node->type->next;
  assert(value_type != NULL);
  TargetInstruction* addr = AtomicAddress(g, addr_node);
  TargetInstruction* inst = NULL;

  switch (node->opcode) {
    case IR_OP(atomic_load):
      inst = NewInstruction1(AARCH64_OP(atomic_load), addr);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[1]), 0, false);
      return FinishAtomicValue(g, node, inst);

    case IR_OP(atomic_store): {
      TargetInstruction* value = Materialize(g, node->inputs.value.p[1]);
      inst = NewInstruction2(AARCH64_OP(atomic_store), value, addr);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[2]), 0, false);
      Emit(g, inst);
      return SetLoweredNode(node, inst);
    }

    case IR_OP(atomic_fetch_add):
    case IR_OP(atomic_fetch_sub):
    case IR_OP(atomic_add_fetch):
    case IR_OP(atomic_sub_fetch): {
      AARCH64Opcode opcode =
          node->opcode == IR_OP(atomic_fetch_add)
              ? AARCH64_OP(atomic_fetch_add)
              : node->opcode == IR_OP(atomic_fetch_sub)
                    ? AARCH64_OP(atomic_fetch_sub)
                    : node->opcode == IR_OP(atomic_add_fetch)
                          ? AARCH64_OP(atomic_add_fetch)
                          : AARCH64_OP(atomic_sub_fetch);
      TargetInstruction* value = Materialize(g, node->inputs.value.p[1]);
      inst = NewInstruction2(opcode, addr, value);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[2]), 0, false);
      return FinishAtomicValue(g, node, inst);
    }

    case IR_OP(atomic_exchange): {
      TargetInstruction* value = Materialize(g, node->inputs.value.p[1]);
      inst = NewInstruction2(AARCH64_OP(atomic_exchange), addr, value);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[2]), 0, false);
      return FinishAtomicValue(g, node, inst);
    }

    case IR_OP(atomic_compare_exchange_bool):
    case IR_OP(atomic_compare_exchange_val):
    case IR_OP(atomic_compare_exchange_n): {
      bool expected_is_pointer =
          node->opcode == IR_OP(atomic_compare_exchange_n);
      AARCH64Opcode opcode =
          expected_is_pointer
              ? AARCH64_OP(atomic_compare_exchange_n)
              : node->opcode == IR_OP(atomic_compare_exchange_bool)
                    ? AARCH64_OP(atomic_compare_exchange_bool)
                    : AARCH64_OP(atomic_compare_exchange_val);
      TargetInstruction* expected =
          Materialize(g, node->inputs.value.p[1]);
      TargetInstruction* desired =
          Materialize(g, node->inputs.value.p[2]);
      inst = NewInstruction3(opcode, addr, expected, desired);
      int order_index = expected_is_pointer ? 4 : 3;
      bool weak =
          expected_is_pointer &&
          AtomicIRConstant(node->inputs.value.p[3]) != 0;
      SetAtomicMetadata(
          inst, value_type,
          AtomicIRConstant(node->inputs.value.p[order_index]),
          AtomicIRConstant(node->inputs.value.p[order_index + 1]), weak);
      return FinishAtomicValue(g, node, inst);
    }

    default:
      assert(false);
      return NULL;
  }
}

static TargetInstruction* LowerIRNode(AARCH64Generator* g, Generator* gen,
                                      IRNode* node) {
  // If we have already lowered the IR node, return it.
  if (node->data.ptr != NULL) {
    return node->data.ptr;
  }
  switch (node->opcode) {
    case IR_OP(popcounti):
      assert(false && "popcount must be software-expanded before AArch64 lowering");
      return NULL;

    case IR_OP(localvar):
    case IR_OP(argument):
    case IR_OP(tempvar):
    case IR_OP(staticvar):
    case IR_OP(externvar):
      // These are handled before we get here.
      return NULL;

    case IR_OP(observable_checkpoint): {
      TargetInstruction* checkpoint =
          Emit(g, NewInstruction(AARCH64_OP(nop)));
      checkpoint->observable_checkpoint = true;
      return checkpoint;
    }
    case IR_OP(prefetch):
      return SetLoweredNode(node, Emit(g, NewInstruction(AARCH64_OP(nop))));
    case IR_OP(nop):
    case last_ir_opcode:
      return NULL;

    case IR_OP(nrvoval):
      return Emit(g, NewInstruction1(AARCH64_OP(nrvoval), Materialize(g, node->inputs.value.p[0])));
      
    case IR_OP(ssavar):
    case IR_OP(phi):
      // We should never see these as we've moved out of SSA form
      // before here.
      break;

    case IR_OP(structreturn): {
      // Always allocate a saved register for the struct return value.
      // g->struct_return_reg = g->num_int_reg_vars++;
      TargetInstruction* result =
          SetLoweredNode(node, EmitSymbol(g, NewInstruction(AARCH64_OP(structreturn))));
      TargetInstruction* mv = Emit(g, NewInstruction1(AARCH64_OP(mov),
                  StructReturnArgumentRegister(g)));
      mv->dest = result;
      return result;
    }

    case IR_OP(literalref):
      return LowerLiteralReference(g, node);

    case IR_OP(addressof):
      return LowerAddressOf(g, node);

    case IR_OP(const32):
      if (TypeIsMemberPointerScalar(node->type) &&
          MemberPointerSize(node->type) == 8) {
        return GetIntConstant(g, node, kTargetType64Bit,
                              ((IRConstant*)node)->value.ivalue);
      }
      return GetIntConstant(g, node, kTargetType32Bit,
                            ((IRConstant*)node)->value.ivalue);
    case IR_OP(consta):
      return GetIntConstant(g, node, kTargetType64Bit,
                            ((IRConstant*)node)->value.ivalue);
    case IR_OP(const8):
      return GetIntConstant(g, node, kTargetType8Bit,
                            ((IRConstant*)node)->value.ivalue);

    case IR_OP(const16):
      return GetIntConstant(g, node, kTargetType16Bit,
                            ((IRConstant*)node)->value.ivalue);

    case IR_OP(const64):
      return GetIntConstant(g, node, kTargetType64Bit,
                            ((IRConstant*)node)->value.ivalue);

    case IR_OP(constf):
      return GetFloatingPointConstant(g, node, kTargetTypeFloat,
                                      ((IRConstant*)node)->value.fvalue);

    case IR_OP(constd):
      return GetFloatingPointConstant(g, node, kTargetTypeDouble,
                                      ((IRConstant*)node)->value.fvalue);

    case IR_OP(enter):
      Emit(g, NewInstruction(AARCH64_OP(save)));
      LowerVariables(g, gen);
      return NULL;

    case IR_OP(leave):
      Emit(g, NewInstruction(AARCH64_OP(restore)));
      return NULL;

    case IR_OP(ret):
      return Emit(g, NewInstruction(AARCH64_OP(ret)));
      
    case IR_OP(load32):
    case IR_OP(load8):
    case IR_OP(load64):
    case IR_OP(load16):
    case IR_OP(loadu32):
    case IR_OP(loadu8):
    case IR_OP(loadu16):
    case IR_OP(loadf):
    case IR_OP(loadd):
    case IR_OP(loada):
      return LowerLoad(g, node);

      // stores.
    case IR_OP(store32):
    case IR_OP(store8):
    case IR_OP(store16):
    case IR_OP(store64):
    case IR_OP(storef):
    case IR_OP(stored):
    case IR_OP(storea):
      return LowerStore(g, node);

    case IR_OP(inc8):
    case IR_OP(inc16):
    case IR_OP(inc32):
    case IR_OP(inc64):
    case IR_OP(uinc8):
    case IR_OP(uinc16):
    case IR_OP(uinc32):
    case IR_OP(uinc64):
   case IR_OP(inca):
    case IR_OP(incf):
    case IR_OP(incd):
      return LowerInc(g, node);
    case IR_OP(dec8):
     case IR_OP(dec16):
     case IR_OP(dec32):
     case IR_OP(dec64):
    case IR_OP(udec8):
     case IR_OP(udec16):
     case IR_OP(udec32):
     case IR_OP(udec64):
    case IR_OP(deca):
     case IR_OP(decf):
     case IR_OP(decd):
    return LowerDec(g, node);
      
    case IR_OP(getbit):
      return LowerGetBitField(g, node);
      
    case IR_OP(setbit):
      return LowerSetBitField(g, node);

    case IR_OP(addi):
    case IR_OP(addf):
    case IR_OP(addd):
    case IR_OP(adda):

    case IR_OP(subi):
    case IR_OP(subf):
    case IR_OP(subd):
    case IR_OP(suba):

    case IR_OP(muli):
    case IR_OP(mulf):
    case IR_OP(muld):

    case IR_OP(divi):
    case IR_OP(divf):
    case IR_OP(divd):

    case IR_OP(modi):

    case IR_OP(lsri):
    case IR_OP(asri):
    case IR_OP(lsli):
    case IR_OP(rotli):
    case IR_OP(rotri):
    case IR_OP(clzi):
    case IR_OP(ctzi):

    case IR_OP(ori):
    case IR_OP(andi):
    case IR_OP(xori):

    case IR_OP(noti):
    case IR_OP(nota):
    case IR_OP(onescomp):
    case IR_OP(negi):
    case IR_OP(negf):
    case IR_OP(negd):

    case IR_OP(i2f):
    case IR_OP(i2d):
    case IR_OP(f2d):
    case IR_OP(d2f):
    case IR_OP(f2i):
    case IR_OP(d2i):

    case IR_OP(movi):
    case IR_OP(movf):
    case IR_OP(movd):
    case IR_OP(mova):
    case IR_OP(tmp):
      return LowerExpression(g, node);
      
    case IR_OP(cmpeqi):
    case IR_OP(cmpnei):
    case IR_OP(cmplti):
    case IR_OP(cmplei):
    case IR_OP(cmpgti):
    case IR_OP(cmpgei):

    case IR_OP(cmpeqf):
    case IR_OP(cmpnef):
    case IR_OP(cmpltf):
    case IR_OP(cmplef):
    case IR_OP(cmpgtf):
    case IR_OP(cmpgef):

    case IR_OP(cmpeqd):
    case IR_OP(cmpned):
    case IR_OP(cmpltd):
    case IR_OP(cmpled):
    case IR_OP(cmpgtd):
    case IR_OP(cmpged):

    case IR_OP(cmpeqa):
    case IR_OP(cmpnea):
    case IR_OP(cmplta):
    case IR_OP(cmplea):
    case IR_OP(cmpgta):
    case IR_OP(cmpgea):
      return LowerComparison(g, node);

    case IR_OP(cmp3wayi):
    case IR_OP(cmp3wayu):
    case IR_OP(cmp3waya):
    case IR_OP(cmp3wayf):
    case IR_OP(cmp3wayd):
      return LowerThreeWay(g, node);

    case IR_OP(btrue):
    case IR_OP(bfalse):
      return LowerConditionalBranch(g, node);

    case IR_OP(bra):
      return LowerBranch(g, node);

    case IR_OP(cbra):
      return LowerComputedBranch(g, node);

    case IR_OP(indirect_bra):
      return LowerIndirectBranch(g, node);

    case IR_OP(label):
      return LowerLabel(g, node);

    case IR_OP(named_label):
      return LowerNamedLabel(g, node);

    case IR_OP(pusharg):
      return SetLoweredNode(node, Materialize(g, node->inputs.value.p[0]));
      
    case IR_OP(calla):
      return LowerCall(g, node);

    case IR_OP(structarg):
    case IR_OP(vectorarg):
      // Same as its input.
      return SetLoweredNode(node, Materialize(g, node->inputs.value.p[0]));
      
    case IR_OP(resulti):
    case IR_OP(resultf):
    case IR_OP(resultd):
    case IR_OP(resulta):
    case IR_OP(resultv):
      return LowerResult(g, node);
    case IR_OP(resultagg):
      return LowerAggregateResult(g, node);
    case IR_OP(capturev):
      return LowerCaptureVectorResult(g, node);
    case IR_OP(captureagg):
      return LowerCaptureAggregateResult(g, node);

    case IR_OP(vadd):
    case IR_OP(vsub):
    case IR_OP(vmul):
    case IR_OP(vdiv):
    case IR_OP(vand):
    case IR_OP(vor):
    case IR_OP(vxor):
    case IR_OP(vcmpeq):
    case IR_OP(vcmplt):
    case IR_OP(vcmple):
    case IR_OP(vcmpgt):
    case IR_OP(vcmpge):
    case IR_OP(vcmpltu):
    case IR_OP(vcmpleu):
    case IR_OP(vcmpgtu):
    case IR_OP(vcmpgeu):
      return LowerVectorOperation(g, node);

    case IR_OP(vmod):
    case IR_OP(vlsl):
    case IR_OP(vlsr):
    case IR_OP(vasr):
    case IR_OP(vneg):
    case IR_OP(vonescomp):
    case IR_OP(vcmpne):
      assert(false && "vector operation must be software-expanded before AArch64 lowering");
      COMPILER_UNREACHABLE();
      return NULL;

    case IR_OP(memzero):
      return LowerMemzero(g, node);

    case IR_OP(memcpy):
      return LowerMemcpy(g, node);

    case IR_OP(cast): {
      TargetInstruction* result = Materialize(g, node->inputs.value.p[0]);
      // A cast just shares its input's value, but it may still carry a merge
      // destination (the "-> $n" annotation used to funnel the arms of
      // &&/||/?: into one location).  Without routing the value there, the
      // merge slot keeps a stale value, e.g. `*s ? (char*)s : 0` would drop
      // the (char*)s arm and return the wrong pointer.
      if (node->dest != NULL) {
        TargetInstruction* dest = GetDestInstruction(g, node);
        if (dest != NULL) {
          result = SetDestOrMove(g, result, dest, AARCH64_OP(mov));
        }
      }
      return SetLoweredNode(node, result);
    }

    case IR_OP(zeroextendi):
      return LowerZeroExtend(g, node);

    case IR_OP(signextendi):
      return LowerSignExtend(g, node);

    case IR_OP(aligni):
       return LowerAlign(g, node);

    case IR_OP(asm):;
      return LowerAsm(g, node);

    case IR_OP(loc):
      return LowerLocation(g, node);

    case IR_OP(builtin_va_start):
      return LowerBuiltinVaStart(g, node);

    case IR_OP(builtin_va_arg):
      return LowerBuiltinVaArg(g, node);

    case IR_OP(builtin_va_end):
      return LowerBuiltinVaEnd(g, node);

    case IR_OP(builtin_va_copy):
      return LowerBuiltinVaCopy(g, node);

    case IR_OP(atomic_load):
    case IR_OP(atomic_store):
    case IR_OP(atomic_fetch_add):
    case IR_OP(atomic_fetch_sub):
    case IR_OP(atomic_add_fetch):
    case IR_OP(atomic_sub_fetch):
    case IR_OP(atomic_exchange):
    case IR_OP(atomic_compare_exchange_bool):
    case IR_OP(atomic_compare_exchange_val):
    case IR_OP(atomic_compare_exchange_n):
    case IR_OP(atomic_fence):
      return LowerAtomic(g, node);
      
    case IR_OP(decsp):
    case IR_OP(savesp):
    case IR_OP(restoresp):
      return LowerStackPointerOps(g, node);
    case IR_OP(frameaddr):
      return LowerFrameAddress(g, node);
  }

  // If we get here we've failed to handle the IR node.
  printf("Unhandled IR OP %s\n", IROpcodeName(node->opcode));
  assert(false);
  return NULL;
}

// Calculate the size of an argument based on its type.
static int64_t CalculateArgumentSize(IRNode* arg) {
  TypeRecord* type = arg->type;
  if (arg->opcode == IR_OP(argument) &&
      ((IRVariable*)arg)->symbol != NULL) {
    type = ((IRVariable*)arg)->symbol->type;
  }
  if (TypeUsesAArch64FpArgReg(type)) {
    return TypeUsesNativeVectorABI(type) && type->size == 16 ? 16 : 8;
  }
  if (TypeIsPointerOrArray(type)) {
    return 8;
  }
  if (TypeIsStructOrUnion(type)) {
    return type->info.struct_info->size;
  }
  return type->size < 4 ? 4 : type->size;
}

static COMPILER_UNUSED int CompareRegisterVar(const void* a, const void* b) {
  const PoolEntry* var1 = *(const PoolEntry**)a;
  const PoolEntry* var2 = *(const PoolEntry**)b;

  Symbol* sym1 = var1->value.symbol;
  Symbol* sym2 = var2->value.symbol;
  int weight1 = sym1->usage_info.reads * (sym1->usage_info.used_in_loop + 1);
  int weight2 = sym2->usage_info.reads * (sym2->usage_info.used_in_loop + 1);

  return weight2 - weight1;
  
  // Sorted in reverse order, highest first.
  //return (int)(var2->pooled->outputs.length - var1->pooled->outputs.length);
}

// Work out where an argument is located.  It will either be in a register
// or on the stack.  If it's in a register, floating points arguments are in the
// fp regs.  All other types are in integer registers.
// Returns the argument location in an ArgLocation struct.  Type type field
// says where it is (in reg or stack) and the location.offset field is either
// the register number or stack offset (from s0 - the frame pointer).
static ArgLocation ArgumentLocation(PoolEntry* arg, Vector* args) {
  IRVariable* var = (IRVariable*)arg->pooled;
  TypeRecord* arg_type =
      var->symbol != NULL ? var->symbol->type : arg->pooled->type;
  size_t arg_num = var->symbol->value.arg_number;
  assert(arg_num < args->length);
  ArgumentUsage used = ArgumentPrefix(args, arg_num);
  int stack_offset = used.stack;
  ArgLocation location = {0};
  if (TypeIsMemberPointerAggregate(arg_type)) {
    if (used.gp + 2 <= AARCH64_NUM_INT_ARGS) {
      location.type = kArgLocationRegisterPair;
      location.location.offset = AARCH64_INT_ARG_START + used.gp;
      location.second_offset = location.location.offset + 1;
    } else {
      location.type = kArgLocationPushedPair;
      location.location.offset = stack_offset;
      location.second_offset = stack_offset + 8;
    }
  } else {
    bool fp = TypeUsesAArch64FpArgReg(arg_type);
    bool in_reg = fp ? used.fp < AARCH64_NUM_FP_ARGS
                     : used.gp < AARCH64_NUM_INT_ARGS;
    location.type = in_reg ? kArgLocationRegister : kArgLocationPushed;
    location.location.offset = !in_reg ? stack_offset :
        fp ? AARCH64_FP_ARG_START + used.fp : AARCH64_INT_ARG_START + used.gp;
  }
  return location;
}

static void AlignOffset(PoolEntry* entry, int* offset) {
  int alignment = PoolEntryStackAlignment(entry);
  *offset = (*offset + (alignment - 1)) & ~(alignment - 1);
}

// Marks register variable |inst| as holding the address of its variable, which
// lives in memory.
static void SetHoldsAddress(AARCH64Generator* g, TargetInstruction* inst) {
  for (size_t i = 0; i < g->var_regs.length; i++) {
    RegisterVariable* var = g->var_regs.value.p[i];
    if (var->inst == inst) {
      var->holds_address = true;
    }
  }
}

// The DWARF number of |r|, or -1 if a location in it does not stay there:
// shrink wrapping moves some callee-saved registers on the fast path.
static int DwarfRegister(TargetGenerator* gen, TargetRegister* r) {
  AARCH64Register* reg = (AARCH64Register*)r;
  if (reg == NULL) {
    return -1;
  }
  if (reg->type == kAARCH64RegTypeFloat) {
    return 64 + reg->base.num;  // v0 to v31.
  }
  uint32_t shrink_wrapped =
      ((AARCH64Generator*)gen)->register_allocator.shrink_wrapped_regs;
  if (reg->base.num > 30 || ((shrink_wrapped >> reg->base.num) & 1) != 0) {
    return -1;
  }
  return reg->base.num;
}

// The frame base offset of spill slot |slot|, which the emitter addresses
// 8 + |slot| bytes below the local variables.
static int SpillSlotFrameOffset(AARCH64Generator* g, int slot) {
  return -(g->base.stack_frame_size + AARCH64_STACK_FRAME_HEADER_SIZE + 8 +
           slot);
}

// Points each register variable's debug information at the registers or spill
// slot allocation chose for it.
static void SetDebugRegisterLocations(AARCH64Generator* g) {
  if (!compiler->debug_output) {
    return;
  }
  TargetDebugVariable* colored =
      malloc((g->var_regs.length + 1) * sizeof(TargetDebugVariable));
  int num_colored = 0;
  for (size_t i = 0; i < g->var_regs.length; i++) {
    RegisterVariable* var = g->var_regs.value.p[i];
    Symbol* symbol = ((TargetSymbol*)var->inst)->symbol;
    if (symbol == NULL) {
      continue;
    }
    // Every assignment of a spilled variable stores it, so its slot holds it
    // throughout, unless splitting gave it a register over part of the
    // function or shrink wrapping moved its stores off the fast path.
    if (var->spilled) {
      if (var->spill_slot >= 0 && !var->holds_address &&
          var->split_location == NULL &&
          g->register_allocator.shrink_wrapped_regs == 0) {
        VariableDIESetStackOffset(SymbolDIE(symbol),
                                  SpillSlotFrameOffset(g, var->spill_slot));
      }
      continue;
    }
    // The allocator reuses a variable's register where the variable is dead.
    colored[num_colored++] = (TargetDebugVariable){
        symbol, {var->inst, var->split_location}, var->holds_address};
  }
  if (num_colored != 0) {
    TargetSetDebugLocationLists(&g->base, AARCH64RAInfo(), colored,
                                num_colored, DwarfRegister,
                                AARCH64InstructionEmitsCode);
  }
  free(colored);
}

static void SetDebugStackLocation(PoolEntry* entry, int offset) {
  VariableDIESetStackOffset(SymbolDIE(entry->value.symbol), offset);
}

static TargetInstruction* LoadFpArgumentIntoRegisterVariable(AARCH64Generator* g,
                                                             int reg_var,
                                             ArgLocation arg_loc,
                                             IRNode* symbol) {
  switch (arg_loc.type) {
  case kArgLocationRegister:
    case kArgLocationPassedByReferenceInRegister: {
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = FloatingPointVariableRegister(g, reg_var, sym->symbol);
      TargetInstruction* arg_reg = FloatingPointArgumentRegister(
          g, (int)arg_loc.location.offset - AARCH64_FP_ARG_START);
      // Reserve this incoming argument register from function entry.
      arg_reg->flags |= TARGET_INST_INCOMING_ARG;
      // fmov has no two-operand register-move form in the emitter (it would be
      // mis-assembled as a three-register instruction); emit a destination
      // move into the variable register instead, mirroring the integer path.
      int size = TypeUsesFloat64Representation(symbol->type)
                     ? kSize64Bit
                     : kSize32Bit;
      TargetInstruction* mv =
          Emit(g, SetInstructionSize(NewInstruction1(AARCH64_OP(fmov), arg_reg), size));
      mv->dest = var;
      return var;
    }
    case kArgLocationPushed:
    case kArgLocationPassedByReferenceOnStack: {
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = FloatingPointVariableRegister(g, reg_var, sym->symbol);
      TargetInstruction* load = PopArg(g, symbol, arg_loc.location.offset);
      load->dest = var;
      return var;
    }
    case kArgLocationRegisterPair:
    case kArgLocationPushedPair:
      assert(false);
      return NULL;
  }
  return NULL;
}

static TargetInstruction* LoadIntArgumentIntoRegisterVariable(AARCH64Generator* g,
                                                              int reg_var,
                                             ArgLocation arg_loc,
                                             IRNode* symbol) {
  switch (arg_loc.type) {
  case kArgLocationRegister:
    case kArgLocationPassedByReferenceInRegister: {
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = IntVariableRegister(g, reg_var, sym->symbol);
      TargetInstruction* arg_reg = IntArgumentRegister(
          g, (int)arg_loc.location.offset - AARCH64_INT_ARG_START);
      // Mark this as an incoming argument register so the allocator reserves
      // its physical register from function entry (it is live until this copy).
      arg_reg->flags |= TARGET_INST_INCOMING_ARG;
      // Size from the parameter type so a 32-bit `int` becomes `mov wN, wM`
      // rather than an unsized (64-bit) copy that forces a later w←x truncate
      // when the value is used at its natural width.
      TargetInstruction* mv = Emit(
          g, CopyOrSetInstructionSize(symbol,
                                      NewInstruction1(AARCH64_OP(mov), arg_reg)));
      CopyOrSetInstructionSize(symbol, var);
      mv->dest = var;
      return var;
    }
    case kArgLocationPassedByReferenceOnStack:
    case kArgLocationPushed: {
      // Argument arrived on the stack but lives in a register variable.  Load
      // it from the incoming-argument area and bind the load's result to the
      // variable's register so it is not clobbered by later argument moves.
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = IntVariableRegister(g, reg_var, sym->symbol);
      TargetInstruction* load = PopArg(g, symbol, arg_loc.location.offset);
      CopyOrSetInstructionSize(symbol, var);
      load->dest = var;
      return var;
    }
    case kArgLocationRegisterPair:
    case kArgLocationPushedPair:
      assert(false);
      return NULL;
  }
  return NULL;
}

// Assign a register to a variable or argument if possible.  The
// var_offset is below the stack frame.
// Place one non-argument local. Disjoint lexical scopes share a slot.
static void AssignLocalStackSlot(PoolEntry* entry, int* var_offset,
                                 int64_t size) {
  int off = StackColorAlloc(entry->value.symbol, size,
                            PoolEntryStackAlignment(entry), var_offset);
  entry->pooled->data.ivalue = off;
  SetDebugStackLocation(entry, off);
}

static void AssignRegisterOrOffset(AARCH64Generator* g, PoolEntry* entry,
                                   Vector* args, int* var_offset) {
  switch (entry->pooled->opcode) {
    case IR_OP(argument):
    case IR_OP(localvar):
    case IR_OP(tempvar):
    case IR_OP(staticvar):
    case IR_OP(externvar): {
      IRVariable* variable = (IRVariable*)entry->pooled;
      if (variable->symbol != NULL && variable->symbol->type != NULL) {
        TypeRecordCalculateSize(variable->symbol->type);
        IRSetType(entry->pooled, variable->symbol->type);
      }
      break;
    }
    default:
      break;
  }

  // Variable length arrays are not given offsets until their block
  // is entered.
  if (TypeIsVLAObject(entry->pooled->type)) {
    return;
  }
  if (SymbolIsAnonymousUnionMemberView(entry->value.symbol)) {
    return;
  }
  bool is_arg = entry->pooled->opcode == IR_OP(argument);
  TypeRecord* variable_type =
      is_arg && ((IRVariable*)entry->pooled)->symbol != NULL
          ? ((IRVariable*)entry->pooled)->symbol->type
          : entry->pooled->type;
  // Optimized-away locals remain in the variable pool for debug/type
  // bookkeeping, but they need neither a register nor a stack slot.
  if (!is_arg && OptLevel1() && entry->pooled->outputs.length == 0) {
    return;
  }
  TypeRecordCalculateSize(entry->pooled->type);
  int64_t size =
      is_arg ? CalculateArgumentSize(entry->pooled) : entry->pooled->type->size;
  assert(size != 0);

  // printf("var %s\n", ((IRVariable*)entry->pooled)->symbol->name.value);
  if (TypeIsVector(variable_type) && TypeUsesNativeVectorABI(variable_type)) {
    AlignOffset(entry, var_offset);
    if (is_arg) {
      ArgLocation location = ArgumentLocation(entry, args);
      if (location.type == kArgLocationRegister) {
        int offset = -24 - (int)g->saved_regs.length * 8;
        SavedArgumentRegister* saved = NewSavedArgumentRegister(
            (int)location.location.offset, AARCH64_FP_REG, offset, true);
        entry->pooled->data.ivalue = offset;
        VectorAppend(&g->saved_regs, saved);
        SetDebugStackLocation(entry, offset);
      } else {
        g->not_leaf = true;
        entry->pooled->data.ivalue = 16 + (int)location.location.offset;
        SetDebugStackLocation(entry, entry->pooled->data.ivalue);
      }
    } else {
      AssignLocalStackSlot(entry, var_offset, size);
    }
  } else if (TypeUsesHardwareFloatRegister(entry->pooled->type)) {
    if (UseRegisterForVariable(g, entry->pooled)) {
      int reg = g->num_fp_reg_vars++;
      entry->pooled->data.ivalue = AARCH64_REG_VAR | reg;
      if (is_arg) {
        ArgLocation location = ArgumentLocation(entry, args);
        LoadFpArgumentIntoRegisterVariable(g, reg, location, entry->pooled);
      }
    } else {
      if (is_arg) {
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationRegister) {
          int offset = -24 - (int)g->saved_regs.length * 8;
          SavedArgumentRegister* saved = NewSavedArgumentRegister(
              (int)location.location.offset, AARCH64_FP_REG, offset, true);
          entry->pooled->data.ivalue = offset;
          VectorAppend(&g->saved_regs, saved);
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else {
          // Passed on the stack: lives at [x29, #16 + pushed_offset].
          g->not_leaf = true;
          entry->pooled->data.ivalue = 16 + (int)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        }
      } else {
        AssignLocalStackSlot(entry, var_offset, size);
      }
    }
  } else if (TypeIsMemberPointerAggregate(variable_type)) {
    AlignOffset(entry, var_offset);
    if (is_arg) {
      ArgLocation location = ArgumentLocation(entry, args);
      if (location.type == kArgLocationRegisterPair) {
        int offset =
            -24 - ((int)g->saved_regs.length + 1) * 8;
        entry->pooled->data.ivalue = offset;
        SetDebugStackLocation(entry, offset);
        VectorAppend(
            &g->saved_regs,
            NewSavedArgumentRegister((int)location.location.offset,
                                     AARCH64_FP_REG, offset, false));
        VectorAppend(
            &g->saved_regs,
            NewSavedArgumentRegister((int)location.second_offset,
                                     AARCH64_FP_REG, offset + 8, false));
      } else {
        g->not_leaf = true;
        entry->pooled->data.ivalue =
            16 + (int)location.location.offset;
        SetDebugStackLocation(entry, entry->pooled->data.ivalue);
      }
    } else {
      AssignLocalStackSlot(entry, var_offset, size);
    }
  } else if (TypePassedAsAArch64Aggregate(variable_type)) {
    if (is_arg) {
      if (size <= 8) {
        // A struct/union that fits in a single register is passed by value in
        // an integer argument register (or on the stack).  Because field
        // accesses need the struct's address, it must live in a stack slot
        // rather than a register variable: home the incoming argument register
        // into a frame slot exactly like a pointer-sized integer argument so
        // the prologue spills it and &param / a.field address that slot.
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationRegister) {
          int offset = -24 - (int)g->saved_regs.length * 8;
          SavedArgumentRegister* saved = NewSavedArgumentRegister(
              (int)location.location.offset, AARCH64_FP_REG, offset, false);
          entry->pooled->data.ivalue = offset;
          VectorAppend(&g->saved_regs, saved);
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else {
          // The struct was passed on the stack by the caller; it lives just
          // above the saved frame-pointer/link-register pair.
          g->not_leaf = true;
          entry->pooled->data.ivalue = 16 + (int)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        }
      } else {
        // Passed by reference: the caller copied the struct to its stack and
        // passed a pointer in an argument register or on the stack.  Locate
        // that pointer exactly like a pointer-sized integer argument; the
        // pointer *is* the address of the parameter (so &param and field
        // accesses dereference it - see GetRegAndOffset).
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationRegister) {
          // Save the pointer-holding argument register into a frame slot.
          int offset = -24 - (int)g->saved_regs.length * 8;
          SavedArgumentRegister* saved = NewSavedArgumentRegister(
              (int)location.location.offset, AARCH64_FP_REG, offset, false);
          entry->pooled->data.ivalue = offset;
          VectorAppend(&g->saved_regs, saved);
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else {
          // The pointer was passed on the stack at [x29, #16 + pushed_offset].
          g->not_leaf = true;
          entry->pooled->data.ivalue = 16 + (int)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        }
      }
    } else {
      // Not an argument.
      // TODO: it is possible to put small structs in registers.
      if ((entry->pooled->flags & kIRNrvoMarker) != 0 &&
          TypeReturnedThroughHiddenPointer(
              compiler->current_function->next)) {
        // Named RVO symbol.  This assigned the same register as the
        // structreturn.
        entry->pooled->data.ivalue = AARCH64_REG_VAR | g->struct_return_reg;
        TargetInstruction* var = IntVariableRegister(g, g->struct_return_reg, entry->value.symbol);
        TargetInstruction* move = Emit(
            g, CopyInstructionSize(
                   NewInstruction1(AARCH64_OP(mov),
                                   StructReturnArgumentRegister(g)),
                   0));
        move->dest = var;
        SetHoldsAddress(g, var);
      } else {
        AssignLocalStackSlot(entry, var_offset, size);
      }
    }
  } else if (TypeIsVLAObject(entry->pooled->type)) {
    // No stack spac allocated for it at entry.  It's allocated
    // by the generated code.
  } else if (TypeIsArray(entry->pooled->type) &&
             !is_arg) {
    // Array local variable, always on the stack.
    AssignLocalStackSlot(entry, var_offset, size);
  } else if (TypeIsFunction(entry->pooled->type)) {
    IRVariable* var = (IRVariable*)entry->pooled;
    TargetInstruction* inst = GetSymbol(g, NULL, var->symbol);
    entry->pooled->data.ptr = inst;
  } else {
    // Integer or pointer.
    if (UseRegisterForVariable(g, entry->pooled)) {
      int reg = g->num_int_reg_vars++;
      entry->pooled->data.ivalue = AARCH64_REG_VAR | reg;
      if (is_arg) {
        // Argument, load it into a register.
        ArgLocation location = ArgumentLocation(entry, args);
        LoadIntArgumentIntoRegisterVariable(g,
                                            reg, location, entry->pooled);
      }
    } else {
      if (is_arg) {
        // The argument is not going to be placed in a register.  We need
        // to make sure it's on the stack.  It is already on the stack
        // if it is not passed in x0..x7.  But if is in an arg reg
        // we need to save it to the stack frame.
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationRegister) {
          // Argument is in a register so we need to save it to the stack. These
          // are stored immediately below the saved frame pointer (24 bytes
          // below the previous stack pointer).
          int offset = -24 - (int)g->saved_regs.length * 8;
          SavedArgumentRegister* saved = NewSavedArgumentRegister(
              (int)location.location.offset, AARCH64_FP_REG, offset, false);
          entry->pooled->data.ivalue = offset;
          VectorAppend(&g->saved_regs, saved);
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else {
          // Argument was passed on the stack by the caller.  It lives just
          // above the saved frame-pointer/link-register pair, i.e. at
          // [x29, #16 + pushed_offset].  Record that positive offset so it is
          // addressed directly from the frame pointer.  This requires a real
          // stack frame.
          g->not_leaf = true;
          entry->pooled->data.ivalue = 16 + (int)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        }
      } else {
        AssignLocalStackSlot(entry, var_offset, size);
      }
    }
  }
}

static void FinalizeDebugStackLocations(AARCH64Generator* g, Vector* vars) {
  if (!compiler->debug_output) {
    return;
  }
  for (size_t i = 0; i < vars->length; i++) {
    PoolEntry* entry = vars->value.p[i];
    if (entry->value.symbol == NULL || SymbolDIE(entry->value.symbol) == NULL) {
      continue;
    }
    VariableDIE* var = (VariableDIE*)SymbolDIE(entry->value.symbol);
    if (var->location.type != kLocationOnStack) {
      continue;
    }
    if (entry->pooled->opcode == IR_OP(localvar) ||
        entry->pooled->opcode == IR_OP(tempvar)) {
      VariableDIESetStackOffset(
          SymbolDIE(entry->value.symbol),
          LocalVariableOffset(g, var->location.v.stack_offset));
    }
  }
}

static void AssignRegisterVars(AARCH64Generator* g, Generator* gen, Vector* vars,
                               Vector* args) {
  if (g->base.varargs) {
    ArgumentUsage used = ArgumentPrefix(args, args->length);
    g->num_int_arg_regs = used.gp;
    g->num_fp_arg_regs = used.fp;
  }
  // Variables are allocated below the frame, arguments are above or in
  // registers.
  // If the argument is in a register, the top bit of the data.ivalue is
  // set and the low order bits are the register number.

  // Sort the pooled local variables in reverse order of usage.  Those
  // with the largest number of references will be at the start of the
  // vector.
  // qsort(vars->value.p, vars->length, sizeof(IRNode*), CompareRegisterVar);

  int32_t var_offset = 0;

  StackColorBegin(gen);
  for (size_t i = 0; i < vars->length; i++) {
    PoolEntry* entry = vars->value.p[i];
    AssignRegisterOrOffset(g, entry, args, &var_offset);
  }
  StackColorEnd();

  AssignAnonymousUnionMemberOffsets(gen);
  
  // Put the variadic save area below the named register homes and above
  // locals. Keep the VR end aligned and x29 pointing at the frame record:
  // a callee walking the chain cannot know its caller's save area size.
  int homes = (int)g->saved_regs.length * 8;
  int save_size = RegisterSaveAreaSize(g);
  if (save_size != 0) {
    homes = ((homes + 15) & ~15) + save_size;
    g->varargs_save_offset = -AARCH64_STACK_FRAME_HEADER_SIZE - homes;
  }
  g->base.stack_frame_size = (int32_t)var_offset + homes;
  // Align to 16 byte boundary.
  g->base.stack_frame_size = (g->base.stack_frame_size + 15) & ~15;
  FinalizeDebugStackLocations(g, vars);
}

static void LowerVariables(AARCH64Generator* g, Generator* gen) {
  Vector local_vars = {0};
  
  // Collect all local variables so that we can assign some of them
  // to registers.
  for (size_t i = 0; i < gen->variable_pool.length; i++) {
    PoolEntry* entry = (PoolEntry*)gen->variable_pool.value.p[i];
    switch (entry->pooled->opcode) {
      case IR_OP(localvar):
      case IR_OP(tempvar):
        VectorAppend(&local_vars, entry);
        break;
      case IR_OP(argument):
        VectorAppend(&local_vars, entry);
        break;
      default: {
        // Static variables are referenced by a symbol instruction.
        IRVariable* var = (IRVariable*)entry->pooled;
        TargetInstruction* inst = GetSymbol(g, NULL, var->symbol);
        entry->pooled->data.ptr = inst;
        break;
      }
    }
  }

  AssignRegisterVars(g, gen, &local_vars,
                     &compiler->current_function->info.function.prototype);
  VectorDestruct(&local_vars);
}

void AARCH64Lower(AARCH64Generator* g, Generator* gen) {
  TrapLower(&gen->func->info.function.symbol->name);
  
  // If the function returns in memory, allocate the struct result
  // register now.
  if (TypeReturnedThroughHiddenPointer(gen->func->next)) {
    g->struct_return_reg = g->num_int_reg_vars++;
    g->struct_return_spill_offset = -24;
    // The hidden x8 result pointer is copied into its dedicated variable
    // register by IR_OP(structreturn).  It only needs an additional stack home
    // when an exception landing pad must reconstruct this function's state
    // after unwinding.
    if (gen->exception_ranges.length != 0) {
      VectorAppend(&g->saved_regs,
                   NewSavedArgumentRegister(AARCH64_XR_REG, AARCH64_FP_REG,
                                            g->struct_return_spill_offset,
                                            /*is_fp=*/false));
    }
  }
  
  IRNode* node = GeneratorFirstInstruction(gen);
  while (node != NULL) {
    LowerIRNode(g, gen, node);
    node = IRNext(node);
  }
  ResolveExceptionRanges(g, gen);

  if (compiler->print_back_end|| compiler->ir_output_file != stdout) {
    AARCH64Print(g, compiler->ir_output_file);
  }
  
  // Build basic blocks for.
  TargetBuildBasicBlocks(&g->base);
  
  if (compiler->print_back_end|| compiler->ir_output_file != stdout) {
    TargetPrintBasicBlocks(&g->base, compiler->ir_output_file);
  }
  
  if (OptLevel2()) {
    // Optimize the code sequence for -O2 and above.
    AARCH64Optimize(g);
  
    if (compiler->print_back_end|| compiler->ir_output_file != stdout) {
      fprintf(compiler->ir_output_file, "\n After AARCH64 optimization\n");
      TargetPrintBasicBlocks(&g->base, compiler->ir_output_file);
    }
  }
  // Allocate registers to the instructions.
  AARCH64AllocateRegisters(&g->register_allocator);
  SetDebugRegisterLocations(g);
}

void AARCH64Print(AARCH64Generator* g, FILE* fp) {
  TargetInstruction* inst = TargetFirstInstruction(&g->base);
  while (inst != NULL) {
    TargetPrintInstruction(inst, AARCH64OpcodeName, fp);
    inst = TargetNext(inst);
  }
}
