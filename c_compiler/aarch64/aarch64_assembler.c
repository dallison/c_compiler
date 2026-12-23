//
//  aarch64_assembler.c
//  c_compiler_library
//
//  Created by David Allison on 7/20/22.
//  Copyright © 2022 David Allison. All rights reseAARCH64ed.
//

#include "aarch64_assembler.h"
#include "aarch64_encode.h"
#include "map.h"
#include <assert.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>


// Shortcut macro avoid typing assembler->base. everywhere we want to access
// the base assembler.
#define ASM assembler->base
#define ASMO (assembler->base.object)

#define DECLARE_INST_FUNC(mnemonic) \
  static void Assemble_##mnemonic(AARCH64Assembler*)


DECLARE_INST_FUNC(adc);
DECLARE_INST_FUNC(add);
DECLARE_INST_FUNC(adcs);
DECLARE_INST_FUNC(adds);
DECLARE_INST_FUNC(adr);
DECLARE_INST_FUNC(adrp);
DECLARE_INST_FUNC(gotaddr);
DECLARE_INST_FUNC(tlsgd);
DECLARE_INST_FUNC(cmn);
DECLARE_INST_FUNC(cmp);
DECLARE_INST_FUNC(madd);
DECLARE_INST_FUNC(mneg);
DECLARE_INST_FUNC(msub);
DECLARE_INST_FUNC(mul);
DECLARE_INST_FUNC(neg);
DECLARE_INST_FUNC(ngc);
DECLARE_INST_FUNC(sbc);
DECLARE_INST_FUNC(negs);
DECLARE_INST_FUNC(ngcs);
DECLARE_INST_FUNC(sbcs);
DECLARE_INST_FUNC(sdiv);
DECLARE_INST_FUNC(smaddl);
DECLARE_INST_FUNC(smnegl);
DECLARE_INST_FUNC(smsubl);
DECLARE_INST_FUNC(smulh);
DECLARE_INST_FUNC(smull);
DECLARE_INST_FUNC(sub);
DECLARE_INST_FUNC(subs);
DECLARE_INST_FUNC(udiv);
DECLARE_INST_FUNC(umaddl);
DECLARE_INST_FUNC(umnegl);
DECLARE_INST_FUNC(umsubl);
DECLARE_INST_FUNC(umulh);
DECLARE_INST_FUNC(umull);

DECLARE_INST_FUNC(bfi);
DECLARE_INST_FUNC(bfxil);
DECLARE_INST_FUNC(cls);
DECLARE_INST_FUNC(clz);
DECLARE_INST_FUNC(crc32b);
DECLARE_INST_FUNC(crc32h);
DECLARE_INST_FUNC(crc32w);
DECLARE_INST_FUNC(crc32x);
DECLARE_INST_FUNC(crc32cb);
DECLARE_INST_FUNC(crc32ch);
DECLARE_INST_FUNC(crc32cw);
DECLARE_INST_FUNC(crc32cx);
DECLARE_INST_FUNC(extr);
DECLARE_INST_FUNC(rbit);
DECLARE_INST_FUNC(rev);
DECLARE_INST_FUNC(rev16);
DECLARE_INST_FUNC(rev32);
DECLARE_INST_FUNC(sbfiz);
DECLARE_INST_FUNC(ubfiz);
DECLARE_INST_FUNC(sbfx);
DECLARE_INST_FUNC(ubfx);
DECLARE_INST_FUNC(sbxt);
DECLARE_INST_FUNC(sbxtb);
DECLARE_INST_FUNC(sbxth);
DECLARE_INST_FUNC(ubxt);
DECLARE_INST_FUNC(ubxtb);
DECLARE_INST_FUNC(ubxth);
DECLARE_INST_FUNC(sxtb);
DECLARE_INST_FUNC(sxth);
DECLARE_INST_FUNC(sxtw);

DECLARE_INST_FUNC(and);
DECLARE_INST_FUNC(ands);
DECLARE_INST_FUNC(asr);
DECLARE_INST_FUNC(asri);
DECLARE_INST_FUNC(asrv);
DECLARE_INST_FUNC(bic);
DECLARE_INST_FUNC(bics);
DECLARE_INST_FUNC(eon);
DECLARE_INST_FUNC(eons);
DECLARE_INST_FUNC(lsl);
DECLARE_INST_FUNC(lslv);
DECLARE_INST_FUNC(lsr);
DECLARE_INST_FUNC(lsrv);
DECLARE_INST_FUNC(rorv);
DECLARE_INST_FUNC(mov);
DECLARE_INST_FUNC(movk);
DECLARE_INST_FUNC(movn);
DECLARE_INST_FUNC(movz);
DECLARE_INST_FUNC(mvn);
DECLARE_INST_FUNC(orn);
DECLARE_INST_FUNC(orr);
DECLARE_INST_FUNC(ror);
DECLARE_INST_FUNC(tst);
DECLARE_INST_FUNC(eor);

DECLARE_INST_FUNC(beq);
DECLARE_INST_FUNC(bne);
DECLARE_INST_FUNC(bcs);
DECLARE_INST_FUNC(bhs);
DECLARE_INST_FUNC(bcc);
DECLARE_INST_FUNC(blo);
DECLARE_INST_FUNC(bmi);
DECLARE_INST_FUNC(bpl);
DECLARE_INST_FUNC(bvs);
DECLARE_INST_FUNC(bvc);
DECLARE_INST_FUNC(bhi);
DECLARE_INST_FUNC(bls);
DECLARE_INST_FUNC(bge);
DECLARE_INST_FUNC(blt);
DECLARE_INST_FUNC(bgt);
DECLARE_INST_FUNC(ble);
DECLARE_INST_FUNC(bal);
DECLARE_INST_FUNC(b);

DECLARE_INST_FUNC(bceq);
DECLARE_INST_FUNC(bcne);
DECLARE_INST_FUNC(bccs);
DECLARE_INST_FUNC(bchs);
DECLARE_INST_FUNC(bccc);
DECLARE_INST_FUNC(bclo);
DECLARE_INST_FUNC(bcmi);
DECLARE_INST_FUNC(bcpl);
DECLARE_INST_FUNC(bcvs);
DECLARE_INST_FUNC(bcvc);
DECLARE_INST_FUNC(bchi);
DECLARE_INST_FUNC(bcls);
DECLARE_INST_FUNC(bcge);
DECLARE_INST_FUNC(bclt);
DECLARE_INST_FUNC(bcgt);
DECLARE_INST_FUNC(bcle);
DECLARE_INST_FUNC(bcal);

DECLARE_INST_FUNC(bl);
DECLARE_INST_FUNC(blr);
DECLARE_INST_FUNC(br);
DECLARE_INST_FUNC(cbnz);
DECLARE_INST_FUNC(cbz);
DECLARE_INST_FUNC(tbnz);
DECLARE_INST_FUNC(tbz);


DECLARE_INST_FUNC(ccmn);
DECLARE_INST_FUNC(ccmni);
DECLARE_INST_FUNC(ccmp);
DECLARE_INST_FUNC(ccmpi);
DECLARE_INST_FUNC(cinc);
DECLARE_INST_FUNC(cinv);
DECLARE_INST_FUNC(cneg);
DECLARE_INST_FUNC(csel);
DECLARE_INST_FUNC(cset);
DECLARE_INST_FUNC(csetm);
DECLARE_INST_FUNC(csinc);
DECLARE_INST_FUNC(csinv);
DECLARE_INST_FUNC(csneg);

DECLARE_INST_FUNC(ldp);
DECLARE_INST_FUNC(ldpsw);
DECLARE_INST_FUNC(ldr);
DECLARE_INST_FUNC(ldur);
DECLARE_INST_FUNC(ldrb);
DECLARE_INST_FUNC(ldrh);
DECLARE_INST_FUNC(ldurb);
DECLARE_INST_FUNC(ldurh);
DECLARE_INST_FUNC(ldrsb);
DECLARE_INST_FUNC(ldrsh);
DECLARE_INST_FUNC(ldrsw);
DECLARE_INST_FUNC(ldursb);
DECLARE_INST_FUNC(ldursh);
DECLARE_INST_FUNC(ldursw);
DECLARE_INST_FUNC(prfm);
DECLARE_INST_FUNC(stp);
DECLARE_INST_FUNC(str);
DECLARE_INST_FUNC(stur);
DECLARE_INST_FUNC(strb);
DECLARE_INST_FUNC(strh);
DECLARE_INST_FUNC(sturb);
DECLARE_INST_FUNC(sturh);
DECLARE_INST_FUNC(ldxr);
DECLARE_INST_FUNC(ldxrb);
DECLARE_INST_FUNC(ldxrh);
DECLARE_INST_FUNC(ldaxr);
DECLARE_INST_FUNC(ldaxrb);
DECLARE_INST_FUNC(ldaxrh);
DECLARE_INST_FUNC(stxr);
DECLARE_INST_FUNC(stxrb);
DECLARE_INST_FUNC(stxrh);
DECLARE_INST_FUNC(stlxr);
DECLARE_INST_FUNC(stlxrb);
DECLARE_INST_FUNC(stlxrh);
DECLARE_INST_FUNC(ldar);
DECLARE_INST_FUNC(ldarb);
DECLARE_INST_FUNC(ldarh);
DECLARE_INST_FUNC(stlr);
DECLARE_INST_FUNC(stlrb);
DECLARE_INST_FUNC(stlrh);
DECLARE_INST_FUNC(dmb);
DECLARE_INST_FUNC(dsb);
DECLARE_INST_FUNC(isb);
DECLARE_INST_FUNC(tlbi);
DECLARE_INST_FUNC(ic);
DECLARE_INST_FUNC(dc);
DECLARE_INST_FUNC(ld1);
DECLARE_INST_FUNC(ld2);
DECLARE_INST_FUNC(ld3);
DECLARE_INST_FUNC(ld4);
DECLARE_INST_FUNC(st1);
DECLARE_INST_FUNC(st2);
DECLARE_INST_FUNC(st3);
DECLARE_INST_FUNC(st4);
DECLARE_INST_FUNC(sys);
DECLARE_INST_FUNC(nop);
DECLARE_INST_FUNC(yield);
DECLARE_INST_FUNC(wfe);
DECLARE_INST_FUNC(wfi);
DECLARE_INST_FUNC(sev);
DECLARE_INST_FUNC(sevl);
DECLARE_INST_FUNC(paciasp);
DECLARE_INST_FUNC(autiasp);
DECLARE_INST_FUNC(hint);
DECLARE_INST_FUNC(bti);
DECLARE_INST_FUNC(brk);
DECLARE_INST_FUNC(hlt);
DECLARE_INST_FUNC(udf);
DECLARE_INST_FUNC(clrex);
DECLARE_INST_FUNC(mrs);
DECLARE_INST_FUNC(msr);
DECLARE_INST_FUNC(eret);

DECLARE_INST_FUNC(fldr);
DECLARE_INST_FUNC(fstr);
DECLARE_INST_FUNC(fadd);
DECLARE_INST_FUNC(fsub);
DECLARE_INST_FUNC(fmul);
DECLARE_INST_FUNC(fdiv);
DECLARE_INST_FUNC(fsqrt);
DECLARE_INST_FUNC(fmin);
DECLARE_INST_FUNC(fmax);
DECLARE_INST_FUNC(fcvtsd);     // Single to double
DECLARE_INST_FUNC(fcvtds);     // Double to single.
DECLARE_INST_FUNC(fcvtns);
DECLARE_INST_FUNC(fcvtnu);
DECLARE_INST_FUNC(fcvtzs);
DECLARE_INST_FUNC(fcvtzu);
DECLARE_INST_FUNC(fcvt);     // Copy from int reg (no conversion)
DECLARE_INST_FUNC(fmov);
DECLARE_INST_FUNC(dup);
DECLARE_INST_FUNC(fcmp);
DECLARE_INST_FUNC(scvtf);
DECLARE_INST_FUNC(ucvtf);
DECLARE_INST_FUNC(fneg);
DECLARE_INST_FUNC(svc);
DECLARE_INST_FUNC(hvc);
DECLARE_INST_FUNC(smc);
DECLARE_INST_FUNC(ret);
DECLARE_INST_FUNC(sbfm);
DECLARE_INST_FUNC(bfm);
DECLARE_INST_FUNC(ubfm);

#undef DECLARE_INST_FUNC

#define INST(mnemonic) \
do {\
MapKeyValue kv;\
kv.key.p = #mnemonic;\
kv.value.p = Assemble_##mnemonic;\
MapInsert(instructions, kv);\
} while(0)

#define INST2(mnemonic, inst) \
  do {\
    MapKeyValue kv;\
    kv.key.p = #inst;\
    kv.value.p = Assemble_##mnemonic;\
    MapInsert(instructions, kv);\
  } while(0)

// Add all instructions to the handler map.  This maps the instruction
// spelling to a handler function.
static void InitializeInstructions(Map* instructions) {
  INST(adc);
  INST(add);
  INST(adcs);
  INST(adds);
  INST(adr);
  INST(adrp);
  INST(gotaddr);
  INST(tlsgd);
  INST(cmn);
  INST(cmp);
  INST(madd);
  INST(mneg);
  INST(msub);
  INST(mul);
  INST(neg);
  INST(ngc);
  INST(sbc);
  INST(negs);
  INST(ngcs);
  INST(sbcs);
  INST(sdiv);
  INST(smaddl);
  INST(smnegl);
  INST(smsubl);
  INST(smulh);
  INST(smull);
  INST(sub);
  INST(subs);
  INST(udiv);
  INST(umaddl);
  INST(umnegl);
  INST(umsubl);
  INST(umulh);
  INST(umull);

  INST(bfi);
  INST(sbfm);
  INST(bfm);
  INST(ubfm);
  INST(bfxil);
  INST(cls);
  INST(clz);
  INST(crc32b);
  INST(crc32h);
  INST(crc32w);
  INST(crc32x);
  INST(crc32cb);
  INST(crc32ch);
  INST(crc32cw);
  INST(crc32cx);
  INST(extr);
  INST(rbit);
  INST(rev);
  INST(rev16);
  INST(rev32);
  INST(sbfiz);
  INST(ubfiz);
  INST(sbfx);
  INST(ubfx);
  INST(sbxt);
  INST(sbxtb);
  INST(sbxth);
  INST(ubxt);
  INST(ubxtb);
  INST(ubxth);
  INST2(ubxtb, uxtb);
  INST2(ubxth, uxth);
  INST(sxtb);
  INST(sxth);
  INST(sxtw);

  INST(and);
  INST(ands);
  INST(asr);
  INST(asri);
  INST(asrv);
  INST(bic);
  INST(bics);
  INST(eon);
  INST(lsl);
  INST(lslv);
  INST(lsr);
  INST(lsrv);
  INST(mov);
  INST(movk);
  INST(movn);
  INST(movz);
  INST(mvn);
  INST(orn);
  INST(orr);
  INST(ror);
  INST(rorv);
  INST(tst);
  INST(eor);

  INST2(beq, b.eq);
  INST2(bne, b.ne);
  INST2(bcs, b.cs);
  INST2(bhs, b.hs);
  INST2(bcc, b.cc);
  INST2(blo, b.lo);
  INST2(bmi, b.mi);
  INST2(bpl, b.pl);
  INST2(bvs, b.vs);
  INST2(bvc, b.vc);
  INST2(bhi, b.hi);
  INST2(bls, b.ls);
  INST2(bge, b.ge);
  INST2(blt, b.lt);
  INST2(bgt, b.gt);
  INST2(ble, b.le);
  INST2(bal, b.al);
  
  INST2(bceq, bc.eq);
  INST2(bcne, bc.ne);
  INST2(bccs, bc.cs);
  INST2(bchs, bc.hs);
  INST2(bccc, bc.cc);
  INST2(bclo, bc.lo);
  INST2(bcmi, bc.mi);
  INST2(bcpl, bc.pl);
  INST2(bcvs, bc.vs);
  INST2(bcvc, bc.vc);
  INST2(bchi, bc.hi);
  INST2(bcls, bc.hs);
  INST2(bcge, bc.ge);
  INST2(bclt, bc.lt);
  INST2(bcgt, bc.gt);
  INST2(bcle, bc.le);
  INST2(bcal, bc.al);
  
  INST(b);
  
  INST(bl);
  INST(blr);
  INST(br);
  INST(cbnz);
  INST(cbz);
  INST(tbnz);
  INST(tbz);


  INST(ccmn);
  INST(ccmni);
  INST(ccmp);
  INST(ccmpi);
  INST(cinc);
  INST(cinv);
  INST(cneg);
  INST(csel);
  INST(cset);
  INST(csetm);
  INST(csinc);
  INST(csinv);
  INST(csneg);

  INST(ldp);
  INST(ldpsw);
  INST(ldr);
  INST(ldur);
  INST(ldrb);
  INST(ldrh);
  INST(ldurb);
  INST(ldurh);
  INST(ldrsb);
  INST(ldrsh);
  INST(ldrsw);
  INST(ldursb);
  INST(ldursh);
  INST(ldursw);
  INST(prfm);
  INST(stp);
  INST(str);
  INST(stur);
  INST(strb);
  INST(strh);
  INST(sturb);
  INST(sturh);
  INST(ldxr);
  INST(ldxrb);
  INST(ldxrh);
  INST(ldaxr);
  INST(ldaxrb);
  INST(ldaxrh);
  INST(stxr);
  INST(stxrb);
  INST(stxrh);
  INST(stlxr);
  INST(stlxrb);
  INST(stlxrh);
  INST(ldar);
  INST(ldarb);
  INST(ldarh);
  INST(stlr);
  INST(stlrb);
  INST(stlrh);
  INST(dmb);
  INST(dsb);
  INST(isb);
  INST(tlbi);
  INST(ic);
  INST(dc);
  INST(ld1);
  INST(ld2);
  INST(ld3);
  INST(ld4);
  INST(st1);
  INST(st2);
  INST(st3);
  INST(st4);
  INST(sys);
  INST(nop);
  INST(yield);
  INST(wfe);
  INST(wfi);
  INST(sev);
  INST(sevl);
  INST(paciasp);
  INST(autiasp);
  INST(hint);
  INST(bti);
  INST(brk);
  INST(hlt);
  INST(udf);
  INST(clrex);
  INST(mrs);
  INST(msr);
  INST(eret);

  INST(fldr);
  INST(fstr);
  INST(fadd);
  INST(fsub);
  INST(fmul);
  INST(fdiv);
  INST(fsqrt);
  INST(fmin);
  INST(fmax);
  INST(fcvtsd);     // Single to double
  INST(fcvtds);     // Double to single.
  INST(fcvtns);
  INST(fcvtnu);
  INST(fcvtzs);
  INST(fcvtzu);
  INST(fcvt);     // Copy from int reg (no conversion)
  INST(fmov);
  INST(dup);
  INST(fcmp);
  INST(scvtf);
  INST(ucvtf);
  INST(fneg);
  INST(svc);
  INST(hvc);
  INST(smc);
  INST(ret);
}

#undef INST

#define UNDEFINED_INST(m)                                     \
  static void Assemble_##m(AARCH64Assembler* assembler) {          \
    AssemblerError(&ASM, "Unimplemented instruction %s", #m); \
  }

typedef AARCH64AsmRegKind RegisterWidth;
#define kBAD AARCH64_ASM_REG_BAD
#define kW AARCH64_ASM_REG_W
#define kX AARCH64_ASM_REG_X
#define kS AARCH64_ASM_REG_S
#define kD AARCH64_ASM_REG_D
#define kB AARCH64_ASM_REG_B
#define kH AARCH64_ASM_REG_H
#define kQ AARCH64_ASM_REG_Q

typedef AARCH64AsmRegister Register;
typedef AARCH64AsmShiftKind ShiftType;
#define kLSL AARCH64_ASM_SHIFT_LSL
#define kLSR AARCH64_ASM_SHIFT_LSR
#define kASR AARCH64_ASM_SHIFT_ASR

typedef AARCH64AsmOperandKind OpType;
#define kUnknown AARCH64_ASM_OPERAND_UNKNOWN
#define kRegister AARCH64_ASM_OPERAND_REGISTER
#define kIntImmediate AARCH64_ASM_OPERAND_INT_IMM
#define kFloatImmediate AARCH64_ASM_OPERAND_FLOAT_IMM

typedef AARCH64AsmShift Shift;
typedef AARCH64AsmOperand Operand;
typedef AARCH64AsmCondition Condition;
#define kCond_eq AARCH64_ASM_COND_EQ
#define kCond_ne AARCH64_ASM_COND_NE
#define kCond_cs AARCH64_ASM_COND_CS
#define kCond_hs AARCH64_ASM_COND_HS
#define kCond_cc AARCH64_ASM_COND_CC
#define kCond_lo AARCH64_ASM_COND_LO
#define kCond_mi AARCH64_ASM_COND_MI
#define kCond_pl AARCH64_ASM_COND_PL
#define kCond_vs AARCH64_ASM_COND_VS
#define kCond_vc AARCH64_ASM_COND_VC
#define kCond_hi AARCH64_ASM_COND_HI
#define kCond_ls AARCH64_ASM_COND_LS
#define kCond_ge AARCH64_ASM_COND_GE
#define kCond_lt AARCH64_ASM_COND_LT
#define kCond_gt AARCH64_ASM_COND_GT
#define kCond_le AARCH64_ASM_COND_LE
#define kCond_al AARCH64_ASM_COND_AL

static Register GetRegister(AARCH64Assembler* assembler) {
  Register reg = {.kind = kBAD};
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected register name");
    return reg;
  }
  // Special / ABI register names (before the letter+number parse so "sp"
  // is not mistaken for an S-register).
  if (StringEqualCaseBlind(&ASM.lex.spelling, "sp") ||
      StringEqualCaseBlind(&ASM.lex.spelling, "wsp")) {
    bool is_wsp = toupper(ASM.lex.spelling.value[0]) == 'W';
    LexNextToken(&ASM.lex);
    reg.kind = is_wsp ? kW : kX;
    // AArch64 encodes SP as register 31 in instruction words.
    reg.num = 31;
    reg.is_sp = true;
    reg.size = is_wsp ? 2 : 3;
    return reg;
  }
  if (StringEqualCaseBlind(&ASM.lex.spelling, "xzr") ||
      StringEqualCaseBlind(&ASM.lex.spelling, "wzr")) {
    reg.kind = toupper(ASM.lex.spelling.value[0]) == 'X' ? kX : kW;
    reg.num = 31;
    reg.size = reg.kind == kX ? 3 : 2;
    LexNextToken(&ASM.lex);
    return reg;
  }
  if (StringEqualCaseBlind(&ASM.lex.spelling, "fp")) {
    LexNextToken(&ASM.lex);
    reg.kind = kX;
    reg.num = 29;
    reg.size = 3;
    return reg;
  }
  if (StringEqualCaseBlind(&ASM.lex.spelling, "lr")) {
    LexNextToken(&ASM.lex);
    reg.kind = kX;
    reg.num = 30;
    reg.size = 3;
    return reg;
  }
  if (StringEqualCaseBlind(&ASM.lex.spelling, "ip0")) {
    LexNextToken(&ASM.lex);
    reg.kind = kX;
    reg.num = 16;
    reg.size = 3;
    return reg;
  }
  if (StringEqualCaseBlind(&ASM.lex.spelling, "ip1")) {
    LexNextToken(&ASM.lex);
    reg.kind = kX;
    reg.num = 17;
    reg.size = 3;
    return reg;
  }
  char prefix = toupper(ASM.lex.spelling.value[0]);
  if (prefix == 'V') {
    // Vector register: v0, v0.16b, v0.s.  The element size is stored in
    // `size` (0=b, 1=h, 2=s, 3=d) when an arrangement or element suffix
    // is present.
    reg.kind = kQ;
    reg.fp_or_simd = true;
    reg.size = -1;
    int i = 1;
    if (i >= ASM.lex.spelling.length || !isdigit(ASM.lex.spelling.value[i])) {
      AssemblerError(&ASM, "Invalid register name %s", ASM.lex.spelling.value);
      LexNextToken(&ASM.lex);
      return reg;
    }
    while (i < ASM.lex.spelling.length && isdigit(ASM.lex.spelling.value[i])) {
      reg.num = reg.num * 10 + ASM.lex.spelling.value[i] - '0';
      i++;
    }
    if (i < ASM.lex.spelling.length && ASM.lex.spelling.value[i] == '.') {
      const char* arr = ASM.lex.spelling.value + i + 1;
      char elem = arr[0];
      if (elem >= '0' && elem <= '9') {
        reg.lanes = 0;
        while (*arr >= '0' && *arr <= '9') {
          reg.lanes = reg.lanes * 10 + (*arr - '0');
          arr++;
        }
        elem = arr[0];
      }
      switch (elem) {
        case 'b':
        case 'B':
          reg.size = 0;
          break;
        case 'h':
        case 'H':
          reg.size = 1;
          break;
        case 's':
        case 'S':
          reg.size = 2;
          break;
        case 'd':
        case 'D':
          reg.size = 3;
          break;
        default:
          AssemblerError(&ASM, "Invalid vector arrangement %s",
                         ASM.lex.spelling.value);
          break;
      }
    }
    if (reg.num < 0 || reg.num > 31) {
      AssemblerError(&ASM, "Invalid register name %s", ASM.lex.spelling.value);
    }
    LexNextToken(&ASM.lex);
    return reg;
  }
  switch (prefix) {
    case 'W':
      reg.kind = kW;
      reg.fp_or_simd = false;
      reg.size = 2;
      break;
    case 'X':
      reg.kind = kX;
      reg.fp_or_simd = false;
      reg.size = 3;
      break;
    case 'S':
      reg.kind = kS;
      reg.fp_or_simd = true;
      reg.size = 2;
      break;
    case 'D':
      reg.kind = kD;
      reg.fp_or_simd = true;
      reg.size = 3;
      break;
    case 'B':
      reg.kind = kB;
      reg.fp_or_simd = true;
      reg.size = 0;
       break;
    case 'H':
      reg.kind = kH;
      reg.fp_or_simd = true;
      reg.size = 1;
      break;
    case 'Q':
      reg.kind = kQ;
      reg.fp_or_simd = true;
      reg.size = 3;
      break;
   default:
      AssemblerError(&ASM, "Invalid register name %s", ASM.lex.spelling.value);
      break;
  }
  int i = 1;
  while (i < ASM.lex.spelling.length && isdigit(ASM.lex.spelling.value[i])) {
    reg.num = reg.num * 10 + ASM.lex.spelling.value[i] - '0';
    i++;
  }
  LexNextToken(&ASM.lex);
  return reg;
}

static void CheckImmediateWidth(AARCH64Assembler* assembler, int immed, int num_bits) {
  int i = immed;
  if (i < 0) {
    i = -i;
  }
  int mask = (1 << num_bits) - 1;
  i &= ~mask;
  if (i != 0) {
    AssemblerError(&ASM, "Immediate value 0x%x doesn't fit in %d bits", immed, num_bits);
  }
}

static char* RegisterName(Register* reg, char* buf, size_t buflen) {
  switch (reg->kind) {
    case kX:
      buf[0] = 'x';
      break;
    case kW:
      buf[0] = 'w';
      break;
    case kS:
      buf[0] = 's';
      break;
   case kD:
      buf[0] = 'd';
      break;
    default:
      buf[0] = 'r';
      break;
  }
  snprintf(&buf[1], buflen - 1, "%d", reg->num);
  return buf;
}

static Register ZeroReg(RegisterWidth width) {
  return AARCH64AsmZeroRegister(width);
}

// After `#`, GNU as accepts a full absolute expression (`.equ` names, `~0`,
// parenthesized forms, …), not only bare literals.
static bool LookingAtHashImmediateExpr(AARCH64Assembler* assembler) {
  return LexLookingAt(&ASM.lex, TOK(number)) ||
         LexLookingAt(&ASM.lex, TOK(lparen)) ||
         LexLookingAt(&ASM.lex, TOK(identifier)) ||
         LexLookingAt(&ASM.lex, TOK(tilde)) ||
         LexLookingAt(&ASM.lex, TOK(bang)) ||
         LexLookingAt(&ASM.lex, TOK(plus)) ||
         LexLookingAt(&ASM.lex, TOK(charconst));
}

// `#` is optional for immediates; a bare `.equ`/`.set` name is an immediate
// rather than a register.
static bool LookingAtBareConstantImmediate(AARCH64Assembler* assembler) {
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    return false;
  }
  AssemblerSymbol* sym = AssemblerFindSymbol(&ASM, ASM.lex.spelling.value);
  return sym != NULL && sym->defined && (sym->is_constant || sym->is_eqv);
}

static Operand GetOperand(AARCH64Assembler* assembler) {
  Operand op = {.type = kUnknown};
  bool negative_immed = false;
  // # is optional but encouraged.  GNU as also accepts #(expr) and #NAME.
  if (LexLookingAt(&ASM.lex, TOK(number)) ||
      LexLookingAt(&ASM.lex, TOK(lparen)) ||
      LexLookingAt(&ASM.lex, TOK(minus)) ||
      LexLookingAt(&ASM.lex, TOK(plus)) ||
      LookingAtBareConstantImmediate(assembler)) {
    op.type = kIntImmediate;
  } else if (LexLookingAt(&ASM.lex, TOK(fnumber))) {
    op.type = kFloatImmediate;
  } else if (LexLookingAt(&ASM.lex, TOK(hash))) {
    LexNextToken(&ASM.lex);

    if (LexMatch(&ASM.lex, TOK(minus))) {
      negative_immed = true;
    }
    if (LookingAtHashImmediateExpr(assembler)) {
      op.type = kIntImmediate;
    } else if (LexLookingAt(&ASM.lex, TOK(fnumber))) {
      op.type = kFloatImmediate;
    } else {
      AssemblerError(&ASM, "Expected immediate value after #");
      op.type = kIntImmediate;
      op.i = 0;
      return op;
    }
  } else {
    op.type = kRegister;
  }
  switch (op.type) {
    case kRegister: {
      op.reg = GetRegister(assembler);
      break;
    }
    case kFloatImmediate:
      op.f = (int)AssemblerEvaluateExpression(&ASM);
      if (negative_immed) {
        op.f = -op.f;
      }
     // TODO: check for valid constants.
      LexNextToken(&ASM.lex);
      break;
    case kIntImmediate:
      op.i = AssemblerEvaluateExpression(&ASM);
      if (negative_immed) {
        op.i = -op.i;
      }
      break;
    case kUnknown:
      abort();
      break;
  }
  return op;
}

static bool GetShift(AARCH64Assembler* assembler, Operand* op, int max_shift) {
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Shift name expected");
    return false;
  }
  if (StringEqualCaseBlind(&ASM.lex.spelling, "LSL")) {
    op->shift.type = kLSL;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "LSR")) {
    op->shift.type = kLSR;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "ASR")) {
    op->shift.type = kASR;
  } else {
    AssemblerError(&ASM, "Invalid shift %s", ASM.lex.spelling.value);
    return false;
  }
  LexNextToken(&ASM.lex);
  LexMatch(&ASM.lex, TOK(hash));      // Optional.
  op->shift.amount = (int)AssemblerEvaluateExpression(&ASM);
  if (op->shift.amount < 0 || op->shift.amount > max_shift) {
    AssemblerError(&ASM, "Invalid shift amount %d", op->shift.amount);
    return false;
  }
  return true;
}

static bool NeedComma(AARCH64Assembler* assembler) {
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Expected comma after operand");
    return false;
  }
  return true;
}

static AssemblerSymbol* GetOrCreateSymbol(AARCH64Assembler* assembler,
                                          const char* symbol_name) {
  AssemblerSymbol* sym = AssemblerFindSymbol(&ASM, symbol_name);
  if (sym == NULL) {
    sym = NewAssemblerSymbol(symbol_name, ASMO.current_section, SYM_TYPE(func),
                             SYM_BIND(local), 0);
    AssemblerInsertSymbol(&ASM, sym);
  }
  return sym;
}


static bool CheckRegWidths(AARCH64Assembler* assembler, Register* r1, Register* r2) {
  if (r1->kind != r2->kind) {
    char buf1[16];
    char buf2[16];
    AssemblerError(&ASM, "Registers %s and %s mismatch in width",
                   RegisterName(r1, buf1, sizeof(buf1)),
                   RegisterName(r2, buf2, sizeof(buf2)));
    return false;
  }
  return true;
}

static COMPILER_UNUSED bool AssemblerFunction(AARCH64Assembler* assembler, String* func,
                              String* symbol) {
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    StringSet(func, ASM.lex.spelling.value);  // Already initialized.
    LexNextToken(&ASM.lex);
    if (LexMatch(&ASM.lex, TOK(lparen))) {
      if (LexLookingAt(&ASM.lex, TOK(identifier))) {
        // Symbol name.
        StringSet(symbol, ASM.lex.spelling.value);
        LexNextToken(&ASM.lex);
        if (!LexMatch(&ASM.lex, TOK(rparen))) {
          AssemblerError(&ASM, "Syntax error in assembler function: missing )");
          return false;
        }
      } else {
        AssemblerError(
            &ASM, "Syntax error in assembler function: missing symbol name");
        return false;
      }
    } else {
      AssemblerError(&ASM, "Syntax error in assembler function: missing (");
      return false;
    }
  } else {
    AssemblerError(&ASM, "Syntax error in assembler function: missing name");
    return false;
  }
  return true;
}

static void AssembleAddSubImmediate(AARCH64Assembler* assembler,
                                    Register* rd, Register* rn,
                                    int immed, int sf, int op, int s,
                                    int shift) {
  if (immed < 0) {
    immed = -immed;
    op ^= 1;
  }
  // Like GNU as, encode a multiple of 4096 without an explicit shift as the
  // shifted form.
  if (!shift && immed > 0xfff && (immed & 0xfff) == 0) {
    immed >>= 12;
    shift = 1;
  }
  CheckImmediateWidth(assembler, immed, 12);
  AARCH64EmitAddSubImmediate(&ASMO, rd, rn, immed, op != 0, s != 0, shift);
  (void)sf;
}

static void AssembleAddSubShiftedRegister(AARCH64Assembler* assembler,
                                          Register* rd, Register* rn,
                                          Operand* op2, int sf, int op, int s) {
  (void)sf;
  AARCH64EmitAddSubShiftedRegister(&ASMO, rd, rn, op2, op != 0, s != 0);
}

// ADD/SUB extended register: `add w0, w1, w2, uxth` / `cmp w0, w1, sxth`.
static bool LookingAtAddSubExtend(AARCH64Assembler* assembler, int* option) {
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    return false;
  }
  const char* name = ASM.lex.spelling.value;
  if (StringEqualCaseBlind(&ASM.lex.spelling, "UXTB")) {
    *option = 0;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "UXTH")) {
    *option = 1;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "UXTW")) {
    *option = 2;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "UXTX")) {
    *option = 3;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "SXTB")) {
    *option = 4;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "SXTH")) {
    *option = 5;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "SXTW")) {
    *option = 6;
  } else if (StringEqualCaseBlind(&ASM.lex.spelling, "SXTX")) {
    *option = 7;
  } else {
    (void)name;
    return false;
  }
  return true;
}

static bool ParseAddSubExtend(AARCH64Assembler* assembler, Register rd,
                              Register rm, int* option, int* amount) {
  bool dest64 = rd.kind == kX;
  bool rm64 = rm.kind == kX;
  // UXTX/SXTX take an X source; the other extends take a W source.
  if (*option == 3 || *option == 7) {
    if (!rm64) {
      AssemblerError(&ASM, "UXTX/SXTX require a 64-bit source register");
      return false;
    }
  } else if (rm64) {
    AssemblerError(&ASM, "Extend source register must be 32-bit");
    return false;
  }
  if (!dest64 && (*option == 3 || *option == 7)) {
    AssemblerError(&ASM, "UXTX/SXTX require a 64-bit destination");
    return false;
  }
  LexNextToken(&ASM.lex);
  *amount = 0;
  if (LexLookingAt(&ASM.lex, TOK(hash)) ||
      LexLookingAt(&ASM.lex, TOK(number))) {
    LexMatch(&ASM.lex, TOK(hash));
    *amount = (int)AssemblerEvaluateExpression(&ASM);
  }
  if (*amount < 0 || *amount > 4) {
    AssemblerError(&ASM, "Extend shift amount must be 0..4");
    return false;
  }
  return true;
}

static void AssembleAddSubExtendedRegister(AARCH64Assembler* assembler,
                                           Register* rd, Register* rn,
                                           Register* rm, int option, int amount,
                                           int opcode, int s) {
  int sf = rd->kind == kX;
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((uint32_t)sf << 31) | ((uint32_t)opcode << 30) | ((uint32_t)s << 29) |
          (0x59u << 21) | ((uint32_t)rm->num << 16) | ((uint32_t)option << 13) |
          ((uint32_t)amount << 10) | ((uint32_t)rn->num << 5) |
          (uint32_t)rd->num);
}

static void AssembleAddSub(AARCH64Assembler* assembler, int opcode, int s, bool one_operand) {
  Register rd;
  if (!one_operand) {
    rd = GetRegister(assembler);
    if (!NeedComma(assembler)) {
      return;
    }
  }
  
  Register rn = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  if (one_operand) {
    rd = ZeroReg(rn.kind);
  } else if (!CheckRegWidths(assembler, &rd, &rn)) {
    return;
  }
  // Handle symbol relocation modifiers used as ADD immediates.
  if (LexLookingAt(&ASM.lex, TOK(colon))) {
    LexNextToken(&ASM.lex);  // consume first ':'
    if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
      AssemblerError(&ASM, "Expected relocation modifier");
      return;
    }
    int reloc_type;
    bool shifted = false;
    if (StringEqualCaseBlind(&ASM.lex.spelling, "lo12")) {
      reloc_type = R_AARCH64_ADD_ABS_LO12_NC;
    } else if (StringEqualCaseBlind(&ASM.lex.spelling, "tprel_hi12")) {
      reloc_type = R_AARCH64_TLSLE_ADD_TPREL_HI12;
      shifted = true;
    } else if (StringEqualCaseBlind(&ASM.lex.spelling, "tprel_lo12_nc")) {
      reloc_type = R_AARCH64_TLSLE_ADD_TPREL_LO12_NC;
    } else if (StringEqualCaseBlind(&ASM.lex.spelling, "tlsgd_lo12")) {
      reloc_type = R_AARCH64_TLSGD_ADD_LO12_NC;
    } else {
      AssemblerError(&ASM, "Unsupported ADD relocation modifier");
      return;
    }
    LexNextToken(&ASM.lex);
    LexMatch(&ASM.lex, TOK(colon));  // consume second ':'
    AssemblerSymbol* sym = GetOrCreateSymbol(assembler, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);
    int32_t instruction_offset = (int32_t)AssemblerCurrentAddress(&ASM);
    AssemblerAddRelocationForSymbol(&ASM, sym, reloc_type,
                                    ASMO.current_section, instruction_offset, 0);
    if (shifted) {
      AssemblerEmitWord(&ASM, ASMO.current_section,
                        ((uint32_t)(rd.kind == kX) << 31) |
                            ((uint32_t)opcode << 30) | ((uint32_t)s << 29) |
                            (0x22u << 23) | (1u << 22) |
                            ((uint32_t)rn.num << 5) | (uint32_t)rd.num);
    } else {
      AssembleAddSubImmediate(assembler, &rd, &rn, 0, rd.kind == kX, opcode,
                              s, 0);
    }
    return;
  }
  Operand src2 = GetOperand(assembler);
  switch (src2.type) {
    case kRegister:
      if (LexMatch(&ASM.lex, TOK(comma))) {
        int extend_option = -1;
        int extend_amount = 0;
        if (LookingAtAddSubExtend(assembler, &extend_option)) {
          if (!ParseAddSubExtend(assembler, rd, src2.reg, &extend_option,
                                 &extend_amount)) {
            return;
          }
          AssembleAddSubExtendedRegister(assembler, &rd, &rn, &src2.reg,
                                         extend_option, extend_amount, opcode,
                                         s);
          break;
        }
        if (!CheckRegWidths(assembler, &rd, &src2.reg)) {
          return;
        }
        if (!GetShift(assembler, &src2, rd.kind == kX ? 63 : 31)) {
          return;
        }
      } else if (!CheckRegWidths(assembler, &rd, &src2.reg)) {
        return;
      }
      AssembleAddSubShiftedRegister(assembler, &rd, &rn, &src2, rd.kind == kX, opcode, s);
      break;
    case kIntImmediate:
      {
        int shift = 0;
        if (LexMatch(&ASM.lex, TOK(comma))) {
          if (!GetShift(assembler, &src2, 12)) {
            return;
          }
          if (src2.shift.type != kLSL || src2.shift.amount != 12) {
            AssemblerError(&ASM,
                           "ADD/SUB immediate shift must be LSL #12");
            return;
          }
          shift = 1;
        }
        AssembleAddSubImmediate(assembler, &rd, &rn, src2.i,
                                rd.kind == kX, opcode, s, shift);
      }
      break;
   case kFloatImmediate:
      AssemblerError(&ASM, "Unexpected floating point immediate");
     break;
    case kUnknown:
      return;
  }
}

static void Assemble_add(AARCH64Assembler* assembler) {
  AssembleAddSub(assembler, 0, 0, /*one_operand=*/false);
}

static void Assemble_adds(AARCH64Assembler* assembler) {
  AssembleAddSub(assembler, 0, 1, /*one_operand=*/false);
}

static void Assemble_sub(AARCH64Assembler* assembler) {
  AssembleAddSub(assembler, 1, 0, /*one_operand=*/false);
}

static void Assemble_subs(AARCH64Assembler* assembler) {
  AssembleAddSub(assembler, 1, 1, /*one_operand=*/false);
}

// Encoded as SUBS with zero as the rd.
static void Assemble_cmp(AARCH64Assembler* assembler) {
  AssembleAddSub(assembler, 1, 1, /*one_operand=*/true);
}

// Encoded as ADDS with zero as the rd.
static void Assemble_cmn(AARCH64Assembler* assembler) {
  AssembleAddSub(assembler, 0, 1, /*one_operand=*/true);
}


static void AssembleAddSubWithCarry(AARCH64Assembler* assembler, int op, int s) {
  Register rd = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  Register rn = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  if (!CheckRegWidths(assembler, &rd, &rn)) {
    return;
  }
  Register rm = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  AARCH64EmitAddSubWithCarry(&ASMO, &rd, &rn, &rm, op != 0, s != 0);
}

static void AssembleLogicalImmediate(AARCH64Assembler* assembler,
                                    Register* rd, Register* rn,
                                    int64_t immed, int sf, int opc) {
  unsigned encoding;
  if (!AARCH64EncodeLogicalImmediate((uint64_t)immed, sf, &encoding)) {
    AssemblerError(&ASM, "Invalid logical immediate");
    return;
  }
  (void)encoding;
  AARCH64EmitLogicalImmediate(&ASMO, rd, rn, immed, sf, opc);
}


static void AssembleLogicalShiftedRegister(AARCH64Assembler* assembler,
                                          Register* rd, Register* rn,
                                          Operand* op2, int sf, int opc, int n) {
  (void)sf;
  AARCH64EmitLogicalShiftedRegister(&ASMO, rd, rn, op2, AARCH64AsmRegSf(rd), opc,
                                    n);
}

static void AssembleLogical(AARCH64Assembler* assembler, int opcode, int n, bool immed_ok, bool one_operand) {
  Register rd;
  if (!one_operand) {
    rd = GetRegister(assembler);
    if (!NeedComma(assembler)) {
      return;
    }
  }
  
  Register rn = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  if (one_operand) {
    rd = ZeroReg(rn.kind);
  } else if (!CheckRegWidths(assembler, &rd, &rn)) {
    return;
  }
  Operand src2 = GetOperand(assembler);
  switch (src2.type) {
    case kRegister:
      if (!CheckRegWidths(assembler, &rd, &src2.reg)) {
        return;
      }
      if (LexMatch(&ASM.lex, TOK(comma))) {
        if (!GetShift(assembler, &src2, rd.kind == kX ? 63 : 31)) {
          return;
        }
      }
      AssembleLogicalShiftedRegister(assembler, &rd, &rn, &src2, rd.kind == kX, opcode, n);
      break;
    case kIntImmediate:
      if (!immed_ok && n == 0) {
        AssemblerError(&ASM, "Immediate operand not valid for this instruction");
        return;
      }
      // bic/orn/eon/bics Rd, Rn, #imm is AND/ORR/EOR/ANDS with the mask inverted.
      AssembleLogicalImmediate(assembler, &rd, &rn, n ? ~src2.i : src2.i,
                               rd.kind == kX, opcode);
      break;
   case kFloatImmediate:
      AssemblerError(&ASM, "Unexpected floating point immediate");
     break;
    case kUnknown:
      return;
  }
}

static void Assemble_and(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 0, 0, /*immed_ok=*/true, /*one_operand=*/false);
}

static void Assemble_bic(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 0, 1, /*immed_ok=*/false, /*one_operand=*/false);
}

static void Assemble_orr(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 1, 0, /*immed_ok=*/true, /*one_operand=*/false);
}

static void Assemble_orn(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 1, 1, /*immed_ok=*/false, /*one_operand=*/false);
}

static void Assemble_eor(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 2, 0, /*immed_ok=*/true, /*one_operand=*/false);
}

static void Assemble_eon(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 2, 1, /*immed_ok=*/false, /*one_operand=*/false);
}

static void Assemble_ands(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 3, 0, /*immed_ok=*/true, /*one_operand=*/false);
}

static void Assemble_bics(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 3, 1, /*immed_ok=*/false, /*one_operand=*/false);
}

static void Assemble_tst(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 3, 0, /*immed_ok=*/true, /*one_operand=*/true);
}

static void Assemble_adc(AARCH64Assembler* assembler) {
  AssembleAddSubWithCarry(assembler, 0, 0);
}

static void Assemble_adcs(AARCH64Assembler* assembler) {
  AssembleAddSubWithCarry(assembler, 0, 1);
}

static void Assemble_sbc(AARCH64Assembler* assembler) {
  AssembleAddSubWithCarry(assembler, 1, 0);
}

static void Assemble_sbcs(AARCH64Assembler* assembler) {
  AssembleAddSubWithCarry(assembler, 1, 1);
}

static void AssembleADR(AARCH64Assembler* assembler, int op) {
  Register rd = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  int32_t instruction_offset = (int32_t)AssemblerCurrentAddress(&ASM);
  if (LexLookingAt(&ASM.lex, TOK(colon))) {
    LexNextToken(&ASM.lex);
    if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
      AssemblerError(&ASM, "Expected relocation modifier");
      return;
    }
    int reloc_type;
    if (op == 1 && StringEqualCaseBlind(&ASM.lex.spelling, "tlsgd")) {
      reloc_type = R_AARCH64_TLSGD_ADR_PAGE21;
    } else if (op == 1 && StringEqualCaseBlind(&ASM.lex.spelling, "got")) {
      reloc_type = R_AARCH64_ADR_GOT_PAGE;
    } else {
      AssemblerError(&ASM, "Unsupported ADRP relocation modifier");
      return;
    }
    LexNextToken(&ASM.lex);
    LexMatch(&ASM.lex, TOK(colon));
    AssemblerSymbol* modifier_sym =
        GetOrCreateSymbol(assembler, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);
    AssemblerAddRelocationForSymbol(&ASM, modifier_sym, reloc_type,
                                    ASMO.current_section, instruction_offset,
                                    0);
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      (1u << 31) | (0x10u << 24) | (uint32_t)rd.num);
    return;
  }
  bool known = false;
  int64_t addr = 0;
  AssemblerSymbol* sym = NULL;
  bool names_address = false;
  if (AssemblerLookingAtSymbol(&ASM)) {
    sym = GetOrCreateSymbol(assembler, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);
    // Keep calls to weak definitions relocatable so the linker can select a
    // strong override.
    known = sym->defined && sym->section == ASMO.current_section &&
            sym->binding != SYM_BIND(weak);
    addr = sym->value;
    names_address = true;
  } else {
    ASM.expression_names_symbol = false;
    addr = AssemblerEvaluateKnownExpression(&ASM, &known);
    names_address = ASM.expression_names_symbol;
  }
  // For adrp (op == 1) the immediate is a *page* delta computed from final
  // load addresses, not a section-relative byte offset.  Resolving it at
  // assembly time using section-relative offsets (the ADR-style math below)
  // produces a wrong page number.  Always defer adrp to the linker, which has
  // the final addresses, when it targets a symbol.
  if (op == 1 && sym != NULL) {
    known = false;
  }
  // For a symbol or local-label (`1b`) target the encoded value is the
  // PC-relative displacement (symbol_address - this_instruction_address).  A
  // bare numeric operand, by contrast, is already a PC-relative byte
  // displacement: the computed-branch table jump emits `adr t1, 12` to mean
  // "pc + 12" (the start of the jump table 12 bytes ahead).  Applying the
  // symbol-style `addr - pc` math to such a constant would treat it as an
  // absolute section offset and produce a wildly wrong displacement, so use
  // the constant directly.
  int32_t offset = names_address ? (int32_t)(addr - instruction_offset)
                                 : (int32_t)addr;
  int32_t immlo = (offset & 0x3);
  int32_t immhi = (offset >> 2) & 0x7ffff;
  if (!known) {
    if (sym != NULL) {
      AssemblerAddRelocationForSymbol(
          &ASM, sym,
          op == 0 ? R_AARCH64_ADR_PREL_LO21 : R_AARCH64_ADR_PREL_PG_HI21,
          ASMO.current_section, instruction_offset, 0);
    }
    immlo = 0;
    immhi = 0;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      (op << 31) | (immlo << 29) | (0x10 << 24) | (immhi << 5) | rd.num);
}

static void Assemble_adr(AARCH64Assembler* assembler) {
  AssembleADR(assembler, 0);
}

static void Assemble_adrp(AARCH64Assembler* assembler) {
  AssembleADR(assembler, 1);
}

static void AssembleLoadStoreUnsignedImmediate(AARCH64Assembler* assembler,
                                               Register* rt, Register* rn,
                                               int size, int fp, int opc,
                                               int v, int32_t offset);

// gotaddr xd, symbol -- load the symbol's address out of the GOT.  This is the
// adrp/ldr pair the AArch64 ABI uses, written as one instruction because the
// ldr needs a :got_lo12: operand that the ordinary load syntax cannot express.
static void Assemble_gotaddr(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected symbol for gotaddr");
    return;
  }
  if (rd.kind != kX) {
    AssemblerError(&ASM, "gotaddr needs a 64 bit register");
    return;
  }
  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, ASM.lex.spelling.value);
  LexNextToken(&ASM.lex);

  // adrp xd, :got:symbol -- the page the symbol's GOT slot is on.
  AssemblerAddRelocationForSymbol(
      &ASM, sym, R_AARCH64_ADR_GOT_PAGE, ASMO.current_section,
      (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    (1u << 31) | (0x10u << 24) | (uint32_t)rd.num);

  // ldr xd, [xd, :got_lo12:symbol] -- the slot's offset within that page.  The
  // linker fills in the offset, so the immediate is emitted as 0.
  AssemblerAddRelocationForSymbol(
      &ASM, sym, R_AARCH64_LD64_GOT_LO12_NC, ASMO.current_section,
      (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssembleLoadStoreUnsignedImmediate(assembler, &rd, &rd, /*size=*/3, /*fp=*/0,
                                     /*opc=*/1, /*v=*/0, /*offset=*/0);
}

// tlsgd xd, symbol -- address of the symbol's TLSGD GOT pair.  This is the
// adrp/add pair the AArch64 ABI uses, written as one instruction because the
// add needs a :tlsgd_lo12: operand.
static void Assemble_tlsgd(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected symbol for tlsgd");
    return;
  }
  if (rd.kind != kX) {
    AssemblerError(&ASM, "tlsgd needs a 64 bit register");
    return;
  }
  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, ASM.lex.spelling.value);
  LexNextToken(&ASM.lex);

  /* Darwin has no TLSGD GOT pair.  adrp/ldr against the TLV descriptor
   * yields a pointer to the thunk; the caller loads that thunk and branches
   * to it.  ELF keeps the adrp/add pair that __tls_get_addr consumes. */
  if (ASMO.write_macho) {
    AssemblerAddRelocationForSymbol(
        &ASM, sym, R_AARCH64_TLSGD_ADR_PAGE21, ASMO.current_section,
        (int32_t)AssemblerCurrentAddress(&ASM), 0);
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      (1u << 31) | (0x10u << 24) | (uint32_t)rd.num);
    AssemblerAddRelocationForSymbol(
        &ASM, sym, R_AARCH64_TLSDESC_LD64_LO12, ASMO.current_section,
        (int32_t)AssemblerCurrentAddress(&ASM), 0);
    AssembleLoadStoreUnsignedImmediate(assembler, &rd, &rd, /*size=*/3,
                                       /*fp=*/0, /*opc=*/1, /*v=*/0,
                                       /*offset=*/0);
    return;
  }

  AssemblerAddRelocationForSymbol(
      &ASM, sym, R_AARCH64_TLSGD_ADR_PAGE21, ASMO.current_section,
      (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    (1u << 31) | (0x10u << 24) | (uint32_t)rd.num);

  AssemblerAddRelocationForSymbol(
      &ASM, sym, R_AARCH64_TLSGD_ADD_LO12_NC, ASMO.current_section,
      (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssembleAddSubImmediate(assembler, &rd, &rd, 0, rd.kind == kX, 0, 0, 0);
}

static void AssembleDataProcessing3Source(AARCH64Assembler* assembler,
                                          int op54, int op31, int o0) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  NeedComma(assembler);
  Register ra = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rn) ||
      !CheckRegWidths(assembler, &rd, &rm) ||
      !CheckRegWidths(assembler, &rd, &ra)) {
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (0x1b << 24) | (op54 << 21) |
      (rm.num << 16) | (o0 << 15) | (ra.num << 10) |
      (rn.num << 5) | rd.num);
}

static void AssembleDataProcessing3SourceLong(AARCH64Assembler* assembler,
                                              int op54, int op31, int o0) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  NeedComma(assembler);
  Register ra = GetRegister(assembler);
  if (rd.kind != kX || ra.kind != kX || rn.kind != kW || rm.kind != kW) {
    AssemblerError(&ASM, "Invalid widening multiply register widths");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      (1 << 31) | (0x1b << 24) | (op54 << 21) | (op31 << 15) |
      (rm.num << 16) | (o0 << 15) | (ra.num << 10) |
      (rn.num << 5) | rd.num);
}

static void Assemble_madd(AARCH64Assembler* assembler) {
  AssembleDataProcessing3Source(assembler, 0, 0, 0);
}

static void Assemble_msub(AARCH64Assembler* assembler) {
  AssembleDataProcessing3Source(assembler, 0, 0, 1);
}

static void AssembleMulAlias(AARCH64Assembler* assembler, int negate) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rn) ||
      !CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  Register zero = ZeroReg(rd.kind);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (0x1b << 24) |
      (rm.num << 16) | (negate << 15) | (zero.num << 10) |
      (rn.num << 5) | rd.num);
}

static void Assemble_mul(AARCH64Assembler* assembler) {
  AssembleMulAlias(assembler, 0);
}

static void Assemble_mneg(AARCH64Assembler* assembler) {
  AssembleMulAlias(assembler, 1);
}

static void AssembleNegAlias(AARCH64Assembler* assembler, int op, int set_flags) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Operand src = GetOperand(assembler);
  if (src.type != kRegister) {
    AssemblerError(&ASM, "Expected register");
    return;
  }
  Register zero = ZeroReg(rd.kind);
  if (!CheckRegWidths(assembler, &rd, &src.reg)) {
    return;
  }
  AssembleAddSubShiftedRegister(
      assembler, &rd, &zero, &src, rd.kind == kX, op, set_flags);
}

static void Assemble_neg(AARCH64Assembler* assembler) {
  AssembleNegAlias(assembler, 1, 0);
}

static void Assemble_negs(AARCH64Assembler* assembler) {
  AssembleNegAlias(assembler, 1, 1);
}

static void AssembleNgcAlias(AARCH64Assembler* assembler, int set_flags) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  Register zero = ZeroReg(rd.kind);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (1 << 30) | (set_flags << 29) |
      (0xd0 << 21) | (rm.num << 16) | (zero.num << 5) | rd.num);
}

static void Assemble_ngc(AARCH64Assembler* assembler) {
  AssembleNgcAlias(assembler, 0);
}

static void Assemble_ngcs(AARCH64Assembler* assembler) {
  AssembleNgcAlias(assembler, 1);
}

static void AssembleDivide(AARCH64Assembler* assembler, int unsigned_divide) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rn) ||
      !CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (0xd6 << 21) |
      (rm.num << 16) | ((unsigned_divide ? 2 : 3) << 10) |
      (rn.num << 5) | rd.num);
}

static void AssembleShiftRegister(AARCH64Assembler* assembler, int shift_op,
                                  Register rd, Register rn) {
  Register rm = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rn) ||
      !CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  if (rd.fp_or_simd || rd.is_sp || rn.is_sp || rm.is_sp) {
    AssemblerError(&ASM, "Expected general-purpose shift registers");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (0xd6 << 21) | (rm.num << 16) |
      (shift_op << 10) | (rn.num << 5) | rd.num);
}

static void AssembleShiftVariable(AARCH64Assembler* assembler, int shift_op) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  AssembleShiftRegister(assembler, shift_op, rd, rn);
}

static void Assemble_lslv(AARCH64Assembler* assembler) {
  AssembleShiftVariable(assembler, 8);
}

static void Assemble_lsrv(AARCH64Assembler* assembler) {
  AssembleShiftVariable(assembler, 9);
}

static void Assemble_asrv(AARCH64Assembler* assembler) {
  AssembleShiftVariable(assembler, 10);
}

static void Assemble_rorv(AARCH64Assembler* assembler) {
  AssembleShiftVariable(assembler, 11);
}

static void Assemble_sdiv(AARCH64Assembler* assembler) {
  AssembleDivide(assembler, 0);
}

static void Assemble_udiv(AARCH64Assembler* assembler) {
  AssembleDivide(assembler, 1);
}

static void Assemble_smaddl(AARCH64Assembler* assembler) {
  AssembleDataProcessing3SourceLong(assembler, 1, 0, 0);
}

static void Assemble_smsubl(AARCH64Assembler* assembler) {
  AssembleDataProcessing3SourceLong(assembler, 1, 0, 1);
}

static void Assemble_umaddl(AARCH64Assembler* assembler) {
  AssembleDataProcessing3SourceLong(assembler, 5, 0, 0);
}

static void Assemble_umsubl(AARCH64Assembler* assembler) {
  AssembleDataProcessing3SourceLong(assembler, 5, 0, 1);
}

static void AssembleLongMulAlias(AARCH64Assembler* assembler, int op54, int negate) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (rd.kind != kX || rn.kind != kW || rm.kind != kW) {
    AssemblerError(&ASM, "Invalid widening multiply register widths");
    return;
  }
  Register zero = ZeroReg(kX);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      (1 << 31) | (0x1b << 24) | (op54 << 21) |
      (rm.num << 16) | (negate << 15) | (zero.num << 10) |
      (rn.num << 5) | rd.num);
}

static void Assemble_smull(AARCH64Assembler* assembler) {
  AssembleLongMulAlias(assembler, 1, 0);
}

static void Assemble_smnegl(AARCH64Assembler* assembler) {
  AssembleLongMulAlias(assembler, 1, 1);
}

static void Assemble_umull(AARCH64Assembler* assembler) {
  AssembleLongMulAlias(assembler, 5, 0);
}

static void Assemble_umnegl(AARCH64Assembler* assembler) {
  AssembleLongMulAlias(assembler, 5, 1);
}

static void AssembleHighMul(AARCH64Assembler* assembler, int unsigned_mul) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (rd.kind != kX || rn.kind != kX || rm.kind != kX) {
    AssemblerError(&ASM, "High multiply requires 64-bit registers");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      (1 << 31) | (0x1b << 24) | ((unsigned_mul ? 6 : 2) << 21) |
      (rm.num << 16) | (0x1f << 10) | (rn.num << 5) | rd.num);
}

static void Assemble_smulh(AARCH64Assembler* assembler) {
  AssembleHighMul(assembler, 0);
}

static void Assemble_umulh(AARCH64Assembler* assembler) {
  AssembleHighMul(assembler, 1);
}

static void AssembleBitFieldMove(AARCH64Assembler* assembler, int opc,
                                 Register* rd, Register* rn,
                                 int sf, int n, int immr, int imms) {
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (sf << 31) | (opc << 29) | (0x26 << 23) | (n << 22) |
                    ((immr & 0x3f) << 16) | ((imms & 0x3f) << 10) |
                    (rn->num << 5) | (rd->num));
}

static void AssembleShiftRight(AARCH64Assembler* assembler, int opc) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register  rn = GetRegister(assembler);
  CheckRegWidths(assembler, &rd, &rn);
  NeedComma(assembler);
  // ASR/LSR with a register count are the preferred spellings of ASRV/LSRV.
  if (LexLookingAt(&ASM.lex, TOK(identifier)) &&
      !LookingAtBareConstantImmediate(assembler)) {
    AssembleShiftRegister(assembler, opc == 0 ? 10 : 9, rd, rn);
    return;
  }
  LexMatch(&ASM.lex, TOK(hash));
  bool is_64bit = rd.kind == kX;
  int64_t shift = AssemblerEvaluateExpression(&ASM);
  int64_t max_shift = is_64bit ? 63 : 31;
  if (shift < 0 || shift > max_shift) {
    AssemblerError(&ASM, "Invalid shift value");
    return;
  }
  int immr = (int)shift;
  int imms = (int)max_shift;
  AssembleBitFieldMove(assembler, opc, &rd, &rn, is_64bit, is_64bit, immr, imms);
}


static void Assemble_lsl(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  // LSL with a register count is the preferred spelling of LSLV.
  if (LexLookingAt(&ASM.lex, TOK(identifier)) &&
      !LookingAtBareConstantImmediate(assembler)) {
    AssembleShiftRegister(assembler, 8, rd, rn);
    return;
  }
  CheckRegWidths(assembler, &rd, &rn);
  LexMatch(&ASM.lex, TOK(hash));
  bool is_64bit = rd.kind == kX;
  int64_t shift = AssemblerEvaluateExpression(&ASM);
  int64_t max_shift = is_64bit ? 63 : 31;
  if (shift < 0 || shift > max_shift) {
    AssemblerError(&ASM, "Invalid shift value");
    return;
  }
  
  // Page C6-1678
  // immr is -shift % (32 or 64)
  // imms is (31 or 63) - shift
  // Use a positive modulo: C's truncated % yields a negative value for a
  // positive shift, which only happens to encode correctly for the 64-bit
  // width once masked to 6 bits.
  int immr = (int)((max_shift + 1 - shift) % (max_shift + 1));
  int imms = (int)(max_shift - shift);
  AssembleBitFieldMove(assembler, 2, &rd, &rn, is_64bit, is_64bit, immr, imms);
}

static void Assemble_asr(AARCH64Assembler* assembler) {
  AssembleShiftRight(assembler, 0);
}

static void Assemble_lsr(AARCH64Assembler* assembler) {
  AssembleShiftRight(assembler, 2);
}


static void AssembleMove(AARCH64Assembler* assembler);

static bool GetImmediate(AARCH64Assembler* assembler, int64_t* value) {
  LexMatch(&ASM.lex, TOK(hash));
  *value = AssemblerEvaluateExpression(&ASM);
  return true;
}

static void AssembleBitfieldRaw(AARCH64Assembler* assembler, int opc) {
  Register rd = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  Register rn = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rn) || !NeedComma(assembler)) {
    return;
  }
  int64_t immr;
  if (!GetImmediate(assembler, &immr) || !NeedComma(assembler)) {
    return;
  }
  int64_t imms;
  if (!GetImmediate(assembler, &imms)) {
    return;
  }
  int maximum = rd.kind == kX ? 63 : 31;
  if (immr < 0 || immr > maximum || imms < 0 || imms > maximum) {
    AssemblerError(&ASM, "Invalid bitfield immediate");
    return;
  }
  AssembleBitFieldMove(assembler, opc, &rd, &rn, rd.kind == kX,
                       rd.kind == kX, (int)immr, (int)imms);
}

static void Assemble_sbfm(AARCH64Assembler* assembler) {
  AssembleBitfieldRaw(assembler, 0);
}

static void Assemble_bfm(AARCH64Assembler* assembler) {
  AssembleBitfieldRaw(assembler, 1);
}

static void Assemble_ubfm(AARCH64Assembler* assembler) {
  AssembleBitfieldRaw(assembler, 2);
}

static bool GetLsbWidth(AARCH64Assembler* assembler, int64_t* lsb,
                        int64_t* width) {
  if (!GetImmediate(assembler, lsb) || !NeedComma(assembler)) {
    return false;
  }
  return GetImmediate(assembler, width);
}

static void AssembleBitfieldAlias(AARCH64Assembler* assembler, int opc,
                                  bool insert_at_lsb) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rn) || !NeedComma(assembler)) {
    return;
  }
  int64_t lsb = 0;
  int64_t width = 0;
  if (!GetLsbWidth(assembler, &lsb, &width)) {
    return;
  }
  int64_t max = rd.kind == kX ? 64 : 32;
  if (lsb < 0 || width <= 0 || lsb + width > max) {
    AssemblerError(&ASM, "Invalid bitfield range");
    return;
  }
  int immr = insert_at_lsb ? (int)((max - lsb) & (max - 1)) : (int)lsb;
  int imms = insert_at_lsb ? (int)(width - 1) : (int)(lsb + width - 1);
  AssembleBitFieldMove(assembler, opc, &rd, &rn, rd.kind == kX,
                       rd.kind == kX, immr, imms);
}

static void Assemble_bfi(AARCH64Assembler* assembler) {
  AssembleBitfieldAlias(assembler, 1, true);
}

static void Assemble_bfxil(AARCH64Assembler* assembler) {
  AssembleBitfieldAlias(assembler, 1, false);
}

static void Assemble_sbfiz(AARCH64Assembler* assembler) {
  AssembleBitfieldAlias(assembler, 0, true);
}

static void Assemble_ubfiz(AARCH64Assembler* assembler) {
  AssembleBitfieldAlias(assembler, 2, true);
}

static void Assemble_sbfx(AARCH64Assembler* assembler) {
  AssembleBitfieldAlias(assembler, 0, false);
}

static void Assemble_ubfx(AARCH64Assembler* assembler) {
  AssembleBitfieldAlias(assembler, 2, false);
}

static void AssembleExtendAlias(AARCH64Assembler* assembler, int opc,
                                int imms, bool wide_dest) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (wide_dest && rd.kind != kX) {
    AssemblerError(&ASM, "Expected 64-bit destination");
    return;
  }
  // SXTB/SXTH/UXTB/UXTH accept W or X destinations; SXTW requires X.
  // The source is the corresponding W register.
  if (rn.kind != kW && rn.kind != kX) {
    AssemblerError(&ASM, "Expected integer source register");
    return;
  }
  int sf = rd.kind == kX;
  int n = sf;
  AssembleBitFieldMove(assembler, opc, &rd, &rn, sf, n, 0, imms);
}

static void Assemble_sbxt(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 0, 31, true);
}

static void Assemble_sbxtb(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 0, 7, true);
}

static void Assemble_sbxth(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 0, 15, true);
}

static void Assemble_sxtb(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 0, 7, false);
}

static void Assemble_sxth(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 0, 15, false);
}

static void Assemble_sxtw(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 0, 31, true);
}

static void Assemble_ubxt(AARCH64Assembler* assembler) {
  AssembleMove(assembler);
}

static void Assemble_ubxtb(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 2, 7, false);
}

static void Assemble_ubxth(AARCH64Assembler* assembler) {
  AssembleExtendAlias(assembler, 2, 15, false);
}

static void AssembleDataProcessing1Source(AARCH64Assembler* assembler, int opcode) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (!CheckRegWidths(assembler, &rd, &rn)) {
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (0x2d6 << 21) |
      (opcode << 10) | (rn.num << 5) | rd.num);
}

static void Assemble_rbit(AARCH64Assembler* assembler) {
  AssembleDataProcessing1Source(assembler, 0);
}

static void Assemble_rev16(AARCH64Assembler* assembler) {
  AssembleDataProcessing1Source(assembler, 1);
}

static void Assemble_rev32(AARCH64Assembler* assembler) {
  AssembleDataProcessing1Source(assembler, 2);
}

static void Assemble_rev(AARCH64Assembler* assembler) {
  AssembleDataProcessing1Source(assembler, 3);
}

static void Assemble_clz(AARCH64Assembler* assembler) {
  AssembleDataProcessing1Source(assembler, 4);
}

static void Assemble_cls(AARCH64Assembler* assembler) {
  AssembleDataProcessing1Source(assembler, 5);
}

// Data-processing (2 source) CRC32 / CRC32C.
// Encoding: sf=1 iff sz==X; Rd/Rn always W; Rm is X for *X, else W.
// opcode[15:10] = 010 | C | sz  (C=0 CRC32, C=1 CRC32C; sz=00/01/10/11).
static void AssembleCrc32(AARCH64Assembler* assembler, int sz, int crc32c) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (rd.kind != kW || rn.kind != kW) {
    AssemblerError(&ASM, "CRC32 accumulator registers must be W registers");
    return;
  }
  if (sz == 3) {
    if (rm.kind != kX) {
      AssemblerError(&ASM, "CRC32X data register must be an X register");
      return;
    }
  } else if (rm.kind != kW) {
    AssemblerError(&ASM, "CRC32 data register must be a W register");
    return;
  }
  int opcode = 0x10 | (crc32c << 2) | sz;
  int sf = sz == 3 ? 1 : 0;
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    (sf << 31) | (0xd6 << 21) | (rm.num << 16) |
                        (opcode << 10) | (rn.num << 5) | rd.num);
}

static void Assemble_crc32b(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 0, 0);
}
static void Assemble_crc32h(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 1, 0);
}
static void Assemble_crc32w(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 2, 0);
}
static void Assemble_crc32x(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 3, 0);
}
static void Assemble_crc32cb(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 0, 1);
}
static void Assemble_crc32ch(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 1, 1);
}
static void Assemble_crc32cw(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 2, 1);
}
static void Assemble_crc32cx(AARCH64Assembler* assembler) {
  AssembleCrc32(assembler, 3, 1);
}

static void Assemble_extr(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  NeedComma(assembler);
  int64_t lsb = 0;
  GetImmediate(assembler, &lsb);
  if (!CheckRegWidths(assembler, &rd, &rn) ||
      !CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  int max = rd.kind == kX ? 63 : 31;
  if (lsb < 0 || lsb > max) {
    AssemblerError(&ASM, "Invalid extract shift");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (0x13 << 24) |
      (1 << 23) | ((rd.kind == kX) << 22) | (rm.num << 16) |
      ((int)lsb << 10) | (rn.num << 5) | rd.num);
}

static COMPILER_UNUSED void AssembleMovInstruction(AARCH64Assembler* assembler,
                                                   Register* rd,
                                   int sf, int opc, int imm16, int hw) {
  (void)assembler;
  AARCH64EmitMoveWide(&ASMO, rd, sf, opc, imm16, hw);
}

static void AssembleMoveImmediate(AARCH64Assembler* assembler, Register* rd,
                                  int64_t immed) {
  (void)assembler;
  AARCH64EmitMoveImmediate(&ASMO, rd, immed);
}

static void AssembleMove(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Operand op = GetOperand(assembler);
  switch (op.type) {
    case kRegister:
      if (!CheckRegWidths(assembler, &rd, &op.reg)) {
        return;
      }
      // MOV to/from SP is the ADD-immediate alias.  Register 31 means XZR in
      // logical instructions, so encoding these forms as ORR would silently
      // read zero or discard the result.
      if (rd.is_sp || op.reg.is_sp) {
        AssembleAddSubImmediate(assembler, &rd, &op.reg, 0,
                                rd.kind == kX, /*op=*/0, /*s=*/0,
                                /*shift=*/0);
        break;
      }
      // General-register MOV is the ORR alias with the zero register as Rn.
      Register zero = ZeroReg(rd.kind);
      AssembleLogicalShiftedRegister(assembler, &rd, &zero, &op, rd.kind == kX, 1, 0);
      break;
    case kIntImmediate:
      AssembleMoveImmediate(assembler, &rd, op.i);
      break;
    case kFloatImmediate:
      // TODO: do this.
      break;
    case kUnknown:
      abort();
  }
}

static void AssembleMoveX(AARCH64Assembler* assembler, int opc) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Operand op = GetOperand(assembler);
  if (op.type != kIntImmediate) {
    AssemblerError(&ASM, "Immediate value expected");
    return;
  }
  
  int64_t shift = 0;
  if (LexMatch(&ASM.lex, TOK(comma))) {
    // Check for LSL.
    if (!LexLookingAt(&ASM.lex, TOK(identifier)) || !StringEqualCaseBlind(&ASM.lex.spelling, "LSL")) {
      AssemblerError(&ASM, "LSL expected for MOV");
      return;
    }
    LexNextToken(&ASM.lex);
    LexMatch(&ASM.lex, TOK(hash));      // Optional #.
    shift = AssemblerEvaluateExpression(&ASM);
    if (rd.kind == kX) {
      switch (shift) {
        case 0:
        case 16:
        case 32:
        case 48:
          break;
        default:
          AssemblerError(&ASM, "Invalid shift for MOV immediate wide");
          return;
      }
    } else {
      switch (shift) {
        case 0:
        case 16:
          break;
        default:
          AssemblerError(&ASM, "Invalid shift for MOV immediate wide");
          return;
      }
    }
  }
  CheckImmediateWidth(assembler, op.i, 16);
  AARCH64EmitMoveWide(&ASMO, &rd, rd.kind == kX, opc, (int)op.i,
                      (int)shift / 16);
}

static void Assemble_mov(AARCH64Assembler* assembler) {
  AssembleMove(assembler);
}

static void Assemble_movk(AARCH64Assembler* assembler) {
  AssembleMoveX(assembler, 3);
}

static void Assemble_movn(AARCH64Assembler* assembler) {
  AssembleMoveX(assembler, 0);
}

static void Assemble_movz(AARCH64Assembler* assembler) {
  AssembleMoveX(assembler, 2);
}

static void Assemble_asri(AARCH64Assembler* assembler) {
  Assemble_asr(assembler);
}

static COMPILER_UNUSED void Assemble_eons(AARCH64Assembler* assembler) {
  AssembleLogical(assembler, 3, 1, /*immed_ok=*/false, /*one_operand=*/false);
}

static void Assemble_mvn(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Operand rm = GetOperand(assembler);
  if (rm.type != kRegister) {
    AssemblerError(&ASM, "Expected register");
    return;
  }
  Register zero = ZeroReg(rd.kind);
  if (!CheckRegWidths(assembler, &rd, &rm.reg)) {
    return;
  }
  AssembleLogicalShiftedRegister(
      assembler, &rd, &zero, &rm, rd.kind == kX, 1, 1);
}

static void Assemble_ror(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  int64_t shift = 0;
  GetImmediate(assembler, &shift);
  if (!CheckRegWidths(assembler, &rd, &rn)) {
    return;
  }
  int max = rd.kind == kX ? 63 : 31;
  if (shift < 0 || shift > max) {
    AssemblerError(&ASM, "Invalid rotate amount");
    return;
  }
  AARCH64EmitInstruction(
      &ASMO, AARCH64EncodeRotateRightImmediate(&rd, &rn, shift));
}

static bool GetCondition(AARCH64Assembler* assembler, Condition* cond) {
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected condition code");
    return false;
  }
#define COND(name) \
  if (StringEqualCaseBlind(&ASM.lex.spelling, #name)) { \
    *cond = kCond_##name; \
    LexNextToken(&ASM.lex); \
    return true; \
  }
  COND(eq);
  COND(ne);
  COND(cs);
  COND(hs);
  COND(cc);
  COND(lo);
  COND(mi);
  COND(pl);
  COND(vs);
  COND(vc);
  COND(hi);
  COND(ls);
  COND(ge);
  COND(lt);
  COND(gt);
  COND(le);
  COND(al);
#undef COND
  AssemblerError(&ASM, "Unknown condition code %s", ASM.lex.spelling.value);
  return false;
}

static Condition InvertCondition(Condition cond) {
  if (cond == kCond_al) {
    return cond;
  }
  return cond ^ 1;
}

static void AssembleConditionalBranch(AARCH64Assembler* assembler,
                                      int cond, int consistent) {
  (void)assembler;
  bool known = false;
  int64_t addr = AssemblerEvaluateKnownExpression(&ASM, &known);
  int32_t offset =
      known ? (int32_t)(addr - AssemblerCurrentAddress(&ASM)) : 0;
  if (known) {
    int32_t off = offset < 0 ? -offset : offset;
    if (off > (1 << 21)) {
      AssemblerError(&ASM, "Branch offset out of range");
      return;
    }
    if ((off & 3) != 0) {
      AssemblerError(&ASM, "Branch offset needs to be mutliple of 4");
      return;
    }
  }
  AARCH64EmitConditionalBranch(&ASMO, offset, (AARCH64AsmCondition)cond,
                               consistent != 0);
}

#define COND_BRANCH(cond) \
static void Assemble_b##cond(AARCH64Assembler* assembler) {\
  AssembleConditionalBranch(assembler, kCond_##cond, 0);\
} \
\
static void Assemble_bc##cond(AARCH64Assembler* assembler) {\
  AssembleConditionalBranch(assembler, kCond_##cond, 1);\
}

COND_BRANCH(eq);
COND_BRANCH(ne);
COND_BRANCH(cs);
COND_BRANCH(hs);
COND_BRANCH(cc);
COND_BRANCH(lo);
COND_BRANCH(mi);
COND_BRANCH(pl);
COND_BRANCH(vs);
COND_BRANCH(vc);
COND_BRANCH(hi);
COND_BRANCH(ls);
COND_BRANCH(ge);
COND_BRANCH(lt);
COND_BRANCH(gt);
COND_BRANCH(le);
COND_BRANCH(al);

#undef COND_BRANCH

static void AssembleUnconditionalBranchImmediate(AARCH64Assembler* assembler,
                                                 int l) {
  if (AssemblerLookingAtSymbol(&ASM)) {
    AssemblerSymbol* sym =
        GetOrCreateSymbol(assembler, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);
    AARCH64EmitUnconditionalBranchToSymbol(&ASM, sym, l != 0,
                                           assembler->base.object.pic);
    return;
  }
  bool known = false;
  int64_t addr = AssemblerEvaluateKnownExpression(&ASM, &known);
  int32_t instruction_offset = (int32_t)AssemblerCurrentAddress(&ASM);
  int32_t offset = known ? (int32_t)(addr - instruction_offset) : 0;
  if (known) {
    int32_t off = offset < 0 ? -offset : offset;
    if (off > (1 << 28) || (off & 3) != 0) {
      AssemblerError(&ASM, "Branch offset out of range");
      return;
    }
  }
  AARCH64EmitUnconditionalBranchImmediate(&ASMO, offset, l != 0);
}

static void Assemble_b(AARCH64Assembler* assembler) {
  AssembleUnconditionalBranchImmediate(assembler, 0);
}

static void Assemble_bl(AARCH64Assembler* assembler) {
  AssembleUnconditionalBranchImmediate(assembler, 1);
}

static void AssembleUnconditionalBranchRegister(AARCH64Assembler* assembler,
                                                int opc, int op3) {
  Register r = GetRegister(assembler);
  (void)assembler;
  AARCH64EmitBranchRegister(&ASMO, opc, op3, r.num);
}
        
static void Assemble_blr(AARCH64Assembler* assembler) {
  AssembleUnconditionalBranchRegister(assembler, 1, 0);
}

static void Assemble_br(AARCH64Assembler* assembler) {
  AssembleUnconditionalBranchRegister(assembler, 0, 0);
}

static void Assemble_ret(AARCH64Assembler* assembler) {
  // Register is optional with 30 as the default.
  int reg = 30;
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    Register r = GetRegister(assembler);
    reg = r.num;
  }
  
  AARCH64EmitReturn(&ASMO, reg);
}

static void AssembleExceptionImmediate(AARCH64Assembler* assembler,
                                       const char* name,
                                       uint32_t (*encode)(uint16_t)) {
  (void)assembler;
  LexMatch(&ASM.lex, TOK(hash));
  int64_t immediate = AssemblerEvaluateExpression(&ASM);
  if (immediate < 0 || immediate > 0xffff) {
    AssemblerError(&ASM, "%s immediate must be in the range 0..65535", name);
    return;
  }
  AARCH64EmitInstruction(&ASMO, encode((uint16_t)immediate));
}

static void Assemble_svc(AARCH64Assembler* assembler) {
  AssembleExceptionImmediate(assembler, "SVC", AARCH64EncodeSvc);
}

static void Assemble_hvc(AARCH64Assembler* assembler) {
  AssembleExceptionImmediate(assembler, "HVC", AARCH64EncodeHvc);
}

static void Assemble_smc(AARCH64Assembler* assembler) {
  AssembleExceptionImmediate(assembler, "SMC", AARCH64EncodeSmc);
}


static void AssembleCompareAndBranch(AARCH64Assembler* assembler, int op) {
  Register rt = GetRegister(assembler);
  NeedComma(assembler);

  bool known = false;
  int64_t addr = AssemblerEvaluateKnownExpression(&ASM, &known);
  int32_t offset =
      known ? (int32_t)(addr - AssemblerCurrentAddress(&ASM)) : 0;

  // We have a 19 bit immediate which is a multiple of 4, so this give us
  // 21 bits of range.
  if (known) {
    int32_t off = offset < 0 ? -offset : offset;
    if (off > (1 << 21)) {
      AssemblerError(&ASM, "Branch offset out of range");
      return;
    }
    if ((off & 3) != 0) {
      AssemblerError(&ASM, "Branch offset needs to be mutliple of 4");
      return;
    }
  }
  int sf = rt.kind == kX;
  int imm19 = (offset >> 2) & 0x7ffff;
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (sf << 31) |
                    (0x1a << 25) |
                    (op << 24) |
                    (imm19 << 5) |
                    (rt.num));
}


static void Assemble_cbnz(AARCH64Assembler* assembler) {
  AssembleCompareAndBranch(assembler, 1);
}

static void Assemble_cbz(AARCH64Assembler* assembler) {
  AssembleCompareAndBranch(assembler, 0);
}

static void AssembleTestAndBranch(AARCH64Assembler* assembler, int op) {
  Register rt = GetRegister(assembler);
  NeedComma(assembler);

  LexMatch(&ASM.lex, TOK(hash));
  int imm = (int)AssemblerEvaluateExpression(&ASM);

  NeedComma(assembler);
  int64_t addr = AssemblerEvaluateExpression(&ASM);
  int32_t offset = (int32_t)(addr - AssemblerCurrentAddress(&ASM));

  // We have a 14 bit immediate which is a multiple of 4, so this give us
  // 16 bits of range.
  int32_t off = offset < 0 ? -offset : offset;
  if (off > (1 << 16)) {
    AssemblerError(&ASM, "Branch offset out of range");
    return;
  }
  if ((off & 3) != 0) {
    AssemblerError(&ASM, "Branch offset needs to be mutliple of 4");
    return;
  }
  // Validate bit in imm.
  int max_bit = rt.kind == kX ? 63 : 31;
  if (imm < 0 || imm > max_bit) {
    AssemblerError(&ASM, "Invalid bit number, need 0..%d", max_bit);
    return;
  }
  int b5 = imm >> 5;      // Bit 5.
  int b40 = imm & 0x1f;   // Bits 4 to 0.
  
  int imm14 = (offset >> 2) & 0x3fff;
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (b5 << 31) |
                    (0x1b << 25) |
                    (op << 24) |
                    (b40 << 19) |
                    (imm14 << 5) |
                    (rt.num));
}

static void Assemble_tbnz(AARCH64Assembler* assembler) {
  AssembleTestAndBranch(assembler, 1);
}

static void Assemble_tbz(AARCH64Assembler* assembler) {
  AssembleTestAndBranch(assembler, 0);
}

static void AssembleConditionalCompare(AARCH64Assembler* assembler, int op,
                                       bool force_immediate) {
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Operand op2 = GetOperand(assembler);
  NeedComma(assembler);
  LexMatch(&ASM.lex, TOK(hash));
  int64_t nzcv = AssemblerEvaluateExpression(&ASM);
  NeedComma(assembler);
  Condition cond;
  if (!GetCondition(assembler, &cond)) {
    return;
  }
  if (nzcv < 0 || nzcv > 15) {
    AssemblerError(&ASM, "Invalid NZCV value");
    return;
  }
  if (op2.type == kRegister && !force_immediate) {
    if (!CheckRegWidths(assembler, &rn, &op2.reg)) {
      return;
    }
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ((rn.kind == kX) << 31) | (op << 30) | (0x1d2 << 21) |
        (op2.reg.num << 16) | (cond << 12) |
        (rn.num << 5) | (int)nzcv);
  } else if (op2.type == kIntImmediate) {
    if (op2.i < 0 || op2.i > 31) {
      AssemblerError(&ASM, "Invalid conditional compare immediate");
      return;
    }
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ((rn.kind == kX) << 31) | (op << 30) | (0x1d2 << 21) |
        (1 << 11) | (op2.i << 16) | (cond << 12) |
        (rn.num << 5) | (int)nzcv);
  } else {
    AssemblerError(&ASM, "Invalid conditional compare operand");
  }
}

static void Assemble_ccmn(AARCH64Assembler* assembler) {
  AssembleConditionalCompare(assembler, 0, false);
}

static void Assemble_ccmni(AARCH64Assembler* assembler) {
  AssembleConditionalCompare(assembler, 0, true);
}

static void Assemble_ccmp(AARCH64Assembler* assembler) {
  AssembleConditionalCompare(assembler, 1, false);
}

static void Assemble_ccmpi(AARCH64Assembler* assembler) {
  AssembleConditionalCompare(assembler, 1, true);
}

static void AssembleConditionalSelect(AARCH64Assembler* assembler, int op,
                                      int op2, bool alias_one_reg,
                                      bool alias_zero, bool invert_cond) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn;
  Register rm;
  if (alias_zero) {
    rn = ZeroReg(rd.kind);
    rm = ZeroReg(rd.kind);
  } else {
    rn = GetRegister(assembler);
    if (!alias_one_reg) {
      NeedComma(assembler);
      rm = GetRegister(assembler);
    } else {
      rm = rn;
    }
  }
  if (!alias_zero) {
    NeedComma(assembler);
  }
  Condition cond;
  if (!GetCondition(assembler, &cond)) {
    return;
  }
  if (invert_cond) {
    cond = InvertCondition(cond);
  }
  if (!CheckRegWidths(assembler, &rd, &rn) ||
      !CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((rd.kind == kX) << 31) | (op << 30) | (0xd4 << 21) |
      (rm.num << 16) | (cond << 12) | (op2 << 10) |
      (rn.num << 5) | rd.num);
}

static void Assemble_csel(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 0, 0, false, false, false);
}

static void Assemble_csinc(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 0, 1, false, false, false);
}

static void Assemble_csinv(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 1, 0, false, false, false);
}

static void Assemble_csneg(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 1, 1, false, false, false);
}

static void Assemble_cset(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 0, 1, false, true, true);
}

static void Assemble_csetm(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 1, 0, false, true, true);
}

static void Assemble_cinc(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 0, 1, true, false, true);
}

static void Assemble_cinv(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 1, 0, true, false, true);
}

static void Assemble_cneg(AARCH64Assembler* assembler) {
  AssembleConditionalSelect(assembler, 1, 1, true, false, true);
}

static void AssembleLoadLiteral(AARCH64Assembler* assembler, Register* rt,
                                int opc, int v,
                                int32_t imm19) {
  CheckImmediateWidth(assembler, imm19, 19);

  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (opc << 30) |
                    (0x3 << 27) |
                    (v << 26) |
                    ((imm19 & 0x7ffff) << 5) |
                    (rt->num));
}

static void AssembleLoadStoreImmediate(AARCH64Assembler* assembler, Register* rt,
                                  Register* rn, int size, int fp,
                                int opc, int v, int addr_mode,
                                int32_t imm9) {
  CheckImmediateWidth(assembler, imm9, 9);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (size << 30) |
                    (0x7 << 27) |
                    (fp << 26) |
                    (opc << 22) |
                    (v << 26) |
                    ((imm9 & 0x1ff) << 12) |
                    (addr_mode << 10) |
                    (rn->num << 5) |
                    (rt->num));
}

static void AssembleLoadStoreUnsignedImmediate(AARCH64Assembler* assembler,
                                               Register* rt, Register* rn,
                                               int size, int fp, int opc,
                                               int v, int32_t offset) {
  // A 128-bit Q access is encoded as size 0 with opc bit 1 set.
  int scale_log2 = (fp || v) && size == 0 && (opc & 2) != 0 ? 4 : size;
  int scale = 1 << scale_log2;
  if ((offset & (scale - 1)) != 0) {
    AssemblerError(&ASM, "Invalid load/store offset alignment");
    return;
  }
  int imm12 = offset / scale;
  CheckImmediateWidth(assembler, imm12, 12);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (size << 30) |
                    (0x39 << 24) |
                    (fp << 26) |
                    (opc << 22) |
                    (v << 26) |
                    (imm12 << 10) |
                    (rn->num << 5) |
                    (rt->num));
}

// C4-587.
static void AssembleLoadStoreRegister(AARCH64Assembler* assembler, Register* rt,
                                  Register* rn, Register* rm,
                                      int size,
                                int opc, int v, int option,
                                int s) {
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (size << 30) |
                    (0x7 << 27) |
                    (v << 26) |
                    (opc << 22) |
                    (1 << 21) |
                    (rm->num << 16) |
                    (option << 13) |
                    (s << 12) |
                    (0x2 << 10) |
                    (rn->num << 5) |
                    (rt->num));
}

static void AssembleLoadStorePair(AARCH64Assembler* assembler, Register* rt,
                                  Register* rt2,
                                  Register* rn,
                                  int opc, int v, int l, int mode,
                                  int32_t imm7) {
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
                    (opc << 30) |
                    (0x28 << 24) |
                    (v << 26) |
                    (mode << 23) |
                    (l << 22) |
                    ((imm7 & 0x7f) << 15) |
                    (rt2->num << 10) |
                    (rn->num << 5) |
                    (rt->num));
}

// Page C4-571.
// The size field, opc and access-size log2 of a single-register load or
// store.  `size` is the mnemonic's access size (log2), or -1 for plain
// ldr/str, which take it from the register.
static bool SingleLoadStoreForm(AARCH64Assembler* assembler, const Register* rt,
                                int size, bool is_load, bool is_signed,
                                int* size_field, int* opc, int* scale_log2) {
  if (rt->fp_or_simd) {
    if (size >= 0 || is_signed) {
      AssemblerError(&ASM, "Invalid register for this load/store");
      return false;
    }
    if (rt->kind == kQ) {
      *size_field = 0;
      *opc = is_load ? 3 : 2;
      *scale_log2 = 4;
    } else {
      *size_field = rt->size;
      *opc = is_load ? 1 : 0;
      *scale_log2 = rt->size;
    }
    return true;
  }
  if (is_signed) {
    // ldrsb/ldrsh to W or X; ldrsw only to X.
    if (!is_load || (size == 2 && rt->kind != kX)) {
      AssemblerError(&ASM, "Invalid register for a sign-extending load");
      return false;
    }
    *size_field = size;
    *opc = rt->kind == kX ? 2 : 3;
    *scale_log2 = size;
    return true;
  }
  *size_field = size < 0 ? rt->size : size;
  *opc = is_load ? 1 : 0;
  *scale_log2 = *size_field;
  return true;
}

// LDR (literal): a PC-relative load of the word at a label, within +-1MB.
static void AssembleLoadLiteralOperand(AARCH64Assembler* assembler,
                                       Register* rt, int size, bool is_load,
                                       bool is_signed) {
  int opc = 0;
  int v = rt->fp_or_simd ? 1 : 0;
  if (!is_load) {
    AssemblerError(&ASM, "Stores have no PC-relative literal form");
    return;
  }
  if (LexLookingAt(&ASM.lex, TOK(equal))) {
    AssemblerError(&ASM, "The `ldr Rt, =value` literal pool pseudo is not supported");
    return;
  }
  if (rt->fp_or_simd) {
    if (size >= 0 || is_signed || rt->kind == kB || rt->kind == kH) {
      AssemblerError(&ASM, "Invalid register for a literal load");
      return;
    }
    opc = rt->kind == kS ? 0 : rt->kind == kD ? 1 : 2;
  } else if (is_signed) {
    if (size != 2 || rt->kind != kX) {
      AssemblerError(&ASM, "Only ldrsw has a sign-extending literal form");
      return;
    }
    opc = 2;
  } else if (size >= 0) {
    AssemblerError(&ASM, "Byte and halfword loads have no literal form");
    return;
  } else {
    opc = rt->kind == kX ? 1 : 0;
  }

  AssemblerSymbol* sym = NULL;
  int64_t addend = 0;
  bool ok = AssemblerEvaluateRelocatableExpression(&ASM, &sym, &addend);
  if (!ok || sym == NULL) {
    if (ASMO.pass == ASM_OBJECT_FINAL_PASS) {
      AssemblerError(&ASM, "Literal load needs a label (+ constant)");
      return;
    }
    AssembleLoadLiteral(assembler, rt, opc, v, 0);
    return;
  }
  int64_t pc = AssemblerCurrentAddress(&ASM);
  if (sym->defined && sym->section == ASMO.current_section &&
      sym->binding == SYM_BIND(local)) {
    int64_t offset = sym->value + addend - pc;
    if ((offset & 3) != 0 || offset < -(1 << 20) || offset >= (1 << 20)) {
      AssemblerError(&ASM, "Literal offset out of range or misaligned");
      return;
    }
    AssembleLoadLiteral(assembler, rt, opc, v, (int32_t)(offset >> 2));
    return;
  }
  AssemblerAddRelocationForSymbol(&ASM, sym, R_AARCH64_LD_PREL_LO19,
                                  ASMO.current_section, (int32_t)pc,
                                  (int32_t)addend);
  AssembleLoadLiteral(assembler, rt, opc, v, 0);
}

static void AssembleLoadStore(AARCH64Assembler* assembler, int is_load,
                              int size,
                              int is_signed, bool is_pair) {
  Register rt = GetRegister(assembler);
  NeedComma(assembler);
  Register rt2;
    if (is_pair) {
    rt2 = GetRegister(assembler);
    NeedComma(assembler);
    if (rt.kind != rt2.kind || rt.fp_or_simd != rt2.fp_or_simd) {
      AssemblerError(&ASM, "LDP/STP registers must match");
      return;
    }
  }
  if (LexMatch(&ASM.lex, TOK(lsquare))) {
    Register rn = GetRegister(assembler);
    if (rn.fp_or_simd) {
      AssemblerError(&ASM, "Base must be an integer register");
      return;
    }
    Operand offset;
    offset.type = kIntImmediate;
    offset.i = 0;
    bool pre_indexed = false;
    bool post_indexed = false;
    bool writeback = false;
    
    // A register offset's extend: `[xn, xm, lsl #3]`, `[xn, wm, sxtw]`.
    int extend_option = 3;  // LSL
    bool has_extend = false;
    bool has_amount = false;
    int amount = 0;
    if (LexMatch(&ASM.lex, TOK(comma))) {
      // Preindexed.
      pre_indexed = true;
      offset = GetOperand(assembler);
      if (offset.type == kRegister && LexMatch(&ASM.lex, TOK(comma))) {
        if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
          AssemblerError(&ASM, "Expected register shift LSL, UXTW, SXTW or SXTX");
          return;
        }
        if (StringEqualCaseBlind(&ASM.lex.spelling, "LSL")) {
        } else if (StringEqualCaseBlind(&ASM.lex.spelling, "UXTW")) {
          extend_option = 2;
        } else if (StringEqualCaseBlind(&ASM.lex.spelling, "SXTW")) {
          extend_option = 6;
        } else if (StringEqualCaseBlind(&ASM.lex.spelling, "SXTX")) {
          extend_option = 7;
        } else {
          AssemblerError(&ASM, "Invalid register shift");
          return;
        }
        LexNextToken(&ASM.lex);
        has_extend = true;
        // The extends may omit the amount; LSL may not.
        has_amount = LexMatch(&ASM.lex, TOK(hash)) || extend_option == 3;
        amount = has_amount ? (int)AssemblerEvaluateExpression(&ASM) : 0;
      }
    }
    if (!LexMatch(&ASM.lex, TOK(rsquare))) {
      AssemblerError(&ASM, "Expected close ]");
      return;
    }
    if (LexMatch(&ASM.lex, TOK(comma))) {
      // Postindexed.
      if (pre_indexed) {
        AssemblerError(&ASM, "Invalid addressing mode");
        return;
      }
      post_indexed = true;
      offset = GetOperand(assembler);
    }
    if (LexMatch(&ASM.lex, TOK(bang))) {
      // Writeback.
      if (post_indexed) {
        AssemblerError(&ASM, "Invalid writeback mode");
        return;
      }
      writeback = true;
    }

    if (is_pair) {
      if (offset.type != kIntImmediate) {
        AssemblerError(&ASM, "LDP/STP require an immediate offset");
        return;
      }
      int scale = 4;
      int opc = 0;
      int v = 0;
      if (rt.fp_or_simd) {
        v = 1;
        if (rt.kind == kQ) {
          scale = 16;
          opc = 2;
        } else if (rt.kind == kD) {
          scale = 8;
          opc = 1;
        } else if (rt.kind == kS) {
          scale = 4;
          opc = 0;
        } else {
          AssemblerError(&ASM, "LDP/STP SIMD register must be S, D, or Q");
          return;
        }
      } else {
        scale = rt.kind == kX ? 8 : 4;
        opc = rt.kind == kX ? 2 : 0;
      }
      if ((offset.i % scale) != 0) {
        AssemblerError(&ASM, "LDP/STP offset must be naturally aligned");
        return;
      }
      int imm7 = offset.i / scale;
      if (imm7 < -64 || imm7 > 63) {
        AssemblerError(&ASM, "LDP/STP offset is out of range");
        return;
      }
      // bits[24:23]: 1 = post-index, 2 = signed offset, 3 = pre-index.
      int mode = post_indexed ? 1 : (writeback ? 3 : 2);
      AssembleLoadStorePair(assembler, &rt, &rt2, &rn, opc, v, is_load, mode,
                            imm7);
    } else {
      int size_field;
      int opc;
      int scale_log2;
      if (!SingleLoadStoreForm(assembler, &rt, size, is_load, is_signed,
                               &size_field, &opc, &scale_log2)) {
        return;
      }
      int v = rt.fp_or_simd ? 1 : 0;
      if (offset.type == kRegister) {
        // Register offset, optionally extended or shifted by the access size.
        if (post_indexed || writeback) {
          AssemblerError(&ASM, "A register offset can't be indexed");
          return;
        }
        int option = extend_option;
        int s = 0;
        if (has_extend) {
          if (amount != 0 && amount != scale_log2) {
            AssemblerError(&ASM, "Invalid register shift amount");
            return;
          }
          // For a byte access an explicit `#0` still selects S = 1.
          s = has_amount && amount == scale_log2 ? 1 : 0;
        }
        bool index_is_w = offset.reg.kind == kW;
        if (index_is_w != (option == 2 || option == 6)) {
          AssemblerError(&ASM, "Index register width does not match the extend");
          return;
        }
        AssembleLoadStoreRegister(assembler, &rt, &rn, &offset.reg, size_field,
                                  opc, v, option, s);
      } else if (offset.type == kIntImmediate) {
        int scale = 1 << scale_log2;
        bool aligned = (offset.i & (scale - 1)) == 0;
        if (!post_indexed && !writeback && offset.i >= 0 && aligned) {
          AssembleLoadStoreUnsignedImmediate(assembler, &rt, &rn, size_field,
                                             v, opc, 0, offset.i);
        } else {
          // Misaligned (or negative/indexed) offsets use the unscaled
          // LDUR/STUR form, which permits any byte offset in [-256, 255].
          int imm9 = offset.i;
          int mode = post_indexed ? 1 : (writeback ? 3 : 0);
          AssembleLoadStoreImmediate(assembler, &rt, &rn, size_field, v, opc,
                                     0, mode, imm9);
        }
      } else {
        AssemblerError(&ASM, "Invalid offset for LDR/STR");
        return;
      }
    }
  } else {
    AssembleLoadLiteralOperand(assembler, &rt, size, is_load, is_signed);
  }
}

static void Assemble_ldrb(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, 0, 0, false);
}

static void Assemble_ldrh(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, 1, 0, false);
}

static void Assemble_ldrsb(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, 0, 1, false);
}

static void Assemble_ldrsh(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, 1, 1, false);
}

static void Assemble_ldrsw(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, 2, 1, false);
}

static void Assemble_strb(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 0, 0, 0, false);
}

static void Assemble_strh(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 0, 1, 0, false);
}

static void Assemble_ldr(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, -1, 0, false);
}

static void Assemble_str(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 0, -1, 0, false);
}

static Register GetAtomicAddress(AARCH64Assembler* assembler) {
  Register bad = {.kind = kBAD};
  if (!LexMatch(&ASM.lex, TOK(lsquare))) {
    AssemblerError(&ASM, "Expected [");
    return bad;
  }
  Register rn = GetRegister(assembler);
  if (rn.fp_or_simd || rn.kind != kX) {
    AssemblerError(&ASM, "Atomic base must be an X register");
    return bad;
  }
  if (!LexMatch(&ASM.lex, TOK(rsquare))) {
    AssemblerError(&ASM, "Expected ]");
    return bad;
  }
  return rn;
}

static void AssembleLoadExclusive(AARCH64Assembler* assembler, bool acquire,
                                  int forced_size) {
  Register rt = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetAtomicAddress(assembler);
  if (rt.fp_or_simd || (rt.kind != kW && rt.kind != kX) ||
      rn.kind == kBAD) {
    AssemblerError(&ASM, "Invalid exclusive load registers");
    return;
  }
  int size = forced_size >= 0 ? forced_size : (rt.kind == kX ? 3 : 2);
  if (forced_size >= 0 && forced_size < 2 && rt.kind != kW) {
    AssemblerError(&ASM, "Byte/halfword exclusive load requires W register");
    return;
  }
  uint32_t word = ((uint32_t)size << 30) | 0x085f7c00u |
                  (acquire ? 0x00008000u : 0) |
                  ((uint32_t)rn.num << 5) | (uint32_t)rt.num;
  AssemblerEmitWord(&ASM, ASMO.current_section, word);
}

static void AssembleStoreExclusive(AARCH64Assembler* assembler, bool release,
                                   int forced_size) {
  Register rs = GetRegister(assembler);
  NeedComma(assembler);
  Register rt = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetAtomicAddress(assembler);
  if (rs.fp_or_simd || rs.kind != kW || rt.fp_or_simd ||
      (rt.kind != kW && rt.kind != kX) || rn.kind == kBAD) {
    AssemblerError(&ASM, "Invalid exclusive store registers");
    return;
  }
  int size = forced_size >= 0 ? forced_size : (rt.kind == kX ? 3 : 2);
  if (forced_size >= 0 && forced_size < 2 && rt.kind != kW) {
    AssemblerError(&ASM, "Byte/halfword exclusive store requires W register");
    return;
  }
  uint32_t word = ((uint32_t)size << 30) | 0x08007c00u |
                  (release ? 0x00008000u : 0) |
                  ((uint32_t)rs.num << 16) |
                  ((uint32_t)rn.num << 5) | (uint32_t)rt.num;
  AssemblerEmitWord(&ASM, ASMO.current_section, word);
}

static void AssembleAcquireRelease(AARCH64Assembler* assembler, bool load,
                                   int forced_size) {
  Register rt = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetAtomicAddress(assembler);
  if (rt.fp_or_simd || (rt.kind != kW && rt.kind != kX) ||
      rn.kind == kBAD) {
    AssemblerError(&ASM, "Invalid acquire/release registers");
    return;
  }
  int size = forced_size >= 0 ? forced_size : (rt.kind == kX ? 3 : 2);
  if (forced_size >= 0 && forced_size < 2 && rt.kind != kW) {
    AssemblerError(&ASM, "Byte/halfword acquire/release requires W register");
    return;
  }
  uint32_t base = load ? 0x08dffc00u : 0x089ffc00u;
  uint32_t word = ((uint32_t)size << 30) | base |
                  ((uint32_t)rn.num << 5) | (uint32_t)rt.num;
  AssemblerEmitWord(&ASM, ASMO.current_section, word);
}

static void Assemble_ldxr(AARCH64Assembler* assembler) {
  AssembleLoadExclusive(assembler, false, -1);
}
static void Assemble_ldxrb(AARCH64Assembler* assembler) {
  AssembleLoadExclusive(assembler, false, 0);
}
static void Assemble_ldxrh(AARCH64Assembler* assembler) {
  AssembleLoadExclusive(assembler, false, 1);
}
static void Assemble_ldaxr(AARCH64Assembler* assembler) {
  AssembleLoadExclusive(assembler, true, -1);
}
static void Assemble_ldaxrb(AARCH64Assembler* assembler) {
  AssembleLoadExclusive(assembler, true, 0);
}
static void Assemble_ldaxrh(AARCH64Assembler* assembler) {
  AssembleLoadExclusive(assembler, true, 1);
}
static void Assemble_stxr(AARCH64Assembler* assembler) {
  AssembleStoreExclusive(assembler, false, -1);
}
static void Assemble_stxrb(AARCH64Assembler* assembler) {
  AssembleStoreExclusive(assembler, false, 0);
}
static void Assemble_stxrh(AARCH64Assembler* assembler) {
  AssembleStoreExclusive(assembler, false, 1);
}
static void Assemble_stlxr(AARCH64Assembler* assembler) {
  AssembleStoreExclusive(assembler, true, -1);
}
static void Assemble_stlxrb(AARCH64Assembler* assembler) {
  AssembleStoreExclusive(assembler, true, 0);
}
static void Assemble_stlxrh(AARCH64Assembler* assembler) {
  AssembleStoreExclusive(assembler, true, 1);
}
static void Assemble_ldar(AARCH64Assembler* assembler) {
  AssembleAcquireRelease(assembler, true, -1);
}
static void Assemble_ldarb(AARCH64Assembler* assembler) {
  AssembleAcquireRelease(assembler, true, 0);
}
static void Assemble_ldarh(AARCH64Assembler* assembler) {
  AssembleAcquireRelease(assembler, true, 1);
}
static void Assemble_stlr(AARCH64Assembler* assembler) {
  AssembleAcquireRelease(assembler, false, -1);
}
static void Assemble_stlrb(AARCH64Assembler* assembler) {
  AssembleAcquireRelease(assembler, false, 0);
}
static void Assemble_stlrh(AARCH64Assembler* assembler) {
  AssembleAcquireRelease(assembler, false, 1);
}

// Barrier option (CRm) of dmb/dsb/isb: a named domain or `#imm`, defaulting
// to sy.  `named_ok` is false for isb, which only accepts sy.
static bool ParseBarrierOption(AARCH64Assembler* assembler, bool named_ok,
                               int* option) {
  static const char* const kNames[16] = {
      NULL, "oshld", "oshst", "osh", NULL, "nshld", "nshst", "nsh",
      NULL, "ishld", "ishst", "ish", NULL, "ld",    "st",    "sy",
  };
  *option = 0xf;
  if (LexMatch(&ASM.lex, TOK(hash))) {
    int64_t value = AssemblerEvaluateExpression(&ASM);
    if (value < 0 || value > 15) {
      AssemblerError(&ASM, "Barrier option must be in the range 0..15");
      return false;
    }
    *option = (int)value;
    return true;
  }
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    return true;
  }
  for (int i = named_ok ? 0 : 15; i < 16; ++i) {
    if (kNames[i] != NULL &&
        StringEqualCaseBlind(&ASM.lex.spelling, kNames[i])) {
      *option = i;
      LexNextToken(&ASM.lex);
      return true;
    }
  }
  AssemblerError(&ASM, "Unsupported barrier option");
  return false;
}

static void AssembleBarrier(AARCH64Assembler* assembler, uint32_t base,
                            bool named_ok) {
  int option = 0;
  if (ParseBarrierOption(assembler, named_ok, &option)) {
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      base | ((uint32_t)option << 8));
  }
}

static void Assemble_dmb(AARCH64Assembler* assembler) {
  AssembleBarrier(assembler, 0xd50330bfu, true);
}

static void Assemble_dsb(AARCH64Assembler* assembler) {
  AssembleBarrier(assembler, 0xd503309fu, true);
}

static void Assemble_isb(AARCH64Assembler* assembler) {
  AssembleBarrier(assembler, 0xd50330dfu, false);
}

// SYS #<op1>, C<n>, C<m>, #<op2>{, Xt}  (L=0, op0 bits 20:19 = 0b01).
// Rt=31 when the operation takes no register.
#define A64_SYS(op1, crn, crm, op2, rt)                                 \
  (0xd5080000u | ((uint32_t)(op1) << 16) | ((uint32_t)(crn) << 12) |     \
   ((uint32_t)(crm) << 8) | ((uint32_t)(op2) << 5) | (uint32_t)(rt))

typedef struct {
  const char* name;
  uint8_t op1;
  uint8_t crn;
  uint8_t crm;
  uint8_t op2;
  bool needs_xt;
} A64SysOp;

static bool AssembleSysOp(AARCH64Assembler* assembler, const char* kind,
                          const A64SysOp* ops, size_t nops) {
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected %s operation name", kind);
    return false;
  }
  const A64SysOp* op = NULL;
  for (size_t i = 0; i < nops; i++) {
    if (StringEqualCaseBlind(&ASM.lex.spelling, ops[i].name)) {
      op = &ops[i];
      break;
    }
  }
  if (op == NULL) {
    AssemblerError(&ASM, "Unsupported %s operation %s", kind,
                   ASM.lex.spelling.value);
    return false;
  }
  LexNextToken(&ASM.lex);

  int rt = 31;
  if (op->needs_xt) {
    if (!NeedComma(assembler)) {
      return false;
    }
    Register xt = GetRegister(assembler);
    if (xt.kind != kX || xt.is_sp) {
      AssemblerError(&ASM, "%s %s expects an X register operand", kind,
                     op->name);
      return false;
    }
    rt = xt.num;
  } else if (LexLookingAt(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "%s %s does not take a register operand", kind,
                   op->name);
    return false;
  }

  AssemblerEmitWord(&ASM, ASMO.current_section,
                    A64_SYS(op->op1, op->crn, op->crm, op->op2, rt));
  return true;
}

static void Assemble_tlbi(AARCH64Assembler* assembler) {
  // CRn is always 8 for TLBI.  Names match GNU as.
  static const A64SysOp kOps[] = {
      {"vmalle1", 0, 8, 7, 0, false},
      {"vae1", 0, 8, 7, 1, true},
      {"aside1", 0, 8, 7, 2, true},
      {"vaae1", 0, 8, 7, 3, true},
      {"vale1", 0, 8, 7, 5, true},
      {"vaale1", 0, 8, 7, 7, true},
      {"vmalle1is", 0, 8, 3, 0, false},
      {"vae1is", 0, 8, 3, 1, true},
      {"aside1is", 0, 8, 3, 2, true},
      {"vaae1is", 0, 8, 3, 3, true},
      {"vale1is", 0, 8, 3, 5, true},
      {"vaale1is", 0, 8, 3, 7, true},
      {"alle1", 4, 8, 7, 4, false},
      {"alle1is", 4, 8, 3, 4, false},
  };
  AssembleSysOp(assembler, "tlbi", kOps, sizeof(kOps) / sizeof(kOps[0]));
}

static void Assemble_ic(AARCH64Assembler* assembler) {
  static const A64SysOp kOps[] = {
      {"ialluis", 0, 7, 1, 0, false},
      {"iallu", 0, 7, 5, 0, false},
      {"ivau", 3, 7, 5, 1, true},
  };
  AssembleSysOp(assembler, "ic", kOps, sizeof(kOps) / sizeof(kOps[0]));
}

static void Assemble_dc(AARCH64Assembler* assembler) {
  // Data-cache maintenance aliases of SYS (GNU as names).
  static const A64SysOp kOps[] = {
      {"zva", 3, 7, 4, 1, true},      /* DC ZVA, Xt */
      {"ivac", 0, 7, 6, 1, true},     /* DC IVAC, Xt */
      {"isw", 0, 7, 6, 2, true},      /* DC ISW, Xt */
      {"cvac", 3, 7, 10, 1, true},    /* DC CVAC, Xt */
      {"csw", 0, 7, 10, 2, true},     /* DC CSW, Xt */
      {"cvau", 3, 7, 11, 1, true},    /* DC CVAU, Xt */
      {"cvap", 3, 7, 12, 1, true},    /* DC CVAP, Xt */
      {"cvadp", 3, 7, 13, 1, true},   /* DC CVADP, Xt */
      {"civac", 3, 7, 14, 1, true},   /* DC CIVAC, Xt */
      {"cisw", 0, 7, 14, 2, true},    /* DC CISW, Xt */
  };
  AssembleSysOp(assembler, "dc", kOps, sizeof(kOps) / sizeof(kOps[0]));
}

// Parse Cn / Cm: identifier "c7" / "C14", or #imm.
static bool ParseSysCReg(AARCH64Assembler* assembler, const char* which,
                         int* out) {
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    const char* s = ASM.lex.spelling.value;
    if ((s[0] == 'c' || s[0] == 'C') && s[1] != '\0') {
      char* end = NULL;
      long v = strtol(s + 1, &end, 10);
      if (end != s + 1 && *end == '\0' && v >= 0 && v <= 15) {
        *out = (int)v;
        LexNextToken(&ASM.lex);
        return true;
      }
    }
    AssemblerError(&ASM, "Expected %s as C<n> (0..15)", which);
    return false;
  }
  LexMatch(&ASM.lex, TOK(hash));
  int64_t v = AssemblerEvaluateExpression(&ASM);
  if (v < 0 || v > 15) {
    AssemblerError(&ASM, "%s must be in the range 0..15", which);
    return false;
  }
  *out = (int)v;
  return true;
}

// SYS #<op1>, Cn, Cm, #<op2>{, Xt}
static void Assemble_sys(AARCH64Assembler* assembler) {
  LexMatch(&ASM.lex, TOK(hash));
  int64_t op1 = AssemblerEvaluateExpression(&ASM);
  if (op1 < 0 || op1 > 7) {
    AssemblerError(&ASM, "SYS op1 must be in the range 0..7");
    return;
  }
  if (!NeedComma(assembler)) {
    return;
  }
  int crn = 0;
  if (!ParseSysCReg(assembler, "CRn", &crn)) {
    return;
  }
  if (!NeedComma(assembler)) {
    return;
  }
  int crm = 0;
  if (!ParseSysCReg(assembler, "CRm", &crm)) {
    return;
  }
  if (!NeedComma(assembler)) {
    return;
  }
  LexMatch(&ASM.lex, TOK(hash));
  int64_t op2 = AssemblerEvaluateExpression(&ASM);
  if (op2 < 0 || op2 > 7) {
    AssemblerError(&ASM, "SYS op2 must be in the range 0..7");
    return;
  }
  int rt = 31;
  if (LexLookingAt(&ASM.lex, TOK(comma))) {
    LexNextToken(&ASM.lex);
    Register xt = GetRegister(assembler);
    if (xt.kind != kX || xt.is_sp) {
      AssemblerError(&ASM, "SYS optional operand must be an X register");
      return;
    }
    rt = xt.num;
  }
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    A64_SYS(op1, crn, crm, op2, rt));
}

static void AssembleHint(AARCH64Assembler* assembler, int imm) {
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    0xd503201fu | ((uint32_t)imm << 5));
}

static void Assemble_nop(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 0);
}
static void Assemble_yield(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 1);
}
static void Assemble_wfe(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 2);
}
static void Assemble_wfi(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 3);
}
static void Assemble_sev(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 4);
}
static void Assemble_sevl(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 5);
}
static void Assemble_paciasp(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 25);
}
static void Assemble_autiasp(AARCH64Assembler* assembler) {
  AssembleHint(assembler, 29);
}

// Advanced SIMD load/store single structure, no-offset and post-index.
// Forms: ld1/st1 .. ld4/st4 { vN.T, ... }[index], [xM]
static void AssembleSimdStruct(AARCH64Assembler* assembler, int n, bool load) {
  if (!LexMatch(&ASM.lex, TOK(lbrace))) {
    AssemblerError(&ASM, "Expected {");
    return;
  }
  Register regs[4];
  int elem = -1;
  for (int i = 0; i < n; i++) {
    if (i > 0 && !NeedComma(assembler)) {
      return;
    }
    regs[i] = GetRegister(assembler);
    if (!regs[i].fp_or_simd || regs[i].kind != kQ) {
      AssemblerError(&ASM, "Expected vector register");
      return;
    }
    if (regs[i].num != regs[0].num + i) {
      AssemblerError(&ASM, "Vector registers must be consecutive");
      return;
    }
    if (regs[i].size < 0) {
      AssemblerError(&ASM, "Vector element size expected");
      return;
    }
    if (elem < 0) {
      elem = regs[i].size;
    } else if (regs[i].size != elem) {
      AssemblerError(&ASM, "Vector element sizes must match");
      return;
    }
  }
  if (!LexMatch(&ASM.lex, TOK(rbrace))) {
    AssemblerError(&ASM, "Expected }");
    return;
  }
  if (!LexMatch(&ASM.lex, TOK(lsquare))) {
    AssemblerError(&ASM, "Expected [");
    return;
  }
  int index = (int)AssemblerEvaluateExpression(&ASM);
  if (!LexMatch(&ASM.lex, TOK(rsquare))) {
    AssemblerError(&ASM, "Expected ]");
    return;
  }
  if (!NeedComma(assembler)) {
    return;
  }
  if (!LexMatch(&ASM.lex, TOK(lsquare))) {
    AssemblerError(&ASM, "Expected [");
    return;
  }
  Register rn = GetRegister(assembler);
  if (rn.fp_or_simd || rn.kind != kX) {
    AssemblerError(&ASM, "Base must be an X register");
    return;
  }
  int rm = 0;
  bool post = false;
  if (LexMatch(&ASM.lex, TOK(comma))) {
    // Post-index is written after the closing bracket.
    AssemblerError(&ASM, "Unexpected comma in SIMD address");
    return;
  }
  if (!LexMatch(&ASM.lex, TOK(rsquare))) {
    AssemblerError(&ASM, "Expected ]");
    return;
  }
  if (LexMatch(&ASM.lex, TOK(comma))) {
    post = true;
    if (LexLookingAt(&ASM.lex, TOK(identifier))) {
      Register r = GetRegister(assembler);
      if (r.fp_or_simd || r.kind != kX) {
        AssemblerError(&ASM, "Post-index must be an X register");
        return;
      }
      rm = r.num;
    } else {
      int imm = (int)AssemblerEvaluateExpression(&ASM);
      int scale = (elem == 3) ? 8 : (1 << elem);
      if (imm != scale * n) {
        AssemblerError(&ASM, "Invalid SIMD post-index immediate");
        return;
      }
      rm = 31;  // immediate post-index
    }
  }

  int max_index = elem == 0 ? 15 : elem == 1 ? 7 : elem == 2 ? 3 : 1;
  if (index < 0 || index > max_index) {
    AssemblerError(&ASM, "SIMD element index out of range");
    return;
  }

  int Q = 0;
  int S = 0;
  int size = 0;
  int opcode = (n >= 3) ? 1 : 0;
  if (elem == 0) {
    opcode |= 0;
    Q = (index >> 3) & 1;
    S = (index >> 2) & 1;
    size = index & 3;
  } else if (elem == 1) {
    opcode |= 2;
    Q = (index >> 2) & 1;
    S = (index >> 1) & 1;
    size = (index & 1) << 1;
  } else if (elem == 2) {
    opcode |= 4;
    Q = (index >> 1) & 1;
    S = index & 1;
    size = 0;
  } else {
    opcode |= 4;
    Q = index & 1;
    S = 0;
    size = 1;
  }
  int R = (n == 2 || n == 4) ? 1 : 0;
  uint32_t word = 0x0d000000u | ((uint32_t)Q << 30) | ((uint32_t)(load ? 1 : 0) << 22) |
                  ((uint32_t)R << 21) | ((uint32_t)(post ? rm : 0) << 16) |
                  ((uint32_t)opcode << 13) | ((uint32_t)S << 12) |
                  ((uint32_t)size << 10) | ((uint32_t)rn.num << 5) |
                  (uint32_t)regs[0].num;
  if (post) {
    word |= 1u << 23;
  }
  AssemblerEmitWord(&ASM, ASMO.current_section, word);
}

static void Assemble_ld1(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 1, true);
}
static void Assemble_ld2(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 2, true);
}
static void Assemble_ld3(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 3, true);
}
static void Assemble_ld4(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 4, true);
}
static void Assemble_st1(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 1, false);
}
static void Assemble_st2(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 2, false);
}
static void Assemble_st3(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 3, false);
}
static void Assemble_st4(AARCH64Assembler* assembler) {
  AssembleSimdStruct(assembler, 4, false);
}

static void Assemble_hint(AARCH64Assembler* assembler) {
  LexMatch(&ASM.lex, TOK(hash));
  int64_t imm = AssemblerEvaluateExpression(&ASM);
  if (imm < 0 || imm > 127) {
    AssemblerError(&ASM, "HINT immediate must be in the range 0..127");
    return;
  }
  AssembleHint(assembler, (int)imm);
}

static void Assemble_bti(AARCH64Assembler* assembler) {
  int targets = 0;
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    if (StringEqualCaseBlind(&ASM.lex.spelling, "c")) {
      targets = 1;
    } else if (StringEqualCaseBlind(&ASM.lex.spelling, "j")) {
      targets = 2;
    } else if (StringEqualCaseBlind(&ASM.lex.spelling, "jc")) {
      targets = 3;
    } else {
      AssemblerError(&ASM, "BTI target must be c, j or jc");
      return;
    }
    LexNextToken(&ASM.lex);
  }
  AssembleHint(assembler, 32 | (targets << 1));
}

// brk/hlt/udf: a 16-bit immediate placed at bit `shift` of `base`.
static void AssembleException16(AARCH64Assembler* assembler,
                                const char* name, uint32_t base, int shift) {
  LexMatch(&ASM.lex, TOK(hash));
  int64_t imm = AssemblerEvaluateExpression(&ASM);
  if (imm < 0 || imm > 0xffff) {
    AssemblerError(&ASM, "%s immediate must be in the range 0..65535", name);
    return;
  }
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    base | ((uint32_t)imm << shift));
}

static void Assemble_brk(AARCH64Assembler* assembler) {
  AssembleException16(assembler, "BRK", 0xd4200000u, 5);
}
static void Assemble_hlt(AARCH64Assembler* assembler) {
  AssembleException16(assembler, "HLT", 0xd4400000u, 5);
}
static void Assemble_udf(AARCH64Assembler* assembler) {
  AssembleException16(assembler, "UDF", 0x00000000u, 0);
}

static void Assemble_clrex(AARCH64Assembler* assembler) {
  AssemblerEmitWord(&ASM, ASMO.current_section, 0xd5033f5fu);
}

// MRS template (Rt = 0): L=1, op0/op1/CRn/CRm/op2 as in the ARM ARM.
#define A64_SYSREG_MRS(op0, op1, crn, crm, op2)                         \
  (0xd5200000u | ((uint32_t)(op0) << 19) | ((uint32_t)(op1) << 16) |     \
   ((uint32_t)(crn) << 12) | ((uint32_t)(crm) << 8) | ((uint32_t)(op2) << 5))

// Parse the architectural S<op0>_<op1>_C<Cn>_C<Cm>_<op2> encoding name.
static bool ParseS3SystemRegisterName(const char* name, uint32_t* encoding) {
  if (name == NULL || (name[0] != 's' && name[0] != 'S')) {
    return false;
  }
  const char* p = name + 1;
  char* end = NULL;
  long op0 = strtol(p, &end, 10);
  if (end == p || *end != '_' || op0 < 0 || op0 > 3) {
    return false;
  }
  p = end + 1;
  long op1 = strtol(p, &end, 10);
  if (end == p || *end != '_' || op1 < 0 || op1 > 7) {
    return false;
  }
  p = end + 1;
  if (*p != 'c' && *p != 'C') {
    return false;
  }
  p++;
  long crn = strtol(p, &end, 10);
  if (end == p || *end != '_' || crn < 0 || crn > 15) {
    return false;
  }
  p = end + 1;
  if (*p != 'c' && *p != 'C') {
    return false;
  }
  p++;
  long crm = strtol(p, &end, 10);
  if (end == p || *end != '_' || crm < 0 || crm > 15) {
    return false;
  }
  p = end + 1;
  long op2 = strtol(p, &end, 10);
  if (end == p || *end != '\0' || op2 < 0 || op2 > 7) {
    return false;
  }
  *encoding = A64_SYSREG_MRS(op0, op1, crn, crm, op2);
  return true;
}

static bool SystemRegisterMrsEncoding(AARCH64Assembler* assembler,
                                      uint32_t* encoding) {
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected system register name");
    return false;
  }
  // Named special / system registers (PSTATE, ID, timer, FP, TLS, …).
  static const struct {
    const char* name;
    uint32_t mrs;
  } kSysRegs[] = {
      {"nzcv", A64_SYSREG_MRS(3, 3, 4, 2, 0)},
      {"daif", A64_SYSREG_MRS(3, 3, 4, 2, 1)},
      {"currentel", A64_SYSREG_MRS(3, 0, 4, 2, 2)},
      {"spsel", A64_SYSREG_MRS(3, 0, 4, 2, 0)},
      {"pan", A64_SYSREG_MRS(3, 0, 4, 2, 3)},
      {"uao", A64_SYSREG_MRS(3, 0, 4, 2, 4)},
      {"dit", A64_SYSREG_MRS(3, 3, 4, 2, 5)},
      {"ssbs", A64_SYSREG_MRS(3, 3, 4, 2, 6)},
      {"fpcr", A64_SYSREG_MRS(3, 3, 4, 4, 0)},
      {"fpsr", A64_SYSREG_MRS(3, 3, 4, 4, 1)},
      {"dspsr_el0", A64_SYSREG_MRS(3, 3, 4, 5, 0)},
      {"dlr_el0", A64_SYSREG_MRS(3, 3, 4, 5, 1)},
      {"sp_el0", A64_SYSREG_MRS(3, 0, 4, 1, 0)},
      {"sp_el1", A64_SYSREG_MRS(3, 4, 4, 1, 0)},
      {"sp_el2", A64_SYSREG_MRS(3, 6, 4, 1, 0)},
      {"midr_el1", A64_SYSREG_MRS(3, 0, 0, 0, 0)},
      {"mpidr_el1", A64_SYSREG_MRS(3, 0, 0, 0, 5)},
      {"revidr_el1", A64_SYSREG_MRS(3, 0, 0, 0, 6)},
      // Identification registers (ARM ARM, op0=3 op1=0 CRn=0).
      {"id_aa64pfr0_el1", A64_SYSREG_MRS(3, 0, 0, 4, 0)},
      {"id_aa64pfr1_el1", A64_SYSREG_MRS(3, 0, 0, 4, 1)},
      {"id_aa64zfr0_el1", A64_SYSREG_MRS(3, 0, 0, 4, 4)},
      {"id_aa64smfr0_el1", A64_SYSREG_MRS(3, 0, 0, 4, 5)},
      {"id_aa64dfr0_el1", A64_SYSREG_MRS(3, 0, 0, 5, 0)},
      {"id_aa64dfr1_el1", A64_SYSREG_MRS(3, 0, 0, 5, 1)},
      {"id_aa64afr0_el1", A64_SYSREG_MRS(3, 0, 0, 5, 4)},
      {"id_aa64afr1_el1", A64_SYSREG_MRS(3, 0, 0, 5, 5)},
      {"id_aa64isar0_el1", A64_SYSREG_MRS(3, 0, 0, 6, 0)},
      {"id_aa64isar1_el1", A64_SYSREG_MRS(3, 0, 0, 6, 1)},
      {"id_aa64isar2_el1", A64_SYSREG_MRS(3, 0, 0, 6, 2)},
      {"id_aa64mmfr0_el1", A64_SYSREG_MRS(3, 0, 0, 7, 0)},
      {"id_aa64mmfr1_el1", A64_SYSREG_MRS(3, 0, 0, 7, 1)},
      {"id_aa64mmfr2_el1", A64_SYSREG_MRS(3, 0, 0, 7, 2)},
      {"clidr_el1", A64_SYSREG_MRS(3, 1, 0, 0, 1)},
      {"ccsidr_el1", A64_SYSREG_MRS(3, 1, 0, 0, 0)},
      {"sctlr_el1", A64_SYSREG_MRS(3, 0, 1, 0, 0)},
      {"cpacr_el1", A64_SYSREG_MRS(3, 0, 1, 0, 2)},
      {"ttbr0_el1", A64_SYSREG_MRS(3, 0, 2, 0, 0)},
      {"ttbr1_el1", A64_SYSREG_MRS(3, 0, 2, 0, 1)},
      {"tcr_el1", A64_SYSREG_MRS(3, 0, 2, 0, 2)},
      {"spsr_el1", A64_SYSREG_MRS(3, 0, 4, 0, 0)},
      {"elr_el1", A64_SYSREG_MRS(3, 0, 4, 0, 1)},
      {"esr_el1", A64_SYSREG_MRS(3, 0, 5, 2, 0)},
      {"far_el1", A64_SYSREG_MRS(3, 0, 6, 0, 0)},
      {"mair_el1", A64_SYSREG_MRS(3, 0, 10, 2, 0)},
      {"vbar_el1", A64_SYSREG_MRS(3, 0, 12, 0, 0)},
      {"ctr_el0", A64_SYSREG_MRS(3, 3, 0, 0, 1)},
      {"dczid_el0", A64_SYSREG_MRS(3, 3, 0, 0, 7)},
      {"rndr", A64_SYSREG_MRS(3, 3, 2, 4, 0)},
      {"rndrrs", A64_SYSREG_MRS(3, 3, 2, 4, 1)},
      {"tpidr_el0", A64_SYSREG_MRS(3, 3, 13, 0, 2)},
      {"tpidrro_el0", A64_SYSREG_MRS(3, 3, 13, 0, 3)},
      {"tpidr_el1", A64_SYSREG_MRS(3, 0, 13, 0, 4)},
      {"cntfrq_el0", A64_SYSREG_MRS(3, 3, 14, 0, 0)},
      {"cntpct_el0", A64_SYSREG_MRS(3, 3, 14, 0, 1)},
      {"cntvct_el0", A64_SYSREG_MRS(3, 3, 14, 0, 2)},
      {"cntkctl_el1", A64_SYSREG_MRS(3, 0, 14, 1, 0)},
      {"cntp_tval_el0", A64_SYSREG_MRS(3, 3, 14, 2, 0)},
      {"cntp_ctl_el0", A64_SYSREG_MRS(3, 3, 14, 2, 1)},
      {"cntp_cval_el0", A64_SYSREG_MRS(3, 3, 14, 2, 2)},
      {"cntv_tval_el0", A64_SYSREG_MRS(3, 3, 14, 3, 0)},
      {"cntv_ctl_el0", A64_SYSREG_MRS(3, 3, 14, 3, 1)},
      {"cntv_cval_el0", A64_SYSREG_MRS(3, 3, 14, 3, 2)},
      // Performance monitors (PMUv3), EL0 counters and EL1 interrupt enables.
      {"pmcr_el0", A64_SYSREG_MRS(3, 3, 9, 12, 0)},
      {"pmcntenset_el0", A64_SYSREG_MRS(3, 3, 9, 12, 1)},
      {"pmcntenclr_el0", A64_SYSREG_MRS(3, 3, 9, 12, 2)},
      {"pmovsclr_el0", A64_SYSREG_MRS(3, 3, 9, 12, 3)},
      {"pmswinc_el0", A64_SYSREG_MRS(3, 3, 9, 12, 4)},
      {"pmselr_el0", A64_SYSREG_MRS(3, 3, 9, 12, 5)},
      {"pmceid0_el0", A64_SYSREG_MRS(3, 3, 9, 12, 6)},
      {"pmceid1_el0", A64_SYSREG_MRS(3, 3, 9, 12, 7)},
      {"pmccntr_el0", A64_SYSREG_MRS(3, 3, 9, 13, 0)},
      {"pmxevtyper_el0", A64_SYSREG_MRS(3, 3, 9, 13, 1)},
      {"pmxevcntr_el0", A64_SYSREG_MRS(3, 3, 9, 13, 2)},
      {"pmuserenr_el0", A64_SYSREG_MRS(3, 3, 9, 14, 0)},
      {"pmintenset_el1", A64_SYSREG_MRS(3, 0, 9, 14, 1)},
      {"pmintenclr_el1", A64_SYSREG_MRS(3, 0, 9, 14, 2)},
      {"pmovsset_el0", A64_SYSREG_MRS(3, 3, 9, 14, 3)},
  };
  for (size_t i = 0; i < sizeof(kSysRegs) / sizeof(kSysRegs[0]); i++) {
    if (StringEqualCaseBlind(&ASM.lex.spelling, kSysRegs[i].name)) {
      *encoding = kSysRegs[i].mrs;
      LexNextToken(&ASM.lex);
      return true;
    }
  }
  if (ParseS3SystemRegisterName(ASM.lex.spelling.value, encoding)) {
    LexNextToken(&ASM.lex);
    return true;
  }
  AssemblerError(&ASM, "Unsupported system register %s",
                 ASM.lex.spelling.value);
  return false;
}

static void Assemble_mrs(AARCH64Assembler* assembler) {
  Register rt = GetRegister(assembler);
  if (rt.kind != kX || rt.is_sp) {
    AssemblerError(&ASM, "MRS destination must be an X register");
    return;
  }
  if (!NeedComma(assembler)) {
    return;
  }
  uint32_t encoding;
  if (!SystemRegisterMrsEncoding(assembler, &encoding)) {
    return;
  }
  AssemblerEmitWord(&ASM, ASMO.current_section, encoding | (uint32_t)rt.num);
}

static void Assemble_msr(AARCH64Assembler* assembler) {
  // PSTATE MSR immediates: msr DAIFSet/DAIFClr/SPSel, #imm
  if (LexLookingAt(&ASM.lex, TOK(identifier)) &&
      (StringEqualCaseBlind(&ASM.lex.spelling, "daifset") ||
       StringEqualCaseBlind(&ASM.lex.spelling, "daifclr") ||
       StringEqualCaseBlind(&ASM.lex.spelling, "spsel"))) {
    bool is_clr = StringEqualCaseBlind(&ASM.lex.spelling, "daifclr");
    bool is_spsel = StringEqualCaseBlind(&ASM.lex.spelling, "spsel");
    LexNextToken(&ASM.lex);
    if (!NeedComma(assembler)) {
      return;
    }
    LexMatch(&ASM.lex, TOK(hash));
    int64_t imm = AssemblerEvaluateExpression(&ASM);
    int max = is_spsel ? 1 : 15;
    if (imm < 0 || imm > max) {
      AssemblerError(&ASM, "PSTATE MSR immediate out of range");
      return;
    }
    uint32_t op2 = is_spsel ? 5u : (is_clr ? 7u : 6u);
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      0xd503401fu | ((uint32_t)imm << 8) | (op2 << 5));
    return;
  }

  uint32_t encoding;
  if (!SystemRegisterMrsEncoding(assembler, &encoding)) {
    return;
  }
  if (!NeedComma(assembler)) {
    return;
  }
  Register rt = GetRegister(assembler);
  if (rt.kind != kX || rt.is_sp) {
    AssemblerError(&ASM, "MSR source must be an X register");
    return;
  }
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    (encoding & ~0x00200000u) | (uint32_t)rt.num);
}

static void Assemble_eret(AARCH64Assembler* assembler) {
  (void)assembler;
  AssemblerEmitWord(&ASM, ASMO.current_section, 0xd69f03e0u);
}

static void Assemble_ldp(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, 0, 0, true);
}

static void Assemble_stp(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 0, 0, 0, true);
}

static void Assemble_ldpsw(AARCH64Assembler* assembler) {
  Register rt = GetRegister(assembler);
  NeedComma(assembler);
  Register rt2 = GetRegister(assembler);
  NeedComma(assembler);
  if (!LexMatch(&ASM.lex, TOK(lsquare))) {
    AssemblerError(&ASM, "Expected [");
    return;
  }
  Register rn = GetRegister(assembler);
  int32_t offset = 0;
  if (LexMatch(&ASM.lex, TOK(comma))) {
    Operand op = GetOperand(assembler);
    if (op.type != kIntImmediate) {
      AssemblerError(&ASM, "Expected immediate offset");
      return;
    }
    offset = op.i;
  }
  if (!LexMatch(&ASM.lex, TOK(rsquare))) {
    AssemblerError(&ASM, "Expected ]");
    return;
  }
  int imm7 = offset / 4;
  CheckImmediateWidth(assembler, imm7, 7);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x69400000 | ((imm7 & 0x7f) << 15) |
      (rt2.num << 10) | (rn.num << 5) | rt.num);
}

static void AssembleUnscaledLoadStore(AARCH64Assembler* assembler, int is_load,
                                      int size, int is_signed) {
  Register rt = GetRegister(assembler);
  NeedComma(assembler);
  if (!LexMatch(&ASM.lex, TOK(lsquare))) {
    AssemblerError(&ASM, "Expected [");
    return;
  }
  Register rn = GetRegister(assembler);
  if (rn.fp_or_simd) {
    AssemblerError(&ASM, "Base must be an integer register");
    return;
  }
  int32_t imm9 = 0;
  if (LexMatch(&ASM.lex, TOK(comma))) {
    Operand offset = GetOperand(assembler);
    if (offset.type != kIntImmediate) {
      AssemblerError(&ASM, "Expected immediate offset");
      return;
    }
    imm9 = offset.i;
  }
  if (!LexMatch(&ASM.lex, TOK(rsquare))) {
    AssemblerError(&ASM, "Expected ]");
    return;
  }
  int size_field = 0;
  int opc = 0;
  int scale_log2 = 0;
  if (!SingleLoadStoreForm(assembler, &rt, size, is_load, is_signed,
                           &size_field, &opc, &scale_log2)) {
    return;
  }
  CheckImmediateWidth(assembler, imm9, 9);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ((uint32_t)size_field << 30) | (0x7 << 27) | (rt.fp_or_simd << 26) |
      (opc << 22) | ((imm9 & 0x1ff) << 12) |
      (rn.num << 5) | rt.num);
}

static void Assemble_ldur(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 1, -1, 0);
}

static void Assemble_ldurb(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 1, 0, 0);
}

static void Assemble_ldurh(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 1, 1, 0);
}

static void Assemble_ldursb(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 1, 0, 1);
}

static void Assemble_ldursh(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 1, 1, 1);
}

static void Assemble_ldursw(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 1, 2, 1);
}

static void Assemble_prfm(AARCH64Assembler* assembler) {
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    LexNextToken(&ASM.lex);
  } else {
    GetOperand(assembler);
  }
  NeedComma(assembler);
  if (!LexMatch(&ASM.lex, TOK(lsquare))) {
    AssemblerError(&ASM, "Expected [");
    return;
  }
  Register rn = GetRegister(assembler);
  int32_t offset = 0;
  if (LexMatch(&ASM.lex, TOK(comma))) {
    Operand op = GetOperand(assembler);
    if (op.type != kIntImmediate) {
      AssemblerError(&ASM, "Expected immediate offset");
      return;
    }
    offset = op.i;
  }
  if (!LexMatch(&ASM.lex, TOK(rsquare))) {
    AssemblerError(&ASM, "Expected ]");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0xf9800000 | (((offset / 8) & 0xfff) << 10) | (rn.num << 5));
}

static void Assemble_stur(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 0, -1, 0);
}

static void Assemble_sturb(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 0, 0, 0);
}

static void Assemble_sturh(AARCH64Assembler* assembler) {
  AssembleUnscaledLoadStore(assembler, 0, 1, 0);
}

static void Assemble_fldr(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 1, -1, 0, false);
}

static void Assemble_fstr(AARCH64Assembler* assembler) {
  AssembleLoadStore(assembler, 0, -1, 0, false);
}

static void AssembleFPDataProcessing2(AARCH64Assembler* assembler, int opcode) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (!rd.fp_or_simd || !rn.fp_or_simd || !rm.fp_or_simd) {
    AssemblerError(&ASM, "Expected floating point registers");
    return;
  }
  if (!CheckRegWidths(assembler, &rd, &rn) ||
      !CheckRegWidths(assembler, &rd, &rm)) {
    return;
  }
  int ftype = rd.kind == kD;
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x1e200000 | (ftype << 22) | (opcode << 10) |
      (rm.num << 16) | (rn.num << 5) | rd.num);
}

static void Assemble_fadd(AARCH64Assembler* assembler) {
  AssembleFPDataProcessing2(assembler, 0xa);
}

static void Assemble_fsub(AARCH64Assembler* assembler) {
  AssembleFPDataProcessing2(assembler, 0xe);
}

static void Assemble_fmul(AARCH64Assembler* assembler) {
  AssembleFPDataProcessing2(assembler, 0x2);
}

static void Assemble_fdiv(AARCH64Assembler* assembler) {
  AssembleFPDataProcessing2(assembler, 0x6);
}

static void Assemble_fsqrt(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (!rd.fp_or_simd || !rn.fp_or_simd ||
      !CheckRegWidths(assembler, &rd, &rn)) {
    AssemblerError(&ASM, "Expected matching floating point registers");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x1e21c000 | ((rd.kind == kD) << 22) | (rn.num << 5) | rd.num);
}

static void Assemble_fmin(AARCH64Assembler* assembler) {
  AssembleFPDataProcessing2(assembler, 0x16);
}

static void Assemble_fmax(AARCH64Assembler* assembler) {
  AssembleFPDataProcessing2(assembler, 0x12);
}

static void AssembleFPIntBitcast(AARCH64Assembler* assembler, Register* rd,
                                 Register* rn) {
  bool is_64bit = rd->kind == kD || rd->kind == kX;
  uint32_t base;
  if (rd->fp_or_simd) {
    base = is_64bit ? 0x9e670000 : 0x1e270000;
  } else {
    base = is_64bit ? 0x9e660000 : 0x1e260000;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      base | (rn->num << 5) | rd->num);
}

static void AssembleFPConvertPrecision(AARCH64Assembler* assembler,
                                       RegisterWidth src_width,
                                       RegisterWidth dest_width) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (rd.fp_or_simd != rn.fp_or_simd) {
    AssembleFPIntBitcast(assembler, &rd, &rn);
    return;
  }
  if (!rd.fp_or_simd || !rn.fp_or_simd ||
      rd.kind != dest_width || rn.kind != src_width) {
    AssemblerError(&ASM, "Invalid floating point conversion registers");
    return;
  }
  int ftype = src_width == kD;
  int opc = dest_width == kD ? 1 : 0;
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x1e224000 | (ftype << 22) | (opc << 15) |
      (rn.num << 5) | rd.num);
}

static void Assemble_fcvtsd(AARCH64Assembler* assembler) {
  AssembleFPConvertPrecision(assembler, kS, kD);
}

static void Assemble_fcvtds(AARCH64Assembler* assembler) {
  AssembleFPConvertPrecision(assembler, kD, kS);
}

static void AssembleFPToInt(AARCH64Assembler* assembler, uint32_t base,
                            int unsigned_convert) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (rd.fp_or_simd || !rn.fp_or_simd) {
    AssemblerError(&ASM, "Expected integer destination and FP source");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      base | ((rd.kind == kX) << 31) | ((rn.kind == kD) << 22) |
      (unsigned_convert << 16) | (rn.num << 5) | rd.num);
}

static void Assemble_fcvtns(AARCH64Assembler* assembler) {
  AssembleFPToInt(assembler, 0x1e200000, 0);
}

static void Assemble_fcvtnu(AARCH64Assembler* assembler) {
  AssembleFPToInt(assembler, 0x1e200000, 1);
}

static void Assemble_fcvtzs(AARCH64Assembler* assembler) {
  AssembleFPToInt(assembler, 0x1e380000, 0);
}

static void Assemble_fcvtzu(AARCH64Assembler* assembler) {
  AssembleFPToInt(assembler, 0x1e380000, 1);
}

static void Assemble_fcvt(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (rd.fp_or_simd == rn.fp_or_simd) {
    AssemblerError(&ASM, "Expected one floating point and one integer register");
    return;
  }
  AssembleFPIntBitcast(assembler, &rd, &rn);
}

static void Assemble_fmov(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (rd.fp_or_simd != rn.fp_or_simd) {
    AssembleFPIntBitcast(assembler, &rd, &rn);
    return;
  }
  if (!rd.fp_or_simd || !CheckRegWidths(assembler, &rd, &rn)) {
    AssemblerError(&ASM, "Expected matching floating point registers");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x1e204000 | ((rd.kind == kD) << 22) | (rn.num << 5) | rd.num);
}

// DUP (general): duplicate a GPR element across a vector.
// Form: dup Vd.T, Rn
static void Assemble_dup(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  if (!NeedComma(assembler)) {
    return;
  }
  Register rn = GetRegister(assembler);
  if (!rd.fp_or_simd || rd.kind != kQ || rd.size < 0 || rd.lanes <= 0) {
    AssemblerError(&ASM, "DUP destination must be a vector with an arrangement");
    return;
  }
  int elem_bytes = 1 << rd.size;
  int width = rd.lanes * elem_bytes;
  if (width != 8 && width != 16) {
    AssemblerError(&ASM, "DUP arrangement must be 64 or 128 bits");
    return;
  }
  if (rd.size == 3 && rn.kind != kX) {
    AssemblerError(&ASM, "DUP source must be an X register");
    return;
  }
  if (rd.size != 3 && rn.kind != kW) {
    AssemblerError(&ASM, "DUP source must be a W register");
    return;
  }
  int qbit = width == 16 ? 1 : 0;
  int imm5 = 1 << rd.size;
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x0e000c00 | (qbit << 30) | (imm5 << 16) | (rn.num << 5) | rd.num);
}

static void Assemble_fcmp(AARCH64Assembler* assembler) {
  Register rn = GetRegister(assembler);
  NeedComma(assembler);
  Register rm = GetRegister(assembler);
  if (!rn.fp_or_simd || !rm.fp_or_simd) {
    AssemblerError(&ASM, "Expected floating point registers");
    return;
  }
  if (!CheckRegWidths(assembler, &rn, &rm)) {
    return;
  }
  int ftype = rn.kind == kD;
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x1e202000 | (ftype << 22) | (rm.num << 16) | (rn.num << 5));
}

static void AssembleIntToFP(AARCH64Assembler* assembler, int unsigned_convert) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (!rd.fp_or_simd || rn.fp_or_simd) {
    AssemblerError(&ASM, "Expected FP destination and integer source");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x1e220000 | ((rn.kind == kX) << 31) | ((rd.kind == kD) << 22) |
      (unsigned_convert << 16) | (rn.num << 5) | rd.num);
}

static void Assemble_scvtf(AARCH64Assembler* assembler) {
  AssembleIntToFP(assembler, 0);
}

static void Assemble_ucvtf(AARCH64Assembler* assembler) {
  AssembleIntToFP(assembler, 1);
}

static void Assemble_fneg(AARCH64Assembler* assembler) {
  Register rd = GetRegister(assembler);
  NeedComma(assembler);
  Register rn = GetRegister(assembler);
  if (!rd.fp_or_simd || !rn.fp_or_simd ||
      !CheckRegWidths(assembler, &rd, &rn)) {
    AssemblerError(&ASM, "Expected matching floating point registers");
    return;
  }
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      0x1e214000 | ((rd.kind == kD) << 22) | (rn.num << 5) | rd.num);
}

#undef INST
#undef UNDEFINED_INST
#undef ASM

// Main assembly function.  This is called by the assembler driver.  It will be
// called twice, one for each pass.
// In pass 1 we parse everything and define all the symbols.
// In pass 2 we also parse everything but we also insert the binary instructions
//    and data into the buffers and expect all symbols to be defined.
void AssembleAARCH64Instruction(Assembler* base, String* word) {
  AARCH64Assembler* assembler = (AARCH64Assembler*)base;

  void* asm_func = MapFindPointerKey(&assembler->instructions, word->value);
  if (asm_func != NULL) {
    void (*func)(AARCH64Assembler*) = asm_func;
    func(assembler);
  } else {
    AssemblerError(&assembler->base, "Syntax error; unknown instruction: %s",
                   word->value);
  }
}

static int kAARCH64RelocTypes[] = {
    R_AARCH64_ABS16, R_AARCH64_ABS32,       R_AARCH64_ABS64,       R_AARCH64_ABS16, R_AARCH64_ABS32,
    R_AARCH64_ABS64,    R_AARCH64_ABS16,    R_AARCH64_ABS32, R_AARCH64_ABS64,
    R_AARCH64_CALL26, R_AARCH64_ADR_PREL_PG_HI21,
    R_AARCH64_TLSLE_ADD_TPREL_HI12,
    R_AARCH64_TLSLE_ADD_TPREL_LO12_NC,
    R_AARCH64_TLS_TPREL,
};

static void AARCH64AssemblerInitSections(AARCH64Assembler* assembler) {
  MapInitForCharPointerKeys(&assembler->instructions);
  InitializeInstructions(&assembler->instructions);

  // Add a NULL section at the start of the file.
  AssemblerAddSection(&assembler->base, NULL, SHT(null), 0, 0);
  // Add a .bss section.
  assembler->bss = AssemblerAddSection(&assembler->base, NewString(".bss"),
                                       SHT(nobits), SHF(alloc) | SHF(write), 8);
}

bool AARCH64AssemblerInit(AARCH64Assembler* assembler, String* infile, String* outfile) {
  if (!AssemblerInit(&assembler->base, ELF_MACHINE_TYPE_AARCH64, 0,
                     kAARCH64RelocTypes, infile, outfile)) {
    return false;
  }
  AARCH64AssemblerInitSections(assembler);
  return true;
}

bool AARCH64AssemblerInitGenerated(AARCH64Assembler* assembler, String* infile,
                                   String* outfile) {
  if (!AARCH64AssemblerInit(assembler, infile, outfile)) {
    return false;
  }
  assembler->base.lex.suppress_preprocessing = true;
  assembler->base.object.allow_layout_pass_skip = true;
  return true;
}

bool AARCH64AssemblerInitFromGeneratedString(AARCH64Assembler* assembler,
                                             const char* name, String* input,
                                             String* outfile) {
  if (!AssemblerInitFromString(&assembler->base, ELF_MACHINE_TYPE_AARCH64, 0,
                               kAARCH64RelocTypes, name, input, outfile)) {
    return false;
  }
  assembler->base.lex.suppress_preprocessing = true;
  assembler->base.object.allow_layout_pass_skip = true;
  AARCH64AssemblerInitSections(assembler);
  return true;
}

AARCH64Assembler* NewAARCH64Assembler(String* infile, String* outfile) {
  AARCH64Assembler* assembler = malloc(sizeof(AARCH64Assembler));
  AARCH64AssemblerInit(assembler, infile, outfile);
  return assembler;
}

// Destruct the assembler.
void AARCH64AssemblerDestruct(AARCH64Assembler* assembler) {
  AssemblerDestruct(&assembler->base);
  MapDestruct(&assembler->instructions);
}

void AARCH64AssemblerDelete(AARCH64Assembler* assembler) {
  AARCH64AssemblerDestruct(assembler);
  free(assembler);
}
