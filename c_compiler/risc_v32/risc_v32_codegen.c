//
//  risc_v32_codegen.c
//  c_compiler_library
//
//  Created by David Allison on 2/20/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#include "risc_v32_codegen.h"
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "compiler.h"
#include "debug.h"
#include "member_pointer.h"
#include "symbol.h"
#include "type_core.h"

#include "risc_v32_optimize.h"
#include "risc_v32_emitter.h"
#include "target_basic_block.h"
#include "target_debug_ranges.h"

// RISC-V32 currently uses the 64-bit double representation for long double.
// Keep the source-language distinction, but select double-width instructions
// and floating-point registers for both types.
static bool RV32FpIsDoubleWidth(TypeRecord* type) {
  return TypeUsesFloat64Representation(type);
}

static void LowerVariables(RV32Generator* rv, Generator* gen);
static bool TypeIsWideInt(TypeRecord* t);
static void SetHoldsAddress(RV32Generator* rv, TargetInstruction* inst);

static void Trap() {}
static void TrapLower(String* name) {
  if (StringEqual(name, "CollectActualArguments")) {
    Trap();
  }
}

const char* RV32OpcodeName(int op) {
  RV32Opcode opcode = (RV32Opcode)op;
  switch (opcode) {
    default:
      return TargetOpcodeName(opcode);

    case RV32_OP(mv):
      return "mv";
    case RV32_OP(fmv_s):
      return "fmv.s";
    case RV32_OP(fmv_d):
      return "fmv.d";

    // RV32I instructions.
    case RV32_OP(lui):
      return "lui";
    case RV32_OP(auipc):
      return "auipc";
    case RV32_OP(jal):
      return "jal";
    case RV32_OP(jalr):
      return "jalr";
    case RV32_OP(beq):
      return "beq";
    case RV32_OP(bne):
      return "bne";
    case RV32_OP(blt):
      return "blt";
    case RV32_OP(bge):
      return "bge";
    case RV32_OP(bltu):
      return "bltu";
    case RV32_OP(bgeu):
      return "bgeu";
    case RV32_OP(lb):
      return "lb";
    case RV32_OP(lh):
      return "lh";
    case RV32_OP(lw):
      return "lw";
    case RV32_OP(lbu):
      return "lbu";
    case RV32_OP(lhu):
      return "lhu";
    case RV32_OP(sb):
      return "sb";
    case RV32_OP(sh):
      return "sh";
    case RV32_OP(sw):
      return "sw";
    case RV32_OP(addi):
      return "addi";
    case RV32_OP(slti):
      return "slti";
    case RV32_OP(sltiu):
      return "sltiu";
    case RV32_OP(xori):
      return "xori";
    case RV32_OP(ori):
      return "ori";
    case RV32_OP(andi):
      return "andi";
    case RV32_OP(slli):
      return "slli";
    case RV32_OP(srli):
      return "srli";
    case RV32_OP(srai):
      return "srai";
    case RV32_OP(add):
      return "add";
    case RV32_OP(sub):
      return "sub";
    case RV32_OP(sll):
      return "sll";
    case RV32_OP(slt):
      return "slt";
    case RV32_OP(sltu):
      return "sltu";
    case RV32_OP(xor):
      return "xor";
    case RV32_OP(srl):
      return "srl";
    case RV32_OP(sra):
      return "sra";
    case RV32_OP(or):
      return "or";
    case RV32_OP(and):
      return "and";
    case RV32_OP(fence):
      return "fence";
    case RV32_OP(fence_i):
      return "fence.i";
    case RV32_OP(ecall):
      return "ecall";
    case RV32_OP(ebreak):
      return "ebreak";
    case RV32_OP(csrrw):
      return "csrrw";
    case RV32_OP(csrrs):
      return "csrrs";
    case RV32_OP(csrrc):
      return "csrrc";
    case RV32_OP(csrrwi):
      return "csrrwi";
    case RV32_OP(csrrsi):
      return "csrrsi";
    case RV32_OP(csrrci):
      return "csrrci";

    // RV64I instructions (kept for opcode completeness; not emitted).
    case RV32_OP(lwu):
      return "lwu";
    case RV32_OP(ld):
      return "ld";
    case RV32_OP(sd):
      return "sd";
    case RV32_OP(addiw):
      return "addiw";
    case RV32_OP(slliw):
      return "slliw";
    case RV32_OP(srliw):
      return "srliw";
    case RV32_OP(sraiw):
      return "sraiw";
    case RV32_OP(addw):
      return "addw";
    case RV32_OP(subw):
      return "subw";
    case RV32_OP(sllw):
      return "sllw";
    case RV32_OP(srlw):
      return "srlw";
    case RV32_OP(sraw):
      return "sraw";

    // RV32M instructions.
    case RV32_OP(mul):
      return "mul";
    case RV32_OP(mulh):
      return "mulh";
    case RV32_OP(mulhsu):
      return "mulhsu";
    case RV32_OP(mulhu):
      return "mulhu";
    case RV32_OP(div):
      return "div";
    case RV32_OP(divu):
      return "divu";
    case RV32_OP(rem):
      return "rem";
    case RV32_OP(remu):
      return "remu";

    // RV64M instructions.
    case RV32_OP(mulw):
      return "mulw";
    case RV32_OP(divw):
      return "divw";
    case RV32_OP(divuw):
      return "divuw";
    case RV32_OP(remw):
      return "remw";
    case RV32_OP(remuw):
      return "remuw";

    // RV32F instructions.
    case RV32_OP(flw):
      return "flw";
    case RV32_OP(fsw):
      return "fsw";
    case RV32_OP(fmadd_s):
      return "fmadd.s";
    case RV32_OP(fmsub_s):
      return "fmsub.s";
    case RV32_OP(fnmsub_s):
      return "fnmsub.s";
    case RV32_OP(fnmadd_s):
      return "fnmadd.s";
    case RV32_OP(fadd_s):
      return "fadd.s";
    case RV32_OP(fsub_s):
      return "fsub.s";
    case RV32_OP(fmul_s):
      return "fmul.s";
    case RV32_OP(fdiv_s):
      return "fdiv.s";
    case RV32_OP(fsqrt_s):
      return "fsqrt.s";
    case RV32_OP(fsgnj_s):
      return "fsgnj.s";
    case RV32_OP(fsgnjn_s):
      return "fsgnjn.s";
    case RV32_OP(fsgnjx_s):
      return "fsgnjx.s";
    case RV32_OP(fmin_s):
      return "fmin.s";
    case RV32_OP(fmax_s):
      return "fmax.s";
    case RV32_OP(fcvt_w_s):
      return "fcvt.w.s";
    case RV32_OP(fcvt_wu_s):
      return "fcvt.wu.s";
    case RV32_OP(fmv_x_w):
      return "fmv.x.w";
    case RV32_OP(feq_s):
      return "feq.s";
    case RV32_OP(flt_s):
      return "flt.s";
    case RV32_OP(fle_s):
      return "fle.s";
    case RV32_OP(fclass_s):
      return "fclass.s";
    case RV32_OP(fcvt_s_w):
      return "fcvt.s.w";
    case RV32_OP(fcvt_s_wu):
      return "fcvt.s.wu";
    case RV32_OP(fmv_w_x):
      return "fmv.w.x";

    // RV64F instructions.
    case RV32_OP(fcvt_l_s):
      return "fcvt.l.s";
    case RV32_OP(fcvt_lu_s):
      return "fcvt.lu.s";
    case RV32_OP(fcvt_s_l):
      return "fcvt.s.l";
    case RV32_OP(fcvt_s_lu):
      return "fcvt.s.lu";

    // RV32D instructions.
    case RV32_OP(fld):
      return "fld";
    case RV32_OP(fsd):
      return "fsd";
    case RV32_OP(fmadd_d):
      return "fmadd.d";
    case RV32_OP(fmsub_d):
      return "fmsub.d";
    case RV32_OP(fnmsub_d):
      return "fnmsub.d";
    case RV32_OP(fnmadd_d):
      return "fnmadd.d";
    case RV32_OP(fadd_d):
      return "fadd.d";
    case RV32_OP(fsub_d):
      return "fsub.d";
    case RV32_OP(fmul_d):
      return "fmul.d";
    case RV32_OP(fdiv_d):
      return "fdiv.d";
    case RV32_OP(fsqrt_d):
      return "fsqrt.d";
    case RV32_OP(fsgnj_d):
      return "fsgnj.d";
    case RV32_OP(fsgnjn_d):
      return "fsgnjn.d";
    case RV32_OP(fsgnjx_d):
      return "fsgnjx.d";
    case RV32_OP(fmin_d):
      return "fmin.d";
    case RV32_OP(fmax_d):
      return "fmax.d";
    case RV32_OP(fcvt_s_d):
      return "fcvt.s.d";
    case RV32_OP(fcvt_d_s):
      return "fcvt.d.s";
    case RV32_OP(feq_d):
      return "feq.d";
    case RV32_OP(flt_d):
      return "flt.d";
    case RV32_OP(fle_d):
      return "fle.d";
    case RV32_OP(fclass_d):
      return "fclass.d";
    case RV32_OP(fcvt_w_d):
      return "fcvt.w.d";
    case RV32_OP(fcvt_wu_d):
      return "fcvt.wu.d";
    case RV32_OP(fcvt_d_w):
      return "fcvt.d.w";
    case RV32_OP(fcvt_d_wu):
      return "fcvt.d.wu";

    // RV64D instructions.
    case RV32_OP(fcvt_l_d):
      return "fcvt.l.d";
    case RV32_OP(fcvt_lu_d):
      return "fcvt.lu.d";
    case RV32_OP(fmv_x_d):
      return "fmv.x.d";
    case RV32_OP(fcvt_d_l):
      return "fcvt.d.l";
    case RV32_OP(fcvt_d_lu):
      return "fcvt.d.lu";
    case RV32_OP(fmv_d_x):
      return "fmv.d.x";

    case RV32_OP(nop):
      return "nop";
    case RV32_OP(not):
      return "not";
    case RV32_OP(neg):
      return "neg";
    case RV32_OP(fneg_s):
      return "fneg.s";
    case RV32_OP(fneg_d):
      return "fneg.d";
    case RV32_OP(li):
      return "li";
    case RV32_OP(seqz):
      return "seqz";
    case RV32_OP(snez):
      return "snez";
    case RV32_OP(sltz):
      return "sltz";
    case RV32_OP(sgtz):
      return "sz";
    case RV32_OP(beqz):
      return "beqz";
    case RV32_OP(bnez):
      return "bnez";
    case RV32_OP(j):
      return "j";
    case RV32_OP(jr):
      return "jr";
    case RV32_OP(call):
      return "call";
    case RV32_OP(rcall):
      return "rcall";

    case RV32_OP(callf):
      return "callf";
    case RV32_OP(rcallf):
      return "rcallf";

    case RV32_OP(la):
      return "la";
    case RV32_OP(lla):
      return "lla";
    case RV32_OP(tprel):
      return "tprel";
    case RV32_OP(tlsgd):
      return "tlsgd";
    case RV32_OP(sext_w):
      return "sext.w";

      // Integer argument registers.
    case RV32_OP(a0):
      return "a0";
    case RV32_OP(a1):
      return "a1";
    case RV32_OP(a2):
      return "a2";
    case RV32_OP(a3):
      return "a3";
    case RV32_OP(a4):
      return "a4";
    case RV32_OP(a5):
      return "a5";
    case RV32_OP(a6):
      return "a6";
    case RV32_OP(a7):
      return "a7";

      // Floating point argument registers.
    case RV32_OP(fa0):
      return "fa0";
    case RV32_OP(fa1):
      return "fa1";
    case RV32_OP(fa2):
      return "fa2";
    case RV32_OP(fa3):
      return "fa3";
    case RV32_OP(fa4):
      return "fa4";
    case RV32_OP(fa5):
      return "fa5";
    case RV32_OP(fa6):
      return "fa6";
    case RV32_OP(fa7):
      return "fa7";
 
    case RV32_OP(regarg):
      return "regarg";

    case RV32_OP(nrvoval):
      return "nrvoval";
      
    case RV32_OP(x0):
      return "x0";
    case RV32_OP(t0):
      return "t0";
    case RV32_OP(t1):
      return "t1";
    case RV32_OP(t2):
      return "t2";
    case RV32_OP(spill):
      return "spill";
    case RV32_OP(reload):
      return "reload";
    case RV32_OP(atomic_load):
      return "atomic_load";
    case RV32_OP(atomic_store):
      return "atomic_store";
    case RV32_OP(atomic_fetch_add):
      return "atomic_fetch_add";
    case RV32_OP(atomic_fetch_sub):
      return "atomic_fetch_sub";
    case RV32_OP(atomic_add_fetch):
      return "atomic_add_fetch";
    case RV32_OP(atomic_sub_fetch):
      return "atomic_sub_fetch";
    case RV32_OP(atomic_exchange):
      return "atomic_exchange";
    case RV32_OP(atomic_compare_exchange_bool):
      return "atomic_compare_exchange_bool";
    case RV32_OP(atomic_compare_exchange_val):
      return "atomic_compare_exchange_val";
    case RV32_OP(atomic_compare_exchange_n):
      return "atomic_compare_exchange_n";
    case RV32_OP(atomic_fence):
      return "atomic_fence";
  }
}

bool RV32IsExpression(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(label):
    case RV32_OP(asm):
    case RV32_OP(jal):
    case RV32_OP(jalr):
    case RV32_OP(beq):
    case RV32_OP(bne):
    case RV32_OP(blt):
    case RV32_OP(bge):
    case RV32_OP(bltu):
    case RV32_OP(bgeu):
    case RV32_OP(beqz):
    case RV32_OP(bnez):
    case RV32_OP(j):
    case RV32_OP(jr):
    case RV32_OP(call):
    case RV32_OP(rcall):
    case RV32_OP(callf):
    case RV32_OP(rcallf):
    case RV32_OP(ret):
    case RV32_OP(save):
    case RV32_OP(restore):
//    case RV32_OP(rmov):
//    case RV32_OP(rmovf):
//    case RV32_OP(rmovd):
    case RV32_OP(sb):
    case RV32_OP(sw):
    case RV32_OP(sh):
    case RV32_OP(sd):
    case RV32_OP(fsw):
    case RV32_OP(fsd):
    case RV32_OP(loc):
    case RV32_OP(named_label):
    case RV32_OP(regarg):
    case RV32_OP(nrvoval):
    case RV32_OP(symbol):
    case RV32_OP(spill):
    case RV32_OP(atomic_store):
    case RV32_OP(atomic_fence):
      return false;
    default:
      return !RV32IsFixedRegister(inst) && !RV32IsConst(inst);
  }
}

bool RV32GeneratesOutput(TargetInstruction* inst) {
  if (RV32IsFixedRegister(inst)) {
    return false;
  }
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(ivarreg):
    case RV32_OP(fvarreg):
    case RV32_OP(resulti):
    case RV32_OP(resultf):
    case RV32_OP(resultd):
      return false;
    default:
      return RV32IsExpression(inst) && !RV32IsSymbol(inst) && !RV32IsConst(inst);
  }
}

bool RV32IsLoad(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(lb):
    case RV32_OP(lw):
    case RV32_OP(ld):
    case RV32_OP(lbu):
    case RV32_OP(lwu):
    case RV32_OP(lh):
    case RV32_OP(lhu):
    case RV32_OP(flw):
    case RV32_OP(fld):
      return true;
    default:
      return false;
  }
}

bool RV32IsSignedLoad(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(lb):
    case RV32_OP(lw):
    case RV32_OP(lh):
    case RV32_OP(ld):
      return true;
    default:
      return false;
  }
}

bool RV32IsStore(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(sb):
    case RV32_OP(sw):
    case RV32_OP(sd):
    case RV32_OP(sh):
    case RV32_OP(fsw):
    case RV32_OP(fsd):
      return true;
    default:
      return false;
  }
}

bool RV32IsIntConst(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(const32):
    case RV32_OP(const8):
    case RV32_OP(const16):
    case RV32_OP(const64):
      return true;
    default:
      return false;
  }
}

bool RV32IsConst(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(const32):
    case RV32_OP(const8):
    case RV32_OP(const16):
    case RV32_OP(const64):
    case RV32_OP(constf):
    case RV32_OP(constd):
      return true;
    default:
      return false;
  }
}

bool RV32IsFloatingPoint(TargetInstruction* inst) {
  if ((RV32Opcode)inst->opcode < RV32_OP(flw) || (RV32Opcode)inst->opcode > RV32_OP(fmv_d_x)) {
    return false;
  }
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(fa0):
    case RV32_OP(fa1):
    case RV32_OP(fa2):
    case RV32_OP(fa3):
    case RV32_OP(fa4):
    case RV32_OP(fa5):
    case RV32_OP(fa6):
    case RV32_OP(fa7):
    case RV32_OP(fvarreg):
    case RV32_OP(constf):
    case RV32_OP(constd):
    case RV32_OP(fmv_s):
    case RV32_OP(fmv_d):
//    case RV32_OP(rmovf):
//    case RV32_OP(rmovd):
      return true;
    default:
      return false;
  }
}

bool RV32IsSymbol(TargetInstruction* inst) {
  return (RV32Opcode)((int)inst->opcode == (int)RV32_OP(symbol));
}

bool RV32IsCall(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(call):
    case RV32_OP(rcall):
    case RV32_OP(callf):
    case RV32_OP(rcallf):
       return true;
    default:
      return false;
  }
}

bool RV32IsArgRegister(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(a0):
    case RV32_OP(a1):
    case RV32_OP(a2):
    case RV32_OP(a3):
    case RV32_OP(a4):
    case RV32_OP(a5):
    case RV32_OP(a6):
    case RV32_OP(a7):
    case RV32_OP(fa0):
    case RV32_OP(fa1):
    case RV32_OP(fa2):
    case RV32_OP(fa3):
    case RV32_OP(fa4):
    case RV32_OP(fa5):
    case RV32_OP(fa6):
    case RV32_OP(fa7):
      return true;
    default:
      return false;
  }
}
 
bool RV32IsVarRegister(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
  case RV32_OP(ivarreg):
  case RV32_OP(fvarreg):
      return true;
  default:
    return false;
  }
}

bool RV32IsFixedRegister(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(a0):
    case RV32_OP(a1):
    case RV32_OP(a2):
    case RV32_OP(a3):
    case RV32_OP(a4):
    case RV32_OP(a5):
    case RV32_OP(a6):
    case RV32_OP(a7):
    case RV32_OP(fa0):
    case RV32_OP(fa1):
    case RV32_OP(fa2):
    case RV32_OP(fa3):
    case RV32_OP(fa4):
    case RV32_OP(fa5):
    case RV32_OP(fa6):
    case RV32_OP(fa7):
    case RV32_OP(x0):
    case RV32_OP(t0):
    case RV32_OP(t1):
    case RV32_OP(t2):
    case RV32_OP(fp):

      // Calls always return in a0 or fa0.
    case RV32_OP(call):
    case RV32_OP(rcall):
    case RV32_OP(callf):
    case RV32_OP(rcallf):
      return true;
    default:
      return false;
  }
}

bool RV32IsResult(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
     case RV32_OP(resulti):
      case RV32_OP(resultf):
      case RV32_OP(resultd):
      return true;
    default:
      return false;
  }
}

bool RV32IsBranch(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(j):
    case RV32_OP(jr):
    case RV32_OP(jal):
    case RV32_OP(jalr):
    case RV32_OP(beq):
    case RV32_OP(bne):
    case RV32_OP(blt):
    case RV32_OP(bge):
    case RV32_OP(bltu):
    case RV32_OP(bgeu):
    case  RV32_OP(beqz):
    case  RV32_OP(bnez):
      return true;
    default:
      return false;
  }
}

bool RV32IsConditionalBranch(TargetInstruction* inst) {
  switch ((RV32Opcode)inst->opcode) {
    case RV32_OP(beq):
    case RV32_OP(bne):
    case RV32_OP(blt):
    case RV32_OP(bge):
    case RV32_OP(bltu):
    case RV32_OP(bgeu):
    case  RV32_OP(beqz):
    case  RV32_OP(bnez):
      return true;
    default:
      return false;
  }
}

bool RV32IsSpill(TargetInstruction* inst) {
  return (RV32Opcode)((int)inst->opcode == (int)RV32_OP(spill));
}

bool RV32IsLabel(TargetInstruction* inst) {
  return (RV32Opcode)((int)inst->opcode == (int)RV32_OP(label));
}

bool RV32IsReturn(TargetInstruction* inst) {
  return (RV32Opcode)((int)inst->opcode == (int)RV32_OP(ret));
}

int64_t RV32IntValue(TargetInstruction* inst) {
  if (inst->opcode == (TargetOpcode)RV32_OP(x0)) {
    return 0;
  }
  return ((TargetConstant*)inst)->value.ivalue;
}

// Is the value small enough to be encoded in an immediate field?
bool RV32IsPossibleImmediate(int64_t value) {
  // Check for 12 bit signed immediate.
  if (value < 0) {
    return value >= -2048;
  }
  return value < 2048;
}

TargetInstruction* RV32GetBranchTarget(TargetInstruction* inst) {
  RV32Opcode opcode = (RV32Opcode)inst->opcode;
  switch (opcode) {
    case RV32_OP(j):
    case RV32_OP(jal):
      return inst->operand[0];
    case RV32_OP(bnez):
    case RV32_OP(beqz):
      return inst->operand[1];
    case RV32_OP(beq):
    case RV32_OP(bne):
    case RV32_OP(blt):
    case RV32_OP(bge):
    case RV32_OP(bltu):
    case RV32_OP(bgeu):
      return inst->operand[2];
    default:
      if (inst->operand[2] != NULL) {
        return inst->operand[2];
      }
      return inst->operand[0];
  }
}

bool RV32IsJumpableEntry(TargetInstruction* inst) {
  return inst->opcode == (TargetOpcode)RV32_OP(j);
}

static TargetVirtuals virtuals = {
  .opcode_name = RV32OpcodeName,
  .is_branch = RV32IsBranch,
  .is_call = RV32IsCall,
  .is_return = RV32IsReturn,
  .is_spill = RV32IsSpill,
  .is_label = RV32IsLabel,
  .is_floating_point = RV32IsFloatingPoint,
  .is_conditional_branch = RV32IsConditionalBranch,
  .is_fixed_register = RV32IsFixedRegister,
  .is_const = RV32IsConst,
  .is_symbol = RV32IsSymbol,
  .is_expression = RV32IsExpression,
  .is_table_entry = RV32IsJumpableEntry,
  .get_branch_target = RV32GetBranchTarget,
  .calls_may_stay_in_block = true,
};

void RV32GeneratorInit(RV32Generator* rv, Generator* gen) {
  TargetGeneratorInit(&rv->base, gen, &virtuals);

  rv->num_int_arg_regs = 0;
  rv->num_fp_arg_regs = 0;
  rv->num_int_reg_vars = 0;
  rv->num_fp_reg_vars = 0;
  rv->struct_return_reg = -1;
  rv->zero = NULL;
  rv->tmp = NULL;
  rv->tmp2 = NULL;
  rv->not_leaf = false;
  rv->stages_tail_target = false;
  memset(rv->int_argument_registers, 0, sizeof(rv->int_argument_registers));
  memset(rv->fp_argument_registers, 0, sizeof(rv->fp_argument_registers));
  VectorInit(&rv->var_regs);
  VectorInit(&rv->saved_regs);
  VectorInit(&rv->exception_ranges);
  VectorInit(&rv->exception_typeinfos);

  RV32RegisterAllocatorInit(&rv->register_allocator, rv);
}

RV32Generator* NewRV32Generator(Generator* gen) {
  RV32Generator* rv = malloc(sizeof(RV32Generator));
  RV32GeneratorInit(rv, gen);
  return rv;
}

void RV32GeneratorDestruct(RV32Generator* rv) {
  TargetGeneratorDestruct(&rv->base);
  VectorDestructWithContents(&rv->var_regs, NULL, /*free_element=*/true);
  VectorDestructWithContents(&rv->saved_regs, NULL, /*free_element=*/true);
  VectorDestructWithContents(&rv->exception_ranges, NULL,
                             /*free_element=*/true);
  VectorDestruct(&rv->exception_typeinfos);
  RV32RegisterAllocatorDestruct(&rv->register_allocator);
  
}

static void ResolveExceptionRanges(RV32Generator* rv, Generator* gen) {
  for (size_t i = 0; i < gen->exception_typeinfos.length; i++) {
    VectorAppend(&rv->exception_typeinfos, gen->exception_typeinfos.value.p[i]);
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
    TargetRecordExceptionEdge(&rv->base, try_start, try_end, catch_label);
    RV32ExceptionRange* range = malloc(sizeof(RV32ExceptionRange));
    range->try_start = try_start;
    range->try_end = try_end;
    range->catch_label = catch_label;
    range->catch_typeinfo = ir_range->catch_typeinfo;
    range->is_cleanup = ir_range->is_cleanup;
    VectorAppend(&rv->exception_ranges, range);
  }
  for (size_t i = 0; i < gen->exception_keep_labels.length; i++) {
    IRNode* label = gen->exception_keep_labels.value.p[i];
    TargetInstruction* target_label = label->data.ptr;
    if (target_label != NULL) {
      target_label->flags |= TARGET_INST_KEEP_UNREACHABLE;
    }
  }
}

void RV32GeneratorDelete(RV32Generator* rv) {
  RV32GeneratorDestruct(rv);
  free(rv);
}

static SavedArgumentRegister* NewSavedArgumentRegister(int reg_num,
                                                       int base_reg_num,
                                                       int offset,
                                                       int size,
                                                       bool is_fp) {
  SavedArgumentRegister* reg = malloc(sizeof(SavedArgumentRegister));
  reg->base_reg_num = base_reg_num;
  reg->reg_num = reg_num;
  reg->offset = offset;
  reg->size = size;
  reg->is_fp = is_fp;
  return reg;
}

static COMPILER_UNUSED void SavedArgumentRegisterDelete(SavedArgumentRegister* reg) {
  free(reg);
}

// Some static utility functions that map to generic target functions.
static TargetInstruction* NewInstruction1(RV32Opcode opcode,
                                          TargetInstruction* op1) {
  return TargetNewInstruction1((TargetOpcode)opcode, op1);
}

static TargetInstruction* NewInstruction2(RV32Opcode opcode,
                                          TargetInstruction* op1,
                                          TargetInstruction* op2) {
  return TargetNewInstruction2((TargetOpcode)opcode, op1, op2);
}

static COMPILER_UNUSED TargetInstruction* NewInstruction3(RV32Opcode opcode,
                                          TargetInstruction* op1,
                                          TargetInstruction* op2,
                                          TargetInstruction* op3) {
  return TargetNewInstruction3((TargetOpcode)opcode, op1, op2, op3);
}

static TargetInstruction* Emit(RV32Generator* rv, TargetInstruction* inst) {
  return TargetEmit(&rv->base, inst);
}

static COMPILER_UNUSED TargetInstruction* EmitBefore(RV32Generator* rv, TargetInstruction* inst,
                                     TargetInstruction* pos) {
  return TargetEmitBefore(&rv->base, inst, pos);
}

static COMPILER_UNUSED TargetInstruction* EmitAfter(RV32Generator* rv, TargetInstruction* inst,
                                    TargetInstruction* pos) {
  return TargetEmitAfter(&rv->base, inst, pos);
}

static COMPILER_UNUSED TargetInstruction* EmitConstant(RV32Generator* rv, TargetInstruction* c) {
  return TargetEmitConstant(&rv->base, c);
}

static COMPILER_UNUSED TargetInstruction* EmitSymbol(RV32Generator* rv, TargetInstruction* c) {
  return TargetEmitSymbol(&rv->base, c);
}

static COMPILER_UNUSED TargetInstruction* FramePointer(RV32Generator* rv) {
  return TargetFramePointer(&rv->base);
}

static COMPILER_UNUSED TargetInstruction* StackPointer(RV32Generator* rv) {
  return TargetStackPointer(&rv->base);
}

static TargetInstruction* GetLoweredNode(IRNode* node) {
  return TargetGetLoweredNode(node);
}

static TargetInstruction* SetLoweredNode(IRNode* node,
                                         TargetInstruction* inst) {
  return TargetSetLoweredNode(node, inst);
}

static TargetInstruction* GetIntConstant(RV32Generator* rv, IRNode* node,
                                         TargetType type, int64_t value) {
  return TargetGetIntConstant(&rv->base, node, type, value);
}

static COMPILER_UNUSED TargetInstruction* GetFloatingPointConstant(RV32Generator* rv,
                                                   IRNode* node,
                                                   TargetType type,
                                                   double value) {
  return TargetGetFloatingPointConstant(&rv->base, node, type, value);
}

static TargetInstruction* GetSymbol(RV32Generator* rv, IRNode* node,
                                    Symbol* symbol) {
  return TargetGetSymbol(&rv->base, node, symbol);
}

static TargetInstruction* NewInstruction(RV32Opcode opcode) {
  return TargetNewInstruction((TargetOpcode)opcode);
}

static TargetInstruction* Zero(RV32Generator* rv) {
  if (rv->zero == NULL) {
    rv->zero = Emit(rv, NewInstruction(RV32_OP(x0)));
  }
  return rv->zero;
}

static TargetInstruction* Tmp(RV32Generator* rv) {
  if (rv->tmp == NULL) {
    rv->tmp = Emit(rv, NewInstruction(RV32_OP(t0)));
  }
  return rv->tmp;
}

static COMPILER_UNUSED TargetInstruction* Tmp2(RV32Generator* rv) {
  if (rv->tmp2 == NULL) {
    rv->tmp2 = Emit(rv, NewInstruction(RV32_OP(t2)));
  }
  return rv->tmp2;
}

static TargetInstruction* IntArgumentRegister(RV32Generator* rv, int argnum) {
  if (rv->int_argument_registers[argnum] == NULL) {
    // Allocate instruction for argument register and emit it.  The argument
    // registers have to be contiguous in value from a0..a7.
    rv->int_argument_registers[argnum] =
        EmitSymbol(rv, NewInstruction(RV32_OP(a0) + argnum));
  }
  return rv->int_argument_registers[argnum];
}


static TargetInstruction* FloatingPointArgumentRegister(RV32Generator* rv,
                                                        int argnum) {
  if (rv->fp_argument_registers[argnum] == NULL) {
    // Allocate instruction for argument register and emit it.  The argument
    // registers have to be contiguous in value from a0..a7.
    rv->fp_argument_registers[argnum] =
        EmitSymbol(rv, NewInstruction(RV32_OP(fa0) + argnum));
  }
  return rv->fp_argument_registers[argnum];
}

static TargetInstruction* IntVariableRegister(RV32Generator* rv, int varnum, Symbol* sym) {
  for (size_t i = 0; i < rv->var_regs.length; i++) {
    RegisterVariable* var = rv->var_regs.value.p[i];
    if (!var->is_fp && var->varnum == varnum) {
      return var->inst;
    }
  }
  RegisterVariable* var = malloc(sizeof(RegisterVariable));
  var->varnum = varnum;
  TargetSymbol* inst = malloc(sizeof(TargetSymbol));
  TargetInitInstruction(&inst->base, TARGET_OP(ivarreg));
  inst->symbol = sym;
  var->inst = &inst->base;
  var->is_fp = false;
  var->holds_address = false;
  var->spilled = false;
  var->spill_slot = -1;
  var->split_location = NULL;
  VectorAppend(&rv->var_regs, var);
  return EmitSymbol(rv, var->inst);
}


static TargetInstruction* FloatingPointVariableRegister(RV32Generator* rv, int varnum, Symbol* sym) {
  for (size_t i = 0; i < rv->var_regs.length; i++) {
    RegisterVariable* var = rv->var_regs.value.p[i];
    if (var->is_fp && var->varnum == varnum) {
      return var->inst;
    }
  }
  RegisterVariable* var = malloc(sizeof(RegisterVariable));
  var->varnum = varnum;
  TargetSymbol* inst = malloc(sizeof(TargetSymbol));
  TargetInitInstruction(&inst->base, TARGET_OP(fvarreg));
  inst->symbol = sym;
  var->inst = &inst->base;
  var->is_fp = true;
  var->holds_address = false;
  var->spilled = false;
  var->spill_slot = -1;
  var->split_location = NULL;
  VectorAppend(&rv->var_regs, var);
  return EmitSymbol(rv, var->inst);
}

// Add immediate to the src.  If it fits in 12 bits we can use an addi
// instruction, otherwise load the immediate and use an add instruction.
static TargetInstruction* AddImmediate(RV32Generator* rv, TargetInstruction* src,
                                       int64_t immed) {
  int64_t imm = immed;
  if (immed < 0) {
    imm = -immed;
  }
  TargetInstruction* immed_inst =
      GetIntConstant(rv, NULL, kTargetType32Bit, immed);
  if (imm <= 0x7ff) {
    return Emit(rv, NewInstruction2(RV32_OP(addi), src, immed_inst));
  }
  TargetInstruction* li = Emit(rv, NewInstruction1(RV32_OP(li), immed_inst));
  return Emit(rv, NewInstruction2(RV32_OP(add), src, li));
}

// An instruction that has not been emitted yet will follow everything that has.
static bool NothingEmittedAfter(RV32Generator* rv, TargetInstruction* inst) {
  TargetInstruction* last = TargetLastInstruction(&rv->base);
  if (TargetNext(inst) == NULL && TargetPrev(inst) == NULL && last != inst) {
    return true;
  }
  for (; last != NULL; last = TargetPrev(last)) {
    if (last == inst) {
      return true;
    }
    if ((RV32Opcode)last->opcode != RV32_OP(loc)) {
      return false;
    }
  }
  return false;
}

static TargetInstruction* SetDestOrMove(RV32Generator* rv,
                                        TargetInstruction* from,
                                        TargetInstruction* to,
                                        RV32Opcode mov_opcode) {
  // The stack and frame pointer pseudos denote fixed architectural registers.
  // Coalescing one directly into an ABI argument destination changes the
  // pseudo's physical register instead of moving its value (notably when a
  // large aggregate copy passes sp to memcpy).
  RV32Opcode from_opcode = (RV32Opcode)from->opcode;
  bool fixed_pointer =
      from_opcode == RV32_OP(sp) || from_opcode == RV32_OP(fp);
  // Retargeting an earlier instruction would occupy |to| across everything
  // emitted since, which the allocator still treats as free to use it.
  bool can_set_dest =
      !fixed_pointer && from->dest == NULL && RV32GeneratesOutput(from) &&
      NothingEmittedAfter(rv, from);

  if (can_set_dest) {
    TargetSetDest(from, to);
    return from;
  }
  TargetInstruction* move = Emit(rv, NewInstruction1(mov_opcode, from));
  move->dest = to;
  return to;
}

static TargetInstruction* AddValue(RV32Generator* rv, TargetInstruction* src,
                                   TargetInstruction* value) {
  if (TargetIsConst(value)) {
    return AddImmediate(rv, src, TargetIntValue(value));
  }

  if (((int)value->opcode == (int)RV32_OP(x0))) {
    return src;
  }
  return Emit(rv, NewInstruction2(RV32_OP(add), src, value));
}

// Calculate the offset from the frame pointer to a local variable in the stack.
static int LocalVariableOffset(RV32Generator* rv, int32_t var_offset) {
  return var_offset - rv->base.stack_frame_size -
      RV32_STACK_FRAME_HEADER_SIZE;
}

static TargetInstruction* PagedOffsetFrom(RV32Generator* rv, TargetInstruction* src,
                                          int32_t offset, int32_t* page_offset) {
  // Offset is not in range.  Need to calculate an offset in a register.
  //
  // We calculate a page offset.  The addi instruction
  // has a 12 bit signed immediate that can be added to an offset
  // calculated from the src.
  int page;
  if (offset < 0) {
    page = -(-offset & ~0x7ff);
  } else {
    page = offset & ~0x7ff;
  }
  // Do not cache this calculation globally.  The source is not necessarily the
  // frame pointer, and a calculation emitted in one control-flow branch may not
  // dominate a later use.  Keeping one page value live across a large function
  // also forces every unrelated block to preserve or spill it.
  TargetInstruction* page_inst = AddImmediate(rv, src, page);
  *page_offset = offset - page;
  return page_inst;
}

// Returns either an integer constant or an instruction to calculate an
// offset from the src.
static TargetInstruction* OffsetFrom(RV32Generator* rv, TargetInstruction* src,
                                     int32_t offset) {
  bool offset_in_range = RV32IsPossibleImmediate(offset);
  if (offset_in_range) {
    return AddImmediate(rv, src, offset);
  }
  int page_offset;
  TargetInstruction* page_inst = PagedOffsetFrom(rv, src, offset, &page_offset);
  if (page_offset == 0) {
    return page_inst;
  }
  return AddImmediate(rv, page_inst, page_offset);
}

static TargetInstruction* LoadImmediate(RV32Generator* rv, RV32Opcode opcode,
                                          TargetInstruction* base, int32_t offset) {
  if (RV32IsPossibleImmediate(offset)) {
    return Emit(rv, NewInstruction2(opcode, base,
                                    GetIntConstant(rv, NULL, kTargetType32Bit, offset)));
  }
  int32_t page_offset;
  TargetInstruction* page_inst = PagedOffsetFrom(rv, base, offset, &page_offset);
  return Emit(rv, NewInstruction2(opcode, page_inst,
                                  GetIntConstant(rv, NULL, kTargetType32Bit, page_offset)));

}

static TargetInstruction* StoreImmediate(RV32Generator* rv, RV32Opcode opcode,
                                         TargetInstruction* value, TargetInstruction* base, int32_t offset) {
  if (RV32IsPossibleImmediate(offset)) {
    return Emit(rv, NewInstruction3(opcode, value, base,
                                    GetIntConstant(rv, NULL, kTargetType32Bit, offset)));
  }
  int32_t page_offset;
  TargetInstruction* page_inst = PagedOffsetFrom(rv, base, offset, &page_offset);
  return Emit(rv, NewInstruction3(opcode, value, page_inst,
                                  GetIntConstant(rv, NULL, kTargetType32Bit, page_offset)));

}

static TargetInstruction* Memcpy(RV32Generator* rv, TargetInstruction* dest_addr,
                                 TargetInstruction* src_addr, int length,
                                 int src_offset, int dest_offset, bool count_as_call) {
  if (length <= 40) {
    // Length is short, copy using sequence of ld/sd and lb/sb instructions.
    int num_bytes = length & 3;
    int num_words = length >> 2;
    TargetInstruction* result = NULL;
    for (int i = 0; i < num_words; i++, src_offset += 4, dest_offset += 4) {
      TargetInstruction* load = LoadImmediate(rv, RV32_OP(lw), src_addr, src_offset);
      result = StoreImmediate(rv, RV32_OP(sw), load, dest_addr, dest_offset);
    }
    for (int i = 0; i < num_bytes; i++, src_offset += 1, dest_offset += 1) {
      TargetInstruction* load = LoadImmediate(rv, RV32_OP(lb), src_addr, src_offset);
      result = StoreImmediate(rv, RV32_OP(sb), load, dest_addr, dest_offset);
    }
    if (count_as_call) {
      rv->base.num_calls--;
    }
    return result;
  }
  // TODO: generate a loop for intermediate lengths?

  // Length in a2.
  TargetInstruction* size = Emit(
      rv, NewInstruction1(RV32_OP(li),
                          GetIntConstant(rv, NULL, kTargetType32Bit, length)));
  TargetInstruction* arg2 = SetDestOrMove(rv, size, IntArgumentRegister(rv, 2),
                                           RV32_OP(mv));
  //TargetInstruction* arg2 =
  //    Emit(rv, NewInstruction2(RV32_OP(rmov), IntArgumentRegister(rv, 2), size));

  // Source in a1.
  if (src_offset != 0) {
    src_addr = OffsetFrom(rv, src_addr, src_offset);
  }
  TargetInstruction* arg1 = SetDestOrMove(rv, src_addr, IntArgumentRegister(rv, 1),
                                           RV32_OP(mv));
      //Emit(
      //rv, NewInstruction2(RV32_OP(rmov), IntArgumentRegister(rv, 1), src_addr));

  // Dest in a0.
  if (dest_offset != 0) {
    dest_addr = OffsetFrom(rv, dest_addr, dest_offset);
  }
  TargetInstruction* arg0 = SetDestOrMove(rv, dest_addr, IntArgumentRegister(rv, 0),
                                          RV32_OP(mv));
      //Emit(
      //rv, NewInstruction2(RV32_OP(rmov), IntArgumentRegister(rv, 0), dest_addr));

  // We need to keep the arguments alive until the point of the call.  This
  // is done using a RV32_OP(regarg) instruction sequence.  See BuildArgList for
  // details on the regarg instruction.
  TargetInstruction* regarg =
      Emit(rv, NewInstruction2(RV32_OP(regarg), NULL, arg2));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg1));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg0));

  TargetInstruction* memcpy = GetSymbol(rv, NULL, rv->base.memcpy);
  return Emit(rv, NewInstruction2(RV32_OP(call), memcpy, regarg));
}

static TargetInstruction* Memzero(RV32Generator* rv, TargetInstruction* dest_addr,
                                  int length, int offset) {
  if (length <= 40) {
    // Length is short, copy using sequence of ld/sd and lb/sb instructions.
    int num_bytes = length & 3;
    int num_words = length >> 2;
    TargetInstruction* result = NULL;
    for (int i = 0; i < num_words; i++, offset += 4) {
      result = StoreImmediate(rv, RV32_OP(sw), Zero(rv), dest_addr, offset);
    }
    for (int i = 0; i < num_bytes; i++, offset += 1) {
      result = StoreImmediate(rv, RV32_OP(sb), Zero(rv), dest_addr, offset);
    }
    rv->base.num_calls--;
    return result;
  }

  // Third parameter to memset is the length.
  TargetInstruction* size = Emit(
      rv, NewInstruction1(RV32_OP(li),
                          GetIntConstant(rv, NULL, kTargetType32Bit, length)));
  TargetInstruction* arg2 = SetDestOrMove(rv, size, IntArgumentRegister(rv, 2), RV32_OP(mv));
  //TargetInstruction* arg2 =
  //    Emit(rv, NewInstruction2(RV32_OP(rmov), IntArgumentRegister(rv, 2), size));

  // Second arg is zero.
  TargetInstruction* arg1 = Emit(
      rv, NewInstruction1(RV32_OP(mv), Zero(rv)));
  arg1->dest = IntArgumentRegister(rv, 1);

  // First arg is the address.
  if (offset != 0) {
    dest_addr = OffsetFrom(rv, dest_addr, offset);
  }
  TargetInstruction* arg0 = SetDestOrMove(rv, dest_addr, IntArgumentRegister(rv, 0), RV32_OP(mv));
  //TargetInstruction* arg0 = Emit(
  //    rv, NewInstruction2(RV32_OP(rmov), IntArgumentRegister(rv, 0), dest_addr));

  // We need to keep the arguments alive until the point of the call.  This
  // is done using a RV32_OP(regarg) instruction sequence.  See BuildArgList for
  // details on the regarg instruction.
  TargetInstruction* regarg =
      Emit(rv, NewInstruction2(RV32_OP(regarg), NULL, arg2));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg1));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg0));

  TargetInstruction* memset = GetSymbol(rv, NULL, rv->base.memset);
  return Emit(rv, NewInstruction2(RV32_OP(call), memset, regarg));
}

static RV32Opcode IR2RV(IROpcode op) {
  switch (op) {
    case IR_OP(addi):
      return RV32_OP(add);
    case IR_OP(addf):
      return RV32_OP(fadd_s);
    case IR_OP(addd):
      return RV32_OP(fadd_d);
    case IR_OP(adda):
      return RV32_OP(add);

    case IR_OP(subi):
      return RV32_OP(sub);
    case IR_OP(subf):
      return RV32_OP(fsub_s);
    case IR_OP(subd):
      return RV32_OP(fsub_d);
    case IR_OP(suba):
      return RV32_OP(sub);

    case IR_OP(muli):
      return RV32_OP(mul);
    case IR_OP(mulf):
      return RV32_OP(fmul_s);
    case IR_OP(muld):
      return RV32_OP(fmul_d);

    case IR_OP(divi):
      return RV32_OP(div);
    case IR_OP(divf):
      return RV32_OP(fdiv_s);
    case IR_OP(divd):
      return RV32_OP(fdiv_d);

    case IR_OP(modi):
      return RV32_OP(rem);

    case IR_OP(lsri):
      return RV32_OP(srl);
    case IR_OP(asri):
      return RV32_OP(sra);
    case IR_OP(lsli):
      return RV32_OP(sll);

    case IR_OP(ori):
      return RV32_OP(or);
    case IR_OP(andi):
      return RV32_OP(and);
    case IR_OP(xori):
      return RV32_OP(xor);

    case IR_OP(noti):
    case IR_OP(nota):
      return RV32_OP(seqz);
    case IR_OP(onescomp):
      return RV32_OP(not);
    case IR_OP(negi):
      return RV32_OP(neg);
    case IR_OP(negf):
      return RV32_OP(fneg_s);
    case IR_OP(negd):
      return RV32_OP(fneg_d);

    case IR_OP(i2f):
      return RV32_OP(fcvt_s_w);
    case IR_OP(i2d):
      return RV32_OP(fcvt_d_w);
    case IR_OP(f2d):
      return RV32_OP(fcvt_d_s);
    case IR_OP(d2f):
      return RV32_OP(fcvt_s_d);
    case IR_OP(f2i):
      return RV32_OP(fcvt_w_s);
    case IR_OP(d2i):
      return RV32_OP(fcvt_w_d);

    case IR_OP(movi):
      return RV32_OP(mv);
    case IR_OP(movf):
      return RV32_OP(fmv_s);
    case IR_OP(movd):
      return RV32_OP(fmv_d);
    case IR_OP(mova):
      return RV32_OP(mv);
//    case IR_OP(rmovi):
//      return RV32_OP(rmov);
//    case IR_OP(rmovf):
//      return RV32_OP(rmovf);
//    case IR_OP(rmovd):
//      return RV32_OP(rmovd);
//    case IR_OP(rmova):
//      return RV32_OP(rmov);
    case IR_OP(tmp):
      return RV32_OP(tmp);
    default:
      assert(false);
      return 0;
  }
}

static int MaxIntRegisterVariables(RV32Generator* rv) {
  (void)rv;
  return INT_MAX;
}

static int MaxFpRegisterVariables(RV32Generator* rv) {
  (void)rv;
  return INT_MAX;
}

static bool UseRegisterForVariable(RV32Generator* rv, IRNode* var_node) {
  if (OptLevel0()) {
    // When not optimizing, all variables are on the stack.
    return false;
  }
  // A volatile object has to be read and written where the source says it is,
  // so it needs storage to be read from and written to.
  IRVariable* var = (IRVariable*)var_node;
  if (TypeIsVolatile(var->symbol->type)) {
    return false;
  }
  // 64-bit integers occupy a register pair and are always homed on the stack.
  if (TypeIsWideInt(var_node->type)) {
    return false;
  }

  // Can't use a register if its address has been taken.
  if (var->symbol->flags.address_taken) {
    return false;
  }

  // No references?  No point in putting it in a register.
  if (var->base.outputs.length == 0) {
    return false;
  }

  // Register variables are assigned to a fixed pool of dedicated registers.
  // If we run out, keep the variable on the stack.
  if (TypeUsesHardwareFloatRegister(var_node->type)) {
    return rv->num_fp_reg_vars < MaxFpRegisterVariables(rv);
  }
  return rv->num_int_reg_vars < MaxIntRegisterVariables(rv);
}

// Static varaibles have an address calculated by the linker so at this
// point they are unknown.  We need to load their address into a register.  This
// is done using a la or lla pseudo-instruction.
static TargetInstruction* LoadStaticVariableAddress(RV32Generator* rv,
                                                    IRNode* node) {
  IRVariable* var = (IRVariable*)node;
  // A local variable is loaded usng the lla instruction and globals
  // are loaded using la.  The difference is in PIC code lla will
  // not use the GOT for the relocation.
  RV32Opcode opcode = var->symbol->flags.is_local ? RV32_OP(lla) : RV32_OP(la);
  // The lowered value may have been redirected to an argument register by a
  // prior call. Address materialization must continue to reference the static
  // variable's symbol, not that transient register.
  return Emit(rv, NewInstruction1(opcode, GetSymbol(rv, NULL, var->symbol)));
}

static struct {
  bool (*type_func)(TypeRecord*);
  RV32Opcode load;
} load_opcodes[] = {
    {TypeIsInt, RV32_OP(lw)},
    {TypeIsShort, RV32_OP(lh)},
    {TypeIsChar8, RV32_OP(lbu)},
    {TypeIsChar, RV32_OP(lb)},
    {TypeIsLong, RV32_OP(lw)},
    {TypeIsLongLong, RV32_OP(lw)},
    {TypeIsUnsignedInt, RV32_OP(lw)},
    {TypeIsUnsignedShort, RV32_OP(lhu)},
    {TypeIsUnsignedChar, RV32_OP(lbu)},
    {TypeUsesFloat32Representation, RV32_OP(flw)},
    {RV32FpIsDoubleWidth, RV32_OP(fld)},
    {TypeIsBool, RV32_OP(lb)},
    {TypeIsPointerOrArray, RV32_OP(lw)},
    {TypeIsFunction, RV32_OP(lw)},
    {NULL, 0},
};

static TargetInstruction* FinishWithDest(RV32Generator* rv, IRNode* node,
                                         TargetInstruction* result,
                                         RV32Opcode mov_opcode);

static COMPILER_UNUSED TargetInstruction* LoadVariableValue(RV32Generator* rv, IRNode* node,
                                            TargetInstruction* addr,
                                            TargetInstruction* offset) {
  RV32Opcode opcode = RV32_OP(lw);
  for (size_t i = 0; load_opcodes[i].type_func != NULL; i++) {
    if (load_opcodes[i].type_func(node->type)) {
      opcode = load_opcodes[i].load;
      break;
    }
  }
  assert(opcode != 0);
  return Emit(rv, NewInstruction2(opcode, addr, offset));
}

static TargetInstruction* TlsGetAddrCall(RV32Generator* rv, IRNode* node) {
  IRVariable* variable = (IRVariable*)node;
  TargetInstruction* symbol = GetSymbol(rv, node, variable->symbol);
  TargetInstruction* index =
      Emit(rv, NewInstruction1(RV32_OP(tlsgd), symbol));
  rv->not_leaf = true;
  rv->base.num_calls++;
  TargetInstruction* arg0 =
      SetDestOrMove(rv, index, IntArgumentRegister(rv, 0), RV32_OP(mv));
  TargetInstruction* regarg =
      Emit(rv, NewInstruction2(RV32_OP(regarg), NULL, arg0));
  TargetInstruction* fn = GetSymbol(rv, NULL, rv->base.__tls_get_addr);
  return Emit(rv, NewInstruction2(RV32_OP(call), fn, regarg));
}

static TargetInstruction* GetTlsVariableAddress(RV32Generator* rv,
                                                IRNode* node) {
  if (compiler->tls_model != TLS(local_exec)) {
    return TlsGetAddrCall(rv, node);
  }
  IRVariable* variable = (IRVariable*)node;
  TargetInstruction* symbol = GetSymbol(rv, node, variable->symbol);
  return Emit(rv, NewInstruction1(RV32_OP(tprel), symbol));
}

static TargetInstruction* MaterializeDoubleConstantBits(RV32Generator* rv,
                                                        uint64_t bits) {
  TargetInstruction* lo = Emit(rv, NewInstruction1(
      RV32_OP(li), GetIntConstant(rv, NULL, kTargetType32Bit,
                                  (int32_t)(uint32_t)bits)));
  TargetInstruction* hi = Emit(rv, NewInstruction1(
      RV32_OP(li), GetIntConstant(rv, NULL, kTargetType32Bit,
                                  (int32_t)(uint32_t)(bits >> 32))));
  TargetInstruction* newsp = AddImmediate(rv, StackPointer(rv), -16);
  TargetSetDest(newsp, StackPointer(rv));
  Emit(rv, NewInstruction3(
               RV32_OP(sw), lo, StackPointer(rv),
               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  Emit(rv, NewInstruction3(
               RV32_OP(sw), hi, StackPointer(rv),
               GetIntConstant(rv, NULL, kTargetType32Bit, 4)));
  TargetInstruction* result = Emit(rv, NewInstruction2(
      RV32_OP(fld), StackPointer(rv),
      GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  TargetInstruction* restore = AddImmediate(rv, StackPointer(rv), 16);
  TargetSetDest(restore, StackPointer(rv));
  TargetAddUser(result, restore);
  return result;
}

// Materialize a value into a register.  This loads a constant into a register
// or returns the instruction associated with the node if it's
// already in a register.
static TargetInstruction* Materialize(RV32Generator* rv, IRNode* node) {
  if (IRIsThreadVariable(node)) {
    return GetTlsVariableAddress(rv, node);
  }
  if (IRIsConst(node)) {
    switch (node->opcode) {
      case IR_OP(const8):
      case IR_OP(const16):
      case IR_OP(const32):
      case IR_OP(const64):
      case IR_OP(consta):
        if (IRIsZero(node)) {
          // RISC-V32 has an explicit zero register (x0).  If we are loading
          // the constant zero, just move it into the destination.
          //return Emit(rv, NewInstruction1(RV32_OP(mv), Zero(rv)));
          return Zero(rv);
        } else {
          return Emit(rv, NewInstruction1(RV32_OP(li), GetLoweredNode(node)));
        }
      case IR_OP(constf): {
        // The constant's fvalue field is always in double precision.
        double dvalue = ((IRConstant*)node)->value.fvalue;

        // Convert to single precision.
        float fvalue = (float)dvalue;
        int32_t bits = *(int32_t*)(&fvalue);
        TargetInstruction* c;
        if (bits == 0) {
          c = Zero(rv);
        } else {
          c = Emit(rv, NewInstruction1(
                           RV32_OP(li),
                           GetIntConstant(rv, NULL, kTargetType32Bit, bits)));
        }
        return Emit(rv, NewInstruction1(RV32_OP(fmv_w_x), c));
      }
      case IR_OP(constd): {
        double value = ((IRConstant*)node)->value.fvalue;
        uint64_t bits;
        memcpy(&bits, &value, sizeof(bits));
        return MaterializeDoubleConstantBits(rv, bits);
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
      if (RV32_IS_REG_VAR(var_offset)) {
        // Variable is in a register.
        int var_num = var_offset & ~RV32_REG_VAR;
        if (TypeUsesHardwareFloatRegister(node->type)) {
          return FloatingPointVariableRegister(rv, var_num, var->symbol);
        } else {
          return IntVariableRegister(rv, var_num, var->symbol);
        }
      }

      // Auto variable is in the stack frame.  These are accessed through
      // the frame pointer with a negative offset.
      TargetInstruction* addr = FramePointer(rv);
      return OffsetFrom(rv, addr, LocalVariableOffset(rv, var_offset));
    }
  } else if (IRIsArgument(node)) {
    // TODO: structs passed by reference.
    int32_t var_offset = node->data.ivalue;
    if (RV32_IS_REG_VAR(var_offset)) {
      // Argument is in a register.
      IRVariable* var = (IRVariable*)node;
      int var_num = var_offset & ~RV32_REG_VAR;
      if (TypeUsesHardwareFloatRegister(node->type)) {
        return FloatingPointVariableRegister(rv, var_num, var->symbol);
      } else {
        return IntVariableRegister(rv, var_num, var->symbol);
      }
    } else {
      // Argument is on the stack.
      TargetInstruction* addr = FramePointer(rv);
      int32_t var_offset = node->data.ivalue;
      return OffsetFrom(rv, addr, var_offset);
    }
  } else if (IRIsStaticVariable(node)) {
    // The address of static variables need to be moved into a register.

    return LoadStaticVariableAddress(rv, node);
  }

  // Node is not a variable, is must be an already-lowered expression.
  return GetLoweredNode(node);
}

static TargetInstruction* MaterializeIntConstantToTmp(RV32Generator* rv,
                                                      IRConstant* constant) {
  return Emit(
      rv, NewInstruction1(
              RV32_OP(li),
              GetIntConstant(rv, NULL, kTargetType64Bit, constant->value.ivalue)));
}

static void ApplyFixups(RV32Generator* rv, IRNode* label_node) {
  TargetApplyFixups(&rv->base, label_node);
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
// While each RISC-V32 processor is different, let's assume that the multiplier
// can do 8 bits at a time.  Since this is a 64 bit processor, that's
// 8 cycles to multiply two 64 bit numbers.  Each 1-bit in the constant
// causes the emission of a shift instruction and these need to be added
// together.  Therefore the number of instructions for a n bits is
// n + (n - 1) = 2n-1.  However for bit 0 we don't do the shift but instead
// use the input value directly.
//
// Let's assume that both a slli and an add instruction take 1 cycle.
static TargetInstruction* MultiplyByConstant(RV32Generator* rv,
                               IRNode* variable,
                               IRConstant* constant) {
  int64_t value = constant->value.ivalue;
  int numbits = PopulationCount(value);
  int num_cycles = numbits * 2 - 1;
  if ((value & 1) == 1) {
    // If the bottom bit is 1 we can subtract one instruction.
    num_cycles--;
  }
  const int kMaxCycles = 8;
  if (num_cycles > kMaxCycles) {
    return NULL;
  }
 
  TargetInstruction* left = NULL;   // Current left instruction.
  TargetInstruction* right = NULL;  // Current right instruction.
  TargetInstruction* input = GetLoweredNode(variable);
  
  int bitpos = 0;
  while (value != 0) {
    if ((value & 1) == 1) {
      // Build a shift by the bitpos.
      TargetInstruction* inst;
      if (bitpos == 0) {
        inst = input;     // Bit 0, use input directly.
      } else {
        // Shift left by the bitpos.
       inst =
           Emit(rv, NewInstruction2(RV32_OP(slli), input,
                           GetIntConstant(rv, NULL, kTargetType32Bit, bitpos)));
      }
      if (left == NULL) {
        left = inst;
      } else if (right == NULL) {
        right = inst;
      }
      if (left != NULL && right != NULL) {
        // Add left and right together.
        inst = Emit(rv, NewInstruction2(RV32_OP(add), left, right));
        
        // Left is now the result of the add.  Right is empty.
        left = inst;
        right = NULL;
      }
    }
    bitpos++;
    value >>= 1;
  }
  return left;
}


static bool TypeIsWideInt(TypeRecord* t);
static bool NodeIsWideInt(IRNode* node);
static TargetInstruction* LowerWideExpression(RV32Generator* rv, IRNode* node);
static TargetInstruction* LowerWideLoad(RV32Generator* rv, IRNode* node);
static TargetInstruction* LowerWideStore(RV32Generator* rv, IRNode* node);
static void MaterializeWide(RV32Generator* rv, IRNode* node,
                            TargetInstruction** lo, TargetInstruction** hi);
static TargetInstruction* LowerWideIntToFP(RV32Generator* rv, IRNode* node);
static TargetInstruction* LowerFPToWideInt(RV32Generator* rv, IRNode* node);

static TargetInstruction* LowerExpression(RV32Generator* rv, IRNode* node) {
  // If we have already lowered the IR node, return it.
  if (node->data.ptr != NULL) {
    return node->data.ptr;
  }
  RV32Opcode opcode = IR2RV(node->opcode);
  if ((node->opcode == IR_OP(i2f) || node->opcode == IR_OP(i2d)) &&
      TypeIsUnsigned(((IRNode*)node->inputs.value.p[0])->type)) {
    opcode = node->opcode == IR_OP(i2f) ? RV32_OP(fcvt_s_wu)
                                        : RV32_OP(fcvt_d_wu);
  } else if ((node->opcode == IR_OP(f2i) || node->opcode == IR_OP(d2i)) &&
             TypeIsUnsigned(node->type)) {
    opcode = node->opcode == IR_OP(f2i) ? RV32_OP(fcvt_wu_s)
                                        : RV32_OP(fcvt_wu_d);
  }
  if (node->opcode == IR_OP(tmp) && TypeIsWideInt(node->type)) {
    TargetInstruction* marker = Emit(rv, NewInstruction(RV32_OP(tmp)));
    return SetLoweredNode(node, marker);
  }
  if ((node->opcode == IR_OP(i2f) || node->opcode == IR_OP(i2d)) &&
      NodeIsWideInt(node->inputs.value.p[0])) {
    return LowerWideIntToFP(rv, node);
  }
  if ((node->opcode == IR_OP(f2i) || node->opcode == IR_OP(d2i)) &&
      NodeIsWideInt(node)) {
    return LowerFPToWideInt(rv, node);
  }
  if (NodeIsWideInt(node)) {
    switch (node->opcode) {
      case IR_OP(const64):
      case IR_OP(consta):
      case IR_OP(addi):
      case IR_OP(subi):
      case IR_OP(andi):
      case IR_OP(ori):
      case IR_OP(xori):
      case IR_OP(onescomp):
      case IR_OP(negi):
      case IR_OP(lsli):
      case IR_OP(lsri):
      case IR_OP(asri):
      case IR_OP(movi):
      case IR_OP(muli):
      case IR_OP(divi):
      case IR_OP(modi):
        return LowerWideExpression(rv, node);
      default:
        break;
    }
  }
  assert(node->inputs.length <= 2);
  TargetInstruction* inst = NULL;
  bool ref_counts_ok =
      false;  // True if we don't need to update operand ref counts.
                
  // Do some strength reduction if we can.
  switch (opcode) {
    default:
      // All others are handled below.
      break;
    case RV32_OP(add): {
      // We have an add with constant instruction.  Use it if we can.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op1) && IRIsConst(op2)) {
        // Both constant, multiply don't replace.
        break;
      }
      // Adds are commutative so we can have a const as first or
      // second operand.
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        if (RV32IsPossibleImmediate(c)) {
          inst = (TargetInstruction*)NewInstruction(RV32_OP(addi));
          inst->operand[0] = Materialize(rv, op1);
          inst->operand[1] = GetLoweredNode(op2);
        }
      } else if (IRIsConst(op1)) {
        int64_t c = ((IRConstant*)op1)->value.ivalue;
        if (RV32IsPossibleImmediate(c)) {
          inst = (TargetInstruction*)NewInstruction(RV32_OP(addi));
          inst->operand[0] = Materialize(rv, op2);
          inst->operand[1] = GetLoweredNode(op1);
        }
      }
      break;
    }

    case RV32_OP(sub): {
      // A subtract immediate can be done using an addi with the negative of the
      // immediate.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        if (RV32IsPossibleImmediate(c)) {
          inst = (TargetInstruction*)NewInstruction(RV32_OP(addi));
          inst->operand[0] = Materialize(rv, op1);
          inst->operand[1] = GetIntConstant(rv, NULL, kTargetType32Bit, -c);
        }
      }
    }
      break;
    case RV32_OP(sll):
    case RV32_OP(srl):
    case RV32_OP(sra): {
      // There are constant shift operations.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        // TODO: what about a shift out of range?
        if (c == 0) {
          // A shift of 0 is a mv.
          inst = NewInstruction(RV32_OP(mv));
          inst->operand[0] = Materialize(rv, op1);
        } else {
          switch (opcode) {
            case RV32_OP(sll):
              // TODO: slliw?
              opcode = RV32_OP(slli);
              break;
            case RV32_OP(srl):
              opcode = RV32_OP(srli);
              break;
            case RV32_OP(sra):
              opcode = RV32_OP(srai);
              break;
            default:
              break;
          }
          inst = (TargetInstruction*)NewInstruction(opcode);
          inst->operand[0] = Materialize(rv, op1);
          inst->operand[1] = GetLoweredNode(op2);
        }
      }
      break;
    }
    case RV32_OP(mul): {
      // If we are multiplying by a constant we can use shifts and
      // adds.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op1) || IRIsConst(op2)) {
        if (IRIsConst(op1) && IRIsConst(op2)) {
          break;
        }
        // One is constant, put it on the right of the slli instruction.
        if (IRIsConst(op1)) {
          int64_t c = ((IRConstant*)op1)->value.ivalue;
          if (c == 0) {
            // Multiply by zero is zero
            inst = Zero(rv);
          } else if (c == 1) {
            // Multiply by 1 is a mv.
            inst = NewInstruction(RV32_OP(mv));
            inst->operand[0] = Materialize(rv, op2);
          } else {
            inst = MultiplyByConstant(rv, op2, (IRConstant*)op1);
            if (inst == NULL) {
              break;
            }
            ref_counts_ok = true;
          }
        } else {
          int64_t c = ((IRConstant*)op2)->value.ivalue;
          if (c == 0) {
            // Multiply by zero is zero
            inst = Zero(rv);
          } else if (c == 1) {
            // Multiply by 1 is a mv.
            inst = NewInstruction(RV32_OP(mv));
            inst->operand[0] = Materialize(rv, op1);
          } else {
            inst = MultiplyByConstant(rv, op1, (IRConstant*)op2);
            if (inst == NULL) {
              break;
            }
            ref_counts_ok = true;
          }
        }
      }
      break;
    }
    case RV32_OP(div): {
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
          inst = NewInstruction(RV32_OP(mv));
          inst->operand[0] = Materialize(rv, op1);
        } else if (TypeIsUnsigned(node->type) && IsPowerOf2(c) && c < 64) {
          // An arithmetic shift would round a negative dividend toward
          // negative infinity rather than zero, so only unsigned division
          // becomes a shift.
          c = Log2(c);
          inst =
              NewInstruction2(RV32_OP(srli), Materialize(rv, op1),
                              GetIntConstant(rv, NULL, kTargetType32Bit, c));
          ref_counts_ok = true;
        }
      }

      break;
    }

    case RV32_OP(rem): {
      // If we are moding an unsigned value by a constant power of 2 we can use
      // an AND. Signed modulo needs truncation toward zero, so keep rem.
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        // TODO: can we give an error on division by zero here?
        if (TypeIsUnsigned(node->type) && IsPowerOf2(c) && c < 64) {
          int64_t mask = c - 1;
          inst =
                 NewInstruction2(RV32_OP(andi), Materialize(rv, op1),
                                 GetIntConstant(rv, NULL, kTargetType32Bit, mask));
          ref_counts_ok = true;
        }
      }
      break;
    }
      
    case RV32_OP(and): {
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        if (c == 0) {
          // Anding with zero is zero.
          inst = Zero(rv);
        } else if (RV32IsPossibleImmediate(c)) {
          inst = (TargetInstruction*)NewInstruction(RV32_OP(andi));
          inst->operand[0] = Materialize(rv, op1);
          inst->operand[1] = GetLoweredNode(op2);
        } else {
          inst = NewInstruction2(RV32_OP(and), Materialize(rv, op1),
                                 MaterializeIntConstantToTmp(rv,
                                                            (IRConstant*)op2));
        }
      } else if (IRIsConst(op1)) {
        int64_t c = ((IRConstant*)op1)->value.ivalue;
        if (c == 0) {
          inst = Zero(rv);
        } else if (!RV32IsPossibleImmediate(c)) {
          inst = NewInstruction2(RV32_OP(and), Materialize(rv, op2),
                                 MaterializeIntConstantToTmp(rv,
                                                            (IRConstant*)op1));
        }
      }
      break;
    }

    case RV32_OP(or): {
      assert(node->inputs.length == 2);
      IRNode* op1 = node->inputs.value.p[0];
      IRNode* op2 = node->inputs.value.p[1];
      if (IRIsConst(op2)) {
        int64_t c = ((IRConstant*)op2)->value.ivalue;
        if (c == 0) {
          // ORing with zero is nop.
          inst = GetLoweredNode(op1);
        } else if (RV32IsPossibleImmediate(c)) {
          inst = (TargetInstruction*)NewInstruction(RV32_OP(ori));
          inst->operand[0] = Materialize(rv, op1);
          inst->operand[1] = GetLoweredNode(op2);
        } else {
          inst = NewInstruction2(RV32_OP(or), Materialize(rv, op1),
                                 MaterializeIntConstantToTmp(rv,
                                                            (IRConstant*)op2));
        }
      } else if (IRIsConst(op1)) {
        int64_t c = ((IRConstant*)op1)->value.ivalue;
        if (c == 0) {
          inst = GetLoweredNode(op2);
        } else if (!RV32IsPossibleImmediate(c)) {
          inst = NewInstruction2(RV32_OP(or), Materialize(rv, op2),
                                 MaterializeIntConstantToTmp(rv,
                                                            (IRConstant*)op1));
        }
      }
      break;
    }
  }

  // RISC-V32 has distinct signed/unsigned divide and remainder instructions, but
  // IR2RV only sees the IR opcode (not the operand type) and so defaults to the
  // signed forms.  Promote to the unsigned forms when the result type is
  // unsigned.  Without this, an unsigned operation such as ULLONG_MAX / 10 would
  // be lowered to the signed (-1) / 10 == 0, corrupting e.g. printf's decimal
  // conversion of large values.  (The strength-reduced power-of-2 cases handled
  // in the switch above are already type-aware and have set `inst`, so they are
  // unaffected.)
  if (TypeIsUnsigned(node->type)) {
    if (opcode == RV32_OP(div)) {
      opcode = RV32_OP(divu);
    } else if (opcode == RV32_OP(rem)) {
      opcode = RV32_OP(remu);
    }
  }
  if (inst == NULL) {
    inst = (TargetInstruction*)NewInstruction(opcode);
    for (size_t i = 0; i < node->inputs.length; i++) {
      IRNode* input = node->inputs.value.p[i];
      inst->operand[i] = Materialize(rv, input);
    }
  }
  if (!ref_counts_ok) {
    TargetUpdateOperandUsers(inst);
  }
  inst = Emit(rv, inst);
  // A bare tmp placeholder carries no type; tag it so the register allocator
  // gives it a float register when it will hold a floating-point value.
  if ((RV32Opcode)inst->opcode == RV32_OP(tmp) && TypeUsesHardwareFloatRegister(node->type)) {
    inst->flags |= RV32_INST_FLOAT_TMP;
  }
  RV32Opcode mov_opcode = RV32_OP(mv);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    mov_opcode = RV32FpIsDoubleWidth(node->type) ? RV32_OP(fmv_d) : RV32_OP(fmv_s);
  }
  return FinishWithDest(rv, node, inst, mov_opcode);
}

static COMPILER_UNUSED TargetInstruction* LowerRmov(RV32Generator* rv, IRNode* node) {
  TargetInstruction* dest = GetLoweredNode(node->inputs.value.p[0]);
  TargetInstruction* src = Materialize(rv, node->inputs.value.p[1]);
  RV32Opcode opcode = IR2RV(node->opcode);
  return SetLoweredNode(node, SetDestOrMove(rv, src, dest, opcode));
}

static TargetInstruction* GetDestInstruction(RV32Generator* rv, IRNode* node) {
  if (node->dest == NULL) {
    return NULL;
  }
  if (node->dest->data.ptr == NULL) {
    LowerExpression(rv, node->dest);
  }
  return GetLoweredNode(node->dest);
}

static TargetInstruction* FinishWithDest(RV32Generator* rv, IRNode* node,
                                         TargetInstruction* result,
                                         RV32Opcode mov_opcode) {
  TargetInstruction* dest = GetDestInstruction(rv, node);
  if (dest != NULL) {
    result = SetDestOrMove(rv, result, dest, mov_opcode);
  }
  return SetLoweredNode(node, result);
}

// There is no compare for equality instruction, it must be synthesized
// using a subtract and compare against zero.  This function
// performs the subtraction.  If it returns NULL there is no subtraction
// and the pseudo-instruction to compare against zero is used directly.
static TargetInstruction* SubtractForComparison(RV32Generator* rv, IRNode* node,
                                                IRNode* op1, IRNode* op2) {
  if (TypeIsWideInt(op1->type) || TypeIsWideInt(op2->type)) {
    TargetInstruction *alo, *ahi, *blo, *bhi;
    MaterializeWide(rv, op1, &alo, &ahi);
    if (IRIsConst(op2) && ((IRConstant*)op2)->value.ivalue == 0) {
      return Emit(rv, NewInstruction2(RV32_OP(or), alo, ahi));
    }
    MaterializeWide(rv, op2, &blo, &bhi);
    TargetInstruction* xlo =
        Emit(rv, NewInstruction2(RV32_OP(xor), alo, blo));
    TargetInstruction* xhi =
        Emit(rv, NewInstruction2(RV32_OP(xor), ahi, bhi));
    return Emit(rv, NewInstruction2(RV32_OP(or), xlo, xhi));
  }
  if (!IRIsConst(op2)) {
    // Second operand isn't constant, compiled as sub.
    return Emit(rv, NewInstruction2(RV32_OP(sub), Materialize(rv, op1),
                                    Materialize(rv, op2)));
  }

  // Second operand is constant.
  int64_t value = ((IRConstant*)op2)->value.ivalue;
  if (value == 0) {
    // Common case, compare with zero, no subtract.
    return NULL;
  }

  if (RV32IsPossibleImmediate(value)) {
    // There is no subi instruction, so we have to use an addi
    // with the negative of the immediate.
    return AddImmediate(rv, Materialize(rv, op1), -value);
  }

  // Constant is too big for an immediate, materialize it into
  // a register and use a sub instruction.
  return Emit(rv, NewInstruction2(RV32_OP(sub), Materialize(rv, op1),
                                  Materialize(rv, op2)));
}

// Compare integers for less than.  This uses the slt/slti
// instructions.
static TargetInstruction* CompareLessThanInt(RV32Generator* rv, IRNode* node,
                                             IRNode* op1, IRNode* op2) {
  bool is_unsigned = IRComparisonIsUnsigned(node);
  if (TypeIsWideInt(op1->type) || TypeIsWideInt(op2->type)) {
    TargetInstruction *alo, *ahi, *blo, *bhi;
    MaterializeWide(rv, op1, &alo, &ahi);
    MaterializeWide(rv, op2, &blo, &bhi);
    TargetInstruction* hi_lt = Emit(
        rv, NewInstruction2(is_unsigned ? RV32_OP(sltu) : RV32_OP(slt), ahi,
                            bhi));
    TargetInstruction* hi_ne =
        Emit(rv, NewInstruction2(RV32_OP(xor), ahi, bhi));
    hi_ne = Emit(rv, NewInstruction1(RV32_OP(snez), hi_ne));
    TargetInstruction* lo_lt =
        Emit(rv, NewInstruction2(RV32_OP(sltu), alo, blo));
    TargetInstruction* hi_eq =
        Emit(rv, NewInstruction1(RV32_OP(seqz), hi_ne));
    TargetInstruction* from_hi =
        Emit(rv, NewInstruction2(RV32_OP(and), hi_lt, hi_ne));
    TargetInstruction* from_lo =
        Emit(rv, NewInstruction2(RV32_OP(and), lo_lt, hi_eq));
    return Emit(rv, NewInstruction2(RV32_OP(or), from_hi, from_lo));
  }
  if (!IRIsConst(op2)) {
    // Second operand isn't constant, compile as slt/sltu.
    TargetInstruction* i1 = Materialize(rv, op1);
    TargetInstruction* i2 = Materialize(rv, op2);
    return Emit(rv, NewInstruction2(is_unsigned ? RV32_OP(sltu) : RV32_OP(slt), i1,
                                    i2));
  }

  // Second operand is constant.
  int64_t value = ((IRConstant*)op2)->value.ivalue;
  if (!is_unsigned && value == 0) {
    // Common case, compare with zero, use sltz.
    return Emit(rv, NewInstruction1(RV32_OP(sltz), Materialize(rv, op1)));
  }

  if (RV32IsPossibleImmediate(value)) {
    // Immediate, use slti/sltiu.
    return Emit(
        rv, NewInstruction2(is_unsigned ? RV32_OP(sltiu) : RV32_OP(slti),
                            Materialize(rv, op1),
                            GetIntConstant(rv, NULL, kTargetType32Bit, value)));
  }

  // Constant is too big for an immediate, materialize it into
  // a register and use an slt/sltu instruction.
  return Emit(rv, NewInstruction2(is_unsigned ? RV32_OP(sltu) : RV32_OP(slt),
                                  Materialize(rv, op1),
                                  Materialize(rv, op2)));
}

// Comparisons set the result register to 1 or 0.  The result of integer
// comparisons is usually used as the input to a conditional branch.  The
// RISC-V32 has combined compare and branch instructions so we can generally
// eliminate the integer comparisons.  This will be done when we lower
// the conditional branch.  However we still need to generate the correct
// result because the result might not be used in a branch.
//
// Floating point comparisons do exist but the only conditions are EQ/LT/LE.
// We need to reverse the operands to perform the other conditions.
static TargetInstruction* LowerComparison(RV32Generator* rv, IRNode* node) {
  assert(node->inputs.length == 2);
  IRNode* op1 = node->inputs.value.p[0];
  IRNode* op2 = node->inputs.value.p[1];
  switch (node->opcode) {
    case IR_OP(cmpeqi):
    case IR_OP(cmpeqa): {
      // Subtract two ops and compare against zero.
      TargetInstruction* sub = SubtractForComparison(rv, node, op1, op2);
      if (sub == NULL) {
        return Emit(
            rv, SetLoweredNode(
                    node, NewInstruction1(RV32_OP(seqz), Materialize(rv, op1))));
      } else {
        return Emit(rv,
                    SetLoweredNode(node, NewInstruction1(RV32_OP(seqz), sub)));
      }
    }
    case IR_OP(cmpnei):
    case IR_OP(cmpnea): {
      // Subtract two ops and compare against zero.
      TargetInstruction* sub = SubtractForComparison(rv, node, op1, op2);
      if (sub == NULL) {
        return Emit(
            rv, SetLoweredNode(
                    node, NewInstruction1(RV32_OP(snez), Materialize(rv, op1))));
      } else {
        return Emit(rv,
                    SetLoweredNode(node, NewInstruction1(RV32_OP(snez), sub)));
      }
    }
    case IR_OP(cmplti):
    case IR_OP(cmplta):
      // Compare using slt/slti.
      return SetLoweredNode(node, CompareLessThanInt(rv, node, op1, op2));

    case IR_OP(cmplei):
    case IR_OP(cmplea): {
      // Use op2 < op1 and invert
      TargetInstruction* slt = CompareLessThanInt(rv, node, op2, op1);
      return Emit(rv, SetLoweredNode(node, NewInstruction1(RV32_OP(seqz), slt)));
    }

    case IR_OP(cmpgti):
    case IR_OP(cmpgta):
      // Use op2 < op1.
      return SetLoweredNode(node, CompareLessThanInt(rv, node, op2, op1));

    case IR_OP(cmpgei):
    case IR_OP(cmpgea): {
      // Compare less than and invert.
      TargetInstruction* slt = CompareLessThanInt(rv, node, op1, op2);
      return Emit(rv, SetLoweredNode(node, NewInstruction1(RV32_OP(seqz), slt)));
    }

    case IR_OP(cmpeqf):
      // feq.s op1, op2
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(feq_s), Materialize(rv, op1),
                                             Materialize(rv, op2))));

    case IR_OP(cmpnef): {
      // feq.s op1, op1
      // invert
      TargetInstruction* cmp =
          Emit(rv, NewInstruction2(RV32_OP(feq_s), Materialize(rv, op1),
                                   Materialize(rv, op2)));
      return Emit(rv, SetLoweredNode(node, NewInstruction1(RV32_OP(seqz), cmp)));
    }

    case IR_OP(cmpltf):
      // flt.s op1, op2
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(flt_s), Materialize(rv, op1),
                                             Materialize(rv, op2))));
    case IR_OP(cmplef):
      // fle.s op1, op2
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(fle_s), Materialize(rv, op1),
                                             Materialize(rv, op2))));
    case IR_OP(cmpgtf):
      // flt.s op2, op1
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(flt_s), Materialize(rv, op2),
                                             Materialize(rv, op1))));
    case IR_OP(cmpgef):
      // fle.s op2, op1
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(fle_s), Materialize(rv, op2),
                                             Materialize(rv, op1))));

    case IR_OP(cmpeqd):
      // feq.d op1, op2
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(feq_d), Materialize(rv, op1),
                                             Materialize(rv, op2))));
    case IR_OP(cmpned): {
      // feq.d op1, op2
      // invert
      TargetInstruction* cmp =
          Emit(rv, NewInstruction2(RV32_OP(feq_d), Materialize(rv, op1),
                                   Materialize(rv, op2)));
      return Emit(rv, SetLoweredNode(node, NewInstruction1(RV32_OP(seqz), cmp)));
    }

    case IR_OP(cmpltd):
      // flt.d op1, op2
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(flt_d), Materialize(rv, op1),
                                             Materialize(rv, op2))));
    case IR_OP(cmpled):
      // fle.d op1, op2
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(fle_d), Materialize(rv, op1),
                                             Materialize(rv, op2))));
    case IR_OP(cmpgtd):
      // flt.d op2, op1
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(flt_d), Materialize(rv, op2),
                                             Materialize(rv, op1))));
    case IR_OP(cmpged):
      // fle.d op2, op1
      return Emit(
          rv, SetLoweredNode(node,
                             NewInstruction2(RV32_OP(fle_d), Materialize(rv, op2),
                                             Materialize(rv, op1))));
    default:
      assert(false);
  }
  return NULL;
}

// Lower a three-way comparison to an integer -1/0/1 (and 2 = unordered for
// floating point).  We build the "less" and "greater" relations as 0/1 values
// (slt/sltu for integers, flt for floats) and subtract them.  For floating
// point we also detect the unordered case: RISC-V32 flt yields 0 for either NaN
// operand, so we add 2 when feq(a,a) & feq(b,b) is false.
static TargetInstruction* LowerThreeWay(RV32Generator* rv, IRNode* node) {
  assert(node->inputs.length == 2);
  IRNode* a = node->inputs.value.p[0];
  IRNode* b = node->inputs.value.p[1];
  bool is_float = node->opcode == IR_OP(cmp3wayf);
  bool is_double = node->opcode == IR_OP(cmp3wayd);
  if (is_float || is_double) {
    RV32Opcode flt = is_double ? RV32_OP(flt_d) : RV32_OP(flt_s);
    RV32Opcode feq = is_double ? RV32_OP(feq_d) : RV32_OP(feq_s);
    TargetInstruction* ma = Materialize(rv, a);
    TargetInstruction* mb = Materialize(rv, b);
    TargetInstruction* lt = Emit(rv, NewInstruction2(flt, ma, mb));   // a < b
    TargetInstruction* gt = Emit(rv, NewInstruction2(flt, mb, ma));   // b < a
    TargetInstruction* diff = Emit(rv, NewInstruction2(RV32_OP(sub), gt, lt));
    TargetInstruction* aord = Emit(rv, NewInstruction2(feq, ma, ma));
    TargetInstruction* bord = Emit(rv, NewInstruction2(feq, mb, mb));
    TargetInstruction* both = Emit(rv, NewInstruction2(RV32_OP(and), aord, bord));
    TargetInstruction* unord = Emit(rv, NewInstruction1(RV32_OP(seqz), both));
    TargetInstruction* twice = Emit(rv, NewInstruction2(RV32_OP(add), unord, unord));
    return SetLoweredNode(node, Emit(rv, NewInstruction2(RV32_OP(add), diff,
                                                         twice)));
  }
  // Integer / pointer: result = (b < a) - (a < b) == (a>b) - (a<b).
  TargetInstruction* lt = CompareLessThanInt(rv, node, a, b);
  TargetInstruction* gt = CompareLessThanInt(rv, node, b, a);
  return SetLoweredNode(node, Emit(rv, NewInstruction2(RV32_OP(sub), gt, lt)));
}

static void GetAddressAndOffsetFrom(RV32Generator* rv,
                                 TargetInstruction* addr,
                                 int offset,
                                 TargetInstruction** addr_inst,
                                 TargetInstruction** offset_inst) {
  if (RV32IsPossibleImmediate(offset)) {
    *addr_inst = addr;
    *offset_inst = GetIntConstant(rv, NULL, kTargetType32Bit, offset);
    return;
  }
  int page_offset;
  TargetInstruction* page_inst = PagedOffsetFrom(rv, addr, offset, &page_offset);
  *addr_inst = page_inst;
  *offset_inst = GetIntConstant(rv, NULL, kTargetType32Bit, page_offset);
}

static bool GetRegAndOffset(RV32Generator* rv, IRNode* addr_node,
                            TargetInstruction** addr,
                            TargetInstruction** offset) {
  if (IRIsThreadVariable(addr_node)) {
    *addr = GetTlsVariableAddress(rv, addr_node);
    *offset = Zero(rv);
  } else if (IRIsAutoVariable(addr_node)) {
    IRVariable* var = (IRVariable*)addr_node;
    if (TypeIsVLAObject(var->symbol->type)) {
      IRNode* vla_addr = var->symbol->value.other;
      *addr = GetLoweredNode(vla_addr);
      *offset = Zero(rv);
      return false;
    }
    if ((addr_node->flags & kIRNrvoMarker) != 0) {
      // NRVO variable.
      int reg = addr_node->data.ivalue & ~RV32_REG_VAR;
      *addr = IntVariableRegister(rv, reg, var->symbol);
      *offset = Zero(rv);
      return true;
    }
    int32_t var_offset = addr_node->data.ivalue;
    if (RV32_IS_REG_VAR(var_offset)) {
      // Variable is in a register.
      int var_num = var_offset & ~RV32_REG_VAR;
      if (TypeUsesHardwareFloatRegister(addr_node->type)) {
        *addr = FloatingPointVariableRegister(rv, var_num, var->symbol);
      } else {
        *addr = IntVariableRegister(rv, var_num, var->symbol);
      }
      *offset = NULL;
      return false;
    }

    // Auto variable is in the stack frame.  These are accessed through
    // the frame pointer with a negative offset.
    GetAddressAndOffsetFrom(rv, FramePointer(rv), LocalVariableOffset(rv, var_offset),
                            addr, offset);
  } else if (IRIsArgument(addr_node)) {
    int32_t var_offset = addr_node->data.ivalue;
    IRVariable* var = (IRVariable*)addr_node;
    if (RV32_IS_REG_VAR(var_offset)) {
      // Argument is in a register.
      int var_num = var_offset & ~RV32_REG_VAR;
      if (TypeUsesHardwareFloatRegister(addr_node->type)) {
        *addr = FloatingPointVariableRegister(rv, var_num, var->symbol);
      } else {
        *addr = IntVariableRegister(rv, var_num, var->symbol);
      }
      *offset = NULL;
      return false;
    } else {
      GetAddressAndOffsetFrom(rv, FramePointer(rv), var_offset,
                              addr, offset);
     }
  } else if (IRIsStaticVariable(addr_node)) {
    // The address of static variables need to be moved into a register.

    *addr = LoadStaticVariableAddress(rv, addr_node);
    *offset = Zero(rv);
  } else {
    // All others have a calculated address.
    *addr = GetLoweredNode(addr_node);
    *offset = Zero(rv);
    assert(addr != NULL);
  }
  return true;
}

static TargetInstruction* Load(RV32Generator* rv, IRNode* addr_node, RV32Opcode opcode) {
  TargetInstruction* addr;
  TargetInstruction* offset;
  bool on_stack = GetRegAndOffset(rv, addr_node, &addr, &offset);

  if (!on_stack) {
    if (TypeUsesHardwareFloatRegister(addr_node->type)) {
      return Emit(rv, NewInstruction1(RV32FpIsDoubleWidth(addr_node->type) ?
                                      RV32_OP(fmv_d) : RV32_OP(fmv_s), addr));
    }
    return Emit(rv, NewInstruction1(RV32_OP(mv), addr));
  }

  return Emit(rv, NewInstruction2(opcode, addr, offset));
}


static void SetLoweredHi(IRNode* node, TargetInstruction* hi) {
  node->data.lvalue = (int64_t)(intptr_t)hi;
}

static TargetInstruction* GetLoweredHi(IRNode* node) {
  return (TargetInstruction*)(intptr_t)node->data.lvalue;
}

static void PairWideHalves(TargetInstruction* lo, TargetInstruction* hi) {
  if (lo == NULL || hi == NULL || lo == hi) {
    return;
  }
  TargetAddUser(lo, hi);
}

static TargetInstruction* WideMov(RV32Generator* rv, TargetInstruction* src) {
  return Emit(rv, NewInstruction1(RV32_OP(mv), src));
}

static void MaterializeWide(RV32Generator* rv, IRNode* node,
                            TargetInstruction** lo, TargetInstruction** hi) {
  if (node->opcode == IR_OP(pusharg) && node->inputs.length > 0) {
    node = node->inputs.value.p[0];
  }
  if (IRIsConst(node)) {
    uint64_t v = (uint64_t)((IRConstant*)node)->value.ivalue;
    *lo = Emit(rv, NewInstruction1(
        RV32_OP(li), GetIntConstant(rv, NULL, kTargetType32Bit,
                                    (int32_t)(uint32_t)v)));
    *hi = Emit(rv, NewInstruction1(
        RV32_OP(li), GetIntConstant(rv, NULL, kTargetType32Bit,
                                    (int32_t)(uint32_t)(v >> 32))));
    if (*lo != *hi) {
      PairWideHalves(*lo, *hi);
    }
    return;
  }
  *lo = GetLoweredNode(node);
  *hi = GetLoweredHi(node);
  if (*hi != NULL && *lo != NULL && *hi != *lo) {
    PairWideHalves(*lo, *hi);
  }
  if (*hi == NULL) {
    *hi = Zero(rv);
  }
}

static Symbol* GetLibcallSymbol(const char* name) {
  static struct {
    const char* name;
    Symbol* sym;
  } cache[16];
  static int count = 0;
  for (int i = 0; i < count; i++) {
    if (strcmp(cache[i].name, name) == 0) {
      return cache[i].sym;
    }
  }
  TypeRecord* base = NewTypeRecord(kTypeInt, kQualPlain);
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.unknown_args = true;
  TypeRecordChain(func, base);
  Symbol* sym = NewSymbol(name, func, STO(extern));
  assert(count < (int)(sizeof(cache) / sizeof(cache[0])));
  cache[count].name = name;
  cache[count].sym = sym;
  count++;
  return sym;
}

static TargetInstruction* LowerWideIntToFP(RV32Generator* rv, IRNode* node) {
  TargetInstruction *lo, *hi;
  MaterializeWide(rv, node->inputs.value.p[0], &lo, &hi);
  TargetInstruction* high = Emit(rv, NewInstruction1(
      TypeIsUnsigned(((IRNode*)node->inputs.value.p[0])->type)
          ? RV32_OP(fcvt_d_wu)
          : RV32_OP(fcvt_d_w),
      hi));
  TargetInstruction* scale =
      MaterializeDoubleConstantBits(rv, UINT64_C(0x41f0000000000000));
  high = Emit(rv, NewInstruction2(RV32_OP(fmul_d), high, scale));
  TargetInstruction* low =
      Emit(rv, NewInstruction1(RV32_OP(fcvt_d_wu), lo));
  TargetInstruction* result =
      Emit(rv, NewInstruction2(RV32_OP(fadd_d), high, low));
  if (node->opcode == IR_OP(i2f)) {
    result = Emit(rv, NewInstruction1(RV32_OP(fcvt_s_d), result));
  }
  return SetLoweredNode(node, result);
}

static TargetInstruction* LowerFPToWideInt(RV32Generator* rv, IRNode* node) {
  TargetInstruction* value = Materialize(rv, node->inputs.value.p[0]);
  if (node->opcode == IR_OP(f2i)) {
    value = Emit(rv, NewInstruction1(RV32_OP(fcvt_d_s), value));
  }
  TargetInstruction* arg0 = SetDestOrMove(
      rv, value, FloatingPointArgumentRegister(rv, 0), RV32_OP(fmv_d));
  TargetInstruction* regarg =
      Emit(rv, NewInstruction2(RV32_OP(regarg), NULL, arg0));
  TargetInstruction* sym =
      GetSymbol(rv, NULL,
                GetLibcallSymbol(TypeIsUnsigned(node->type)
                                     ? "__davecc_double_to_u64"
                                     : "__davecc_double_to_i64"));
  TargetInstruction* call =
      Emit(rv, NewInstruction2(RV32_OP(call), sym, regarg));
  rv->not_leaf = true;
  rv->base.num_calls++;

  TargetInstruction* hi =
      Emit(rv, NewInstruction1(RV32_OP(mv), IntArgumentRegister(rv, 1)));
  TargetInstruction* lo = Emit(rv, NewInstruction1(RV32_OP(mv), call));
  PairWideHalves(lo, hi);
  SetLoweredHi(node, hi);
  return SetLoweredNode(node, lo);
}

static TargetInstruction* WideLibCall(RV32Generator* rv, IRNode* node,
                                      const char* name) {
  IRNode* a = node->inputs.value.p[0];
  IRNode* b = node->inputs.value.p[1];
  TargetInstruction *alo, *ahi, *blo, *bhi;
  MaterializeWide(rv, a, &alo, &ahi);
  MaterializeWide(rv, b, &blo, &bhi);

  TargetInstruction* arg0 =
      SetDestOrMove(rv, alo, IntArgumentRegister(rv, 0), RV32_OP(mv));
  TargetInstruction* arg1 =
      SetDestOrMove(rv, ahi, IntArgumentRegister(rv, 1), RV32_OP(mv));
  TargetInstruction* arg2 =
      SetDestOrMove(rv, blo, IntArgumentRegister(rv, 2), RV32_OP(mv));
  TargetInstruction* arg3 =
      SetDestOrMove(rv, bhi, IntArgumentRegister(rv, 3), RV32_OP(mv));

  TargetInstruction* regarg =
      Emit(rv, NewInstruction2(RV32_OP(regarg), NULL, arg3));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg2));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg1));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg0));

  TargetInstruction* sym = GetSymbol(rv, NULL, GetLibcallSymbol(name));
  TargetInstruction* call = Emit(rv, NewInstruction2(RV32_OP(call), sym, regarg));
  rv->not_leaf = true;
  rv->base.num_calls++;

  TargetInstruction* a1 = IntArgumentRegister(rv, 1);
  TargetInstruction* hi = Emit(rv, NewInstruction1(RV32_OP(mv), a1));
  TargetInstruction* lo = Emit(rv, NewInstruction1(RV32_OP(mv), call));
  PairWideHalves(lo, hi);
  SetLoweredHi(node, hi);
  return SetLoweredNode(node, lo);
}

static TargetInstruction* WideLibCallShift(RV32Generator* rv, IRNode* node,
                                           const char* name) {
  IRNode* a = node->inputs.value.p[0];
  IRNode* b = node->inputs.value.p[1];
  TargetInstruction *alo, *ahi;
  MaterializeWide(rv, a, &alo, &ahi);
  TargetInstruction* amount = Materialize(rv, b);

  TargetInstruction* arg0 =
      SetDestOrMove(rv, alo, IntArgumentRegister(rv, 0), RV32_OP(mv));
  TargetInstruction* arg1 =
      SetDestOrMove(rv, ahi, IntArgumentRegister(rv, 1), RV32_OP(mv));
  TargetInstruction* arg2 =
      SetDestOrMove(rv, amount, IntArgumentRegister(rv, 2), RV32_OP(mv));

  TargetInstruction* regarg =
      Emit(rv, NewInstruction2(RV32_OP(regarg), NULL, arg2));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg1));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg0));

  TargetInstruction* sym = GetSymbol(rv, NULL, GetLibcallSymbol(name));
  TargetInstruction* call = Emit(rv, NewInstruction2(RV32_OP(call), sym, regarg));
  rv->not_leaf = true;
  rv->base.num_calls++;

  TargetInstruction* a1 = IntArgumentRegister(rv, 1);
  TargetInstruction* hi = Emit(rv, NewInstruction1(RV32_OP(mv), a1));
  TargetInstruction* lo = Emit(rv, NewInstruction1(RV32_OP(mv), call));
  PairWideHalves(lo, hi);
  SetLoweredHi(node, hi);
  return SetLoweredNode(node, lo);
}

static TargetInstruction* LowerWideExpression(RV32Generator* rv, IRNode* node) {
  TargetInstruction* lo = NULL;
  TargetInstruction* hi = NULL;

  switch (node->opcode) {
    case IR_OP(const64):
    case IR_OP(consta):
      MaterializeWide(rv, node, &lo, &hi);
      break;

    case IR_OP(movi): {
      TargetInstruction *alo, *ahi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      lo = WideMov(rv, alo);
      hi = WideMov(rv, ahi);
      break;
    }

    case IR_OP(addi): {
      TargetInstruction *alo, *ahi, *blo, *bhi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      MaterializeWide(rv, node->inputs.value.p[1], &blo, &bhi);
      lo = Emit(rv, NewInstruction2(RV32_OP(add), alo, blo));
      TargetInstruction* carry =
          Emit(rv, NewInstruction2(RV32_OP(sltu), lo, alo));
      hi = Emit(rv, NewInstruction2(RV32_OP(add), ahi, bhi));
      hi = Emit(rv, NewInstruction2(RV32_OP(add), hi, carry));
      break;
    }

    case IR_OP(subi): {
      TargetInstruction *alo, *ahi, *blo, *bhi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      MaterializeWide(rv, node->inputs.value.p[1], &blo, &bhi);
      lo = Emit(rv, NewInstruction2(RV32_OP(sub), alo, blo));
      TargetInstruction* borrow =
          Emit(rv, NewInstruction2(RV32_OP(sltu), alo, blo));
      hi = Emit(rv, NewInstruction2(RV32_OP(sub), ahi, bhi));
      hi = Emit(rv, NewInstruction2(RV32_OP(sub), hi, borrow));
      break;
    }

    case IR_OP(andi):
    case IR_OP(ori):
    case IR_OP(xori): {
      RV32Opcode op = node->opcode == IR_OP(andi)   ? RV32_OP(and)
                      : node->opcode == IR_OP(ori)  ? RV32_OP(or)
                                                    : RV32_OP(xor);
      TargetInstruction *alo, *ahi, *blo, *bhi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      MaterializeWide(rv, node->inputs.value.p[1], &blo, &bhi);
      lo = Emit(rv, NewInstruction2(op, alo, blo));
      hi = Emit(rv, NewInstruction2(op, ahi, bhi));
      break;
    }

    case IR_OP(muli): {
      TargetInstruction *alo, *ahi, *blo, *bhi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      MaterializeWide(rv, node->inputs.value.p[1], &blo, &bhi);
      lo = Emit(rv, NewInstruction2(RV32_OP(mul), alo, blo));
      hi = Emit(rv, NewInstruction2(RV32_OP(mulhu), alo, blo));
      TargetInstruction* t1 =
          Emit(rv, NewInstruction2(RV32_OP(mul), alo, bhi));
      hi = Emit(rv, NewInstruction2(RV32_OP(add), hi, t1));
      TargetInstruction* t2 =
          Emit(rv, NewInstruction2(RV32_OP(mul), ahi, blo));
      hi = Emit(rv, NewInstruction2(RV32_OP(add), hi, t2));
      break;
    }

    case IR_OP(divi):
      return WideLibCall(
          rv, node, TypeIsUnsigned(node->type) ? "__udivdi3" : "__divdi3");

    case IR_OP(modi):
      return WideLibCall(
          rv, node, TypeIsUnsigned(node->type) ? "__umoddi3" : "__moddi3");

    case IR_OP(onescomp): {
      TargetInstruction *alo, *ahi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      lo = Emit(rv, NewInstruction1(RV32_OP(not), alo));
      hi = Emit(rv, NewInstruction1(RV32_OP(not), ahi));
      break;
    }

    case IR_OP(negi): {
      TargetInstruction *alo, *ahi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      TargetInstruction* nlo = Emit(rv, NewInstruction1(RV32_OP(not), alo));
      TargetInstruction* nhi = Emit(rv, NewInstruction1(RV32_OP(not), ahi));
      TargetInstruction* one =
          GetIntConstant(rv, NULL, kTargetType32Bit, 1);
      lo = Emit(rv, NewInstruction2(RV32_OP(addi), nlo, one));
      TargetInstruction* carry =
          Emit(rv, NewInstruction2(RV32_OP(sltu), lo, nlo));
      hi = Emit(rv, NewInstruction2(RV32_OP(add), nhi, carry));
      break;
    }

    case IR_OP(lsli):
    case IR_OP(lsri):
    case IR_OP(asri): {
      IRNode* amount = node->inputs.value.p[1];
      if (!IRIsConst(amount)) {
        const char* name = node->opcode == IR_OP(lsli)   ? "__ashldi3"
                           : node->opcode == IR_OP(lsri) ? "__lshrdi3"
                                                         : "__ashrdi3";
        return WideLibCallShift(rv, node, name);
      }
      TargetInstruction *alo, *ahi;
      MaterializeWide(rv, node->inputs.value.p[0], &alo, &ahi);
      int n = (int)(((IRConstant*)amount)->value.ivalue) & 63;
      IROpcode op = node->opcode;
      if (n == 0) {
        lo = WideMov(rv, alo);
        hi = WideMov(rv, ahi);
      } else if (op == IR_OP(lsli)) {
        if (n < 32) {
          TargetInstruction* nconst =
              GetIntConstant(rv, NULL, kTargetType32Bit, n);
          TargetInstruction* ncross =
              GetIntConstant(rv, NULL, kTargetType32Bit, 32 - n);
          TargetInstruction* hi_hi =
              Emit(rv, NewInstruction2(RV32_OP(slli), ahi, nconst));
          TargetInstruction* hi_lo =
              Emit(rv, NewInstruction2(RV32_OP(srli), alo, ncross));
          hi = Emit(rv, NewInstruction2(RV32_OP(or), hi_hi, hi_lo));
          lo = Emit(rv, NewInstruction2(RV32_OP(slli), alo, nconst));
        } else {
          hi = (n == 32)
                   ? WideMov(rv, alo)
                   : Emit(rv, NewInstruction2(
                                 RV32_OP(slli), alo,
                                 GetIntConstant(rv, NULL, kTargetType32Bit,
                                                n - 32)));
          lo = Zero(rv);
        }
      } else {
        RV32Opcode high_op = (op == IR_OP(asri)) ? RV32_OP(srai) : RV32_OP(srli);
        if (n < 32) {
          TargetInstruction* nconst =
              GetIntConstant(rv, NULL, kTargetType32Bit, n);
          TargetInstruction* ncross =
              GetIntConstant(rv, NULL, kTargetType32Bit, 32 - n);
          TargetInstruction* lo_lo =
              Emit(rv, NewInstruction2(RV32_OP(srli), alo, nconst));
          TargetInstruction* lo_hi =
              Emit(rv, NewInstruction2(RV32_OP(slli), ahi, ncross));
          lo = Emit(rv, NewInstruction2(RV32_OP(or), lo_lo, lo_hi));
          hi = Emit(rv, NewInstruction2(high_op, ahi, nconst));
        } else if (op == IR_OP(asri)) {
          lo = (n == 32)
                   ? WideMov(rv, ahi)
                   : Emit(rv, NewInstruction2(
                                 RV32_OP(srai), ahi,
                                 GetIntConstant(rv, NULL, kTargetType32Bit,
                                                n - 32)));
          hi = Emit(rv, NewInstruction2(
                            RV32_OP(srai), ahi,
                            GetIntConstant(rv, NULL, kTargetType32Bit, 31)));
        } else {
          lo = (n == 32)
                   ? WideMov(rv, ahi)
                   : Emit(rv, NewInstruction2(
                                 RV32_OP(srli), ahi,
                                 GetIntConstant(rv, NULL, kTargetType32Bit,
                                                n - 32)));
          hi = Zero(rv);
        }
      }
      break;
    }

    default:
      assert(false && "unhandled wide (64-bit) integer operation");
      break;
  }

  PairWideHalves(lo, hi);
  SetLoweredHi(node, hi);
  return SetLoweredNode(node, lo);
}

static TargetInstruction* LowerWideLoad(RV32Generator* rv, IRNode* node) {
  IRNode* addr_node = node->inputs.value.p[0];
  TargetInstruction* addr;
  TargetInstruction* offset;
  bool on_stack = GetRegAndOffset(rv, addr_node, &addr, &offset);
  TargetInstruction* lo;
  TargetInstruction* hi;
  if (!on_stack) {
    lo = addr;
    hi = Zero(rv);
  } else {
    int off = TargetIsConst(offset) ? (int)TargetIntValue(offset) : 0;
    lo = Emit(rv, NewInstruction2(RV32_OP(lw), addr, offset));
    TargetInstruction* offset_hi =
        GetIntConstant(rv, NULL, kTargetType32Bit, off + 4);
    hi = Emit(rv, NewInstruction2(RV32_OP(lw), addr, offset_hi));
    PairWideHalves(lo, hi);
  }
  SetLoweredHi(node, hi);
  return SetLoweredNode(node, lo);
}

static TargetInstruction* LowerWideStore(RV32Generator* rv, IRNode* node) {
  IRNode* addr_node = node->inputs.value.p[0];
  IRNode* src_node = node->inputs.value.p[1];
  TargetInstruction *src_lo, *src_hi;
  MaterializeWide(rv, src_node, &src_lo, &src_hi);
  PairWideHalves(src_lo, src_hi);

  TargetInstruction* addr;
  TargetInstruction* offset;
  bool on_stack = GetRegAndOffset(rv, addr_node, &addr, &offset);
  if (!on_stack) {
    TargetInstruction* result = SetDestOrMove(rv, src_lo, addr, RV32_OP(mv));
    SetLoweredHi(addr_node, src_hi);
    PairWideHalves(result, src_hi);
    return SetLoweredNode(node, result);
  }
  int off = TargetIsConst(offset) ? (int)TargetIntValue(offset) : 0;
  TargetInstruction* low_store =
      Emit(rv, NewInstruction3(RV32_OP(sw), src_lo, addr, offset));
  TargetInstruction* offset_hi =
      GetIntConstant(rv, NULL, kTargetType32Bit, off + 4);
  Emit(rv, NewInstruction3(RV32_OP(sw), src_hi, addr, offset_hi));
  return SetLoweredNode(node, low_store);
}

static TargetInstruction* LowerLoad(RV32Generator* rv, IRNode* node) {
  RV32Opcode opcode;
  assert(node->inputs.length == 1);
  IRNode* addr_node = node->inputs.value.p[0];
  
  switch (node->opcode) {
    case IR_OP(load32):
      opcode = RV32_OP(lw);
      break;
    case IR_OP(load8):
      opcode = RV32_OP(lb);
      break;
    case IR_OP(load64):
      if (node->type != NULL && TypeIsIntegral(node->type)) {
        return LowerWideLoad(rv, node);
      }
      opcode = RV32_OP(lw);
      break;
    case IR_OP(load16):
      opcode = RV32_OP(lh);
      break;
    case IR_OP(loadu32):
      opcode = RV32_OP(lw);
      break;
    case IR_OP(loadu8):
      opcode = RV32_OP(lbu);
      break;
    case IR_OP(loadu16):
      opcode = RV32_OP(lhu);
      break;
    case IR_OP(loadf):
      opcode = RV32_OP(flw);
      break;
    case IR_OP(loadd):
      opcode = RV32_OP(fld);
      break;
    case IR_OP(loada):
      opcode = RV32_OP(lw);
      break;
    default:
      assert(false);
      COMPILER_UNREACHABLE();
  }

  TargetInstruction* result = Load(rv, addr_node, opcode);
  RV32Opcode mov_opcode = RV32_OP(mv);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    mov_opcode = RV32FpIsDoubleWidth(node->type) ? RV32_OP(fmv_d) : RV32_OP(fmv_s);
  }
  return FinishWithDest(rv, node, result, mov_opcode);
}

// The width in bytes that |opcode| writes, or 8 for a store that fills a whole
// register.
static int StoreWidth(RV32Opcode opcode) {
  switch (opcode) {
    case RV32_OP(sb):
      return 1;
    case RV32_OP(sh):
      return 2;
    case RV32_OP(sw):
      return 4;
    default:
      return 8;
  }
}

// The type of the object a store addresses.  A store to a variable names the
// variable's IR node, whose own type does not always describe the object (a
// parameter's does not), so ask its symbol.
static TypeRecord* StoredObjectType(IRNode* addr_node) {
  if (addr_node == NULL) {
    return NULL;
  }
  if (IRIsVariable(addr_node)) {
    Symbol* symbol = ((IRVariable*)addr_node)->symbol;
    if (symbol != NULL && symbol->type != NULL) {
      return symbol->type;
    }
  }
  return addr_node->type;
}

// Narrow |value| to the low |width| bytes as |type| would be read back, for a
// variable that lives in a register.  A store to memory drops the high bytes on
// its own; a register has to be told to.  Reads cannot make up for it later:
// reading such a variable is just naming its register, and only an explicit
// conversion in the source would add a mask, so `f(c)` for `unsigned char c`
// would hand the callee whatever the arithmetic left above bit 7.
static TargetInstruction* NarrowToStoreWidth(RV32Generator* rv,
                                             TargetInstruction* value,
                                             TypeRecord* type, int width) {
  if (width >= 8) {
    return value;
  }
  // Signed unless the type says otherwise: `int` carries no explicit sign bit
  // in its TypeRecord, and the IR reads such an object back with a signed load
  // (lw rather than lwu), so the register has to hold the value the way that
  // load would have produced it.
  bool is_signed = type == NULL || !TypeIsUnsigned(type);
  int bits = width * 8;
  // A constant narrows here rather than at run time; shifting the zero
  // register, which is not a real register, is not an option.
  if (TargetIsConst(value)) {
    int64_t original = TargetIntValue(value);
    int64_t narrowed =
        is_signed ? (int64_t)((uint64_t)original << (32 - bits)) >> (32 - bits)
                  : (int64_t)((uint64_t)original & ((1ULL << bits) - 1));
    if (narrowed == original) {
      return value;
    }
    return Emit(rv, NewInstruction1(RV32_OP(li),
                                    GetIntConstant(rv, NULL, kTargetType32Bit,
                                                   narrowed)));
  }
  TargetInstruction* shift =
      GetIntConstant(rv, NULL, kTargetType32Bit, (int64_t)(32 - bits));
  TargetInstruction* left =
      Emit(rv, NewInstruction2(RV32_OP(slli), value, shift));
  return Emit(rv, NewInstruction2(is_signed ? RV32_OP(srai) : RV32_OP(srli), left,
                                  shift));
}

// |src_shared| says the stored value has users other than this store.
static TargetInstruction* Store(RV32Generator* rv, IRNode* addr_node, TargetInstruction* src, RV32Opcode opcode,
                                bool src_shared) {
  TargetInstruction* addr;
  TargetInstruction* offset;
  bool on_stack = GetRegAndOffset(rv, addr_node, &addr, &offset);
  // addr is a register.
  // if the variable is in memory offset will be an integer constant
  // containing the offset.  Otherwise it is NULL.

  // If we are not on the stack, move the src to the dest.
  if (!on_stack) {
    bool is_fp = TypeUsesHardwareFloatRegister(addr_node->type);
    if (!is_fp) {
      TargetInstruction* narrowed = NarrowToStoreWidth(
          rv, src, StoredObjectType(addr_node), StoreWidth(opcode));
      src_shared = src_shared && narrowed == src;
      src = narrowed;
    }
    RV32Opcode opcode = is_fp ? RV32_OP(fmv_d) : RV32_OP(mv);
    // Computing the value straight into the variable's register is only safe
    // when nothing between that instruction and here reads the variable, and
    // nothing later reads the value after the variable has changed.
    if (src != addr && (src_shared || !NothingEmittedAfter(rv, src))) {
      TargetInstruction* move = Emit(rv, NewInstruction1(opcode, src));
      move->dest = addr;
      return addr;
    }
    TargetInstruction* result = SetDestOrMove(rv, src, addr, opcode);
    return result;
  }

  return Emit(rv, NewInstruction3(opcode, src, addr, offset));
}

static TargetInstruction* LowerStore(RV32Generator* rv, IRNode* node) {
  RV32Opcode opcode;
  assert(node->inputs.length == 2);

  // Address to store to is the first operand of the store IR node.
  IRNode* addr_node = node->inputs.value.p[0];

  // Value to store is in second input.
  IRNode* src_node = node->inputs.value.p[1];

  // Work out store opcode.
  switch (node->opcode) {
    case IR_OP(store32):
      opcode = RV32_OP(sw);
      break;
    case IR_OP(store8):
      opcode = RV32_OP(sb);
      break;
    case IR_OP(store64):
      if (src_node->type != NULL && TypeIsIntegral(src_node->type) &&
          src_node->type->size == 8) {
        return LowerWideStore(rv, node);
      }
      opcode = RV32_OP(sw);
      break;
    case IR_OP(store16):
      opcode = RV32_OP(sh);
      break;
    case IR_OP(storef):
      opcode = RV32_OP(fsw);
      break;
    case IR_OP(stored):
      opcode = RV32_OP(fsd);
      break;
    case IR_OP(storea):
      opcode = RV32_OP(sw);
      break;
    default:
      assert(false);
      COMPILER_UNREACHABLE();
  }
  TargetInstruction* src = Materialize(rv, src_node);
  TargetInstruction* stored = Store(rv, addr_node, src, opcode,
      src_node->outputs.length > 1);
  if (node->outputs.length > 0 && !TypeUsesHardwareFloatRegister(addr_node->type)) {
    // `return value += amount;` reads the assignment's value, which the IR
    // spells as a use of the store.  A store to memory produces no value of its
    // own, so hand on what was stored, narrowed the way reading the object back
    // would give it.  Left as the store instruction this picks up whatever
    // register the allocator happened to give the store, which holds nothing in
    // particular -- the address, as it turns out.
    return SetLoweredNode(
        node, NarrowToStoreWidth(rv, src, StoredObjectType(addr_node),
                                 StoreWidth(opcode)));
  }
  return SetLoweredNode(node, stored);
}

static struct BranchInfo {
  IROpcode cmp;     // IR comparison opcode.
  bool btrue;       // IR branch was btrue.
  RV32Opcode branch;  // Branch opcode.
  bool reverse;     // Reverse operands.
} branch_compare_ops[] = {
    {IR_OP(cmpeqi), true, RV32_OP(beq), false},
    {IR_OP(cmpnei), true, RV32_OP(bne), false},
    {IR_OP(cmplti), true, RV32_OP(blt), false},
    {IR_OP(cmplei), false, RV32_OP(blt), true},
    {IR_OP(cmpgti), true, RV32_OP(blt), true},
    {IR_OP(cmpgei), true, RV32_OP(bge), false},

    {IR_OP(cmpeqa), true, RV32_OP(beq), false},
    {IR_OP(cmpnea), true, RV32_OP(bne), false},
    {IR_OP(cmplta), true, RV32_OP(bltu), false},
    {IR_OP(cmplea), false, RV32_OP(bltu), true},
    {IR_OP(cmpgta), true, RV32_OP(bltu), true},
    {IR_OP(cmpgea), true, RV32_OP(bgeu), false},

    {IR_OP(cmpeqi), false, RV32_OP(bne), false},
    {IR_OP(cmpnei), false, RV32_OP(beq), false},
    {IR_OP(cmplti), false, RV32_OP(bge), false},
    {IR_OP(cmplei), true, RV32_OP(bge), true},
    {IR_OP(cmpgti), false, RV32_OP(bge), true},
    {IR_OP(cmpgei), false, RV32_OP(blt), false},

    {IR_OP(cmpeqa), false, RV32_OP(bne), false},
    {IR_OP(cmpnea), false, RV32_OP(beq), false},
    {IR_OP(cmplta), false, RV32_OP(bgeu), false},
    {IR_OP(cmplea), true, RV32_OP(bgeu), true},
    {IR_OP(cmpgta), false, RV32_OP(bgeu), true},
    {IR_OP(cmpgea), false, RV32_OP(bltu), false},
};

#define NUM_BRANCH_COMPARES \
  (sizeof(branch_compare_ops) / sizeof(branch_compare_ops[0]))

static TargetInstruction* LowerConditionalBranch(RV32Generator* rv,
                                                 IRNode* node) {
  assert(node->inputs.length == 2);
  IRNode* expr = node->inputs.value.p[0];
  IRNode* target_node = node->inputs.value.p[1];
  bool btrue = node->opcode == IR_OP(btrue);

  // The RISC-V32 has 3 operand integer compare and branch instructions.
  // For these we can remove the comparison instructions and combine
  // them with the branch.

  struct BranchInfo* branch_info = NULL;
  for (size_t i = 0; i < NUM_BRANCH_COMPARES; i++) {
    if (branch_compare_ops[i].cmp == expr->opcode &&
        branch_compare_ops[i].btrue == btrue) {
      branch_info = &branch_compare_ops[i];
      break;
    }
  }

  // 64-bit compares cannot fold into a single beq/blt: those only see the
  // low register.  Leave the comparison materialized (xor/or or slt of both
  // halves) and branch on that 0/1 instead.
  if (branch_info != NULL && expr->inputs.length >= 2) {
    IRNode* lhs = expr->inputs.value.p[0];
    IRNode* rhs = expr->inputs.value.p[1];
    if (NodeIsWideInt(lhs) || NodeIsWideInt(rhs)) {
      branch_info = NULL;
    }
  }

  if (branch_info != NULL) {
    // Found an integer comparison as the expression for the
    // branch.  The comparison will be eliminated later if it is
    // only used in this branch.
    IRNode* op1 = expr->inputs.value.p[0];
    IRNode* op2 = expr->inputs.value.p[1];

    // There are beqz and bnez pseudo-instructions for comparing against zero.
    // Use them if possible.
    if ((IRIsZero(op1) || IRIsZero(op2)) &&
        (branch_info->branch == RV32_OP(beq) ||
         branch_info->branch == RV32_OP(bne))) {
      RV32Opcode branch =
          branch_info->branch == RV32_OP(beq) ? RV32_OP(beqz) : RV32_OP(bnez);

      // Put the zero in operand 2.
      if (IRIsZero(op1)) {
        // Swap op1 and op2.
        IRNode* tmp = op1;
        op1 = op2;
        op2 = tmp;
      }
      TargetInstruction* inst =
          Emit(rv, NewInstruction1(branch, Materialize(rv, op1)));

      TargetInstruction* target = target_node->data.ptr;
      if (target == NULL) {
        // Forward branch, add fixup for target label.
        VectorAppend(&rv->base.fixups, NewBranchFixup(inst, target_node, 1));
      } else {
        inst->operand[1] = target;
      }

      return inst;
    }

    if (branch_info->reverse) {
      // Swap op1 and op2.
      IRNode* tmp = op1;
      op1 = op2;
      op2 = tmp;
    }

    // The IR uses the signed integer compare opcodes (cmpl*i) for *both* signed
    // and unsigned integer operands, leaving the backend to pick the correct
    // instruction from the operand type -- exactly as the sltu/slt selection
    // does when a comparison result is materialized into a register.  Promote
    // the signed relational branch to its unsigned form when the operands are
    // unsigned, otherwise e.g. `(size_type)-1 < n` would be judged as the
    // signed `-1 < n` and taken, corrupting unsigned-size loops (rfind, substr,
    // ...).  Equality branches (beq/bne) are sign-agnostic and unchanged.
    RV32Opcode branch_opcode = branch_info->branch;
    if ((op1 != NULL && TypeIsUnsigned(op1->type)) ||
        (op2 != NULL && TypeIsUnsigned(op2->type))) {
      if (branch_opcode == RV32_OP(blt)) {
        branch_opcode = RV32_OP(bltu);
      } else if (branch_opcode == RV32_OP(bge)) {
        branch_opcode = RV32_OP(bgeu);
      }
    }

    TargetInstruction* inst =
        Emit(rv, NewInstruction2(branch_opcode, Materialize(rv, op1),
                                 Materialize(rv, op2)));

    TargetInstruction* target = target_node->data.ptr;
    if (target == NULL) {
      // Forward branch, add fixup for target label.
      VectorAppend(&rv->base.fixups, NewBranchFixup(inst, target_node, 2));
    } else {
      inst->operand[2] = target;
    }

    return inst;
  }

  RV32Opcode opcode;
  switch (node->opcode) {
    case IR_OP(btrue):
      opcode = RV32_OP(bnez);
      break;
    case IR_OP(bfalse):
      opcode = RV32_OP(beqz);
      break;
    default:
      assert(false);
  }

  int target_operand_num = 1;
  TargetInstruction* inst;

  if (OptLevel1() && IRIsConst(expr)) {
    int64_t value = ((IRConstant*)expr)->value.ivalue;
    if (value == 0) {
      // Expression is zero.  This becomes unconditional.
      if (opcode == RV32_OP(bnez)) {
        // bnez with zero operand means branch will never be taken.
        return Emit(rv, NewInstruction(RV32_OP(nop)));
      }
      // beqz with zero is unconditional.
      inst = Emit(rv, NewInstruction(RV32_OP(j)));
      target_operand_num = 0;
    } else {
      if (opcode == RV32_OP(beqz)) {
         // beq with zero operand means branch will never be taken.
         return Emit(rv, NewInstruction(RV32_OP(nop)));
       }
       // bnez with zero is unconditional.
       inst = Emit(rv, NewInstruction(RV32_OP(j)));
       target_operand_num = 0;
    }
  } else {
    TargetInstruction* cond;
    if (NodeIsWideInt(expr)) {
      TargetInstruction *lo, *hi;
      MaterializeWide(rv, expr, &lo, &hi);
      cond = Emit(rv, NewInstruction2(RV32_OP(or), lo, hi));
    } else {
      cond = Materialize(rv, expr);
    }
    inst = Emit(rv, NewInstruction1(opcode, cond));
  }
  
  TargetInstruction* target = target_node->data.ptr;
  if (target == NULL) {
    // Forward branch, add fixup for target label.
    VectorAppend(&rv->base.fixups,
                 NewBranchFixup(inst, target_node, target_operand_num));
  } else {
    inst->operand[target_operand_num] = target;
  }
  return inst;
}

static TargetInstruction* LowerBranch(RV32Generator* rv, IRNode* node) {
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
      (TargetInstruction*)Emit(rv, NewInstruction(RV32_OP(j)));

  TargetInstruction* target = target_node->data.ptr;
  if (target == NULL) {
    // Forward branch, add fixup for target label.
    VectorAppend(&rv->base.fixups, NewBranchFixup(inst, target_node, 0));
  } else {
    inst->operand[0] = target;
  }
  return inst;
}

static TargetInstruction* LowerLabel(RV32Generator* rv, IRNode* label) {
  TargetInstruction* inst =  Emit(rv, NewInstruction(RV32_OP(label)));
  label->data.ptr = inst;
  ApplyFixups(rv, label);
  return inst;
}

static TargetInstruction* LowerNamedLabel(RV32Generator* rv, IRNode* label) {
  IRNamedLabel* n = (IRNamedLabel*)label;
  TargetInstruction* inst =  Emit(rv, TargetNewNamedLabel(n->name));
  label->data.ptr = inst;
  return inst;
}

static TargetInstruction* LowerResult(RV32Generator* rv, IRNode* node) {
  assert(node->inputs.length == 1);
  RV32Opcode result_reg_opcode, opcode;
  switch (node->opcode) {
    case IR_OP(resulti):
    case IR_OP(resulta):
      result_reg_opcode = RV32_OP(resulti);
      opcode = RV32_OP(mv);
      break;
    case IR_OP(resultf):
      result_reg_opcode = RV32_OP(resultf);
      opcode = RV32_OP(fmv_s);
      break;
    case IR_OP(resultd):
      result_reg_opcode = RV32_OP(resultd);
      opcode = RV32_OP(fmv_d);
      break;
    default:
      assert(false);
      COMPILER_UNREACHABLE();
  }
#if 0
  TargetInstruction* result = Materialize(rv, node->inputs.value.p[0]);
  TargetInstruction* result_reg = Emit(rv, NewInstruction(result_reg_opcode));
  return Emit(rv, NewInstruction2(opcode, result_reg, result));
#else
  if (node->opcode == IR_OP(resulti) &&
      (NodeIsWideInt(node) || NodeIsWideInt(node->inputs.value.p[0]))) {
    TargetInstruction *lo, *hi;
    MaterializeWide(rv, node->inputs.value.p[0], &lo, &hi);
    TargetInstruction* a0 = EmitSymbol(rv, NewInstruction(RV32_OP(resulti)));
    SetDestOrMove(rv, lo, a0, RV32_OP(mv));
    TargetInstruction* a1 = IntArgumentRegister(rv, 1);
    return SetLoweredNode(node, SetDestOrMove(rv, hi, a1, RV32_OP(mv)));
  }
  TargetInstruction* result = Materialize(rv, node->inputs.value.p[0]);
  TargetInstruction* result_reg = EmitSymbol(rv, NewInstruction(result_reg_opcode));
  return SetLoweredNode(node, SetDestOrMove(rv, result, result_reg, opcode));
#endif
}

static TargetInstruction* LowerAsm(RV32Generator* rv, IRNode* node) {
  // The first argument is a literal containing the assembly language.
  IRConstant* id_node = node->inputs.value.p[0];
  TargetInstruction* literal =
      Emit(rv, TargetNewLiteral((int)id_node->value.ivalue));

  AsmASTNode* asm_node = node->aux;
  if (asm_node == NULL ||
      (asm_node->outputs.length == 0 && asm_node->inputs.length == 0 &&
       asm_node->clobbers.length == 0 && asm_node->labels.length == 0)) {
    TargetInstruction* result = Emit(rv, NewInstruction1(RV32_OP(asm), literal));

    SetLoweredNode(node, result);
    return result;
  }

  assert(asm_node->outputs.length + asm_node->inputs.length <= RV32_MAX_ASM_OPERANDS);
  RV32AsmInstruction* asm_inst = malloc(sizeof(RV32AsmInstruction));
  TargetInitInstruction(&asm_inst->base, (TargetOpcode)RV32_OP(asm));
  asm_inst->base.flags |= RV32_INST_EXTENDED_ASM;
  asm_inst->base.operand[0] = literal;
  asm_inst->asm_node = asm_node;
  asm_inst->num_operands = (int)(asm_node->outputs.length + asm_node->inputs.length);
  memset(asm_inst->immediate_values, 0, sizeof(asm_inst->immediate_values));

  size_t ir_index = 1;
  int operand_index = 0;
  TargetInstruction* output_regs[RV32_MAX_ASM_OPERANDS] = {0};
  for (size_t i = 0; i < asm_node->outputs.length; i++, operand_index++) {
    AsmOperand* operand = asm_node->outputs.value.p[i];
    IRNode* addr_node = node->inputs.value.p[ir_index++];
    int arg_reg = 7 - (int)i;
    if (arg_reg < 0) {
      arg_reg = 7;
    }
    TargetInstruction* reg = IntArgumentRegister(rv, arg_reg);
    asm_inst->reg_nums[operand_index] = RV32_INT_ARG_START + arg_reg;
    asm_inst->is_fp[operand_index] = false;
    output_regs[i] = reg;
    if (operand->is_readwrite) {
      TargetInstruction* loaded =
          Load(rv, addr_node, operand->expr->type->size <= 4 ? RV32_OP(lw) : RV32_OP(lw));
      SetDestOrMove(rv, loaded, reg, RV32_OP(mv));
    }
  }

  for (size_t i = 0; i < asm_node->inputs.length; i++, operand_index++) {
    AsmOperand* operand = asm_node->inputs.value.p[i];
    IRNode* input_node = node->inputs.value.p[ir_index++];
    asm_inst->is_fp[operand_index] = false;
    if (strchr(operand->constraint.value, 'i') != NULL && IRIsIntConst(input_node)) {
      asm_inst->reg_nums[operand_index] = INT_MIN;
      asm_inst->immediate_values[operand_index] = IRIntConstValue(input_node);
      continue;
    }
    int arg_reg = (int)i;
    TargetInstruction* reg = IntArgumentRegister(rv, arg_reg);
    asm_inst->reg_nums[operand_index] = RV32_INT_ARG_START + arg_reg;
    SetDestOrMove(rv, Materialize(rv, input_node), reg, RV32_OP(mv));
  }

  TargetInstruction* result = Emit(rv, &asm_inst->base);
  for (size_t i = 0; i < asm_node->outputs.length; i++) {
    AsmOperand* operand = asm_node->outputs.value.p[i];
    IRNode* addr_node = node->inputs.value.p[1 + i];
    Store(rv, addr_node, output_regs[i],
          operand->expr->type->size <= 4 ? RV32_OP(sw) : RV32_OP(sw), false);
  }

  SetLoweredNode(node, result);
  return result;
}

// A literal reference is an add of the literal offset (the first input
// to the literalref node) to the 'literal' with the given id.  This will
// be assembled as a reference to a symbol with the name .str.%d.
static TargetInstruction* LowerLiteralReference(RV32Generator* rv, IRNode* node) {
  IRConstant* id_node = node->inputs.value.p[0];
  TargetInstruction* literal =
      Emit(rv, TargetNewLiteral((int)id_node->value.ivalue));

  TargetInstruction* result = Emit(rv, NewInstruction1(RV32_OP(lla), literal));

  // Route the result into a destination tmp when this literalref is a ?: / && /
  // || branch (the "-> $n" annotation); otherwise the merge tmp is never
  // written and the value is read uninitialized.
  return FinishWithDest(rv, node, result, RV32_OP(mv));
}

static TargetInstruction* LowerAddressOf(RV32Generator* rv, IRNode* node) {
  TargetInstruction* src = Materialize(rv, node->inputs.value.p[0]);
  if (RV32IsVarRegister(src)) {
    src = Emit(rv, NewInstruction1(RV32_OP(mv), src));
  }
  return SetLoweredNode(node, src);
}

static TargetInstruction* LowerZeroExtend(RV32Generator* rv, IRNode* node) {
  IRNode* input = node->inputs.value.p[0];
  TargetInstruction* value;
  if (NodeIsWideInt(input)) {
    TargetInstruction* unused_hi;
    MaterializeWide(rv, input, &value, &unused_hi);
  } else {
    value = Materialize(rv, input);
  }
  // The second IR operand is the bit-difference between destination and source
  // widths (e.g. 24 for char->int), not an AND mask.
  IRConstant* diff_node = (IRConstant*)node->inputs.value.p[1];
  int64_t diff = diff_node->value.ivalue;
  if (NodeIsWideInt(node)) {
    TargetInstruction* lo = value;
    if (diff > 0 && diff < 32) {
      TargetInstruction* immed =
          GetIntConstant(rv, NULL, kTargetType32Bit, diff);
      TargetInstruction* lsl =
          Emit(rv, NewInstruction2(RV32_OP(slli), value, immed));
      lo = Emit(rv, NewInstruction2(RV32_OP(srli), lsl, immed));
    }
    TargetInstruction* hi = Zero(rv);
    PairWideHalves(lo, hi);
    SetLoweredHi(node, hi);
    return SetLoweredNode(node, lo);
  }
  if (diff <= 0 || diff >= 32) {
    return FinishWithDest(rv, node, value, RV32_OP(mv));
  }
  TargetInstruction* immed = GetIntConstant(rv, NULL, kTargetType32Bit, diff);
  TargetInstruction* lsl =
      Emit(rv, NewInstruction2(RV32_OP(slli), value, immed));
  TargetInstruction* lsr =
      Emit(rv, NewInstruction2(RV32_OP(srli), lsl, immed));
  return FinishWithDest(rv, node, lsr, RV32_OP(mv));
}

static bool RV32AddressPointsToVolatile(IRNode* addr_node) {
  if (addr_node == NULL || addr_node->type == NULL) {
    return false;
  }
  if (TypeIsVolatile(addr_node->type)) {
    return true;
  }
  return TypeIsPointer(addr_node->type) && addr_node->type->next != NULL &&
         TypeIsVolatile(addr_node->type->next);
}

static TargetInstruction* RV32ReuseAdjacentPostIncOldLoad(IRNode* node,
                                                          IRNode* addr_node) {
  if (node->inputs.length <= 2 || node->outputs.length != 0 ||
      (node->type != NULL && TypeIsVolatile(node->type)) ||
      (node->type != NULL && TypeIsIntegral(node->type) &&
       node->type->size > 4) ||
      RV32AddressPointsToVolatile(addr_node)) {
    return NULL;
  }
  IRNode* old_load = node->inputs.value.p[2];
  if (old_load == NULL || IRPrev(node) != old_load ||
      old_load->block != node->block || old_load->dest != NULL ||
      !IRIsLoadOnly(old_load) || old_load->inputs.length != 1 ||
      old_load->inputs.value.p[0] != addr_node ||
      (old_load->type != NULL && TypeIsVolatile(old_load->type)) ||
      (old_load->type != NULL && node->type != NULL &&
       (TypeUsesHardwareFloatRegister(old_load->type) !=
            TypeUsesHardwareFloatRegister(node->type) ||
        (TypeUsesHardwareFloatRegister(node->type) &&
         RV32FpIsDoubleWidth(old_load->type) !=
             RV32FpIsDoubleWidth(node->type)))) ||
      old_load->data.ptr == NULL) {
    return NULL;
  }
  TargetInstruction* old = GetLoweredNode(old_load);
  if (old == NULL || old->dest != NULL || RV32IsVarRegister(old) ||
      RV32IsConst(old) || RV32IsFixedRegister(old)) {
    return NULL;
  }
  return old;
}

static TargetInstruction* LowerInc(RV32Generator* rv, IRNode* node) {
  IRNode* addr_node = node->inputs.value.p[0];
  RV32Opcode ld_opcode;
  RV32Opcode st_opcode;
  switch (node->opcode) {
    case IR_OP(inc8):
      ld_opcode = RV32_OP(lb);
      st_opcode = RV32_OP(sb);
      break;
    case IR_OP(uinc8):
      ld_opcode = RV32_OP(lbu);
      st_opcode = RV32_OP(sb);
      break;
    case IR_OP(inc16):
      ld_opcode = RV32_OP(lh);
      st_opcode = RV32_OP(sh);
      break;
    case IR_OP(uinc16):
      ld_opcode = RV32_OP(lhu);
      st_opcode = RV32_OP(sh);
      break;
   case IR_OP(inc32):
      ld_opcode = RV32_OP(lw);
      st_opcode = RV32_OP(sw);
      break;
    case IR_OP(uinc32):
       ld_opcode = RV32_OP(lw);
       st_opcode = RV32_OP(sw);
       break;
    case IR_OP(inc64):
    case IR_OP(uinc64):
    case IR_OP(inca):
      ld_opcode = RV32_OP(lw);
      st_opcode = RV32_OP(sw);
     break;
    case IR_OP(incf):
      ld_opcode = RV32_OP(flw);
      st_opcode = RV32_OP(fsw);
     break;
    case IR_OP(incd):
      ld_opcode = RV32_OP(fld);
      st_opcode = RV32_OP(fsd);
     break;
    default:
      abort();
  }
  TargetInstruction* load = RV32ReuseAdjacentPostIncOldLoad(node, addr_node);
  if (load == NULL) {
    load = Load(rv, addr_node, ld_opcode);
  }
  TargetInstruction* inc;
  IRNode* amount_node = node->inputs.value.p[1];
  TargetInstruction* amount = GetLoweredNode(amount_node);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    amount = Materialize(rv, amount_node);
    inc =  Emit(rv, NewInstruction2(RV32FpIsDoubleWidth(node->type) ? RV32_OP(fadd_d) : RV32_OP(fadd_s), load, amount));
  } else  {
    inc =  AddImmediate(rv, load, RV32IntValue(amount));
  }
  Store(rv, addr_node, inc, st_opcode, false);
  return SetLoweredNode(node, inc);
}


static TargetInstruction* LowerDec(RV32Generator* rv, IRNode* node) {
  IRNode* addr_node = node->inputs.value.p[0];
  RV32Opcode ld_opcode;
  RV32Opcode st_opcode;
  switch (node->opcode) {
    case IR_OP(dec8):
      ld_opcode = RV32_OP(lb);
      st_opcode = RV32_OP(sb);
      break;
    case IR_OP(udec8):
      ld_opcode = RV32_OP(lbu);
      st_opcode = RV32_OP(sb);
      break;
    case IR_OP(dec16):
      ld_opcode = RV32_OP(lh);
      st_opcode = RV32_OP(sh);
      break;
    case IR_OP(udec16):
      ld_opcode = RV32_OP(lhu);
      st_opcode = RV32_OP(sh);
      break;
   case IR_OP(dec32):
      ld_opcode = RV32_OP(lw);
      st_opcode = RV32_OP(sw);
      break;
    case IR_OP(udec32):
       ld_opcode = RV32_OP(lw);
       st_opcode = RV32_OP(sw);
       break;
    case IR_OP(dec64):
    case IR_OP(udec64):
    case IR_OP(deca):
      ld_opcode = RV32_OP(lw);
      st_opcode = RV32_OP(sw);
     break;
    case IR_OP(decf):
      ld_opcode = RV32_OP(flw);
      st_opcode = RV32_OP(fsw);
     break;
    case IR_OP(decd):
      ld_opcode = RV32_OP(fld);
      st_opcode = RV32_OP(fsd);
     break;
    default:
      abort();
  }
  TargetInstruction* load = RV32ReuseAdjacentPostIncOldLoad(node, addr_node);
  if (load == NULL) {
    load = Load(rv, addr_node, ld_opcode);
  }
  TargetInstruction* inc;
  IRNode* amount_node = node->inputs.value.p[1];
  TargetInstruction* amount = GetLoweredNode(amount_node);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    amount = Materialize(rv, amount_node);
    inc =  Emit(rv, NewInstruction2(RV32FpIsDoubleWidth(node->type) ? RV32_OP(fsub_d) : RV32_OP(fsub_s), load, amount));
  } else  {
    inc =  AddImmediate(rv, load, -RV32IntValue(amount));
  }
  Store(rv, addr_node, inc, st_opcode, false);
  return SetLoweredNode(node, inc);}

static TargetInstruction* LowerGetBitField(RV32Generator* rv, IRNode* node) {
  TargetInstruction* value = Materialize(rv, node->inputs.value.p[0]);
  int bit_pos = (int)IRIntConstValue(node->inputs.value.p[1]);
  int bit_size = (int)IRIntConstValue(node->inputs.value.p[2]);
  if (TypeIsUnsigned(node->type)) {
    // Shift right by bit_pos
    // Mask with bit_size
    TargetInstruction* lsr = Emit(rv, NewInstruction2(RV32_OP(srai), value, GetIntConstant(rv, NULL, kTargetType32Bit, bit_pos)));
    uint64_t mask = bit_size == 64 ? -1LL : (UINT64_C(1) << bit_size) - 1;
    TargetInstruction* m = Emit(rv, NewInstruction2(RV32_OP(andi), lsr, GetIntConstant(rv, NULL, kTargetType32Bit, mask)));
    SetLoweredNode(node, m);
    return m;
  }
  // Shift left by 32 - (bit_pos + bit_size).  Top bit in bit 31.
  // Shift right by 32 - bit_size.
  TargetInstruction* lsl = Emit(rv, NewInstruction2(RV32_OP(slli), value, GetIntConstant(rv, NULL, kTargetType32Bit, 32 - (bit_pos + bit_size))));
  TargetInstruction* asr = Emit(rv, NewInstruction2(RV32_OP(srai), lsl, GetIntConstant(rv, NULL, kTargetType32Bit, 32 - bit_size)));

  SetLoweredNode(node, asr);
  return asr;
}

// Shift input left by bit_pos
// Mask input to bit_size bits (in correct position)
// Mask output by ~mask
// Or input into output.
static TargetInstruction* LowerSetBitField(RV32Generator* rv, IRNode* node) {
  IRNode* output_node = node->inputs.value.p[0];
  IRNode* input_node = node->inputs.value.p[1];
  int bit_pos = (int)IRIntConstValue(node->inputs.value.p[2]);
  int bit_size = (int)IRIntConstValue(node->inputs.value.p[3]);
  uint64_t mask = bit_size == 64 ? -1LL : (UINT64_C(1) << bit_size) - 1;
  mask <<= bit_pos;
  
  TargetInstruction* input = Materialize(rv, input_node);
  TargetInstruction* output = Materialize(rv, output_node);
  TargetInstruction* lsl = Emit(rv, NewInstruction2(RV32_OP(slli), input, GetIntConstant(rv, NULL, kTargetType32Bit, bit_pos)));
  TargetInstruction* m1 = Emit(rv, NewInstruction2(RV32_OP(andi), lsl, GetIntConstant(rv, NULL, kTargetType32Bit, mask)));

  TargetInstruction* m2 = Emit(rv, NewInstruction2(RV32_OP(andi), output, GetIntConstant(rv, NULL, kTargetType32Bit, ~mask)));
  TargetInstruction* result = Emit(rv, NewInstruction2(RV32_OP(or), m1, m2));
  SetLoweredNode(node, result);
  return result;
}

static TargetInstruction* FinishSignExtend(RV32Generator* rv, IRNode* node,
                                           TargetInstruction* lo) {
  if (NodeIsWideInt(node)) {
    TargetInstruction* hi = Emit(
        rv, NewInstruction2(RV32_OP(srai), lo,
                            GetIntConstant(rv, NULL, kTargetType32Bit, 31)));
    PairWideHalves(lo, hi);
    SetLoweredHi(node, hi);
    return SetLoweredNode(node, lo);
  }
  return FinishWithDest(rv, node, lo, RV32_OP(mv));
}

static TargetInstruction* LowerSignExtend(RV32Generator* rv, IRNode* node) {
  IRNode* input = node->inputs.value.p[0];
  TargetInstruction* value;
  if (NodeIsWideInt(input)) {
    TargetInstruction* unused_hi;
    MaterializeWide(rv, input, &value, &unused_hi);
  } else {
    value = Materialize(rv, input);
  }
  if (RV32IsSignedLoad(value)) {
    return FinishSignExtend(rv, node, value);
  }
  IRConstant* diff_value = node->inputs.value.p[1];
  int64_t diff = diff_value->value.ivalue;
  if (diff > 0) {
    return FinishSignExtend(rv, node, value);
  }
  diff = -diff;
  if (diff == 32 || diff == 0) {
    // The low word already holds the full source value (e.g. int -> long long);
    // only the high word (handled by FinishSignExtend) needs filling.
    return FinishSignExtend(rv, node,
                            Emit(rv, NewInstruction1(RV32_OP(mv), value)));
  }
  TargetInstruction* immed = GetIntConstant(rv, NULL, kTargetType32Bit, diff);
  TargetInstruction* lsl = Emit(rv, NewInstruction2(RV32_OP(slli), value, immed));
  TargetInstruction* asr = Emit(rv, NewInstruction2(RV32_OP(srai), lsl, immed));

  return FinishSignExtend(rv, node, asr);
}

static TargetInstruction* LowerAlign(RV32Generator* rv, IRNode* node) {
  TargetInstruction* value = Materialize(rv, node->inputs.value.p[0]);
  IRConstant* align = node->inputs.value.p[1];

  TargetInstruction* immed = GetIntConstant(rv, NULL, kTargetType32Bit, align->value.ivalue - 1);
  TargetInstruction* inv_immed = GetIntConstant(rv, NULL, kTargetType32Bit, ~(align->value.ivalue - 1));
  TargetInstruction* add = Emit(rv, NewInstruction2(RV32_OP(addi), value, immed));
  TargetInstruction* and = Emit(rv, NewInstruction2(RV32_OP(andi), add, inv_immed));

  SetLoweredNode(node, and);
  return and;
}

static TargetInstruction* PushArg(RV32Generator* rv, IRNode* node,
                                  TargetInstruction* inst, size_t offset) {
  if (node->type == NULL) {
    return Emit(rv, NewInstruction3(
                        RV32_OP(sw), inst, StackPointer(rv),
                        GetIntConstant(rv, node, kTargetType64Bit, offset)));
  }
  RV32Opcode opcode = RV32_OP(sw);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    opcode = RV32FpIsDoubleWidth(node->type) ? RV32_OP(fsd) : RV32_OP(fsw);
  }
  return Emit(rv, NewInstruction3(
                      opcode, inst, StackPointer(rv),
                      GetIntConstant(rv, node, kTargetType64Bit, offset)));
}

static TargetInstruction* PopArg(RV32Generator* rv, IRNode* node, size_t offset) {
  if (node->type == NULL) {
    return Emit(rv, NewInstruction2(
                        RV32_OP(lw), FramePointer(rv),
                        GetIntConstant(rv, node, kTargetType64Bit, offset)));
  }
  RV32Opcode opcode = RV32_OP(lw);
  if (TypeUsesHardwareFloatRegister(node->type)) {
    opcode = RV32FpIsDoubleWidth(node->type) ? RV32_OP(fld) : RV32_OP(flw);
  }
  return Emit(rv, NewInstruction2(
                      opcode, FramePointer(rv),
                      GetIntConstant(rv, node, kTargetType64Bit, offset)));
}


static TargetInstruction* LowerMemcpy(RV32Generator* rv, IRNode* node) {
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
  int src_offset_value = 0;
  GetRegAndOffset(rv, src_node, &src_addr, &src_offset);
  if (src_offset != NULL) {
    if (!RV32IsIntConst(src_offset)) {
      src_addr = AddValue(rv, src_addr, src_offset);
    } else {
      src_offset_value = (int)((TargetConstant*)src_offset)->value.ivalue;
    }
  }

  // Destination address.
  IRNode* dest_node = node->inputs.value.p[0];
  TargetInstruction* dest_addr;
  TargetInstruction* dest_offset;
  int dest_offset_value = 0;
  GetRegAndOffset(rv, dest_node, &dest_addr, &dest_offset);

  if (dest_offset != NULL) {
    if (!RV32IsIntConst(dest_offset)) {
      // We have an address and register for the address, add them together.
      dest_addr = AddValue(rv, dest_addr, dest_offset);
    } else {
      dest_offset_value = (int)((TargetConstant*)dest_offset)->value.ivalue;
    }
  }

  int length = (int)((IRConstant*)node->inputs.value.p[2])->value.ivalue;
  TargetInstruction* result = Memcpy(rv, dest_addr, src_addr, length,
                                     src_offset_value, dest_offset_value, true);

  SetLoweredNode(node, result);
  return result;
}

static TargetInstruction* LowerMemzero(RV32Generator* rv, IRNode* node) {
  // The memzero IR node has one input: the variable to zero.  We
  // emit this is as a call to memset using the size of the symbol unless
  // we can do it more efficiently.
  assert(node->inputs.length == 1);
  IRNode* addr_node = node->inputs.value.p[0];

  // Dest ddress.
  IRNode* dest_node = node->inputs.value.p[0];
  TargetInstruction* dest_addr;
  TargetInstruction* dest_offset;
  int offset_value = 0;
  GetRegAndOffset(rv, dest_node, &dest_addr, &dest_offset);

  if (dest_offset != NULL) {
    if (!RV32IsIntConst(dest_offset)) {
      // We have an address and register for the address, add them together.
      dest_addr = AddValue(rv, dest_addr, dest_offset);
    } else {
      offset_value = (int)((TargetConstant*)dest_offset)->value.ivalue;
    }
  }
  // Prefer the backing symbol's size, but fall back to the memzero node's type
  // when the destination is a symbol-less slot (e.g. an sret return location).
  Symbol* symbol = IRGetVariableSymbol(addr_node);
  int64_t zero_size = (symbol != NULL && symbol->type != NULL)
                          ? symbol->type->size
                          : (node->type != NULL ? node->type->size : 0);
  TargetInstruction* result =
      Memzero(rv, dest_addr, zero_size, offset_value);

  SetLoweredNode(node, result);
  return result;
}

typedef enum {
  kArgLocationRegister,
  kArgLocationRegisterPair,
  kArgLocationFPRegisterAggregate,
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
} ArgLocation;

typedef struct {
  TargetInstruction* source;
  TargetInstruction* destination;
  RV32Opcode opcode;
} RV32PendingArgMove;

static RV32PendingArgMove* NewPendingArgMove(TargetInstruction* source,
                                           TargetInstruction* destination,
                                           RV32Opcode opcode) {
  RV32PendingArgMove* move = malloc(sizeof(*move));
  move->source = source;
  move->destination = destination;
  move->opcode = opcode;
  return move;
}

static ArgLocation* NewArgLocationRegister(TargetInstruction* reg) {
  ArgLocation* loc = malloc(sizeof(ArgLocation));
  loc->type = kArgLocationRegister;
  loc->location.reg = reg;
  loc->reference_offset = 0;
  loc->second_reg = NULL;
  loc->second_offset = 0;
  return loc;
}

static ArgLocation* NewArgLocationPushed(ArgLocationType type, size_t offset) {
  ArgLocation* loc = malloc(sizeof(ArgLocation));
  loc->type = type;
  loc->location.offset = offset;
  loc->reference_offset = 0;
  loc->second_reg = NULL;
  loc->second_offset = 0;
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
  loc->second_offset = first_offset + 4;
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
  return loc;
}

// Build a list of RV32_OP(regarg) instructions to hold the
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
static TargetInstruction* BuildArgList(RV32Generator* rv, Vector* arg_locations) {
  TargetInstruction* result = NULL;
  // Find next -based argument and add it to the regargs instruction list.
  for (size_t i = 0; i < arg_locations->length; i++) {
    ArgLocation* loc = arg_locations->value.p[i];
    if (loc->type == kArgLocationRegister) {
      result =
          Emit(rv, NewInstruction2(RV32_OP(regarg), result, loc->location.reg));
    } else if (loc->type == kArgLocationRegisterPair ||
               loc->type == kArgLocationFPRegisterAggregate) {
      result =
          Emit(rv, NewInstruction2(RV32_OP(regarg), result, loc->location.reg));
      if (loc->second_reg != NULL) {
        result = Emit(rv,
                      NewInstruction2(RV32_OP(regarg), result, loc->second_reg));
      }
    }
  }
  return result;
}

// The RISC-V32 calling convention is very complex.  There are 8 integer and 8
// floating pointer registers that can be used to pass arguments.  Structs are
// particularly complex and how they are passed depends on their size and
// contents.
typedef struct {
  int count;
  TypeRecord* type[2];
  int offset[2];
} RV32FloatingAggregate;

static bool GetFloatingAggregate(TypeRecord* type,
                                 RV32FloatingAggregate* aggregate) {
  memset(aggregate, 0, sizeof(*aggregate));
  if (!TypeIsStructOrUnion(type) || type->info.struct_info->is_union ||
      type->info.struct_info->bases.length != 0) {
    return false;
  }
  Struct* info = type->info.struct_info;
  for (size_t i = 0; i < info->members.length; i++) {
    StructMember* member = info->members.value.p[i];
    if (member->is_static || member->is_member_function) {
      continue;
    }
    if (member->bit_size != 0 || member->symbol == NULL ||
        (!TypeUsesFloat32Representation(member->symbol->type) &&
         !RV32FpIsDoubleWidth(member->symbol->type)) ||
        aggregate->count == 2) {
      return false;
    }
    int n = aggregate->count++;
    aggregate->type[n] = member->symbol->type;
    aggregate->offset[n] = member->byte_offset;
  }
  return aggregate->count != 0;
}

static bool TypeIsWideInt(TypeRecord* t) {
  return t != NULL && TypeIsIntegral(t) && !TypeUsesHardwareFloatRegister(t) &&
         !TypeIsStructOrUnion(t) && !TypeIsArray(t) && !TypeIsPointer(t) &&
         t->size == 8;
}

static bool NodeIsWideInt(IRNode* node) {
  return node != NULL && TypeIsWideInt(node->type);
}

static bool IsRegisterPairAggregate(TypeRecord* type) {
  if (TypeIsWideInt(type)) {
    return true;
  }
  if (TypeIsMemberPointerAggregate(type)) {
    return true;
  }
  if (!TypeIsStructOrUnion(type)) {
    return false;
  }
  TypeRecordCalculateSize(type);
  return type->size > 4 && type->size <= 8;
}

static void MaterializeDoubleBits(RV32Generator* rv, IRNode* node,
                                  TargetInstruction** lo,
                                  TargetInstruction** hi) {
  TargetInstruction* value = Materialize(rv, node);
  TargetInstruction* newsp = AddImmediate(rv, StackPointer(rv), -16);
  TargetSetDest(newsp, StackPointer(rv));
  Emit(rv, NewInstruction3(
               RV32_OP(fsd), value, StackPointer(rv),
               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  *lo = Emit(rv, NewInstruction2(
      RV32_OP(lw), StackPointer(rv),
      GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  *hi = Emit(rv, NewInstruction2(
      RV32_OP(lw), StackPointer(rv),
      GetIntConstant(rv, NULL, kTargetType32Bit, 4)));
  TargetInstruction* restore = AddImmediate(rv, StackPointer(rv), 16);
  TargetSetDest(restore, StackPointer(rv));
  TargetAddUser(*lo, restore);
  TargetAddUser(*hi, restore);
  PairWideHalves(*lo, *hi);
}

static TargetInstruction* LowerCall(RV32Generator* rv, IRNode* node) {
  assert(node->inputs.length >= 1);
  size_t struct_area_size = 0;
  int next_int_arg_reg = 0;
  int next_fp_arg_reg = 0;
  size_t next_pushed_arg_offset = 0;
  Vector arg_locations;
  VectorInit(&arg_locations);
  IRNode* callee_node = node->inputs.value.p[0];
  // Do not rely on a static callee node's cached lowering: the same IR symbol
  // can survive across function generators after its old target instruction
  // has been destroyed.  Look the symbol up in this generator instead.  An
  // indirect callee is a value and must be materialized normally.
  TargetInstruction* addr =
      IRIsStaticVariable(callee_node)
          ? GetSymbol(rv, NULL, ((IRVariable*)callee_node)->symbol)
          : Materialize(rv, callee_node);
  TypeRecord* callee_type = callee_node->type;
  if (callee_type != NULL && TypeIsPointer(callee_type)) {
    callee_type = callee_type->next;
  }
  bool is_varargs_call = callee_type != NULL && TypeIsFunction(callee_type) &&
                         callee_type->info.function.varargs;
  size_t num_fixed_args =
      is_varargs_call ? callee_type->info.function.prototype.length : 0;
  bool has_hidden_struct_result = (node->flags & kIRStructReturnCall) != 0;

  // Phase 1:
  // Work out the locations for all arguments.  The first 8 go in argument
  // registers, split into integer and floating point sets.
  for (size_t i = 1; i < node->inputs.length; i++) {
    IRNode* arg_node = node->inputs.value.p[i];
    bool is_variadic_arg = is_varargs_call && (i - 1) >= num_fixed_args;
    bool is_hidden_struct_result = i == 1 && has_hidden_struct_result;
    RV32FloatingAggregate floating_aggregate;
    bool pass_floating_aggregate =
        !is_variadic_arg &&
        GetFloatingAggregate(arg_node->type, &floating_aggregate) &&
        next_fp_arg_reg + floating_aggregate.count <= RV32_NUM_FP_ARGS;
    if (is_hidden_struct_result) {
      TargetInstruction* arg_reg =
          IntArgumentRegister(rv, next_int_arg_reg++);
      VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
    } else if (pass_floating_aggregate) {
      TargetInstruction* first =
          FloatingPointArgumentRegister(rv, next_fp_arg_reg++);
      TargetInstruction* second =
          floating_aggregate.count == 2
              ? FloatingPointArgumentRegister(rv, next_fp_arg_reg++)
              : NULL;
      ArgLocation* location = NewArgLocationRegisterPair(first, second);
      location->type = kArgLocationFPRegisterAggregate;
      VectorAppend(&arg_locations, location);
    } else if (IsRegisterPairAggregate(arg_node->type) ||
               (is_variadic_arg && TypeUsesHardwareFloatRegister(arg_node->type) &&
                RV32FpIsDoubleWidth(arg_node->type))) {
      // Variadic 2*XLEN values use an even-numbered argument-register pair.
      // Once alignment consumes the final single register, the value is
      // passed wholly in an 8-byte-aligned stack slot.
      if (is_variadic_arg && (next_int_arg_reg & 1) != 0) {
        next_int_arg_reg++;
      }
      if (next_int_arg_reg + 1 < RV32_NUM_INT_ARGS) {
        TargetInstruction* first =
            IntArgumentRegister(rv, next_int_arg_reg++);
        TargetInstruction* second =
            IntArgumentRegister(rv, next_int_arg_reg++);
        VectorAppend(&arg_locations,
                     NewArgLocationRegisterPair(first, second));
      } else {
        next_pushed_arg_offset =
            (next_pushed_arg_offset + 7) & ~(size_t)7;
        VectorAppend(&arg_locations,
                     NewArgLocationPushedPair(next_pushed_arg_offset));
        next_pushed_arg_offset += 8;
      }
    } else if (TypeIsStructOrUnion(arg_node->type) ||
               TypeUsesLongDoubleRepresentation(arg_node->type)) {
      if (i == 1 && arg_node->opcode == IR_OP(structreturn) &&
          !has_hidden_struct_result) {
        // RVO (Return Value Optimization), passing structreturn as arg.
        TargetInstruction* arg_reg =
             IntArgumentRegister(rv, next_int_arg_reg++);
         VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
        continue;
      }
      // Struct or union that fit in a register are passed in a register.  If
      // they are bigger than 8 bytes they are passed by reference (first making
      // a copy on the stack).
      size_t struct_size = arg_node->type->size;
      if (struct_size <= 4) {
        if (next_int_arg_reg < RV32_NUM_INT_ARGS) {
          // Argument goes in an argument register.
          TargetInstruction* arg_reg =
              IntArgumentRegister(rv, next_int_arg_reg++);
          VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
        } else {
          // Need to push argument on to the stack.  But we do that in reverse
          // order so for now, we record that the arg location is on the stack.
          VectorAppend(
              &arg_locations,
              NewArgLocationPushed(kArgLocationPushed, next_pushed_arg_offset));
          next_pushed_arg_offset += 4;
        }
      } else {
        // The struct needs to be copied onto the stack and then its address
        // passed either in a register or on the stack.
        if (next_int_arg_reg < RV32_NUM_INT_ARGS) {
          // Argument goes in an argument register.
          TargetInstruction* arg_reg =
              IntArgumentRegister(rv, next_int_arg_reg++);
          VectorAppend(&arg_locations, NewArgLocationReferenceInRegister(
                                           arg_reg, struct_area_size));
        } else {
          VectorAppend(&arg_locations,
                       NewArgLocationReferenceOnStack(next_pushed_arg_offset,
                                                      struct_area_size));
          next_pushed_arg_offset += 4;
        }
        struct_area_size += struct_size;
      }
    } else if (TypeUsesHardwareFloatRegister(arg_node->type) && !is_variadic_arg) {
      if (next_fp_arg_reg < RV32_NUM_FP_ARGS) {
        // Argument goes in an argument register.
        TargetInstruction* arg_reg =
            FloatingPointArgumentRegister(rv, next_fp_arg_reg++);
        VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
      } else {
        // Need to push argument on to the stack.  But we do that in reverse
        // order so for now, we record that the arg location is on the stack.
        size_t arg_size = arg_node->type->size;
        next_pushed_arg_offset =
            (next_pushed_arg_offset + arg_size - 1) & ~(arg_size - 1);
        VectorAppend(
            &arg_locations,
            NewArgLocationPushed(kArgLocationPushed, next_pushed_arg_offset));
        next_pushed_arg_offset += arg_size;
      }
    } else {
      if (next_int_arg_reg < RV32_NUM_INT_ARGS) {
        // Argument goes in an argument register.
        TargetInstruction* arg_reg =
            IntArgumentRegister(rv, next_int_arg_reg++);
        VectorAppend(&arg_locations, NewArgLocationRegister(arg_reg));
      } else {
        // Need to push argument on to the stack.  But we do that in reverse
        // order so for now, we record that the arg location is on the stack.
        VectorAppend(
            &arg_locations,
            NewArgLocationPushed(kArgLocationPushed, next_pushed_arg_offset));
        next_pushed_arg_offset += 4;
      }
    }
  }

  // Phase 2:
  // Decrement the stack pointer to make space for the stack args
  size_t total_stack_size =
      (struct_area_size + next_pushed_arg_offset + 15) & ~(size_t)15;
  if (total_stack_size > 0) {
    TargetInstruction* newsp =
        AddImmediate(rv, StackPointer(rv), -total_stack_size);
    TargetSetDest(newsp, StackPointer(rv));
    //Emit(rv, NewInstruction2(RV32_OP(rmov), StackPointer(rv), newsp));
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
        // Copy struct onto stack.
        // NOTE: the ABI says that these are passed by reference, but that
        // means they are not copied and the callee can modify the original.
        // This seems wrong to me.
        TargetInstruction* arg = Materialize(rv, arg_node);
        Memcpy(rv, StackPointer(rv), arg, (int)size, 0,
               (int)(arg_location->reference_offset + next_pushed_arg_offset), false);
        break;
      }
      default:
        break;
    }
  }

  bool will_tail_call = (node->flags & kIRTailCall) != 0 &&
                        total_stack_size == 0 &&
                        rv->base.stack_frame_size == 0;
  TargetInstruction* staged_target = NULL;
  if ((int)addr->opcode != (int)RV32_OP(symbol)) {
    // t2 is reserved from general allocation and from the argument parallel
    // copy resolver, so it keeps the target intact while argument registers
    // are populated.  A tail call needs this as much as a call does: the
    // target may otherwise sit in an argument register.
    staged_target =
        Emit(rv, NewInstruction2(RV32_OP(mv), Tmp2(rv), addr));
    rv->stages_tail_target |= will_tail_call;
  }

  // Phase 4:
  // Pass through all args, in reverse order, pushing those not passed in
  // registers and moving the register arguments into their argument
  // registers.
  //
  // TODO: figure out if we can just set the dest to the reg.
  Vector pending_arg_moves;
  VectorInit(&pending_arg_moves);
  for (size_t i = node->inputs.length - 1; i >= 1; i--) {
    IRNode* arg_node = node->inputs.value.p[i];
    ArgLocation* arg_location = arg_locations.value.p[i - 1];
    bool is_variadic_arg = is_varargs_call && (i - 1) >= num_fixed_args;
    bool pass_float_as_int =
        is_variadic_arg && TypeUsesHardwareFloatRegister(arg_node->type);
    switch (arg_location->type) {
      case kArgLocationFPRegisterAggregate: {
        RV32FloatingAggregate aggregate;
        if (!GetFloatingAggregate(arg_node->type, &aggregate)) {
          assert(false);
        }
        TargetInstruction* address = Materialize(rv, arg_node);
        for (int member = 0; member < aggregate.count; member++) {
          RV32Opcode load_opcode =
              RV32FpIsDoubleWidth(aggregate.type[member]) ? RV32_OP(fld) : RV32_OP(flw);
          RV32Opcode move_opcode =
              RV32FpIsDoubleWidth(aggregate.type[member]) ? RV32_OP(fmv_d)
                                                   : RV32_OP(fmv_s);
          TargetInstruction* value = Emit(rv, NewInstruction2(
              load_opcode, address,
              GetIntConstant(rv, NULL, kTargetType32Bit,
                             aggregate.offset[member])));
          TargetInstruction* destination =
              member == 0 ? arg_location->location.reg
                          : arg_location->second_reg;
          VectorAppend(&pending_arg_moves,
                       NewPendingArgMove(value, destination, move_opcode));
        }
        break;
      }
      case kArgLocationRegisterPair: {
        if (TypeUsesHardwareFloatRegister(arg_node->type)) {
          TargetInstruction *lo, *hi;
          MaterializeDoubleBits(rv, arg_node, &lo, &hi);
          VectorAppend(&pending_arg_moves,
                       NewPendingArgMove(lo, arg_location->location.reg,
                                         RV32_OP(mv)));
          VectorAppend(&pending_arg_moves,
                       NewPendingArgMove(hi, arg_location->second_reg,
                                         RV32_OP(mv)));
          break;
        }
        if (NodeIsWideInt(arg_node)) {
          TargetInstruction *lo, *hi;
          MaterializeWide(rv, arg_node, &lo, &hi);
          VectorAppend(&pending_arg_moves,
                       NewPendingArgMove(lo, arg_location->location.reg,
                                         RV32_OP(mv)));
          VectorAppend(&pending_arg_moves,
                       NewPendingArgMove(hi, arg_location->second_reg,
                                         RV32_OP(mv)));
          break;
        }
        TargetInstruction* address = Materialize(rv, arg_node);
        TargetInstruction* first = Emit(rv, NewInstruction2(
            RV32_OP(lw), address,
            GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
        TargetInstruction* second = Emit(rv, NewInstruction2(
            RV32_OP(lw), address,
            GetIntConstant(rv, NULL, kTargetType32Bit, 4)));
        VectorAppend(&pending_arg_moves,
                     NewPendingArgMove(first, arg_location->location.reg,
                                       RV32_OP(mv)));
        VectorAppend(&pending_arg_moves,
                     NewPendingArgMove(second, arg_location->second_reg,
                                       RV32_OP(mv)));
        break;
      }
      case kArgLocationPushedPair: {
        if (TypeUsesHardwareFloatRegister(arg_node->type)) {
          TargetInstruction* value = Materialize(rv, arg_node);
          Emit(rv, NewInstruction3(
                       RV32_OP(fsd), value, StackPointer(rv),
                       GetIntConstant(rv, NULL, kTargetType32Bit,
                                      arg_location->location.offset)));
          break;
        }
        TargetInstruction* address = Materialize(rv, arg_node);
        TargetInstruction* first = Emit(rv, NewInstruction2(
            RV32_OP(lw), address,
            GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
        TargetInstruction* second = Emit(rv, NewInstruction2(
            RV32_OP(lw), address,
            GetIntConstant(rv, NULL, kTargetType32Bit, 4)));
        Emit(rv, NewInstruction3(
                     RV32_OP(sw), first, StackPointer(rv),
                     GetIntConstant(rv, NULL, kTargetType64Bit,
                                    arg_location->location.offset)));
        Emit(rv, NewInstruction3(
                     RV32_OP(sw), second, StackPointer(rv),
                     GetIntConstant(rv, NULL, kTargetType64Bit,
                                    arg_location->second_offset)));
        break;
      }
      case kArgLocationPassedByReferenceInRegister: {
        // Struct passed by reference in a register.  The reference_offset
        // contains the offset from the to of the pushed args to the copied
        // struct.
        TargetInstruction* arg = AddImmediate(
            rv, StackPointer(rv),
            arg_location->reference_offset + next_pushed_arg_offset);
        VectorAppend(&pending_arg_moves,
                     NewPendingArgMove(arg, arg_location->location.reg,
                                       RV32_OP(mv)));
        break;
      }
      case kArgLocationPassedByReferenceOnStack: {
        // Struct passed by reference on the stack.
        TargetInstruction* arg = AddImmediate(
            rv, StackPointer(rv),
            arg_location->reference_offset + next_pushed_arg_offset);
        PushArg(rv, arg_node, arg, arg_location->location.offset);
        break;
      }
      case kArgLocationPushed: {
        TargetInstruction* arg = Materialize(rv, arg_node);
        if (pass_float_as_int) {
          arg = Emit(rv, NewInstruction1(!TypeUsesFloat32Representation(
                                             arg_node->type)
                                             ? RV32_OP(fmv_x_d)
                                             : RV32_OP(fmv_x_w),
                                       arg));
          Emit(rv, NewInstruction3(
                       RV32_OP(sw), arg, StackPointer(rv),
                       GetIntConstant(rv, arg_node, kTargetType64Bit,
                                      arg_location->location.offset)));
        } else if (TypeIsStructOrUnion(arg_node->type) ||
                   TypeUsesLongDoubleRepresentation(arg_node->type)) {
          size_t size = arg_node->type->size;
          if (size <= 8) {
            // A struct less than 8 bytes is passed directly on stack.  The
            // Materialize call will result in the address of the struct.  We
            // need to load it.
            arg = Emit(rv, NewInstruction2(
                               RV32_OP(lw), arg,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
          }
        }
        if (!pass_float_as_int) {
          PushArg(rv, arg_node, arg, arg_location->location.offset);
        }
        break;
      }
      case kArgLocationRegister: {
        // Argument is in a register.
        TargetInstruction* arg = Materialize(rv, arg_node);
        if (TypeIsStructOrUnion(arg_node->type) ||
            TypeUsesLongDoubleRepresentation(arg_node->type)) {
          size_t size = arg_node->type->size;
          if (size <= 8) {
            // A struct less than 8 bytes is passed in a register.  The
            // Materialize call will result in the address of the struct.  We
            // need to load it.
            arg = Emit(rv, NewInstruction2(
                               RV32_OP(lw), arg,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
          }
        }
        RV32Opcode mov_opcode = RV32_OP(mv);
        if (pass_float_as_int) {
          arg = Emit(rv, NewInstruction1(!TypeUsesFloat32Representation(
                                             arg_node->type)
                                             ? RV32_OP(fmv_x_d)
                                             : RV32_OP(fmv_x_w),
                                       arg));
          VectorAppend(&pending_arg_moves,
                       NewPendingArgMove(arg, arg_location->location.reg,
                                         RV32_OP(mv)));
          break;
        } else if (TypeUsesHardwareFloatRegister(arg_node->type)) {
          if (RV32FpIsDoubleWidth(arg_node->type)) {
            mov_opcode = RV32_OP(fmv_d);
          } else {
            mov_opcode = RV32_OP(fmv_s);
          }
        }
        VectorAppend(&pending_arg_moves,
                     NewPendingArgMove(arg, arg_location->location.reg,
                                       mov_opcode));
        break;
      }
    }
  }

  for (size_t i = 0; i < pending_arg_moves.length; i++) {
    RV32PendingArgMove* pending = pending_arg_moves.value.p[i];
    TargetInstruction* move = Emit(
        rv, NewInstruction2(pending->opcode, pending->destination,
                            pending->source));
    move->flags |= RV32_INST_ARG_MOVE;
  }

  // Finally emit the call instruction containing the address
  // to call, as its first operand and a linked list of regarg
  // pseudo-instructions as its second operand.  This list makes
  // the lifetime of the registers allocated for argument passing
  // extend to the call site, thus enabling the register allocator
  // to keep them from being used before the call.
  RV32Opcode opcode;
  TargetInstruction* call;
  
  // If the node has been identified as a tail call by the IR
  // optimizer we might be able to convert it to a jump.
  //
  // Possible optimization: if the arguments don't contain an address in
  // the current stack frame we can allow tail calls when we have space
  // allocated on the stack.  I don't know how to detect that though.
  bool can_be_tail_call = will_tail_call;
  if (staged_target != NULL) {
    addr = staged_target;
  }

  if (can_be_tail_call) {
    // Tail call.
    // Add a restore instruction and replace the call with a jump.
    if (RV32IsExpression(addr)) {
      // The address is calculated inside the function body.  It needs
      // to survive a restore operation so we need to put it in
      // a temp register.  All 't' regs should not be allocated now
      // since we are leaving the function.
      BuildArgList(rv, &arg_locations);
      TargetInstruction* mv = Emit(rv, NewInstruction1(RV32_OP(mv), addr));
      mv->dest = Tmp(rv);
      Emit(rv, NewInstruction(RV32_OP(restore)));
      call = Emit(rv, NewInstruction1(RV32_OP(jr), Tmp(rv)));
    } else {
      Emit(rv, NewInstruction(RV32_OP(restore)));
      BuildArgList(rv, &arg_locations);
      if (((int)addr->opcode == (int)RV32_OP(symbol))) {
        // Direct tail call to a known function: a plain jump to the symbol.
        call = Emit(rv, NewInstruction1(RV32_OP(j), addr));
      } else {
        // Tail call through a register-held address (e.g. a function pointer,
        // including a constant null that lowers to x0): an indirect jump.
        call = Emit(rv, NewInstruction1(RV32_OP(jr), addr));
      }
    }
    rv->base.num_calls--;
  } else {
    if (((int)addr->opcode == (int)RV32_OP(symbol))) {
      // Calling a symbol, use a regular 'call' instruction.
      opcode = TypeUsesHardwareFloatRegister(node->type) ? RV32_OP(callf) : RV32_OP(call);
    } else {
      // Calling through a register, rcall.
      opcode = TypeUsesHardwareFloatRegister(node->type) ? RV32_OP(rcallf) : RV32_OP(rcall);
    }
    call =
        Emit(rv, NewInstruction2(opcode, addr, BuildArgList(rv, &arg_locations)));

    // Increment the stack pointer again to remove pushed args.
    if (total_stack_size > 0) {
      TargetInstruction* newsp =
          AddImmediate(rv, StackPointer(rv), total_stack_size);
      TargetSetDest(newsp, StackPointer(rv));
      // Emit(rv, NewInstruction2(RV32_OP(rmov), StackPointer(rv), newsp));
    }
  }
  TargetInstruction* result = call;
  if (!can_be_tail_call) {
    RV32Opcode mov_opcode = RV32_OP(mv);
    if (node->type != NULL && TypeUsesHardwareFloatRegister(node->type)) {
      mov_opcode = RV32FpIsDoubleWidth(node->type) ? RV32_OP(fmv_d) : RV32_OP(fmv_s);
    }
    TargetInstruction* dest = GetDestInstruction(rv, node);
    if (dest != NULL) {
      result = SetDestOrMove(rv, call, dest, mov_opcode);
    } else {
      result = Emit(rv, NewInstruction1(mov_opcode, call));
    }
    if (NodeIsWideInt(node)) {
      TargetInstruction* a1 = IntArgumentRegister(rv, 1);
      TargetInstruction* hi =
          Emit(rv, NewInstruction1(RV32_OP(mv), a1));
      PairWideHalves(result, hi);
      SetLoweredHi(node, hi);
    }
    SetLoweredNode(node, result);
  } else {
    SetLoweredNode(node, call);
  }

  VectorDestructWithContents(&arg_locations, NULL, /*free_element=*/true);
  VectorDestructWithContents(&pending_arg_moves, NULL, /*free_element=*/true);
  return result;
}

// A computed branch is used to branch to a dense switch table consisting
// of a sequence of 'j' instructions to the case labels.  Each instruction
// is 4 bytes long.  The instruction sequence for the computed branch is:
//
// entry: t0 = index into table.
// slli t1, t0, 2      - byte offset into table
// auipc t2, 0        - high 20 bits of pc at this instruction
// addi t2, t2, t1     - address of jump instruction
// jalr x0, t2, 12    - jump to jump instruction + 12
//
// The offset in the jalr instruction is because the auipc instruction
// is 12 bytes before the branch table start.  The value of t2 is the
// pc of the auipc instruction plus the offset into the table.

static TargetInstruction* LowerComputedBranch(RV32Generator* rv, IRNode* node) {
  assert(node->inputs.length == 1);
  TargetInstruction* value = GetLoweredNode(node->inputs.value.p[0]);
  TargetInstruction* slli =
      Emit(rv, NewInstruction2(RV32_OP(slli), value,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 2)));
  TargetInstruction* auipc =
      Emit(rv, NewInstruction1(RV32_OP(auipc),
                               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  TargetInstruction* add = Emit(rv, NewInstruction2(RV32_OP(add), auipc, slli));
  TargetInstruction* jalr =
      Emit(rv, NewInstruction3(RV32_OP(jalr), Zero(rv), add,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 12)));
  jalr->flags |= TARGET_INST_TABLE_JUMP;
  SetLoweredNode(node, jalr);
  return jalr;
}

// The first input is the address of the 'ap' variable.  The second is the
// address of the last named function argument. The prologue saves the first
// unnamed integer argument at s0; when the argument registers are exhausted,
// s0 is also the address of the first stack argument.
static TargetInstruction* LowerBuiltinVaStart(RV32Generator* rv, IRNode* node) {
  TargetInstruction* s0 = Emit(rv, NewInstruction(RV32_OP(fp)));
  // Odd named-arg counts leave a0 at an 8-byte boundary, so the first unnamed
  // register (a1, a3, ...) is saved at s0+4.  Point va_list at that slot.
  if ((rv->num_int_arg_regs & 1) != 0) {
    s0 = Emit(rv, NewInstruction2(
                      RV32_OP(addi), s0,
                      GetIntConstant(rv, NULL, kTargetType32Bit, 4)));
  }
  TargetInstruction* addr;
  TargetInstruction* offset;
  bool on_stack = GetRegAndOffset(rv, node->inputs.value.p[0], &addr, &offset);
  if (!on_stack) {
    TargetInstruction* mv = Emit(rv, NewInstruction1(RV32_OP(mv), s0));
    mv->dest = addr;
    return SetLoweredNode(node, addr);
  }
  return SetLoweredNode(node,
                        Emit(rv, NewInstruction3(RV32_OP(sw), s0, addr, offset)));
}

// The first input is &ap.  The 'ap' variable contains the address of the
// current argument (starts at s0).  The code is:
// ld t0, 0(ap)  // Address of current arg.
// ld a0, 0(t1)      // Load current arg.
// addi t0, t0, 8    // Next arg
// sd t0, 0(a0)      // Update

static TargetInstruction* LowerBuiltinVaArg(RV32Generator* rv, IRNode* node) {
  TargetInstruction* ap_addr;
  TargetInstruction* ap_offset;
  bool on_stack =
      GetRegAndOffset(rv, node->inputs.value.p[0], &ap_addr, &ap_offset);
  TargetInstruction* ap_load;
  if (!on_stack) {
    ap_load = ap_addr;
  } else {
    ap_load = Emit(rv, NewInstruction2(RV32_OP(lw), ap_addr, ap_offset));
  }
  TargetInstruction* result;
  size_t arg_size = 4;
  bool is_eight = node->type != NULL && node->type->size > 4 &&
                  !TypeIsStructOrUnion(node->type) &&
                  !TypeUsesLongDoubleRepresentation(node->type);
  if (is_eight) {
    ap_load = Emit(rv, NewInstruction2(
                           RV32_OP(addi), ap_load,
                           GetIntConstant(rv, NULL, kTargetType32Bit, 7)));
    ap_load = Emit(rv, NewInstruction2(
                           RV32_OP(andi), ap_load,
                           GetIntConstant(rv, NULL, kTargetType32Bit, -8)));
    arg_size = 8;
  }
  if (TypeIsStructOrUnion(node->type) &&
      node->type->info.struct_info->size <= 16) {
    // Aggregates no larger than 2*XLEN are stored inline in the integer
    // argument-register save area (or inline on the stack).  The IR represents
    // aggregate values by address, so return the current va_list pointer rather
    // than interpreting the first XLEN bytes as an indirect pointer.
    size_t struct_size = node->type->info.struct_info->size;
    if (struct_size > 8) {
      ap_load = Emit(rv, NewInstruction2(
                             RV32_OP(addi), ap_load,
                             GetIntConstant(rv, NULL, kTargetType32Bit, 15)));
      ap_load = Emit(rv, NewInstruction2(
                             RV32_OP(andi), ap_load,
                             GetIntConstant(rv, NULL, kTargetType32Bit, -16)));
    }
    result = ap_load;
    arg_size = (struct_size + 3) & ~(size_t)3;
  } else if (TypeUsesLongDoubleRepresentation(node->type) ||
             (TypeIsStructOrUnion(node->type) &&
              node->type->info.struct_info->size > 16)) {
    // Hidden pointer in one XLEN slot.  Load it; do not 8-align as if this
    // were a scalar long long, or va_arg would skip the next argument.
    result = Emit(rv, NewInstruction2(RV32_OP(lw), ap_load,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
    arg_size = 4;
  } else if (TypeUsesHardwareFloatRegister(node->type)) {
    result = Emit(rv, NewInstruction2(RV32_OP(fld), ap_load,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  } else if (NodeIsWideInt(node)) {
    result = Emit(rv, NewInstruction2(RV32_OP(lw), ap_load,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
    TargetInstruction* hi = Emit(rv, NewInstruction2(
        RV32_OP(lw), ap_load,
        GetIntConstant(rv, NULL, kTargetType32Bit, 4)));
    PairWideHalves(result, hi);
    SetLoweredHi(node, hi);
  } else {
    result = Emit(rv, NewInstruction2(RV32_OP(lw), ap_load,
                               GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  }
  TargetInstruction* addi =
      Emit(rv, NewInstruction2(RV32_OP(addi), ap_load,
                               GetIntConstant(rv, NULL, kTargetType32Bit,
                                              arg_size)));
  if (on_stack) {
    Emit(rv, NewInstruction3(RV32_OP(sw), addi, ap_addr, ap_offset));
  } else {
    TargetInstruction* mv = Emit(rv, NewInstruction1(RV32_OP(mv), addi));
    mv->dest = ap_load;
  }
  return SetLoweredNode(node, result);
}

static TargetInstruction* LowerBuiltinVaEnd(RV32Generator* rv, IRNode* node) {
  // Nothing to do for va_end.
  return NULL;
}

static TargetInstruction* LowerBuiltinVaCopy(RV32Generator* rv, IRNode* node) {
  TargetInstruction* dest_addr;
  TargetInstruction* dest_offset;
  bool dest_on_stack =
      GetRegAndOffset(rv, node->inputs.value.p[0], &dest_addr, &dest_offset);

  TargetInstruction* src_addr;
  TargetInstruction* src_offset;
  bool src_on_stack =
      GetRegAndOffset(rv, node->inputs.value.p[1], &src_addr, &src_offset);
  TargetInstruction* value =
      src_on_stack
          ? Emit(rv, NewInstruction2(RV32_OP(lw), src_addr, src_offset))
          : src_addr;

  if (dest_on_stack) {
    return SetLoweredNode(
        node, Emit(rv,
                   NewInstruction3(RV32_OP(sw), value, dest_addr, dest_offset)));
  }
  TargetInstruction* move = Emit(rv, NewInstruction1(RV32_OP(mv), value));
  move->dest = dest_addr;
  return SetLoweredNode(node, dest_addr);
}

static TargetInstruction* LowerLocation(RV32Generator* rv, IRNode* node) {
  IRLocation* loc = (IRLocation*)node;
  return SetLoweredNode(node, Emit(rv, TargetNewLocation(loc)));
}

static TargetInstruction* LowerStackPointerOps(RV32Generator* rv, IRNode* node) {
  switch (node->opcode) {
    case IR_OP(decsp): {
      TargetInstruction* size = Materialize(rv, node->inputs.value.p[0]);
      TargetInstruction* new_sp;
      if (TargetIsConst(size)) {
        int64_t s = RV32IntValue(size);
        new_sp = AddImmediate(rv, StackPointer(rv), -s);
      } else {
        new_sp = Emit(rv, NewInstruction2(RV32_OP(sub), StackPointer(rv), size));
      }
      new_sp->dest = StackPointer(rv);
      return new_sp;
    }
    case IR_OP(savesp): {
      // One operand, a temp to hold stack pointer.  The move has to reach the
      // instruction stream: without it the temp keeps whatever the register
      // happened to hold, which is where a variable-length array's base address
      // was coming from.
      TargetInstruction* tmp = Materialize(rv, node->inputs.value.p[0]);
      TargetInstruction* mv =
          Emit(rv, NewInstruction1(RV32_OP(mv), StackPointer(rv)));
      mv->dest = tmp;
      return tmp;
    }
    case IR_OP(restoresp): {
      TargetInstruction* tmp = Materialize(rv, node->inputs.value.p[0]);
      TargetInstruction* mv = Emit(rv, NewInstruction1(RV32_OP(mv), tmp));
      mv->dest = StackPointer(rv);
      return mv->dest;
    }
    default:
      assert(false);
      return NULL;
  }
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
    default:
      assert(false && "RISC-V32 atomics require a 1/2/4-byte object");
      return 2;
  }
}

static TargetInstruction* AtomicAddress(RV32Generator* rv, IRNode* addr_node) {
  TargetInstruction* base;
  TargetInstruction* offset;
  GetRegAndOffset(rv, addr_node, &base, &offset);
  if (offset == NULL || TargetIsZero(offset)) {
    return base;
  }
  if (TargetIsConst(offset)) {
    return AddImmediate(rv, base, RV32IntValue(offset));
  }
  return Emit(rv, NewInstruction2(RV32_OP(add), base, offset));
}

static void SetAtomicMetadata(TargetInstruction* inst, TypeRecord* value_type,
                              int success_order, int failure_order,
                              bool weak) {
  inst->flags |= AtomicAccessLog2(value_type) << RV32_ATOMIC_SIZE_SHIFT;
  inst->flags |= success_order << RV32_ATOMIC_ORDER_SHIFT;
  inst->flags |= failure_order << RV32_ATOMIC_FAILURE_ORDER_SHIFT;
  if (weak) {
    inst->flags |= RV32_ATOMIC_WEAK;
  }
}

static TargetInstruction* FinishAtomicValue(RV32Generator* rv, IRNode* node,
                                             TargetInstruction* inst) {
  Emit(rv, inst);
  TargetInstruction* dest = GetDestInstruction(rv, node);
  if (dest != NULL) {
    inst = SetDestOrMove(rv, inst, dest, RV32_OP(mv));
  }
  return SetLoweredNode(node, inst);
}

static TargetInstruction* LowerAtomic64(RV32Generator* rv, IRNode* node) {
  IRNode* addr_node = node->inputs.value.p[0];
  TargetInstruction* addr = AtomicAddress(rv, addr_node);
  int op = 0;
  TargetInstruction* a_lo = NULL;
  TargetInstruction* a_hi = NULL;
  TargetInstruction* b_lo = NULL;
  TargetInstruction* b_hi = NULL;
  bool wide_result = false;
  bool scalar_result = false;

  switch (node->opcode) {
    case IR_OP(atomic_load):
      op = 1;
      wide_result = true;
      break;
    case IR_OP(atomic_store):
      op = 2;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      break;
    case IR_OP(atomic_fetch_add):
      op = 3;
      wide_result = true;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      break;
    case IR_OP(atomic_fetch_sub):
      op = 4;
      wide_result = true;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      break;
    case IR_OP(atomic_add_fetch):
      op = 5;
      wide_result = true;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      break;
    case IR_OP(atomic_sub_fetch):
      op = 6;
      wide_result = true;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      break;
    case IR_OP(atomic_exchange):
      op = 10;
      wide_result = true;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      break;
    case IR_OP(atomic_compare_exchange_bool):
      op = 7;
      scalar_result = true;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      MaterializeWide(rv, node->inputs.value.p[2], &b_lo, &b_hi);
      break;
    case IR_OP(atomic_compare_exchange_val):
      op = 8;
      wide_result = true;
      MaterializeWide(rv, node->inputs.value.p[1], &a_lo, &a_hi);
      MaterializeWide(rv, node->inputs.value.p[2], &b_lo, &b_hi);
      break;
    case IR_OP(atomic_compare_exchange_n):
      op = 9;
      scalar_result = true;
      a_lo = Materialize(rv, node->inputs.value.p[1]);
      MaterializeWide(rv, node->inputs.value.p[2], &b_lo, &b_hi);
      break;
    default:
      assert(false);
      return NULL;
  }

  TargetInstruction* zero = Zero(rv);
  if (a_lo == NULL) a_lo = zero;
  if (a_hi == NULL) a_hi = zero;
  if (b_lo == NULL) b_lo = zero;
  if (b_hi == NULL) b_hi = zero;

  TargetInstruction* newsp = AddImmediate(rv, StackPointer(rv), -32);
  TargetSetDest(newsp, StackPointer(rv));
  TargetInstruction* sp = StackPointer(rv);
  Emit(rv, NewInstruction3(RV32_OP(sw), a_lo, sp,
                           GetIntConstant(rv, NULL, kTargetType32Bit, 0)));
  Emit(rv, NewInstruction3(RV32_OP(sw), a_hi, sp,
                           GetIntConstant(rv, NULL, kTargetType32Bit, 4)));
  Emit(rv, NewInstruction3(RV32_OP(sw), b_lo, sp,
                           GetIntConstant(rv, NULL, kTargetType32Bit, 8)));
  Emit(rv, NewInstruction3(RV32_OP(sw), b_hi, sp,
                           GetIntConstant(rv, NULL, kTargetType32Bit, 12)));

  TargetInstruction* sp_copy =
      Emit(rv, NewInstruction1(RV32_OP(mv), StackPointer(rv)));
  TargetInstruction* bslot = AddImmediate(rv, sp_copy, 8);
  TargetInstruction* out_slot =
      (wide_result || scalar_result) ? AddImmediate(rv, sp_copy, 16) : zero;
  TargetInstruction* op_reg = Emit(
      rv, NewInstruction1(RV32_OP(li),
                          GetIntConstant(rv, NULL, kTargetType32Bit, op)));

  TargetInstruction* arg2 =
      SetDestOrMove(rv, sp_copy, IntArgumentRegister(rv, 2), RV32_OP(mv));
  TargetInstruction* arg3 =
      SetDestOrMove(rv, bslot, IntArgumentRegister(rv, 3), RV32_OP(mv));
  TargetInstruction* arg4 =
      SetDestOrMove(rv, out_slot, IntArgumentRegister(rv, 4), RV32_OP(mv));
  TargetInstruction* arg1 =
      SetDestOrMove(rv, addr, IntArgumentRegister(rv, 1), RV32_OP(mv));
  TargetInstruction* arg0 =
      SetDestOrMove(rv, op_reg, IntArgumentRegister(rv, 0), RV32_OP(mv));

  TargetInstruction* regarg =
      Emit(rv, NewInstruction2(RV32_OP(regarg), NULL, arg4));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg3));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg2));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg1));
  regarg = Emit(rv, NewInstruction2(RV32_OP(regarg), regarg, arg0));

  TargetInstruction* sym =
      GetSymbol(rv, NULL, GetLibcallSymbol("__davecc_atomic64"));
  Emit(rv, NewInstruction2(RV32_OP(call), sym, regarg));
  rv->not_leaf = true;
  rv->base.num_calls++;

  TargetInstruction* lo = NULL;
  TargetInstruction* hi = NULL;
  if (wide_result || scalar_result) {
    lo = Emit(rv, NewInstruction2(
                     RV32_OP(lw), sp,
                     GetIntConstant(rv, NULL, kTargetType32Bit, 16)));
    if (wide_result) {
      hi = Emit(rv, NewInstruction2(
                       RV32_OP(lw), sp,
                       GetIntConstant(rv, NULL, kTargetType32Bit, 20)));
    }
  }
  TargetInstruction* restore = AddImmediate(rv, StackPointer(rv), 32);
  TargetSetDest(restore, StackPointer(rv));
  if (lo != NULL) {
    TargetAddUser(lo, restore);
  }
  if (hi != NULL) {
    TargetAddUser(hi, restore);
  }

  if (wide_result) {
    PairWideHalves(lo, hi);
    SetLoweredHi(node, hi);
    return SetLoweredNode(node, lo);
  }
  if (scalar_result) {
    return FinishWithDest(rv, node, lo, RV32_OP(mv));
  }
  return SetLoweredNode(node, restore);
}

static TargetInstruction* LowerAtomic(RV32Generator* rv, IRNode* node) {
  if (node->opcode == IR_OP(atomic_fence)) {
    TargetInstruction* inst = NewInstruction(RV32_OP(atomic_fence));
    SetAtomicMetadata(inst, NewTypeRecordWithSize(kTypeInt, kQualPlain),
                      AtomicIRConstant(node->inputs.value.p[0]), 0, false);
    Emit(rv, inst);
    return SetLoweredNode(node, inst);
  }

  IRNode* addr_node = node->inputs.value.p[0];
  TypeRecord* value_type = addr_node->type->next;
  assert(value_type != NULL);
  if (value_type->size == 8) {
    return LowerAtomic64(rv, node);
  }
  TargetInstruction* addr = AtomicAddress(rv, addr_node);
  TargetInstruction* inst = NULL;

  switch (node->opcode) {
    case IR_OP(atomic_load):
      inst = NewInstruction1(RV32_OP(atomic_load), addr);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[1]), 0, false);
      return FinishAtomicValue(rv, node, inst);

    case IR_OP(atomic_store): {
      TargetInstruction* value = Materialize(rv, node->inputs.value.p[1]);
      inst = NewInstruction2(RV32_OP(atomic_store), value, addr);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[2]), 0, false);
      Emit(rv, inst);
      return SetLoweredNode(node, inst);
    }

    case IR_OP(atomic_fetch_add):
    case IR_OP(atomic_fetch_sub):
    case IR_OP(atomic_add_fetch):
    case IR_OP(atomic_sub_fetch): {
      RV32Opcode opcode =
          node->opcode == IR_OP(atomic_fetch_add)
              ? RV32_OP(atomic_fetch_add)
              : node->opcode == IR_OP(atomic_fetch_sub)
                    ? RV32_OP(atomic_fetch_sub)
                    : node->opcode == IR_OP(atomic_add_fetch)
                          ? RV32_OP(atomic_add_fetch)
                          : RV32_OP(atomic_sub_fetch);
      TargetInstruction* value = Materialize(rv, node->inputs.value.p[1]);
      inst = NewInstruction2(opcode, addr, value);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[2]), 0, false);
      return FinishAtomicValue(rv, node, inst);
    }

    case IR_OP(atomic_exchange): {
      TargetInstruction* value = Materialize(rv, node->inputs.value.p[1]);
      inst = NewInstruction2(RV32_OP(atomic_exchange), addr, value);
      SetAtomicMetadata(inst, value_type,
                        AtomicIRConstant(node->inputs.value.p[2]), 0, false);
      return FinishAtomicValue(rv, node, inst);
    }

    case IR_OP(atomic_compare_exchange_bool):
    case IR_OP(atomic_compare_exchange_val):
    case IR_OP(atomic_compare_exchange_n): {
      bool expected_is_pointer =
          node->opcode == IR_OP(atomic_compare_exchange_n);
      RV32Opcode opcode =
          expected_is_pointer
              ? RV32_OP(atomic_compare_exchange_n)
              : node->opcode == IR_OP(atomic_compare_exchange_bool)
                    ? RV32_OP(atomic_compare_exchange_bool)
                    : RV32_OP(atomic_compare_exchange_val);
      TargetInstruction* expected =
          Materialize(rv, node->inputs.value.p[1]);
      TargetInstruction* desired =
          Materialize(rv, node->inputs.value.p[2]);
      inst = NewInstruction3(opcode, addr, expected, desired);
      int order_index = expected_is_pointer ? 4 : 3;
      bool weak = expected_is_pointer &&
                  AtomicIRConstant(node->inputs.value.p[3]) != 0;
      SetAtomicMetadata(
          inst, value_type,
          AtomicIRConstant(node->inputs.value.p[order_index]),
          AtomicIRConstant(node->inputs.value.p[order_index + 1]), weak);
      return FinishAtomicValue(rv, node, inst);
    }

    default:
      assert(false);
      return NULL;
  }
}

static TargetInstruction* LowerIRNode(RV32Generator* rv, Generator* gen,
                                      IRNode* node) {
  // If we have already lowered the IR node, return it.
  if (node->data.ptr != NULL) {
    return node->data.ptr;
  }
  switch (node->opcode) {
    case IR_OP(rotli):
    case IR_OP(rotri):
    case IR_OP(clzi):
    case IR_OP(ctzi):
    case IR_OP(popcounti):
      assert(false && "bit operation must be software-expanded before RISC-V32 lowering");
      return NULL;

    case IR_OP(vadd):
    case IR_OP(vsub):
    case IR_OP(vmul):
    case IR_OP(vdiv):
    case IR_OP(vmod):
    case IR_OP(vlsl):
    case IR_OP(vlsr):
    case IR_OP(vasr):
    case IR_OP(vand):
    case IR_OP(vor):
    case IR_OP(vxor):
    case IR_OP(vneg):
    case IR_OP(vonescomp):
    case IR_OP(vcmpeq):
    case IR_OP(vcmpne):
    case IR_OP(vcmplt):
    case IR_OP(vcmple):
    case IR_OP(vcmpgt):
    case IR_OP(vcmpge):
    case IR_OP(vcmpltu):
    case IR_OP(vcmpleu):
    case IR_OP(vcmpgtu):
    case IR_OP(vcmpgeu):
    case IR_OP(vectorarg):
    case IR_OP(resultv):
    case IR_OP(capturev):
    case IR_OP(resultagg):
    case IR_OP(captureagg):
      assert(false && "vector operation must be software-expanded before RISC-V32 lowering");
      return NULL;

    case IR_OP(localvar):
    case IR_OP(argument):
    case IR_OP(tempvar):
    case IR_OP(staticvar):
    case IR_OP(externvar):
      // These are handled before we get here.
      return NULL;

    case IR_OP(observable_checkpoint): {
      TargetInstruction* checkpoint = Emit(rv, NewInstruction(RV32_OP(nop)));
      checkpoint->observable_checkpoint = true;
      return checkpoint;
    }
    case IR_OP(prefetch):
      return SetLoweredNode(node, Emit(rv, NewInstruction(RV32_OP(nop))));
    case IR_OP(nop):
    case last_ir_opcode:
      return NULL;

    case IR_OP(nrvoval):
      return Emit(rv, NewInstruction1(RV32_OP(nrvoval), Materialize(rv, node->inputs.value.p[0])));
      
    case IR_OP(ssavar):
    case IR_OP(phi):
      // We should never see these as we've moved out of SSA form
      // before here.
      break;

    case IR_OP(structreturn): {
      // Always allocate a saved register for the struct return value.
      // rv->struct_return_reg = rv->num_int_reg_vars++;
      TargetInstruction* result =
          SetLoweredNode(node, EmitSymbol(rv, NewInstruction(RV32_OP(structreturn))));
      TargetInstruction* mv = Emit(rv, NewInstruction1(RV32_OP(mv),
                  IntArgumentRegister(rv, 0)));
      mv->dest = result;
      return result;
    }

    case IR_OP(literalref):
      return LowerLiteralReference(rv, node);

    case IR_OP(addressof):
      return LowerAddressOf(rv, node);

    case IR_OP(const32):
    case IR_OP(consta):
      return GetIntConstant(rv, node, kTargetType32Bit,
                            ((IRConstant*)node)->value.ivalue);
    case IR_OP(const8):
      return GetIntConstant(rv, node, kTargetType8Bit,
                            ((IRConstant*)node)->value.ivalue);

    case IR_OP(const16):
      return GetIntConstant(rv, node, kTargetType16Bit,
                            ((IRConstant*)node)->value.ivalue);

    case IR_OP(const64):
      return GetIntConstant(rv, node, kTargetType64Bit,
                            ((IRConstant*)node)->value.ivalue);

    case IR_OP(constf):
      return GetFloatingPointConstant(rv, node, kTargetTypeFloat,
                                      ((IRConstant*)node)->value.fvalue);

    case IR_OP(constd):
      return GetFloatingPointConstant(rv, node, kTargetTypeDouble,
                                      ((IRConstant*)node)->value.fvalue);

    case IR_OP(enter):
      Emit(rv, NewInstruction(RV32_OP(save)));
      LowerVariables(rv, gen);
      return NULL;

    case IR_OP(leave):
      Emit(rv, NewInstruction(RV32_OP(restore)));
      return NULL;

    case IR_OP(ret):
      return Emit(rv, NewInstruction(RV32_OP(ret)));
      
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
      return LowerLoad(rv, node);

      // stores.
    case IR_OP(store32):
    case IR_OP(store8):
    case IR_OP(store16):
    case IR_OP(store64):
    case IR_OP(storef):
    case IR_OP(stored):
    case IR_OP(storea):
      return LowerStore(rv, node);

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
      return LowerInc(rv, node);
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
    return LowerDec(rv, node);
      
    case IR_OP(getbit):
      return LowerGetBitField(rv, node);
      
    case IR_OP(setbit):
      return LowerSetBitField(rv, node);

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
      return LowerExpression(rv, node);

//    case IR_OP(rmovi):
//    case IR_OP(rmovf):
//    case IR_OP(rmovd):
//    case IR_OP(rmova):
//      return LowerRmov(rv, node);
      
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
      return FinishWithDest(rv, node, LowerComparison(rv, node), RV32_OP(mv));

    case IR_OP(cmp3wayi):
    case IR_OP(cmp3wayu):
    case IR_OP(cmp3waya):
    case IR_OP(cmp3wayf):
    case IR_OP(cmp3wayd):
      return FinishWithDest(rv, node, LowerThreeWay(rv, node), RV32_OP(mv));

    case IR_OP(btrue):
    case IR_OP(bfalse):
      return LowerConditionalBranch(rv, node);

    case IR_OP(bra):
      return LowerBranch(rv, node);

    case IR_OP(cbra):
      return LowerComputedBranch(rv, node);

    case IR_OP(label):
      return LowerLabel(rv, node);

    case IR_OP(named_label):
      return LowerNamedLabel(rv, node);

    case IR_OP(pusharg):
      if (NodeIsWideInt(node) ||
          NodeIsWideInt(node->inputs.value.p[0])) {
        TargetInstruction* lo;
        TargetInstruction* hi;
        MaterializeWide(rv, node->inputs.value.p[0], &lo, &hi);
        PairWideHalves(lo, hi);
        SetLoweredHi(node, hi);
        return SetLoweredNode(node, lo);
      }
      return SetLoweredNode(node, Materialize(rv, node->inputs.value.p[0]));
      
    case IR_OP(calla):
      return LowerCall(rv, node);

    case IR_OP(structarg):
      // Same as its input.
      return SetLoweredNode(node, Materialize(rv, node->inputs.value.p[0]));
      
    case IR_OP(resulti):
    case IR_OP(resultf):
    case IR_OP(resultd):
    case IR_OP(resulta):
      return LowerResult(rv, node);

    case IR_OP(memzero):
      return LowerMemzero(rv, node);

    case IR_OP(memcpy):
      return LowerMemcpy(rv, node);

    case IR_OP(cast):
        return FinishWithDest(rv, node, Materialize(rv, node->inputs.value.p[0]),
                              RV32_OP(mv));

    case IR_OP(zeroextendi):
      return LowerZeroExtend(rv, node);

    case IR_OP(signextendi):
      return LowerSignExtend(rv, node);

    case IR_OP(aligni):
       return LowerAlign(rv, node);

    case IR_OP(asm):;
      return LowerAsm(rv, node);

    case IR_OP(loc):
      return LowerLocation(rv, node);

    case IR_OP(builtin_va_start):
      return LowerBuiltinVaStart(rv, node);

    case IR_OP(builtin_va_arg):
      return LowerBuiltinVaArg(rv, node);

    case IR_OP(builtin_va_end):
      return LowerBuiltinVaEnd(rv, node);

    case IR_OP(builtin_va_copy):
      return LowerBuiltinVaCopy(rv, node);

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
      return LowerAtomic(rv, node);
      
    case IR_OP(decsp):
    case IR_OP(savesp):
    case IR_OP(restoresp):
      return LowerStackPointerOps(rv, node);

    default:
      break;
  }

  // If we get here we've failed to handle the IR node.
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
  if (TypeUsesHardwareFloatRegister(type)) {
    return 8;
  }
  if (TypeIsPointerOrArray(type)) {
    return 4;
  }
  if (TypeIsStructOrUnion(type) || TypeUsesLongDoubleRepresentation(type)) {
    return type->size;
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
  bool is_struct_return = TypeReturnedThroughHiddenPointer(
      compiler->current_function->info.function.symbol->type->next);
  int int_reg = RV32_INT_ARG_START;
  if (is_struct_return) {
    int_reg +=
        1;  // For struct returns, the first arg is the address of the struct.
  }
  int fp_reg = RV32_FP_ARG_START;
  int stack_offset = 0;
  for (size_t i = 0; i < args->length; i++) {
    if (i == arg_num) {
      ArgLocation location = {0};
      RV32FloatingAggregate aggregate;
      bool in_fp_registers =
          GetFloatingAggregate(arg_type, &aggregate) &&
          fp_reg + aggregate.count - 1 <= RV32_FP_ARG_END;
      if (in_fp_registers) {
        location.type = kArgLocationFPRegisterAggregate;
        location.location.offset = fp_reg;
        location.second_offset =
            aggregate.count == 2 ? (size_t)(fp_reg + 1) : 0;
      } else if (IsRegisterPairAggregate(arg_type)) {
        if (int_reg + 1 <= RV32_INT_ARG_END) {
          location.type = kArgLocationRegisterPair;
          location.location.offset = int_reg;
          location.second_offset = int_reg + 1;
        } else {
          location.type = kArgLocationPushedPair;
          stack_offset = (stack_offset + 7) & ~7;
          location.location.offset = stack_offset;
          location.second_offset = stack_offset + 4;
        }
      } else if (TypeUsesHardwareFloatRegister(arg_type)) {
        if (fp_reg <= RV32_FP_ARG_END) {
          // Arg is in a floating point register.
          location.type = kArgLocationRegister;
          location.location.offset = fp_reg;
        } else {
          location.type = kArgLocationPushed;
          int alignment = arg_type->size;
          stack_offset = (stack_offset + alignment - 1) & ~(alignment - 1);
          location.location.offset = stack_offset;
        }
      } else {
        if (int_reg <= RV32_INT_ARG_END) {
          // Arg is in an integer register.
          location.type = kArgLocationRegister;
          location.location.offset = int_reg;
        } else {
          location.type = kArgLocationPushed;
          location.location.offset = stack_offset;
        }
      }
      return location;
    }

    Symbol* arg_symbol = args->value.p[i];
    RV32FloatingAggregate aggregate;
    bool in_fp_registers =
        GetFloatingAggregate(arg_symbol->type, &aggregate) &&
        fp_reg + aggregate.count - 1 <= RV32_FP_ARG_END;
    if (in_fp_registers) {
      fp_reg += aggregate.count;
    } else if (IsRegisterPairAggregate(arg_symbol->type)) {
      if (int_reg + 1 <= RV32_INT_ARG_END) {
        int_reg += 2;
      } else {
        stack_offset = (stack_offset + 7) & ~7;
        stack_offset += 8;
      }
    } else if (TypeUsesHardwareFloatRegister(arg_symbol->type)) {
      if (fp_reg <= RV32_FP_ARG_END) {
        fp_reg++;
      } else {
        int alignment = arg_symbol->type->size;
        stack_offset = (stack_offset + alignment - 1) & ~(alignment - 1);
        stack_offset += arg_symbol->type->size;
      }
    } else {
      if (int_reg <= RV32_INT_ARG_END) {
        int_reg++;
      } else {
        // The caller allocates one XLEN slot for each stack-passed argument.
        stack_offset += 4;
      }
    }
  }
  // Can't find argument.
  assert(false);
  ArgLocation error = {0};
  return error;
}

static void AlignOffset(PoolEntry* entry, int* offset) {
  int alignment = PoolEntryStackAlignment(entry);
  *offset = (*offset + (alignment - 1)) & ~(alignment - 1);
}

static void SetDebugStackLocation(PoolEntry* entry, int offset) {
  VariableDIESetStackOffset(SymbolDIE(entry->value.symbol), offset);
}

static TargetInstruction* LoadFpArgumentIntoRegisterVariable(RV32Generator* rv,
                                                             int reg_var,
                                             ArgLocation arg_loc,
                                             IRNode* symbol) {
  switch (arg_loc.type) {
  case kArgLocationRegister:
    case kArgLocationPassedByReferenceInRegister: {
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = FloatingPointVariableRegister(rv, reg_var, sym->symbol);
      RV32Opcode move_op = RV32FpIsDoubleWidth(symbol->type) ? RV32_OP(fmv_d) : RV32_OP(fmv_s);
      Emit(rv, NewInstruction2(move_op, var,
                FloatingPointArgumentRegister(rv,
                    (int)arg_loc.location.offset - RV32_FP_ARG_START)));
      return var;
    }
    case kArgLocationPushed:
    case kArgLocationPassedByReferenceOnStack: {
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = FloatingPointVariableRegister(rv, reg_var, sym->symbol);
      TargetInstruction* load = PopArg(rv, symbol, arg_loc.location.offset);
      RV32Opcode move_op = RV32FpIsDoubleWidth(symbol->type) ? RV32_OP(fmv_d) : RV32_OP(fmv_s);
      Emit(rv, NewInstruction2(move_op, var, load));
      return var;
    }
    case kArgLocationRegisterPair:
    case kArgLocationFPRegisterAggregate:
    case kArgLocationPushedPair:
      assert(false);
      return NULL;
  }
  return NULL;
}

static TargetInstruction* LoadIntArgumentIntoRegisterVariable(RV32Generator* rv,
                                                              int reg_var,
                                             ArgLocation arg_loc,
                                             IRNode* symbol) {
  switch (arg_loc.type) {
  case kArgLocationRegister:
    case kArgLocationPassedByReferenceInRegister: {
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = IntVariableRegister(rv, reg_var, sym->symbol);
      TargetInstruction* mv = Emit(rv, NewInstruction1(RV32_OP(mv),
                 IntArgumentRegister(rv,
                          (int)arg_loc.location.offset - RV32_INT_ARG_START)));
      mv->dest = var;
      return var;
    }
    case kArgLocationPassedByReferenceOnStack:
    case kArgLocationPushed: {
      IRVariable* sym = (IRVariable*)symbol;
      TargetInstruction* var = IntVariableRegister(rv, reg_var, sym->symbol);
      TargetInstruction* mv = Emit(rv, NewInstruction1(RV32_OP(mv),
                                                       PopArg(rv, symbol, arg_loc.location.offset)));
      mv->dest = var;
      return var;
    }
    case kArgLocationRegisterPair:
    case kArgLocationFPRegisterAggregate:
    case kArgLocationPushedPair:
      assert(false);
      return NULL;
  }
  return NULL;
}

static int SavedArgumentAreaLowAddress(const RV32Generator* rv) {
  int low = -RV32_STACK_FRAME_HEADER_SIZE;
  for (size_t i = 0; i < rv->saved_regs.length; i++) {
    const SavedArgumentRegister* saved = rv->saved_regs.value.p[i];
    if (saved->offset < low) {
      low = saved->offset;
    }
  }
  return low;
}

static int AllocateSavedArgumentArea(const RV32Generator* rv, int size,
                                     int alignment) {
  assert(size > 0);
  assert(alignment > 0 && (alignment & (alignment - 1)) == 0);
  int offset = SavedArgumentAreaLowAddress(rv) - size;
  return offset & ~(alignment - 1);
}

static int SavedArgumentAreaSize(const RV32Generator* rv) {
  return -RV32_STACK_FRAME_HEADER_SIZE - SavedArgumentAreaLowAddress(rv);
}

static void HomeFloatingAggregateArgument(
    RV32Generator* rv, PoolEntry* entry, ArgLocation location,
    const RV32FloatingAggregate* aggregate) {
  int size = 0;
  for (int member = 0; member < aggregate->count; member++) {
    int end = aggregate->offset[member] + aggregate->type[member]->size;
    if (end > size) {
      size = end;
    }
  }
  int offset = AllocateSavedArgumentArea(
      rv, size, TypeRecordAlignment(entry->pooled->type));
  entry->pooled->data.ivalue = offset;
  SetDebugStackLocation(entry, offset);
  for (int member = 0; member < aggregate->count; member++) {
    int reg = (int)location.location.offset + member;
    VectorAppend(
        &rv->saved_regs,
        NewSavedArgumentRegister(reg, RV32_FP_REG,
                                 offset + aggregate->offset[member],
                                 aggregate->type[member]->size, true));
  }
  rv->num_fp_arg_regs += aggregate->count;
}

// Assign a register to a variable or argument if possible.  The
// var_offset is below the stack frame.
static void AssignRegisterOrOffset(RV32Generator* rv, PoolEntry* entry,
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
  TypeRecord* variable_type = entry->pooled->type;
  TypeRecordCalculateSize(entry->pooled->type);
  int64_t size =
      is_arg ? CalculateArgumentSize(entry->pooled) : entry->pooled->type->size;
  assert(size != 0);

  // printf("var %s\n", ((IRVariable*)entry->pooled)->symbol->name.value);
  if (TypeUsesHardwareFloatRegister(entry->pooled->type)) {
    if (UseRegisterForVariable(rv, entry->pooled)) {
      int reg = rv->num_fp_reg_vars++;
      entry->pooled->data.ivalue = RV32_REG_VAR | reg;
      if (is_arg) {
        ArgLocation location = ArgumentLocation(entry, args);
        LoadFpArgumentIntoRegisterVariable(rv, reg, location, entry->pooled);
        if (location.type == kArgLocationRegister) {
          // See the integer case below for why this is counted here too.
          rv->num_fp_arg_regs++;
        }
      }
    } else {
      if (is_arg) {
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationRegister) {
          int offset = AllocateSavedArgumentArea(rv, 8, 8);
          SavedArgumentRegister* saved = NewSavedArgumentRegister(
              (int)location.location.offset, RV32_FP_REG, offset,
              entry->pooled->type->size,
              true);
          entry->pooled->data.ivalue = offset;
          VectorAppend(&rv->saved_regs, saved);
          rv->num_fp_arg_regs++;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else if (location.type == kArgLocationPushed ||
                   location.type == kArgLocationPassedByReferenceOnStack) {
          rv->not_leaf = true;
          entry->pooled->data.ivalue = (int32_t)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        }
      } else {
        AlignOffset(entry, var_offset);
        entry->pooled->data.ivalue = *var_offset;
        SetDebugStackLocation(entry, *var_offset);
        *var_offset += size;
      }
    }
  } else if (TypeIsMemberPointerAggregate(variable_type) ||
             (is_arg && IsRegisterPairAggregate(variable_type))) {
    AlignOffset(entry, var_offset);
    if (is_arg) {
      ArgLocation location = ArgumentLocation(entry, args);
      if (location.type == kArgLocationFPRegisterAggregate) {
        RV32FloatingAggregate aggregate;
        if (!GetFloatingAggregate(variable_type, &aggregate)) {
          assert(false);
        }
        HomeFloatingAggregateArgument(rv, entry, location, &aggregate);
      } else if (location.type == kArgLocationRegisterPair) {
        int offset = AllocateSavedArgumentArea(
            rv, 16, TypeRecordAlignment(variable_type));
        entry->pooled->data.ivalue = offset;
        SetDebugStackLocation(entry, offset);
        VectorAppend(
            &rv->saved_regs,
            NewSavedArgumentRegister((int)location.location.offset,
                                     RV32_FP_REG,
                                     offset, 4, false));
        VectorAppend(
            &rv->saved_regs,
            NewSavedArgumentRegister((int)location.second_offset,
                                     RV32_FP_REG,
                                     offset + 4, 4, false));
        rv->num_int_arg_regs += 2;
      } else {
        rv->not_leaf = true;
        entry->pooled->data.ivalue = (int32_t)location.location.offset;
        SetDebugStackLocation(entry, entry->pooled->data.ivalue);
      }
    } else {
      entry->pooled->data.ivalue = *var_offset;
      SetDebugStackLocation(entry, *var_offset);
      *var_offset += size;
    }
  } else if (TypeIsStructOrUnion(entry->pooled->type) ||
             TypeUsesLongDoubleRepresentation(entry->pooled->type)) {
    if (is_arg) {
      if (size <= 4) {
        // A struct/union that fits in a single register is passed by value in
        // an integer argument register (or on the stack).  It must NOT be kept
        // in a register variable: a field access such as `a.x` (and `&a`) needs
        // the struct's address, and the frontend does not mark a by-value struct
        // parameter as address-taken, so UseRegisterForVariable would wrongly
        // promote it.  Home the incoming value into a stack slot exactly like a
        // pointer-sized integer argument so the prologue spills it and the
        // address computation refers to that slot.
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationFPRegisterAggregate) {
          RV32FloatingAggregate aggregate;
          if (!GetFloatingAggregate(variable_type, &aggregate)) {
            assert(false);
          }
          HomeFloatingAggregateArgument(rv, entry, location, &aggregate);
        } else if (location.type == kArgLocationRegister) {
          int offset = AllocateSavedArgumentArea(rv, 8, 8);
          SavedArgumentRegister* saved = NewSavedArgumentRegister(
              (int)location.location.offset, RV32_FP_REG, offset, 8, false);
          entry->pooled->data.ivalue = offset;
          VectorAppend(&rv->saved_regs, saved);
          rv->num_int_arg_regs++;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else if (location.type == kArgLocationPushed ||
                   location.type == kArgLocationPassedByReferenceOnStack) {
          rv->not_leaf = true;
          entry->pooled->data.ivalue = (int32_t)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else {
          AlignOffset(entry, var_offset);
          entry->pooled->data.ivalue = *var_offset;
          SetDebugStackLocation(entry, *var_offset);
          *var_offset += size;
        }
      } else {
        // Passed by reference.  This means it is pushed onto the stack
        // and the address of the copy is passed in an argument register
        // or on the stack.
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationPassedByReferenceInRegister ||
            location.type == kArgLocationRegister) {
          int reg = rv->num_int_reg_vars++;
          entry->pooled->data.ivalue = RV32_REG_VAR | reg;
          SetHoldsAddress(rv, LoadIntArgumentIntoRegisterVariable(
                                  rv, reg, location, entry->pooled));
        } else if (location.type == kArgLocationPushed ||
                   location.type == kArgLocationPassedByReferenceOnStack) {
          rv->not_leaf = true;
          entry->pooled->data.ivalue = (int32_t)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        }
      }
    } else {
      // Not an argument.
      // TODO: it is possible to put small structs in registers.
      if ((entry->pooled->flags & kIRNrvoMarker) != 0) {
        // Named RVO symbol.  This assigned the same register as the
        // structreturn.
        entry->pooled->data.ivalue = RV32_REG_VAR | rv->struct_return_reg;
        TargetInstruction* var = IntVariableRegister(rv, rv->struct_return_reg, entry->value.symbol);
        Emit(rv, NewInstruction2(RV32_OP(mv), var,
                    IntArgumentRegister(rv, 0)));
        SetHoldsAddress(rv, var);
      } else {
        AlignOffset(entry, var_offset);
        entry->pooled->data.ivalue = *var_offset;
        SetDebugStackLocation(entry, *var_offset);
        *var_offset += size;
      }
    }
  } else if (TypeIsVLAObject(entry->pooled->type)) {
    // No stack spac allocated for it at entry.  It's allocated
    // by the generated code.
  } else if (TypeIsArray(entry->pooled->type) &&
             !is_arg) {
    // Array local variable, always on the stack.
    AlignOffset(entry, var_offset);
    entry->pooled->data.ivalue = *var_offset;
    SetDebugStackLocation(entry, *var_offset);
    *var_offset += size;
  } else if (TypeIsFunction(entry->pooled->type)) {
    IRVariable* var = (IRVariable*)entry->pooled;
    TargetInstruction* inst = GetSymbol(rv, NULL, var->symbol);
    entry->pooled->data.ptr = inst;
  } else {
    // Integer or pointer.
    if (UseRegisterForVariable(rv, entry->pooled)) {
      int reg = rv->num_int_reg_vars++;
      entry->pooled->data.ivalue = RV32_REG_VAR | reg;
      if (is_arg) {
        // Argument, load it into a register.
        ArgLocation location = ArgumentLocation(entry, args);
        LoadIntArgumentIntoRegisterVariable(rv,
                                            reg, location, entry->pooled);
        if (location.type == kArgLocationRegister) {
          // A named argument arriving in a register counts whether or not it
          // goes on to live in one.  The count is what divides the named
          // argument registers from the variadic save area the prologue writes
          // and va_start describes, and when optimizing, only the last named
          // argument fails UseRegisterForVariable, because va_start takes its
          // address.  Counting just that one put the save area on top of the
          // earlier named registers, so the first va_arg returned a named
          // argument.
          rv->num_int_arg_regs++;
        }
      }
    } else {
      if (is_arg) {
        // The argument is not going to be placed in a register.  We need
        // to make sure it's on the stack.  It is already on the stack
        // if it is not passed in a0..a7.  But if is in an arg reg
        // we need to save it to the stack frame.
        ArgLocation location = ArgumentLocation(entry, args);
        if (location.type == kArgLocationRegister) {
          // Argument is in a register so we need to save it to the stack. These
          // are stored immediately below the saved frame pointer (24 bytes
          // below the previous stack pointer).
          int offset = AllocateSavedArgumentArea(rv, 8, 8);
          SavedArgumentRegister* saved = NewSavedArgumentRegister(
              (int)location.location.offset, RV32_FP_REG, offset, 8, false);
          entry->pooled->data.ivalue = offset;
          VectorAppend(&rv->saved_regs, saved);
          rv->num_int_arg_regs++;  // Argument was passed in a register.
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        } else if (location.type == kArgLocationPushed ||
                   location.type == kArgLocationPassedByReferenceOnStack) {
          rv->not_leaf = true;
          entry->pooled->data.ivalue = (int32_t)location.location.offset;
          SetDebugStackLocation(entry, entry->pooled->data.ivalue);
        }
      } else {
        AlignOffset(entry, var_offset);
        entry->pooled->data.ivalue = *var_offset;
        SetDebugStackLocation(entry, *var_offset);
        *var_offset += size;
      }
    }
  }
}

static void FinalizeDebugStackLocations(RV32Generator* rv, Vector* vars) {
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
          LocalVariableOffset(rv, var->location.v.stack_offset));
    }
  }
}

static void AssignRegisterVars(RV32Generator* rv, Generator* gen, Vector* vars,
                               Vector* args) {
  // Variables are allocated below the frame, arguments are above or in
  // registers.
  // If the argument is in a register, the top bit of the data.ivalue is
  // set and the low order bits are the register number.

  // Sort the pooled local variables in reverse order of usage.  Those
  // with the largest number of references will be at the start of the
  // vector.
  // qsort(vars->value.p, vars->length, sizeof(IRNode*), CompareRegisterVar);

  int32_t var_offset = 0;

  for (size_t i = 0; i < vars->length; i++) {
    PoolEntry* entry = vars->value.p[i];
    AssignRegisterOrOffset(rv, entry, args, &var_offset);
  }

  AssignAnonymousUnionMemberOffsets(gen);
  
  // Include the complete argument-home area, including any alignment gaps
  // between homed aggregate arguments.
  rv->base.stack_frame_size =
      (int32_t)var_offset + SavedArgumentAreaSize(rv);
  // Align to 16 byte boundary.
  rv->base.stack_frame_size = (rv->base.stack_frame_size + 15) & ~15;
  FinalizeDebugStackLocations(rv, vars);
}

static void LowerVariables(RV32Generator* rv, Generator* gen) {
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
        TargetInstruction* inst = GetSymbol(rv, NULL, var->symbol);
        entry->pooled->data.ptr = inst;
        break;
      }
    }
  }

  AssignRegisterVars(rv, gen, &local_vars,
                     &compiler->current_function->info.function.prototype);
  VectorDestruct(&local_vars);
}

static void SetHoldsAddress(RV32Generator* rv, TargetInstruction* inst) {
  for (size_t i = 0; i < rv->var_regs.length; i++) {
    RegisterVariable* var = rv->var_regs.value.p[i];
    if (var->inst == inst) {
      var->holds_address = true;
    }
  }
}

// The DWARF number of |r|, or -1.
static int DwarfRegister(TargetGenerator* gen, TargetRegister* r) {
  (void)gen;
  RV32Register* reg = (RV32Register*)r;
  if (reg == NULL) {
    return -1;
  }
  if (reg->type == kRV32RegTypeFloat) {
    return 32 + reg->base.num;  // f0 to f31.
  }
  return reg->base.num;
}

// The frame base offset of spill slot |slot|, which the emitter addresses
// 8 + |slot| bytes below the local variables.
static int SpillSlotFrameOffset(RV32Generator* rv, int slot) {
  return -(rv->base.stack_frame_size + RV32_STACK_FRAME_HEADER_SIZE + 8 +
           slot);
}

// Points each register variable's debug information at the registers or spill
// slot allocation chose for it.
static void SetDebugRegisterLocations(RV32Generator* rv) {
  if (!compiler->debug_output) {
    return;
  }
  TargetDebugVariable* colored =
      malloc((rv->var_regs.length + 1) * sizeof(TargetDebugVariable));
  int num_colored = 0;
  for (size_t i = 0; i < rv->var_regs.length; i++) {
    RegisterVariable* var = rv->var_regs.value.p[i];
    Symbol* symbol = ((TargetSymbol*)var->inst)->symbol;
    if (symbol == NULL) {
      continue;
    }
    // Every assignment of a spilled variable stores it, so its slot holds it
    // throughout, unless splitting gave it a register over part of the
    // function.
    if (var->spilled) {
      if (var->spill_slot >= 0 && !var->holds_address &&
          var->split_location == NULL) {
        VariableDIESetStackOffset(SymbolDIE(symbol),
                                  SpillSlotFrameOffset(rv, var->spill_slot));
      }
      continue;
    }
    colored[num_colored++] = (TargetDebugVariable){
        symbol, {var->inst, var->split_location}, var->holds_address};
  }
  if (num_colored != 0) {
    TargetSetDebugLocationLists(&rv->base, RV32RAInfo(), colored, num_colored,
                                DwarfRegister, RV32InstructionEmitsCode);
  }
  free(colored);
}

void RV32Lower(RV32Generator* rv, Generator* gen) {
  TrapLower(&gen->func->info.function.symbol->name);
  
  // If the function returns in memory, allocate the struct result
  // register now.
  if (TypeReturnedThroughHiddenPointer(gen->func->next)) {
    rv->struct_return_reg = rv->num_int_reg_vars++;
  }
  
  IRNode* node = GeneratorFirstInstruction(gen);
  while (node != NULL) {
    LowerIRNode(rv, gen, node);
    node = IRNext(node);
  }
  ResolveExceptionRanges(rv, gen);

  if (compiler->print_back_end|| compiler->ir_output_file != stdout) {
    RV32Print(rv, compiler->ir_output_file);
  }
  
  // Build basic blocks for.
  TargetBuildBasicBlocks(&rv->base);
  
  if (compiler->print_back_end|| compiler->ir_output_file != stdout) {
    TargetPrintBasicBlocks(&rv->base, compiler->ir_output_file);
  }
  
  if (OptLevel2()) {
    // Optimize the code sequence for -O2 and above.
    RV32Optimize(rv);
  
    if (compiler->print_back_end|| compiler->ir_output_file != stdout) {
      fprintf(compiler->ir_output_file, "\n After RISC-V32 optimization\n");
      TargetPrintBasicBlocks(&rv->base, compiler->ir_output_file);
    }
  }
  // Allocate registers to the instructions.
  RV32AllocateRegisters(&rv->register_allocator);
  SetDebugRegisterLocations(rv);
}

void RV32Print(RV32Generator* rv, FILE* fp) {
  TargetInstruction* inst = TargetFirstInstruction(&rv->base);
  while (inst != NULL) {
    TargetPrintInstruction(inst, RV32OpcodeName, fp);
    inst = TargetNext(inst);
  }
}
