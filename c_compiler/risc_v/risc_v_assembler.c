//
//  risc_v_assembler.c
//  c_compiler_library
//
//  Created by David Allison on 3/2/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#include "risc_v_assembler.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include "elf.h"
#include "risc_v_machine.h"

static COMPILER_UNUSED int CompareString(const void* a, const void* b) {
  MapKeyValue* s1 = (MapKeyValue*)a;
  MapKeyValue* s2 = (MapKeyValue*)b;
  return strcmp(s1->key.p, s2->key.p);
}

//
// Forward declarations of instruction assembly functions.
//

#define DECLARE_INST_FUNC(mnemonic) \
  static void Assemble_##mnemonic(RVAssembler*)

DECLARE_INST_FUNC(mv);
DECLARE_INST_FUNC(fmv_s);
DECLARE_INST_FUNC(fmv_d);

DECLARE_INST_FUNC(ret);

// RV32I instructions.
DECLARE_INST_FUNC(lui);
DECLARE_INST_FUNC(auipc);
DECLARE_INST_FUNC(jal);
DECLARE_INST_FUNC(jalr);
DECLARE_INST_FUNC(beq);
DECLARE_INST_FUNC(bne);
DECLARE_INST_FUNC(blt);
DECLARE_INST_FUNC(bge);
DECLARE_INST_FUNC(bltu);
DECLARE_INST_FUNC(bgeu);
DECLARE_INST_FUNC(lb);
DECLARE_INST_FUNC(lh);
DECLARE_INST_FUNC(lw);
DECLARE_INST_FUNC(lbu);
DECLARE_INST_FUNC(lhu);
DECLARE_INST_FUNC(sb);
DECLARE_INST_FUNC(sh);
DECLARE_INST_FUNC(sw);
DECLARE_INST_FUNC(addi);
DECLARE_INST_FUNC(slti);
DECLARE_INST_FUNC(sltiu);
DECLARE_INST_FUNC(xori);
DECLARE_INST_FUNC(ori);
DECLARE_INST_FUNC(andi);
DECLARE_INST_FUNC(slli);
DECLARE_INST_FUNC(srli);
DECLARE_INST_FUNC(srai);
DECLARE_INST_FUNC(add);
DECLARE_INST_FUNC(sub);
DECLARE_INST_FUNC(sll);
DECLARE_INST_FUNC(slt);
DECLARE_INST_FUNC(sltu);
DECLARE_INST_FUNC(xor);
DECLARE_INST_FUNC(srl);
DECLARE_INST_FUNC(sra);
DECLARE_INST_FUNC(or);
DECLARE_INST_FUNC(and);
DECLARE_INST_FUNC(fence);
DECLARE_INST_FUNC(fence_i);
DECLARE_INST_FUNC(ecall);
DECLARE_INST_FUNC(ebreak);
DECLARE_INST_FUNC(csrrw);
DECLARE_INST_FUNC(csrrs);
DECLARE_INST_FUNC(csrrc);
DECLARE_INST_FUNC(csrrwi);
DECLARE_INST_FUNC(csrrsi);
DECLARE_INST_FUNC(csrrci);

// RV64I instructions.
DECLARE_INST_FUNC(lwu);
DECLARE_INST_FUNC(ld);
DECLARE_INST_FUNC(sd);
DECLARE_INST_FUNC(addiw);
DECLARE_INST_FUNC(slliw);
DECLARE_INST_FUNC(srliw);
DECLARE_INST_FUNC(sraiw);
DECLARE_INST_FUNC(addw);
DECLARE_INST_FUNC(subw);
DECLARE_INST_FUNC(sllw);
DECLARE_INST_FUNC(srlw);
DECLARE_INST_FUNC(sraw);

// RV32M instructions.
DECLARE_INST_FUNC(mul);
DECLARE_INST_FUNC(mulh);
DECLARE_INST_FUNC(mulhsu);
DECLARE_INST_FUNC(mulhu);
DECLARE_INST_FUNC(div);
DECLARE_INST_FUNC(divu);
DECLARE_INST_FUNC(rem);
DECLARE_INST_FUNC(remu);

// RV64M instructions.
DECLARE_INST_FUNC(mulw);
DECLARE_INST_FUNC(divw);
DECLARE_INST_FUNC(divuw);
DECLARE_INST_FUNC(remw);
DECLARE_INST_FUNC(remuw);

DECLARE_INST_FUNC(lr_w);
DECLARE_INST_FUNC(lr_w_aq);
DECLARE_INST_FUNC(lr_w_aqrl);
DECLARE_INST_FUNC(lr_d);
DECLARE_INST_FUNC(lr_d_aq);
DECLARE_INST_FUNC(lr_d_aqrl);
DECLARE_INST_FUNC(sc_w);
DECLARE_INST_FUNC(sc_w_rl);
DECLARE_INST_FUNC(sc_w_aqrl);
DECLARE_INST_FUNC(sc_d);
DECLARE_INST_FUNC(sc_d_rl);
DECLARE_INST_FUNC(sc_d_aqrl);
DECLARE_INST_FUNC(amoadd_w);
DECLARE_INST_FUNC(amoadd_w_aq);
DECLARE_INST_FUNC(amoadd_w_rl);
DECLARE_INST_FUNC(amoadd_w_aqrl);
DECLARE_INST_FUNC(amoadd_d);
DECLARE_INST_FUNC(amoadd_d_aq);
DECLARE_INST_FUNC(amoadd_d_rl);
DECLARE_INST_FUNC(amoadd_d_aqrl);
DECLARE_INST_FUNC(amoswap_w);
DECLARE_INST_FUNC(amoswap_w_aq);
DECLARE_INST_FUNC(amoswap_w_rl);
DECLARE_INST_FUNC(amoswap_w_aqrl);
DECLARE_INST_FUNC(amoswap_d);
DECLARE_INST_FUNC(amoswap_d_aq);
DECLARE_INST_FUNC(amoswap_d_rl);
DECLARE_INST_FUNC(amoswap_d_aqrl);

// RV32F instructions.
DECLARE_INST_FUNC(flw);
DECLARE_INST_FUNC(fsw);
DECLARE_INST_FUNC(fmadd_s);
DECLARE_INST_FUNC(fmsub_s);
DECLARE_INST_FUNC(fnmsub_s);
DECLARE_INST_FUNC(fnmadd_s);
DECLARE_INST_FUNC(fadd_s);
DECLARE_INST_FUNC(fsub_s);
DECLARE_INST_FUNC(fmul_s);
DECLARE_INST_FUNC(fdiv_s);
DECLARE_INST_FUNC(fsqrt_s);
DECLARE_INST_FUNC(fsgnj_s);
DECLARE_INST_FUNC(fsgnjn_s);
DECLARE_INST_FUNC(fsgnjx_s);
DECLARE_INST_FUNC(fmin_s);
DECLARE_INST_FUNC(fmax_s);
DECLARE_INST_FUNC(fcvt_w_s);
DECLARE_INST_FUNC(fcvt_wu_s);
DECLARE_INST_FUNC(fmv_x_w);
DECLARE_INST_FUNC(feq_s);
DECLARE_INST_FUNC(flt_s);
DECLARE_INST_FUNC(fle_s);
DECLARE_INST_FUNC(fclass_s);
DECLARE_INST_FUNC(fcvt_s_w);
DECLARE_INST_FUNC(fcvt_s_wu);
DECLARE_INST_FUNC(fmv_w_x);

// RV64F instructions.
DECLARE_INST_FUNC(fcvt_l_s);
DECLARE_INST_FUNC(fcvt_lu_s);
DECLARE_INST_FUNC(fcvt_s_l);
DECLARE_INST_FUNC(fcvt_s_lu);

// RV32D instructions.
DECLARE_INST_FUNC(fld);
DECLARE_INST_FUNC(fsd);
DECLARE_INST_FUNC(fmadd_d);
DECLARE_INST_FUNC(fmsub_d);
DECLARE_INST_FUNC(fnmsub_d);
DECLARE_INST_FUNC(fnmadd_d);
DECLARE_INST_FUNC(fadd_d);
DECLARE_INST_FUNC(fsub_d);
DECLARE_INST_FUNC(fmul_d);
DECLARE_INST_FUNC(fdiv_d);
DECLARE_INST_FUNC(fsqrt_d);
DECLARE_INST_FUNC(fsgnj_d);
DECLARE_INST_FUNC(fsgnjn_d);
DECLARE_INST_FUNC(fsgnjx_d);
DECLARE_INST_FUNC(fmin_d);
DECLARE_INST_FUNC(fmax_d);
DECLARE_INST_FUNC(fcvt_s_d);
DECLARE_INST_FUNC(fcvt_d_s);
DECLARE_INST_FUNC(feq_d);
DECLARE_INST_FUNC(flt_d);
DECLARE_INST_FUNC(fle_d);
DECLARE_INST_FUNC(fclass_d);
DECLARE_INST_FUNC(fcvt_w_d);
DECLARE_INST_FUNC(fcvt_wu_d);
DECLARE_INST_FUNC(fcvt_d_w);
DECLARE_INST_FUNC(fcvt_d_wu);

// RV64D instructions.
DECLARE_INST_FUNC(fcvt_l_d);
DECLARE_INST_FUNC(fcvt_lu_d);
DECLARE_INST_FUNC(fmv_x_d);
DECLARE_INST_FUNC(fcvt_d_l);
DECLARE_INST_FUNC(fcvt_d_lu);
DECLARE_INST_FUNC(fmv_d_x);

DECLARE_INST_FUNC(vsetivli);
DECLARE_INST_FUNC(vle8_v);
DECLARE_INST_FUNC(vle16_v);
DECLARE_INST_FUNC(vle32_v);
DECLARE_INST_FUNC(vle64_v);
DECLARE_INST_FUNC(vse8_v);
DECLARE_INST_FUNC(vse16_v);
DECLARE_INST_FUNC(vse32_v);
DECLARE_INST_FUNC(vse64_v);
DECLARE_INST_FUNC(vadd_vv);
DECLARE_INST_FUNC(vsub_vv);
DECLARE_INST_FUNC(vmul_vv);
DECLARE_INST_FUNC(vdiv_vv);
DECLARE_INST_FUNC(vdivu_vv);
DECLARE_INST_FUNC(vrem_vv);
DECLARE_INST_FUNC(vremu_vv);
DECLARE_INST_FUNC(vsll_vv);
DECLARE_INST_FUNC(vsrl_vv);
DECLARE_INST_FUNC(vsra_vv);
DECLARE_INST_FUNC(vand_vv);
DECLARE_INST_FUNC(vor_vv);
DECLARE_INST_FUNC(vxor_vv);
DECLARE_INST_FUNC(vfadd_vv);
DECLARE_INST_FUNC(vfsub_vv);
DECLARE_INST_FUNC(vfmul_vv);
DECLARE_INST_FUNC(vfdiv_vv);
DECLARE_INST_FUNC(vmseq_vv);
DECLARE_INST_FUNC(vmsne_vv);
DECLARE_INST_FUNC(vmslt_vv);
DECLARE_INST_FUNC(vmsle_vv);
DECLARE_INST_FUNC(vmsltu_vv);
DECLARE_INST_FUNC(vmsleu_vv);
DECLARE_INST_FUNC(vmv_v_i);
DECLARE_INST_FUNC(vmerge_vim);

// Pseudo ops
DECLARE_INST_FUNC(nop);
DECLARE_INST_FUNC(not);
DECLARE_INST_FUNC(neg);
DECLARE_INST_FUNC(fneg_s);
DECLARE_INST_FUNC(fneg_d);
DECLARE_INST_FUNC(li);
DECLARE_INST_FUNC(la);
DECLARE_INST_FUNC(lla);
DECLARE_INST_FUNC(tprel);
DECLARE_INST_FUNC(tlsgd);
DECLARE_INST_FUNC(sext_w);
DECLARE_INST_FUNC(seqz);
DECLARE_INST_FUNC(snez);
DECLARE_INST_FUNC(sltz);
DECLARE_INST_FUNC(sgtz);
DECLARE_INST_FUNC(beqz);
DECLARE_INST_FUNC(bnez);
DECLARE_INST_FUNC(j);
DECLARE_INST_FUNC(jr);
DECLARE_INST_FUNC(call);
DECLARE_INST_FUNC(rcall);
DECLARE_INST_FUNC(callf);
DECLARE_INST_FUNC(rcallf);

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
  INST(mv);
  INST2(fmv_s, fmv.s);
  INST2(fmv_d, fmv.d);

  INST(ret);

  // RV32I instructions.
  INST(lui);
  INST(auipc);
  INST(jal);
  INST(jalr);
  INST(beq);
  INST(bne);
  INST(blt);
  INST(bge);
  INST(bltu);
  INST(bgeu);
  INST(lb);
  INST(lh);
  INST(lw);
  INST(lbu);
  INST(lhu);
  INST(sb);
  INST(sh);
  INST(sw);
  INST(addi);
  INST(slti);
  INST(sltiu);
  INST(xori);
  INST(ori);
  INST(andi);
  INST(slli);
  INST(srli);
  INST(srai);
  INST(add);
  INST(sub);
  INST(sll);
  INST(slt);
  INST(sltu);
  INST(xor);
  INST(srl);
  INST(sra);
  INST(or);
  INST(and);
  INST(fence);
  INST(fence_i);
  INST(ecall);
  INST(ebreak);
  INST(csrrw);
  INST(csrrs);
  INST(csrrc);
  INST(csrrwi);
  INST(csrrsi);
  INST(csrrci);

  // RV64I instructions.
  INST(lwu);
  INST(ld);
  INST(sd);
  INST(addiw);
  INST(slliw);
  INST(srliw);
  INST(sraiw);
  INST(addw);
  INST(subw);
  INST(sllw);
  INST(srlw);
  INST(sraw);

  // RV32M instructions.
  INST(mul);
  INST(mulh);
  INST(mulhsu);
  INST(mulhu);
  INST(div);
  INST(divu);
  INST(rem);
  INST(remu);

  // RV64M instructions.
  INST(mulw);
  INST(divw);
  INST(divuw);
  INST(remw);
  INST(remuw);

  INST2(lr_w, lr.w);
  INST2(lr_w_aq, lr.w.aq);
  INST2(lr_w_aqrl, lr.w.aqrl);
  INST2(lr_d, lr.d);
  INST2(lr_d_aq, lr.d.aq);
  INST2(lr_d_aqrl, lr.d.aqrl);
  INST2(sc_w, sc.w);
  INST2(sc_w_rl, sc.w.rl);
  INST2(sc_w_aqrl, sc.w.aqrl);
  INST2(sc_d, sc.d);
  INST2(sc_d_rl, sc.d.rl);
  INST2(sc_d_aqrl, sc.d.aqrl);
  INST2(amoadd_w, amoadd.w);
  INST2(amoadd_w_aq, amoadd.w.aq);
  INST2(amoadd_w_rl, amoadd.w.rl);
  INST2(amoadd_w_aqrl, amoadd.w.aqrl);
  INST2(amoadd_d, amoadd.d);
  INST2(amoadd_d_aq, amoadd.d.aq);
  INST2(amoadd_d_rl, amoadd.d.rl);
  INST2(amoadd_d_aqrl, amoadd.d.aqrl);
  INST2(amoswap_w, amoswap.w);
  INST2(amoswap_w_aq, amoswap.w.aq);
  INST2(amoswap_w_rl, amoswap.w.rl);
  INST2(amoswap_w_aqrl, amoswap.w.aqrl);
  INST2(amoswap_d, amoswap.d);
  INST2(amoswap_d_aq, amoswap.d.aq);
  INST2(amoswap_d_rl, amoswap.d.rl);
  INST2(amoswap_d_aqrl, amoswap.d.aqrl);

  // RV32F instructions.
  INST(flw);
  INST(fsw);
  INST2(fmadd_s, fmadd.s);
  INST2(fmsub_s, fmsub.s);
  INST2(fnmsub_s, fnmsub.s);
  INST2(fnmadd_s, fnmadd.s);
  INST2(fadd_s, fadd.s);
  INST2(fsub_s, fsub.s);
  INST2(fmul_s, fmul.s);
  INST2(fdiv_s, fdiv.s);
  INST2(fsqrt_s, fsqrt.s);
  INST2(fsgnj_s, fsgnj.s);
  INST2(fsgnjn_s, fsgnjn.s);
  INST2(fsgnjx_s, fsgnjx.s);
  INST2(fmin_s, fmin.s);
  INST2(fmax_s, fmax.s);
  INST2(fcvt_w_s, fcvt.w.s);
  INST2(fcvt_wu_s, fcvt.wu.s);
  INST2(fmv_x_w, fmv.x.w);
  INST2(feq_s, feq.s);
  INST2(flt_s, flt.s);
  INST2(fle_s, fle.s);
  INST2(fclass_s, fclass.s);
  INST2(fcvt_s_w, fcvt.s.w);
  INST2(fcvt_s_wu, fcvt.s.wu);
  INST2(fmv_w_x, fmv.w.x);

  // RV64F instructions.
  INST2(fcvt_l_s, fcvt.l.s);
  INST2(fcvt_lu_s, fcvt.lu.s);
  INST2(fcvt_s_l, fcvt.s.l);
  INST2(fcvt_s_lu, fcvt.s.lu);

  // RV32D instructions.
  INST(fld);
  INST(fsd);
  INST2(fmadd_d, fmadd.d);
  INST2(fmsub_d, fmsub.d);
  INST2(fnmsub_d, fnmsub.d);
  INST2(fnmadd_d, fnmadd.d);
  INST2(fadd_d, fadd.d);
  INST2(fsub_d, fsub.d);
  INST2(fmul_d, fmul.d);
  INST2(fdiv_d, fdiv.d);
  INST2(fsqrt_d, fsqrt.d);
  INST2(fsgnj_d, fsgnj.d);
  INST2(fsgnjn_d, fsgnjn.d);
  INST2(fsgnjx_d, fsgnjx.d);
  INST2(fmin_d, fmin.d);
  INST2(fmax_d, fmax.d);
  INST2(fcvt_s_d, fcvt.s.d);
  INST2(fcvt_d_s, fcvt.d.s);
  INST2(feq_d, feq.d);
  INST2(flt_d, flt.d);
  INST2(fle_d, fle.d);
  INST2(fclass_d, fclass.d);
  INST2(fcvt_w_d, fcvt.w.d);
  INST2(fcvt_wu_d, fcvt.wu.d);
  INST2(fcvt_d_w, fcvt.d.w);
  INST2(fcvt_d_wu, fcvt.d.wu);

  // RV64D instructions.
  INST2(fcvt_l_d, fcvt.l.d);
  INST2(fcvt_lu_d, fcvt.lu.d);
  INST2(fmv_x_d, fmv.x.d);
  INST2(fcvt_d_l, fcvt.d.l);
  INST2(fcvt_d_lu, fcvt.d.lu);
  INST2(fmv_d_x, fmv.d.x);

  INST(vsetivli);
  INST2(vle8_v, vle8.v);
  INST2(vle16_v, vle16.v);
  INST2(vle32_v, vle32.v);
  INST2(vle64_v, vle64.v);
  INST2(vse8_v, vse8.v);
  INST2(vse16_v, vse16.v);
  INST2(vse32_v, vse32.v);
  INST2(vse64_v, vse64.v);
  INST2(vadd_vv, vadd.vv);
  INST2(vsub_vv, vsub.vv);
  INST2(vmul_vv, vmul.vv);
  INST2(vdiv_vv, vdiv.vv);
  INST2(vdivu_vv, vdivu.vv);
  INST2(vrem_vv, vrem.vv);
  INST2(vremu_vv, vremu.vv);
  INST2(vsll_vv, vsll.vv);
  INST2(vsrl_vv, vsrl.vv);
  INST2(vsra_vv, vsra.vv);
  INST2(vand_vv, vand.vv);
  INST2(vor_vv, vor.vv);
  INST2(vxor_vv, vxor.vv);
  INST2(vfadd_vv, vfadd.vv);
  INST2(vfsub_vv, vfsub.vv);
  INST2(vfmul_vv, vfmul.vv);
  INST2(vfdiv_vv, vfdiv.vv);
  INST2(vmseq_vv, vmseq.vv);
  INST2(vmsne_vv, vmsne.vv);
  INST2(vmslt_vv, vmslt.vv);
  INST2(vmsle_vv, vmsle.vv);
  INST2(vmsltu_vv, vmsltu.vv);
  INST2(vmsleu_vv, vmsleu.vv);
  INST2(vmv_v_i, vmv.v.i);
  INST2(vmerge_vim, vmerge.vim);

  // Pseudo ops
  INST(nop);
  INST(not);
  INST(neg);
  INST2(fneg_s, fneg.s);
  INST2(fneg_d, fneg.d);
  INST(li);
  INST(la);
  INST(lla);
  INST(tprel);
  INST(tlsgd);
  INST2(sext_w, sext.w);
  INST(seqz);
  INST(snez);
  INST(sltz);
  INST(sgtz);
  INST(beqz);
  INST(bnez);
  INST(j);
  INST(jr);
  INST(call);
  INST(rcall);
  INST(callf);
  INST(rcallf);
}

#undef INST

// Initialize the assembler.  Returns true if it worked.
bool RVAssemblerInit(RVAssembler* assembler, String* infile, String* outfile) {
  static int reloc_types[] = {
      R_RISCV_ADD16, R_RISCV_32,       R_RISCV_64,       R_RISCV_ADD16, R_RISCV_ADD32,
      R_RISCV_ADD64,    R_RISCV_SUB16,    R_RISCV_SUB32, R_RISCV_SUB64,
      R_RISCV_CALL_PLT, R_RISCV_GOT_HI20,
      R_RISCV_TPREL_HI20, R_RISCV_TPREL_LO12_I, R_RISCV_TPREL_ADD,
  };

  // 4 for the flags specifies the 64 bit float ABI.
  if (!AssemblerInit(&assembler->base, ELF_MACHINE_TYPE_RISC_V, 4, reloc_types, infile, outfile)) {
    return false;
  }

  MapInit(&assembler->instructions, CompareString);

  InitializeInstructions(&assembler->instructions);

  // Add a NULL section at the start of the file.
  AssemblerAddSection(&assembler->base, NULL, SHT(null), 0, 0);
  // Add a .bss section.
  assembler->bss = AssemblerAddSection(&assembler->base, NewString(".bss"),
                                       SHT(nobits), SHF(alloc) | SHF(write), 8);
  assembler->next_la_label = 0;
  return true;
}

RVAssembler* NewRVAssembler(String* infile, String* outfile) {
  RVAssembler* assembler = malloc(sizeof(RVAssembler));
  RVAssemblerInit(assembler, infile, outfile);
  return assembler;
}

// Destruct the assembler.
void RVAssemblerDestruct(RVAssembler* assembler) {
  AssemblerDestruct(&assembler->base);
  MapDestruct(&assembler->instructions);
}

void RVAssemblerDelete(RVAssembler* assembler) {
  RVAssemblerDestruct(assembler);
  free(assembler);
}

// Main assembly function.  This is called by the assembler driver.  It will be
// called twice, one for each pass.
// In pass 1 we parse everything and define all the symbols.
// In pass 2 we also parse everything but we also insert the binary instructions
//    and data into the buffers and expect all symbols to be defined.
void AssembleRVInstruction(Assembler* base, String* word) {
  RVAssembler* assembler = (RVAssembler*)base;

  void* asm_func = MapFindPointerKey(&assembler->instructions, word->value);
  if (asm_func != NULL) {
    void (*func)(RVAssembler*) = asm_func;
    func(assembler);
  } else {
    AssemblerError(&assembler->base, "Syntax error; unknown instruction: %s",
                   word->value);
  }
}

// Known RISC-V register names.
static struct {
  const char* name;
  int number;
} known_reg_names[] = {
    {"sp", RV_SP_REG},  {"float", RV_FP_REG},
    {"ra", RV_RET_REG}, {"zero", RV_INT_ZERO_REG},
    {NULL, 0},
};

// Prefixed register naems.
static struct PrefixedReg {
  const char* prefix;  // Register prefix.
  int prefix_length;   // Length of prefix.
  int num_start;
  int range_start;
  int range_end;
  RVRegisterType type;
} prefixed_reg_names[] = {
    {"x", 1, 0, 0, RV_NUM_INT_REGS, kRVRegTypeInt},
    {"a", 1, 0, RV_INT_ARG_START, RV_INT_ARG_END, kRVRegTypeInt},
    {"s", 1, 0, RV_INT_SAVED_START_1, RV_INT_SAVED_END_1, kRVRegTypeInt},
    {"s", 1, 2, RV_INT_SAVED_START_2, RV_INT_SAVED_END_2, kRVRegTypeInt},
    {"t", 1, 0, RV_INT_TEMP_START_1, RV_INT_TEMP_END_1, kRVRegTypeInt},
    {"t", 1, 3, RV_INT_TEMP_START_2, RV_INT_TEMP_END_2, kRVRegTypeInt},
    {"fa", 2, 0, RV_FP_ARG_START, RV_FP_ARG_END, kRVRegTypeFloat},
    {"fs", 2, 0, RV_FP_SAVED_START_1, RV_FP_SAVED_END_1, kRVRegTypeFloat},
    {"fs", 2, 2, RV_FP_SAVED_START_2, RV_FP_SAVED_END_2, kRVRegTypeFloat},
    {"ft", 2, 0, RV_FP_TEMP_START_1, RV_FP_TEMP_END_1, kRVRegTypeFloat},
    {"ft", 2, 2, RV_FP_TEMP_START_2, RV_FP_TEMP_END_2, kRVRegTypeFloat},
    {"f", 1, 0, 0, RV_NUM_FLOAT_REGS, kRVRegTypeFloat},
    {"v", 1, 0, 0, RV_NUM_VECTOR_REGS, kRVRegTypeVector},
    {NULL, 0, 0, 0, 0, 0}};

static int ExtractRegNumber(String* reg_name, size_t i) {
  int num = 0;
  while (reg_name->value[i] != '\0') {
    num = num * 10 + reg_name->value[i++] - '0';
  }
  return num;
}

// Shortcut macro avoid typing assembler->base. everywhere we want to access
// the base assembler.
#define ASM assembler->base
#define ASMO (assembler->base.object)

static bool RegNumber(String* reg_name, int* reg_num,
                      RVRegisterType* reg_type) {
  for (size_t i = 0; known_reg_names[i].name != NULL; i++) {
    if (StringEqual(reg_name, known_reg_names[i].name)) {
      *reg_num = known_reg_names[i].number;
      *reg_type = kRVRegTypeInt;  // All int regs.
      return true;
    }
  }
  // Keep track of the last prefix length to avoid calling ExtractRegNumber
  // every iteration.
  int last_prefix_length = 0;
  int num = 0;  // Number extracted from register name.

  // Look for the register in the set of prefixed register names.
  // Each register name starts with a prefix and is followed by a number.
  // The prefix can be 1 or 2 characters and the number is offset from the
  // start of the range type ("s" for saved, "t" for temp, etc.)
  for (size_t i = 0; prefixed_reg_names[i].prefix != NULL; i++) {
    struct PrefixedReg* reg = &prefixed_reg_names[i];
    if (strncmp(reg->prefix, reg_name->value, reg->prefix_length) == 0) {
      if (last_prefix_length != reg->prefix_length) {
        // Extract register number only if the prefix length changed.
        num = ExtractRegNumber(reg_name, reg->prefix_length);
        last_prefix_length = reg->prefix_length;
      }

      // Get length of register range.
      int range_length = reg->range_end - reg->range_start + 1;

      // Say the register name is s3: therefore prefix = "s" and num = 3
      // The PrefixedReg entry for this is the second saved int range.
      // However, there are two ranges for this and we need to select the one
      // whose num_start is less than or equal to 3.  We also need to check that
      // 3 - 2 <= range_length so that we don't overrun the range.
      if (num >= reg->num_start && (num - reg->num_start) < range_length) {
        *reg_num = reg->range_start + num - reg->num_start;
        *reg_type = reg->type;
        return true;
      }
    }
  }
  return false;
}

static bool RegisterName(RVAssembler* assembler, int* num,
                         RVRegisterType* type) {
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    String reg_name;
    StringInit(&reg_name, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);

    bool ok = RegNumber(&reg_name, num, type);
    StringDestruct(&reg_name);
    return ok;
  }
  return false;
}

static int Register(RVAssembler* assembler, RVRegisterType type_needed,
                    const char* type_name) {
  int num;
  RVRegisterType type;
  if (!RegisterName(assembler, &num, &type)) {
    AssemblerError(&ASM, "Expected %s register name", type_name);
    return 0;
  }

  if (type != type_needed) {
    const char* reg_type = "integer";
    if (type == kRVRegTypeFloat) {
      reg_type = "float";
    } else if (type == kRVRegTypeVector) {
      reg_type = "vector";
    }
    AssemblerError(&ASM, "Invalid register type; got %s expected %s", reg_type,
                   type_name);
    return 0;
  }
  return num;
}

// An optional register, returning -1 if there was no register specified.
static int OptionalRegister(RVAssembler* assembler) {
  int num;
  RVRegisterType type;
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    String reg_name;
    StringInit(&reg_name, ASM.lex.spelling.value);

    bool ok = RegNumber(&reg_name, &num, &type);
    if (ok) {
      // A register is present, advance token.
      LexNextToken(&ASM.lex);
    }
    StringDestruct(&reg_name);
    return ok ? num : -1;
  }
  return -1;
}

static bool ParseRegisterTriple(RVAssembler* assembler,
                                RVRegisterType type_needed,
                                const char* type_name, int* regs) {
  regs[0] = Register(assembler, type_needed, type_name);
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return false;
  }
  regs[1] = Register(assembler, type_needed, type_name);
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return false;
  }
  regs[2] = Register(assembler, type_needed, type_name);
  return true;
}

static bool ParseRegisterPair(RVAssembler* assembler,
                              RVRegisterType type_needed, const char* type_name,
                              int* regs) {
  regs[0] = Register(assembler, type_needed, type_name);
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return false;
  }
  regs[1] = Register(assembler, type_needed, type_name);
  return true;
}

static int32_t RTypeInstruction(int opcode, int rd, int rs1, int rs2,
                                int funct3, int funct7) {
  return funct7 << 25 | rs2 << 20 | rs1 << 15 | funct3 << 12 | rd << 7 | opcode;
}

static void AssembleAtomic(RVAssembler* assembler, int funct5, int width,
                           bool aq, bool rl, bool load_reserved) {
  int rd = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  int rs2 = 0;
  if (!load_reserved) {
    rs2 = Register(assembler, kRVRegTypeInt, "integer");
    if (!LexMatch(&ASM.lex, TOK(comma))) {
      AssemblerError(&ASM, "Missing comma");
      return;
    }
  }
  if (!LexMatch(&ASM.lex, TOK(lparen))) {
    AssemblerError(&ASM, "Expected (address register)");
    return;
  }
  int rs1 = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(rparen))) {
    AssemblerError(&ASM, "Missing close paren");
    return;
  }
  int funct7 = (funct5 << 2) | (aq ? 2 : 0) | (rl ? 1 : 0);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      RTypeInstruction(RV_OPCODE(amo), rd, rs1, rs2, width, funct7));
}

#define ASSEMBLE_ATOMIC_LR(name, width, aq, rl)                  \
  static void Assemble_##name(RVAssembler* assembler) {          \
    AssembleAtomic(assembler, 0x02, width, aq, rl, true);         \
  }
#define ASSEMBLE_ATOMIC(name, funct5, width, aq, rl)             \
  static void Assemble_##name(RVAssembler* assembler) {          \
    AssembleAtomic(assembler, funct5, width, aq, rl, false);      \
  }

ASSEMBLE_ATOMIC_LR(lr_w, 2, false, false)
ASSEMBLE_ATOMIC_LR(lr_w_aq, 2, true, false)
ASSEMBLE_ATOMIC_LR(lr_w_aqrl, 2, true, true)
ASSEMBLE_ATOMIC_LR(lr_d, 3, false, false)
ASSEMBLE_ATOMIC_LR(lr_d_aq, 3, true, false)
ASSEMBLE_ATOMIC_LR(lr_d_aqrl, 3, true, true)
ASSEMBLE_ATOMIC(sc_w, 0x03, 2, false, false)
ASSEMBLE_ATOMIC(sc_w_rl, 0x03, 2, false, true)
ASSEMBLE_ATOMIC(sc_w_aqrl, 0x03, 2, true, true)
ASSEMBLE_ATOMIC(sc_d, 0x03, 3, false, false)
ASSEMBLE_ATOMIC(sc_d_rl, 0x03, 3, false, true)
ASSEMBLE_ATOMIC(sc_d_aqrl, 0x03, 3, true, true)
ASSEMBLE_ATOMIC(amoadd_w, 0x00, 2, false, false)
ASSEMBLE_ATOMIC(amoadd_w_aq, 0x00, 2, true, false)
ASSEMBLE_ATOMIC(amoadd_w_rl, 0x00, 2, false, true)
ASSEMBLE_ATOMIC(amoadd_w_aqrl, 0x00, 2, true, true)
ASSEMBLE_ATOMIC(amoadd_d, 0x00, 3, false, false)
ASSEMBLE_ATOMIC(amoadd_d_aq, 0x00, 3, true, false)
ASSEMBLE_ATOMIC(amoadd_d_rl, 0x00, 3, false, true)
ASSEMBLE_ATOMIC(amoadd_d_aqrl, 0x00, 3, true, true)
ASSEMBLE_ATOMIC(amoswap_w, 0x01, 2, false, false)
ASSEMBLE_ATOMIC(amoswap_w_aq, 0x01, 2, true, false)
ASSEMBLE_ATOMIC(amoswap_w_rl, 0x01, 2, false, true)
ASSEMBLE_ATOMIC(amoswap_w_aqrl, 0x01, 2, true, true)
ASSEMBLE_ATOMIC(amoswap_d, 0x01, 3, false, false)
ASSEMBLE_ATOMIC(amoswap_d_aq, 0x01, 3, true, false)
ASSEMBLE_ATOMIC(amoswap_d_rl, 0x01, 3, false, true)
ASSEMBLE_ATOMIC(amoswap_d_aqrl, 0x01, 3, true, true)

#undef ASSEMBLE_ATOMIC
#undef ASSEMBLE_ATOMIC_LR

static int32_t ITypeInstruction(int opcode, int rd, int rs1, int funct3,
                                int immed) {
  return immed << 20 | rs1 << 15 | funct3 << 12 | rd << 7 | opcode;
}

static int32_t STypeInstruction(int opcode, int rs1, int rs2, int funct3,
                                int immed) {
  return (immed >> 5) << 25 | rs2 << 20 | rs1 << 15 | funct3 << 12 |
         (immed & 0x1f) << 7 | opcode;
}

static int32_t UTypeInstruction(int opcode, int rd, int immed) {
  return immed << 12 | rd << 7 | opcode;
}

static int32_t BTypeInstruction(int opcode, int rs1, int rs2, int funct3,
                                int immed) {
  return ((immed >> 12) & 1) << 31 |                  // imm[12]
         ((immed >> 5) & 0x3f) << 25 |                // imm[10:5]
         rs2 << 20 |                                  // rs2
         rs1 << 15 |                                  // rs1
         funct3 << 12 | ((immed >> 1) & 0x0f) << 8 |  // imm[4:1]
         ((immed >> 11) & 1) << 7 |                   // imm[11]
         opcode;                                      // opcode
}

static int32_t JTypeInstruction(int opcode, int rd, int immed) {
  return ((immed >> 20) & 1) << 31 |     // imm[20]
         ((immed >> 1) & 0x3ff) << 21 |  // imm[10:1]
         ((immed >> 11) & 1) << 20 |     // imm[11]
         ((immed >> 12) & 0xff) << 12 |  // imm[19:12]
         rd << 7 |                       // rd
         opcode;                         // opcode
}

static AssemblerSymbol* GetOrCreateSymbol(RVAssembler* assembler,
                                          const char* symbol_name) {
  AssemblerSymbol* sym = AssemblerFindSymbol(&ASM, symbol_name);
  if (sym == NULL) {
    sym = NewAssemblerSymbol(symbol_name, ASMO.current_section, SYM_TYPE(func),
                             SYM_BIND(local), 0);
    AssemblerInsertSymbol(&ASM, sym);
  }
  return sym;
}

// Assemble a load immediate into a register.
// If the immediate is constant and positive:
//   Look for first 1 bit from high to low.
//   a. less than or equal to 12 bits:
//      addi reg, x0, imm
//   b. more than 12 bits and less than or equal to 32 bits:
//      lui reg, imm[31:12]
//      addi reg, reg, imm[11:0]
//   c. more than 32 bits (uses x6 as a temporary):
//      li x6, imm[63:32]
//      slli x6, x6, 32
//      li reg, imm[31:0]
//      or reg, reg, x6
//
// It the immediate is constant and negative:
//   Look for first 0 bit from high to low.
//   Use same sequences as for positive.
//
// If the immediate is a symbol:
//   Output relocation R_RISCV_HI20
//     auipc reg, 0
//   Output reloation R_RISCV_LO12_I
//     addi reg, reg, 0

static void AssembleLoadImmediateConstant(RVAssembler* assembler, int reg,
                                          int64_t immed) {
  int bit_width = 0;
  uint64_t value = (uint64_t)immed;
  if (immed < 0) {
    // Look for first 0 bit
    for (int i = 63; i >= 0; i--) {
      if ((value & (1ULL << i)) == 0) {
        bit_width = i + 1;
        break;
      }
    }
  } else {
    // Look for first 1 bit
    for (int i = 63; i >= 0; i--) {
      if ((value & (1ULL << i)) != 0) {
        bit_width = i + 1;
        break;
      }
    }
  }
  // printf("LoadImmediate %" PRId64 ", bit width: %d\n", immed, bit_width);
  if (bit_width < 12) {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(RV_OPCODE(op_imm), reg, 0, RV_F3(addi), (int)immed));

  } else if ((immed >= 0 && bit_width < 31) ||
             (immed < 0 && bit_width <= 32)) {
    int64_t hi20 = (immed + 0x800) >> 12;
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      UTypeInstruction(RV_OPCODE(lui), reg, (int)hi20));
    if ((immed & 0xfff) != 0) {
      AssemblerEmitWord(&ASM, ASMO.current_section,
                        ITypeInstruction(RV_OPCODE(op_imm), reg, reg, RV_F3(addi),
                                       (int)immed & 0xfff));
    }
  } else {
    int top_group = 63 / 11;
    while (top_group > 0 && ((value >> (top_group * 11)) & 0x7ff) == 0) {
      top_group--;
    }
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(RV_OPCODE(op_imm), reg, 0, RV_F3(addi),
                         (int)((value >> (top_group * 11)) & 0x7ff)));
    for (int group = top_group - 1; group >= 0; group--) {
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          ITypeInstruction(RV_OPCODE(op_imm), reg, reg, RV_F3(slli), 11));
      int chunk = (int)((value >> (group * 11)) & 0x7ff);
      if (chunk != 0) {
        AssemblerEmitWord(&ASM, ASMO.current_section,
                          ITypeInstruction(RV_OPCODE(op_imm), reg, reg,
                                           RV_F3(ori), chunk));
      }
    }
  }
}

static COMPILER_UNUSED bool AssemblerFunction(RVAssembler* assembler, String* func,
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

static void AssembleALUReg(RVAssembler* assembler, int opcode, int funct3,
                           int funct7, int* regs) {
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      RTypeInstruction(opcode, regs[0], regs[1], regs[2], funct3, funct7));
}

static void AssembleALUImm(RVAssembler* assembler, int opcode, int funct3,
                           int immed, int* regs) {
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    ITypeInstruction(opcode, regs[0], regs[1], funct3, immed));
}

// Loads and stores have a 12 bit signed offset.  So the offset must
// be in the range. -2048..2047.
static void CheckLoadStoreOffset(RVAssembler* assembler, int offset) {
  bool offset_ok = true;
  if (offset < 0) {
    offset_ok = offset >= -2048;
  } else {
    offset_ok = offset < 2048;
  }
  if (!offset_ok) {
    AssemblerError(&assembler->base, "Invalid load/store offset %d", offset);
  }
}

// Load or store with a constant offset.
static void AssembleLoadStore(RVAssembler* assembler, bool isload, int funct3,
                              int offset, int* regs) {
  CheckLoadStoreOffset(assembler, offset);
  if (isload) {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(RV_OPCODE(load), regs[0], regs[1], funct3, offset));
  } else {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        STypeInstruction(RV_OPCODE(store), regs[1], regs[0], funct3, offset));
  }
}

// Load or store with a symbol.  A LO12 relocation will be inserted.  The
// load/store opcodes are passed in so this serves both the integer
// (load/store) and floating-point (load_fp/store_fp) forms.
static void AssembleLoadStoreSymbolOp(RVAssembler* assembler, bool isload,
                                      int load_opcode, int store_opcode,
                                      int funct3, String* symbol,
                                      String* asmfunc, int* regs) {
  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol->value);

  int reloc_type;
  bool pcrel = StringEqual(asmfunc, "pcrel_lo");
  if (isload) {
    reloc_type = pcrel ? R_RISCV_PCREL_LO12_I : R_RISCV_LO12_I;
  } else {
    reloc_type = pcrel ? R_RISCV_PCREL_LO12_S : R_RISCV_LO12_S;
  }
  AssemblerRelocation* reloc =
      NewAssemblerRelocation(sym, reloc_type, ASMO.current_section,
                             (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerAddRelocation(&ASM, reloc);

  if (isload) {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(load_opcode, regs[0], regs[1], funct3, 0));
  } else {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        STypeInstruction(store_opcode, regs[1], regs[0], funct3, 0));
  }
}

static void AssembleLoadStoreSymbol(RVAssembler* assembler, bool isload,
                                    int funct3, String* symbol, String* asmfunc,
                                    int* regs) {
  AssembleLoadStoreSymbolOp(assembler, isload, RV_OPCODE(load),
                            RV_OPCODE(store), funct3, symbol, asmfunc, regs);
}

#define ASSEMBLE_INT_ALU_REG(inst)                                        \
  static void Assemble_##inst(RVAssembler* assembler) {                   \
    int regs[3];                                                          \
    if (ParseRegisterTriple(assembler, kRVRegTypeInt, "integer", regs)) { \
      AssembleALUReg(assembler, RV_OPCODE(op), RV_F3(inst), RV_F7(inst),  \
                     regs);                                               \
    }                                                                     \
  }

#define ASSEMBLE_INT_ALU_REG_32(inst)                                        \
  static void Assemble_##inst(RVAssembler* assembler) {                      \
    int regs[3];                                                             \
    if (ParseRegisterTriple(assembler, kRVRegTypeInt, "integer", regs)) {    \
      AssembleALUReg(assembler, RV_OPCODE(op_32), RV_F3(inst), RV_F7(inst),  \
                     regs);                                                  \
    }                                                                        \
  }

#define ASSEMBLE_INT_ALU_IMM(inst)                                          \
  static void Assemble_##inst(RVAssembler* assembler) {                     \
    int regs[2];                                                            \
    if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {     \
      if (!LexMatch(&ASM.lex, TOK(comma))) {                                \
        AssemblerError(&ASM, "Missing comma");                              \
        return;                                                             \
      }                                                                     \
      int imm = (int)AssemblerEvaluateExpression(&ASM);                     \
      AssembleALUImm(assembler, RV_OPCODE(op_imm), RV_F3(inst), imm, regs); \
    }                                                                       \
  }

// This is the R64 shift immediates with a 6 bit shift amount.
#define ASSEMBLE_INT_SHIFT_IMM(inst)                                         \
  static void Assemble_##inst(RVAssembler* assembler) {                      \
    int regs[3];                                                             \
    if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {      \
      if (!LexMatch(&ASM.lex, TOK(comma))) {                                 \
        AssemblerError(&ASM, "Missing comma");                               \
        return;                                                              \
      }                                                                      \
      int imm = (int)AssemblerEvaluateExpression(&ASM);                      \
      imm &= 0x3f;                                                           \
      regs[2] = imm;                                                         \
      AssembleALUReg(assembler, RV_OPCODE(op_imm), RV_F3(inst), RV_F7(inst), \
                     regs);                                                  \
    }                                                                        \
  }

#define ASSEMBLE_INT_SHIFT_IMM_32(inst)                                             \
  static void Assemble_##inst(RVAssembler* assembler) {                             \
    int regs[3];                                                                    \
    if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {             \
      if (!LexMatch(&ASM.lex, TOK(comma))) {                                        \
        AssemblerError(&ASM, "Missing comma");                                      \
        return;                                                                     \
      }                                                                             \
      int imm = (int)AssemblerEvaluateExpression(&ASM);                             \
      imm &= 0x1f;                                                                  \
      regs[2] = imm;                                                                \
      AssembleALUReg(assembler, RV_OPCODE(op_imm_32), RV_F3(inst), RV_F7(inst),     \
                     regs);                                                         \
    }                                                                               \
  }

// Assemble a load or store instruction.
static void AssembleLoadStoreInstruction(RVAssembler* assembler, bool isload,
                                         int funct3) {
  int regs[2];
  regs[0] = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (LexMatch(&ASM.lex, TOK(percent))) {
    String func;
    StringInit(&func, "");
    String symbol_name;
    StringInit(&symbol_name, "");
    bool ok = AssemblerFunction(assembler, &func, &symbol_name);
    if (!ok) {
      goto error;
    }
    if (!StringEqual(&func, "lo") && !StringEqual(&func, "pcrel_lo")) {
      AssemblerError(&ASM,
                     "Bad assembler function %%%s() for load/store instruction",
                     func.value);
      goto error;
    }
    if (!LexMatch(&ASM.lex, TOK(lparen))) {
      AssemblerError(&ASM, "Expected offset(reg) for load/store");
      goto error;
    }
    regs[1] = Register(assembler, kRVRegTypeInt, "integer");
    if (!LexMatch(&ASM.lex, TOK(rparen))) {
      AssemblerError(&ASM, "Missing close paren");
      goto error;
    }
    AssembleLoadStoreSymbol(assembler, isload, funct3, &symbol_name, &func,
                            regs);

  error:
    StringDestruct(&func);
    StringDestruct(&symbol_name);
  } else {
    int offset = (int)AssemblerEvaluateExpression(&ASM);
    if (!LexMatch(&ASM.lex, TOK(lparen))) {
      AssemblerError(&ASM, "Expected offset(reg) for load/store");
      return;
    }
    regs[1] = Register(assembler, kRVRegTypeInt, "integer");
    if (!LexMatch(&ASM.lex, TOK(rparen))) {
      AssemblerError(&ASM, "Missing close paren");
      return;
    }
    AssembleLoadStore(assembler, isload, funct3, offset, regs);
  }
}

#define ASSEMBLE_INT_LOAD_STORE(inst, isload)                     \
  static void Assemble_##inst(RVAssembler* assembler) {           \
    AssembleLoadStoreInstruction(assembler, isload, RV_F3(inst)); \
  }

#define UNDEFINED_INST(m)                                     \
  static void Assemble_##m(RVAssembler* assembler) {          \
    AssemblerError(&ASM, "Unimplemented instruction %s", #m); \
  }

static void Assemble_mv(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    AssembleALUImm(assembler, RV_OPCODE(op_imm), RV_F3(addi), 0, regs);
  }
}

// Assembled as fsgnj.s rd, rs, rs
static void Assemble_fmv_s(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeFloat, "float", regs)) {
    regs[2] = regs[1];
    AssembleALUReg(assembler, RV_OPCODE(op_fp), RV_F3(fsgnj_s), RV_F7(fsgnj_s),
                   regs);
  }
}

// Assembled as fsgnj.d rd, rs, rs
static void Assemble_fmv_d(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeFloat, "float", regs)) {
    regs[2] = regs[1];
    AssembleALUReg(assembler, RV_OPCODE(op_fp), RV_F3(fsgnj_d), RV_F7(fsgnj_d),
                   regs);
  }
}

static void Assemble_ret(RVAssembler* assembler) {
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    ITypeInstruction(RV_OPCODE(jalr), 0, 1, RV_F3(jalr), 0));
}

static void AssembleJType(RVAssembler* assembler, int opcode, int reg,
                          String* symbol_name, int reloc_type) {
  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name->value);

  AssemblerRelocation* reloc =
      NewAssemblerRelocation(sym, reloc_type, ASMO.current_section,
                             (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerAddRelocation(&ASM, reloc);

  AssemblerEmitWord(&ASM, ASMO.current_section,
                    JTypeInstruction(opcode, reg, 0));
}

static void AssembleUType(RVAssembler* assembler, int opcode, int reg,
                          String* symbol_name, int rel_reloc_type, int pic_reloc_type) {
  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name->value);

  int reloc_type = rel_reloc_type;
  if (assembler->base.object.pic &&
      (sym->binding == SYM_BIND(global) || sym->binding == SYM_BIND(weak))) {
    reloc_type = pic_reloc_type;
  }
  AssemblerRelocation* reloc =
      NewAssemblerRelocation(sym, reloc_type, ASMO.current_section,
                             (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerAddRelocation(&ASM, reloc);

  AssemblerEmitWord(&ASM, ASMO.current_section,
                    UTypeInstruction(opcode, reg, 0));
}

static void Assemble_lui(RVAssembler* assembler) {
  int reg = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  String symbol_name;
  StringInit(&symbol_name, "");
  if (LexMatch(&ASM.lex, TOK(percent))) {
    // Assembler function.
    String func;
    StringInit(&func, "");
    bool ok = AssemblerFunction(assembler, &func, &symbol_name);
    if (!ok) {
      StringDestruct(&func);
      return;
    }
    if (!StringEqual(&func, "hi")) {
      AssemblerError(&ASM, "Bad assembler function %%%s() for lui instruction",
                     func.value);
      StringDestruct(&func);
      return;
    }
    StringDestruct(&func);
    AssembleUType(assembler, RV_OPCODE(lui), reg, &symbol_name, R_RISCV_HI20, R_RISCV_GOT_HI20);
  }
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    StringSet(&symbol_name, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);
    AssembleUType(assembler, RV_OPCODE(lui), reg, &symbol_name, R_RISCV_HI20, R_RISCV_GOT_HI20);
  } else {
    // Expression.
    int64_t value = AssemblerEvaluateExpression(&ASM);
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      UTypeInstruction(RV_OPCODE(lui), reg, (int32_t)value));
  }
}

static void Assemble_auipc(RVAssembler* assembler) {
  int reg = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  String symbol_name;
  StringInit(&symbol_name, "");
  if (LexMatch(&ASM.lex, TOK(percent))) {
    // Assembler function.
    String func;
    StringInit(&func, "");
    bool ok = AssemblerFunction(assembler, &func, &symbol_name);
    if (!ok) {
      StringDestruct(&func);
      return;
    }
    if (!StringEqual(&func, "pcrel_hi")) {
      AssemblerError(&ASM,
                     "Bad assembler function %%%s() for auipc instruction",
                     func.value);
      StringDestruct(&func);
      return;
    }
    StringDestruct(&func);
  } else {
    if (LexLookingAt(&ASM.lex, TOK(identifier))) {
      StringSet(&symbol_name, ASM.lex.spelling.value);
      LexNextToken(&ASM.lex);
    } else {
      int64_t value = AssemblerEvaluateExpression(&ASM);
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          UTypeInstruction(RV_OPCODE(auipc), reg, (int32_t)value));
      return;
    }
  }

  AssembleUType(assembler, RV_OPCODE(auipc), reg, &symbol_name,
                R_RISCV_PCREL_HI20, R_RISCV_GOT_HI20);
}

static void Assemble_jal(RVAssembler* assembler) {
  // The assembler should allow:
  // jal offset   -> jal x1, offset
  int reg = OptionalRegister(assembler);
  if (reg == -1) {
    reg = 1;  // x1.
  } else {
    if (!LexMatch(&ASM.lex, TOK(comma))) {
      AssemblerError(&ASM, "Missing comma");
      return;
    }
  }
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Missing symbol for jal instruction");
    return;
  }
  String symbol_name;
  StringInit(&symbol_name, ASM.lex.spelling.value);
  LexNextToken(&ASM.lex);

  // TODO: what relocation?
  AssembleJType(assembler, RV_OPCODE(jal), reg, &symbol_name, R_RISCV_NONE);
  StringDestruct(&symbol_name);
}

static void Assemble_j(RVAssembler* assembler) {
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Missing symbol for j instruction");
    return;
  }
  String symbol_name;
  StringInit(&symbol_name, ASM.lex.spelling.value);
  LexNextToken(&ASM.lex);

  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name.value);
  if (sym->is_label && sym->binding == SYM_BIND(local) && sym->defined) {
    // j offset   -> jal x0, offset
    int64_t addr = sym->value;
    int32_t offset = (int32_t)(addr - AssemblerCurrentAddress(&ASM));
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      JTypeInstruction(RV_OPCODE(jal), 0, offset));
  } else {
    // j symbol.
    // For PIC we use a R_RISCV_CALL_PLT and generate the auipc and jalr
    // For non-PIC we generate a R_RISCV_JAL relocation and a jal instruction.
    // R_RISCV_JAL relocation.
    int reloc_type = R_RISCV_JAL;
    if ((sym->binding == SYM_BIND(global) || sym->binding == SYM_BIND(weak)) &&
        assembler->base.object.pic) {
      reloc_type = R_RISCV_CALL_PLT;
    }
    AssemblerRelocation* reloc = NewAssemblerRelocation(
        sym, reloc_type,
        ASMO.current_section, (int32_t)AssemblerCurrentAddress(&ASM), 0);
    AssemblerAddRelocation(&ASM, reloc);
    if (reloc_type == R_RISCV_CALL_PLT) {
      // The general instruction sequence for a jump is:
      // auipc t0, %hi(addr)
      // jalr x0, t0, %lo(addr)(ra)
      //
      // But if the address is within range of a jal instruction immediate
      // the linker can relax the instrucitons to a jal and a nop:
      // jal t0, addr
      AssemblerEmitWord(&ASM, ASMO.current_section,
                        UTypeInstruction(RV_OPCODE(auipc), RV_INT_TEMP_START_1, 0));
      AssemblerEmitWord(&ASM, ASMO.current_section,
                        ITypeInstruction(RV_OPCODE(jalr), 0, RV_INT_TEMP_START_1,
                                         RV_F3(jalr), 0));
    } else {
      // Non-PIC.
      AssemblerEmitWord(&ASM, ASMO.current_section,
                      JTypeInstruction(RV_OPCODE(jal), 0, 0));
    }
  }
  StringDestruct(&symbol_name);
}

static void Assemble_jr(RVAssembler* assembler) {
  int reg = Register(assembler,  kRVRegTypeInt, "integer");
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    ITypeInstruction(RV_OPCODE(jalr), 0, reg,
                                     RV_F3(jalr), 0));
}

static void Assemble_call(RVAssembler* assembler) {
  // call offset   -> auipc ra, offset[31:21]
  //                  jalr ra, ra, offset[11:0]
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Missing symbol for call instruction");
    return;
  }
  String symbol_name;
  StringInit(&symbol_name, ASM.lex.spelling.value);
  LexNextToken(&ASM.lex);

  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name.value);

  // Call relocation: this is a macro relocation that acts on two instructions
  // put the destination address in a register and use a jalr instruction to
  // jump to it, saving the return address.
  // Use a PLT relocation for interposable PIC calls.
  int reloc_type = R_RISCV_CALL;
  if ((sym->binding == SYM_BIND(global) || sym->binding == SYM_BIND(weak)) &&
      assembler->base.object.pic) {
    reloc_type = R_RISCV_CALL_PLT;
  }
  AssemblerRelocation* reloc = NewAssemblerRelocation(
      sym, reloc_type,
      ASMO.current_section, (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerAddRelocation(&ASM, reloc);

  // Call is followed by R_RISC_V_RELAX relocation to allow the linker to
  // relax the call instruction sequence to a jal instruction if the
  // address is within range.
  reloc = NewAssemblerRelocation(sym, R_RISCV_RELAX, ASMO.current_section,
                                 (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerAddRelocation(&ASM, reloc);

  // The general instruction sequence for a call is:
  // auipc ra, %hi(addr)
  // jalr ra, ra, %lo(addr)(ra)
  //
  // But if the address is within range of a jal instruction immediate
  // the linker can relax the instrucitons to a jal and a nop:
  // jal ra, addr
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    UTypeInstruction(RV_OPCODE(auipc), RV_RET_REG, 0));
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    ITypeInstruction(RV_OPCODE(jalr), RV_RET_REG, RV_RET_REG,
                                     RV_F3(jalr), 0));
  StringDestruct(&symbol_name);
}

static void Assemble_jalr(RVAssembler* assembler) {
  int regs[2];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    if (!LexMatch(&ASM.lex, TOK(comma))) {
      AssemblerError(&ASM, "Missing comma");
      return;
    }
    int64_t immed = AssemblerEvaluateExpression(&ASM);
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      ITypeInstruction(RV_OPCODE(jalr), regs[0], regs[1],
                                       RV_F3(jalr), (int32_t)immed));
  }
}

static void AssembleConditionalBranch(RVAssembler* assembler, int funct3) {
  int regs[2];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    if (!LexMatch(&ASM.lex, TOK(comma))) {
      AssemblerError(&ASM, "Missing comma");
      return;
    }
    int64_t addr = AssemblerEvaluateExpression(&ASM);
    int32_t offset = (int32_t)(addr - AssemblerCurrentAddress(&ASM));
    if (offset >= -4096 && offset <= 4094) {
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          BTypeInstruction(RV_OPCODE(branch), regs[0], regs[1], funct3,
                           offset));
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          ITypeInstruction(RV_OPCODE(op_imm), 0, 0, RV_F3(addi), 0));
    } else {
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          BTypeInstruction(RV_OPCODE(branch), regs[0], regs[1], funct3 ^ 1,
                           8));
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          JTypeInstruction(RV_OPCODE(jal), 0, offset - 4));
    }
  }
}

#define ASSEMBLE_CONDITIONAL_BRANCH(inst)               \
  static void Assemble_##inst(RVAssembler* assembler) { \
    AssembleConditionalBranch(assembler, RV_F3(inst));  \
  }

ASSEMBLE_CONDITIONAL_BRANCH(beq);
ASSEMBLE_CONDITIONAL_BRANCH(bne);
ASSEMBLE_CONDITIONAL_BRANCH(blt);
ASSEMBLE_CONDITIONAL_BRANCH(bge);
ASSEMBLE_CONDITIONAL_BRANCH(bltu);
ASSEMBLE_CONDITIONAL_BRANCH(bgeu);

#undef ASSEMBLE_CONDITIONAL_BRANCH

ASSEMBLE_INT_LOAD_STORE(lb, true);
ASSEMBLE_INT_LOAD_STORE(lh, true);
ASSEMBLE_INT_LOAD_STORE(lw, true);
ASSEMBLE_INT_LOAD_STORE(lbu, true);
ASSEMBLE_INT_LOAD_STORE(lhu, true);
ASSEMBLE_INT_LOAD_STORE(sb, false);
ASSEMBLE_INT_LOAD_STORE(sh, false);
ASSEMBLE_INT_LOAD_STORE(sw, false);

ASSEMBLE_INT_ALU_IMM(addi);
ASSEMBLE_INT_ALU_IMM(slti);
ASSEMBLE_INT_ALU_IMM(sltiu);
ASSEMBLE_INT_ALU_IMM(xori);
ASSEMBLE_INT_ALU_IMM(ori);
ASSEMBLE_INT_ALU_IMM(andi);

ASSEMBLE_INT_SHIFT_IMM(slli);
ASSEMBLE_INT_SHIFT_IMM(srli);
ASSEMBLE_INT_SHIFT_IMM(srai);

ASSEMBLE_INT_ALU_REG(add);
ASSEMBLE_INT_ALU_REG(sub);
ASSEMBLE_INT_ALU_REG(sll);
ASSEMBLE_INT_ALU_REG(slt);
ASSEMBLE_INT_ALU_REG(sltu);
ASSEMBLE_INT_ALU_REG(xor);
ASSEMBLE_INT_ALU_REG(srl);
ASSEMBLE_INT_ALU_REG(sra);
ASSEMBLE_INT_ALU_REG(or);
ASSEMBLE_INT_ALU_REG(and);

static void Assemble_fence(RVAssembler* assembler) {
  AssemblerEmitWord(&ASM, ASMO.current_section, 0x0ff0000f);
}

static void Assemble_fence_i(RVAssembler* assembler) {
  AssemblerEmitWord(&ASM, ASMO.current_section, 0x0000100f);
}

static void Assemble_ecall(RVAssembler* assembler) {
  AssemblerEmitWord(&ASM, ASMO.current_section, RV_OPCODE(system));
}

static void Assemble_ebreak(RVAssembler* assembler) {
  AssemblerEmitWord(&ASM, ASMO.current_section, RV_OPCODE(system) | (1 << 20));
}

UNDEFINED_INST(csrrw);
UNDEFINED_INST(csrrs);
UNDEFINED_INST(csrrc);
UNDEFINED_INST(csrrwi);
UNDEFINED_INST(csrrsi);
UNDEFINED_INST(csrrci);

// RV64I instructions.
ASSEMBLE_INT_LOAD_STORE(lwu, true);
ASSEMBLE_INT_LOAD_STORE(ld, true);
ASSEMBLE_INT_LOAD_STORE(sd, false);
ASSEMBLE_INT_ALU_IMM(addiw);
ASSEMBLE_INT_SHIFT_IMM_32(slliw);
ASSEMBLE_INT_SHIFT_IMM_32(srliw);
ASSEMBLE_INT_SHIFT_IMM_32(sraiw);
ASSEMBLE_INT_ALU_REG_32(addw);
ASSEMBLE_INT_ALU_REG_32(subw);
ASSEMBLE_INT_ALU_REG_32(sllw);
ASSEMBLE_INT_ALU_REG_32(srlw);
ASSEMBLE_INT_ALU_REG_32(sraw);

// RV32M instructions.
ASSEMBLE_INT_ALU_REG(mul);
ASSEMBLE_INT_ALU_REG(mulh);
ASSEMBLE_INT_ALU_REG(mulhsu);
ASSEMBLE_INT_ALU_REG(mulhu);
ASSEMBLE_INT_ALU_REG(div);
ASSEMBLE_INT_ALU_REG(divu);
ASSEMBLE_INT_ALU_REG(rem);
ASSEMBLE_INT_ALU_REG(remu);

// RV64M instructions.
ASSEMBLE_INT_ALU_REG_32(mulw);
ASSEMBLE_INT_ALU_REG_32(divw);
ASSEMBLE_INT_ALU_REG_32(divuw);
ASSEMBLE_INT_ALU_REG_32(remw);
ASSEMBLE_INT_ALU_REG_32(remuw);

static void AssembleFpLoadStore(RVAssembler* assembler, bool isload, int funct3,
                                int offset, int* regs) {
  if (isload) {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(RV_OPCODE(load_fp), regs[0], regs[1], funct3, offset));
  } else {
    AssemblerEmitWord(&ASM, ASMO.current_section,
                      STypeInstruction(RV_OPCODE(store_fp), regs[1], regs[0],
                                       funct3, offset));
  }
}

// Floating-point load/store.  Like the integer form, the offset may be a
// %lo()/%pcrel_lo() relocation referencing the paired auipc, e.g.
//   fld ft0, %pcrel_lo(.label)(t0)
static void AssembleFpLoadStoreInstruction(RVAssembler* assembler, bool isload,
                                           int funct3) {
  int regs[2];
  regs[0] = Register(assembler, kRVRegTypeFloat, "float");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (LexMatch(&ASM.lex, TOK(percent))) {
    String func;
    StringInit(&func, "");
    String symbol_name;
    StringInit(&symbol_name, "");
    bool ok = AssemblerFunction(assembler, &func, &symbol_name);
    if (!ok) {
      goto error;
    }
    if (!StringEqual(&func, "lo") && !StringEqual(&func, "pcrel_lo")) {
      AssemblerError(&ASM,
                     "Bad assembler function %%%s() for load/store instruction",
                     func.value);
      goto error;
    }
    if (!LexMatch(&ASM.lex, TOK(lparen))) {
      AssemblerError(&ASM, "Expected offset(reg) for load/store");
      goto error;
    }
    regs[1] = Register(assembler, kRVRegTypeInt, "integer");
    if (!LexMatch(&ASM.lex, TOK(rparen))) {
      AssemblerError(&ASM, "Missing close paren");
      goto error;
    }
    AssembleLoadStoreSymbolOp(assembler, isload, RV_OPCODE(load_fp),
                              RV_OPCODE(store_fp), funct3, &symbol_name, &func,
                              regs);
  error:
    StringDestruct(&func);
    StringDestruct(&symbol_name);
  } else {
    int offset = (int)AssemblerEvaluateExpression(&ASM);
    if (!LexMatch(&ASM.lex, TOK(lparen))) {
      AssemblerError(&ASM, "Expected offset(reg) for load/store");
      return;
    }
    regs[1] = Register(assembler, kRVRegTypeInt, "integer");
    if (!LexMatch(&ASM.lex, TOK(rparen))) {
      AssemblerError(&ASM, "Missing close paren");
      return;
    }
    AssembleFpLoadStore(assembler, isload, funct3, offset, regs);
  }
}

#define ASSEMBLE_FP_LOAD_STORE(inst, isload)                       \
  static void Assemble_##inst(RVAssembler* assembler) {            \
    AssembleFpLoadStoreInstruction(assembler, isload, RV_F3(inst)); \
  }

// Floating point rounding modes.
static struct {
  const char* name;
  int value;
} rounding_modes[] = {
    {"rne", 0}, {"rtz", 1}, {"rdn", 2}, {"rup", 3},
    {"rmm", 4}, {"dyn", 7}, {NULL, 0},
};

static int RoundingMode(RVAssembler* assembler, const char* v) {
  for (int i = 0; rounding_modes[i].name != NULL; i++) {
    if (strcmp(v, rounding_modes[i].name) == 0) {
      return rounding_modes[i].value;
    }
  }
  AssemblerError(&ASM, "Invalid floating point rounding mode: %s", v);
  return 0;
}

#define ASSEMBLE_FP_ALU_REG(inst)                                         \
  static void Assemble_##inst(RVAssembler* assembler) {                   \
    int regs[3];                                                          \
    if (ParseRegisterTriple(assembler, kRVRegTypeFloat, "float", regs)) { \
      int rm = 0;                                                         \
      if (LexMatch(&ASM.lex, TOK(comma))) {                               \
        if (LexMatch(&ASM.lex, TOK(identifier))) {                        \
          rm = RoundingMode(assembler, ASM.lex.spelling.value);           \
          LexNextToken(&ASM.lex);                                         \
        }                                                                 \
      }                                                                   \
      AssembleALUReg(assembler, RV_OPCODE(op_fp), rm, RV_F7(inst), regs); \
    }                                                                     \
  }

#define ASSEMBLE_FP_ALU_F3(inst)                                            \
  static void Assemble_##inst(RVAssembler* assembler) {                     \
    int regs[3];                                                            \
    if (ParseRegisterTriple(assembler, kRVRegTypeFloat, "float", regs)) {   \
      AssembleALUReg(assembler, RV_OPCODE(op_fp), RV_F3(inst), RV_F7(inst), \
                     regs);                                                 \
    }                                                                       \
  }

#define ASSEMBLE_FP_FLOAT_TO_INT(inst)                                    \
  static void Assemble_##inst(RVAssembler* assembler) {                   \
    int regs[3];                                                          \
    regs[0] = Register(assembler, kRVRegTypeInt, "integer");              \
    if (LexMatch(&ASM.lex, TOK(comma))) {                                 \
      regs[1] = Register(assembler, kRVRegTypeFloat, "float");            \
      regs[2] = RV_FP_RS2(inst);                                          \
      int rm = 0;                                                         \
      if (LexMatch(&ASM.lex, TOK(comma))) {                               \
        if (LexMatch(&ASM.lex, TOK(identifier))) {                        \
          rm = RoundingMode(assembler, ASM.lex.spelling.value);           \
          LexNextToken(&ASM.lex);                                         \
        }                                                                 \
      }                                                                   \
      AssembleALUReg(assembler, RV_OPCODE(op_fp), rm, RV_F7(inst), regs); \
    }                                                                     \
  }

#define ASSEMBLE_FP_INT_TO_FLOAT(inst)                                    \
  static void Assemble_##inst(RVAssembler* assembler) {                   \
    int regs[3];                                                          \
    regs[0] = Register(assembler, kRVRegTypeFloat, "float");              \
    if (LexMatch(&ASM.lex, TOK(comma))) {                                 \
      regs[1] = Register(assembler, kRVRegTypeInt, "integer");            \
      regs[2] = RV_FP_RS2(inst);                                          \
      int rm = 0;                                                         \
      if (LexMatch(&ASM.lex, TOK(comma))) {                               \
        if (LexMatch(&ASM.lex, TOK(identifier))) {                        \
          rm = RoundingMode(assembler, ASM.lex.spelling.value);           \
          LexNextToken(&ASM.lex);                                         \
        }                                                                 \
      }                                                                   \
      AssembleALUReg(assembler, RV_OPCODE(op_fp), rm, RV_F7(inst), regs); \
    }                                                                     \
  }

#define ASSEMBLE_FP_FLOAT_TO_FLOAT(inst)                                  \
  static void Assemble_##inst(RVAssembler* assembler) {                   \
    int regs[3];                                                          \
    regs[0] = Register(assembler, kRVRegTypeFloat, "float");              \
    if (LexMatch(&ASM.lex, TOK(comma))) {                                 \
      regs[1] = Register(assembler, kRVRegTypeFloat, "float");            \
      regs[2] = RV_FP_RS2(inst);                                          \
      int rm = 0;                                                         \
      if (LexMatch(&ASM.lex, TOK(comma))) {                               \
        if (LexMatch(&ASM.lex, TOK(identifier))) {                        \
          rm = RoundingMode(assembler, ASM.lex.spelling.value);           \
          LexNextToken(&ASM.lex);                                         \
        }                                                                 \
      }                                                                   \
      AssembleALUReg(assembler, RV_OPCODE(op_fp), rm, RV_F7(inst), regs); \
    }                                                                     \
  }

#define ASSEMBLE_FP_INT_TO_INT(inst)                                   \
  static void Assemble_##inst(RVAssembler* assembler) {                \
    int regs[3];                                                       \
    ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs);      \
    regs[2] = RV_FP_RS2(inst);                                         \
    AssembleALUReg(assembler, RV_OPCODE(op_fp), 0, RV_F7(inst), regs); \
  }

#define ASSEMBLE_FP_CMP(inst)                                               \
  static void Assemble_##inst(RVAssembler* assembler) {                     \
    int regs[3];                                                            \
    regs[0] = Register(assembler, kRVRegTypeInt, "integer");                \
    if (LexMatch(&ASM.lex, TOK(comma))) {                                   \
      ParseRegisterPair(assembler, kRVRegTypeFloat, "float", &regs[1]);     \
      AssembleALUReg(assembler, RV_OPCODE(op_fp), RV_F3(inst), RV_F7(inst), \
                     regs);                                                 \
    }                                                                       \
  }

// RV32F instructions.
ASSEMBLE_FP_LOAD_STORE(flw, true);
ASSEMBLE_FP_LOAD_STORE(fsw, false);
UNDEFINED_INST(fmadd_s);
UNDEFINED_INST(fmsub_s);
UNDEFINED_INST(fnmsub_s);
UNDEFINED_INST(fnmadd_s);
ASSEMBLE_FP_ALU_REG(fadd_s);
ASSEMBLE_FP_ALU_REG(fsub_s);
ASSEMBLE_FP_ALU_REG(fmul_s);
ASSEMBLE_FP_ALU_REG(fdiv_s);

UNDEFINED_INST(fsqrt_s);

ASSEMBLE_FP_ALU_F3(fsgnj_s);
ASSEMBLE_FP_ALU_F3(fsgnjn_s);
ASSEMBLE_FP_ALU_F3(fsgnjx_s);
ASSEMBLE_FP_ALU_F3(fmin_s);
ASSEMBLE_FP_ALU_F3(fmax_s);
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_w_s);
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_wu_s);
ASSEMBLE_FP_INT_TO_INT(fmv_x_w);
ASSEMBLE_FP_CMP(feq_s);
ASSEMBLE_FP_CMP(flt_s);
ASSEMBLE_FP_CMP(fle_s);
UNDEFINED_INST(fclass_s);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_s_w);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_s_wu);
ASSEMBLE_FP_INT_TO_FLOAT(fmv_w_x);

// RV64F instructions.
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_l_s);
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_lu_s);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_s_l);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_s_lu);

// RV32D instructions.
ASSEMBLE_FP_LOAD_STORE(fld, true);
ASSEMBLE_FP_LOAD_STORE(fsd, false);
UNDEFINED_INST(fmadd_d);
UNDEFINED_INST(fmsub_d);
UNDEFINED_INST(fnmsub_d);
UNDEFINED_INST(fnmadd_d);
ASSEMBLE_FP_ALU_REG(fadd_d);
ASSEMBLE_FP_ALU_REG(fsub_d);
ASSEMBLE_FP_ALU_REG(fmul_d);
ASSEMBLE_FP_ALU_REG(fdiv_d);
UNDEFINED_INST(fsqrt_d);
ASSEMBLE_FP_ALU_F3(fsgnj_d);
ASSEMBLE_FP_ALU_F3(fsgnjn_d);
ASSEMBLE_FP_ALU_F3(fsgnjx_d);
ASSEMBLE_FP_ALU_F3(fmin_d);
ASSEMBLE_FP_ALU_F3(fmax_d);
ASSEMBLE_FP_FLOAT_TO_FLOAT(fcvt_s_d);
ASSEMBLE_FP_FLOAT_TO_FLOAT(fcvt_d_s);
ASSEMBLE_FP_CMP(feq_d);
ASSEMBLE_FP_CMP(flt_d);
ASSEMBLE_FP_CMP(fle_d);
UNDEFINED_INST(fclass_d);
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_w_d);
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_wu_d);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_d_w);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_d_wu);

// RV64D instructions.
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_l_d);
ASSEMBLE_FP_FLOAT_TO_INT(fcvt_lu_d);
ASSEMBLE_FP_FLOAT_TO_INT(fmv_x_d);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_d_l);
ASSEMBLE_FP_INT_TO_FLOAT(fcvt_d_lu);
ASSEMBLE_FP_INT_TO_FLOAT(fmv_d_x);

static void Assemble_nop(RVAssembler* assembler) {
  // Assemble as nop as addi x0, x0, 0.
  int regs[2] = {0,0};
  AssembleALUImm(assembler, RV_OPCODE(op_imm), RV_F3(addi), 0, regs);
}

// Assembled as xori d, s, -1
static void Assemble_not(RVAssembler* assembler) {
  int regs[2];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    AssembleALUImm(assembler, RV_OPCODE(op_imm), RV_F3(xori), -1, regs);
  }
}

// Assembled as sub d, x0, s
static void Assemble_neg(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    regs[2] = regs[1];
    regs[1] = 0;
    AssembleALUReg(assembler, RV_OPCODE(op), RV_F3(sub), RV_F7(sub), regs);
  }
}

// Assembled as fsgnjn.s rd, rs, rs
static void Assemble_fneg_s(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeFloat, "float", regs)) {
    regs[2] = regs[1];
    AssembleALUReg(assembler, RV_OPCODE(op_fp), RV_F3(fsgnjn_s), RV_F7(fsgnjn_s),
                   regs);
  }
}

// Assembled as fsgnjn.d rd, rs, rs
static void Assemble_fneg_d(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeFloat, "float", regs)) {
    regs[2] = regs[1];
    AssembleALUReg(assembler, RV_OPCODE(op_fp), RV_F3(fsgnjn_d), RV_F7(fsgnjn_d),
                   regs);
  }
}

static void Assemble_li(RVAssembler* assembler) {
  int reg = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    String symbol_name;
    StringInit(&symbol_name, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);

    AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name.value);

    //   Output relocation R_RISCV_HI20
    //     auipc reg, 0
    AssembleUType(assembler, RV_OPCODE(auipc), reg, &symbol_name, R_RISCV_HI20, R_RISCV_GOT_HI20);

    //   Output relocation R_RISCV_LO12_I
    //     addi reg, reg, 0
    AssemblerRelocation* reloc =
        NewAssemblerRelocation(sym, R_RISCV_LO12_I, ASMO.current_section,
                               (int32_t)AssemblerCurrentAddress(&ASM), 0);
    AssemblerAddRelocation(&ASM, reloc);
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(RV_OPCODE(op_imm), reg, reg, RV_F3(addi), 0));

    StringDestruct(&symbol_name);
  } else {
    int64_t value = AssemblerEvaluateExpression(&ASM);
    AssembleLoadImmediateConstant(assembler, reg, value);
  }
}

static void Assemble_la(RVAssembler* assembler) {
  int reg = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    String symbol_name;
    StringInit(&symbol_name, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);

    // Since we are using PC relative relocations we need a label before the
    // auipc instruction relocation (PCREL_HI20).  This label is referred to by
    // the LO12_I relocation.  For PIC code the first reloation is
    // R_RISCV_GOT_HI20.
    char label_name[256];
    snprintf(label_name, sizeof(label_name), ".la_label_%" PRId64 "",
             AssemblerCurrentAddress(&ASM));
    AssemblerSymbol* label = GetOrCreateSymbol(assembler, label_name);
    label->value = AssemblerCurrentAddress(&ASM);
    label->exported = true;
    label->defined = true;
    
    // Output relocation R_RISCV_PCREL_HI20 or R_RISCV_GOT_HI20
    //   auipc reg, 0
    AssembleUType(assembler, RV_OPCODE(auipc), reg, &symbol_name,
                  R_RISCV_PCREL_HI20, R_RISCV_GOT_HI20);

    AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name.value);

    if (assembler->base.object.pic &&
        (sym->binding == SYM_BIND(global) || sym->binding == SYM_BIND(weak))) {
      // Position independent, Load the address from the GOT.
      //   Output relocation R_RISCV_PCREL_LO12_I
      //     ld reg, 0(reg)
      AssemblerRelocation* reloc = NewAssemblerRelocation(
          label, R_RISCV_PCREL_LO12_I, ASMO.current_section,
          (int32_t)AssemblerCurrentAddress(&ASM), 0);
      AssemblerAddRelocation(&ASM, reloc);
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          ITypeInstruction(RV_OPCODE(load), reg, reg, RV_F3(ld), 0));
    } else {
      //   Output relocation R_RISCV_PCREL_LO12_I
      //     addi reg, reg, 0
      AssemblerRelocation* reloc = NewAssemblerRelocation(
          label, R_RISCV_PCREL_LO12_I, ASMO.current_section,
          (int32_t)AssemblerCurrentAddress(&ASM), 0);
      AssemblerAddRelocation(&ASM, reloc);
      AssemblerEmitWord(
          &ASM, ASMO.current_section,
          ITypeInstruction(RV_OPCODE(op_imm), reg, reg, RV_F3(addi), 0));
    }

    StringDestruct(&symbol_name);
  } else {
    AssemblerError(&ASM, "Expected symbol name for la instruction");
  }
}

// Load a local address (pc relative but not using GOT)
static void Assemble_lla(RVAssembler* assembler) {
  int reg = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (LexLookingAt(&ASM.lex, TOK(identifier))) {
    String symbol_name;
    StringInit(&symbol_name, ASM.lex.spelling.value);
    LexNextToken(&ASM.lex);

    // Since we are using PC relative relocations we need a label before the
    // auipc instruction relocation (PCREL_HI20).  This label is referred to by
    // the LO12_I relocation.
    char label_name[256];
    snprintf(label_name, sizeof(label_name), ".la_label_%" PRId64 "",
             AssemblerCurrentAddress(&ASM));
    AssemblerSymbol* label = GetOrCreateSymbol(assembler, label_name);
    label->value = AssemblerCurrentAddress(&ASM);
    label->exported = true;
    label->defined = true;
    
    // Output relocation R_RISCV_PCREL_HI20
    //   auipc reg, 0
    AssembleUType(assembler, RV_OPCODE(auipc), reg, &symbol_name,
                  R_RISCV_PCREL_HI20, R_RISCV_PCREL_HI20);

    //   Output relocation R_RISCV_PCREL_LO12_I
    //     addi reg, reg, 0
    AssemblerRelocation* reloc = NewAssemblerRelocation(
        label, R_RISCV_PCREL_LO12_I, ASMO.current_section,
        (int32_t)AssemblerCurrentAddress(&ASM), 0);
    AssemblerAddRelocation(&ASM, reloc);
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(RV_OPCODE(op_imm), reg, reg, RV_F3(addi), 0));
    
    StringDestruct(&symbol_name);
  } else {
    AssemblerError(&ASM, "Expected symbol name for lla instruction");
  }
}

static void Assemble_tprel(RVAssembler* assembler) {
  int rd = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected TLS symbol name");
    return;
  }
  String symbol_name;
  StringInit(&symbol_name, ASM.lex.spelling.value);
  LexNextToken(&ASM.lex);
  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name.value);

  AssemblerAddRelocation(
      &ASM, NewAssemblerRelocation(sym, R_RISCV_TPREL_HI20,
                                   ASMO.current_section,
                                   (int32_t)AssemblerCurrentAddress(&ASM), 0));
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    UTypeInstruction(RV_OPCODE(lui), rd, 0));

  AssemblerAddRelocation(
      &ASM, NewAssemblerRelocation(sym, R_RISCV_TPREL_ADD,
                                   ASMO.current_section,
                                   (int32_t)AssemblerCurrentAddress(&ASM), 0));
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      RTypeInstruction(RV_OPCODE(op), rd, rd, 4, RV_F3(add), RV_F7(add)));

  AssemblerAddRelocation(
      &ASM, NewAssemblerRelocation(sym, R_RISCV_TPREL_LO12_I,
                                   ASMO.current_section,
                                   (int32_t)AssemblerCurrentAddress(&ASM), 0));
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ITypeInstruction(RV_OPCODE(op_imm), rd, rd, RV_F3(addi), 0));
  StringDestruct(&symbol_name);
}

static void Assemble_tlsgd(RVAssembler* assembler) {
  int rd = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected TLS symbol name");
    return;
  }
  String symbol_name;
  StringInit(&symbol_name, ASM.lex.spelling.value);
  LexNextToken(&ASM.lex);
  AssemblerSymbol* sym = GetOrCreateSymbol(assembler, symbol_name.value);

  char label_name[256];
  snprintf(label_name, sizeof(label_name), ".tlsgd_label_%" PRId64 "",
           AssemblerCurrentAddress(&ASM));
  AssemblerSymbol* label = GetOrCreateSymbol(assembler, label_name);
  label->value = AssemblerCurrentAddress(&ASM);
  label->exported = true;
  label->defined = true;

  AssemblerAddRelocation(
      &ASM, NewAssemblerRelocation(sym, R_RISCV_TLS_GD_HI20,
                                   ASMO.current_section,
                                   (int32_t)AssemblerCurrentAddress(&ASM), 0));
  AssemblerEmitWord(&ASM, ASMO.current_section,
                    UTypeInstruction(RV_OPCODE(auipc), rd, 0));

  AssemblerRelocation* lo_reloc = NewAssemblerRelocation(
      label, R_RISCV_PCREL_LO12_I, ASMO.current_section,
      (int32_t)AssemblerCurrentAddress(&ASM), 0);
  AssemblerAddRelocation(&ASM, lo_reloc);
  AssemblerEmitWord(
      &ASM, ASMO.current_section,
      ITypeInstruction(RV_OPCODE(op_imm), rd, rd, RV_F3(addi), 0));
  StringDestruct(&symbol_name);
}

// Assembled as addiw rd, rs, 0
static void Assemble_sext_w(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    AssembleALUImm(assembler, RV_OPCODE(op_imm_32), RV_F3(addiw), 0, regs);
  }
}

// Assembled as sltiu rd, rs, 1
static void Assemble_seqz(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    AssembleALUImm(assembler, RV_OPCODE(op_imm), RV_F3(sltiu), 1, regs);
  }
}

// Assembled as sltu rd, x0, rs
static void Assemble_snez(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    regs[2] = regs[1];
    regs[1] = 0;
    AssembleALUReg(assembler, RV_OPCODE(op), RV_F3(sltu), RV_F7(sltu), regs);
  }
}

// Assembled as slt rd, rs, x0
static void Assemble_sltz(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    regs[2] = 0;
    AssembleALUReg(assembler, RV_OPCODE(op), RV_F3(slt), RV_F7(slt), regs);
  }
}

// Assembled as slt rd, x0, x0
static void Assemble_sgtz(RVAssembler* assembler) {
  int regs[3];
  if (ParseRegisterPair(assembler, kRVRegTypeInt, "integer", regs)) {
    regs[2] = regs[1];
    regs[1] = 0;
    AssembleALUReg(assembler, RV_OPCODE(op), RV_F3(slt), RV_F7(slt), regs);
  }
}

static void AssembleConditionalBranchZero(RVAssembler* assembler, int funct3) {
  int reg = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  int64_t addr = AssemblerEvaluateExpression(&ASM);
  int32_t offset = (int32_t)(addr - AssemblerCurrentAddress(&ASM));
  if (offset >= -4096 && offset <= 4094) {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        BTypeInstruction(RV_OPCODE(branch), reg, 0, funct3, offset));
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        ITypeInstruction(RV_OPCODE(op_imm), 0, 0, RV_F3(addi), 0));
  } else {
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        BTypeInstruction(RV_OPCODE(branch), reg, 0, funct3 ^ 1, 8));
    AssemblerEmitWord(
        &ASM, ASMO.current_section,
        JTypeInstruction(RV_OPCODE(jal), 0, offset - 4));
  }
}

#define ASSEMBLE_CONDITIONAL_BRANCH_ZERO(inst)             \
  static void Assemble_##inst(RVAssembler* assembler) {    \
    AssembleConditionalBranchZero(assembler, RV_F3(inst)); \
  }

ASSEMBLE_CONDITIONAL_BRANCH_ZERO(beqz);
ASSEMBLE_CONDITIONAL_BRANCH_ZERO(bnez);

// OP-V funct3 values.
#define RV_V_OPIVV 0
#define RV_V_OPFVV 1
#define RV_V_OPMVV 2
#define RV_V_OPIVI 3

static void AssembleVectorVV(RVAssembler* assembler, int funct3, int funct6) {
  int regs[3];
  if (!ParseRegisterTriple(assembler, kRVRegTypeVector, "vector", regs)) {
    return;
  }
  // Assembly is vd, vs2, vs1; encoding is rd=vd, rs1=vs1, rs2=vs2.
  int encoded[3] = {regs[0], regs[2], regs[1]};
  AssembleALUReg(assembler, RV_OPCODE(op_v), funct3, (funct6 << 1) | 1,
                 encoded);
}

#define ASSEMBLE_VECTOR_VV(name, funct3, funct6)                 \
  static void Assemble_##name(RVAssembler* assembler) {          \
    AssembleVectorVV(assembler, funct3, funct6);                 \
  }

ASSEMBLE_VECTOR_VV(vadd_vv, RV_V_OPIVV, 0x00)
ASSEMBLE_VECTOR_VV(vsub_vv, RV_V_OPIVV, 0x02)
ASSEMBLE_VECTOR_VV(vand_vv, RV_V_OPIVV, 0x09)
ASSEMBLE_VECTOR_VV(vor_vv, RV_V_OPIVV, 0x0a)
ASSEMBLE_VECTOR_VV(vxor_vv, RV_V_OPIVV, 0x0b)
ASSEMBLE_VECTOR_VV(vsll_vv, RV_V_OPIVV, 0x25)
ASSEMBLE_VECTOR_VV(vsrl_vv, RV_V_OPIVV, 0x28)
ASSEMBLE_VECTOR_VV(vsra_vv, RV_V_OPIVV, 0x29)
ASSEMBLE_VECTOR_VV(vmseq_vv, RV_V_OPIVV, 0x18)
ASSEMBLE_VECTOR_VV(vmsne_vv, RV_V_OPIVV, 0x19)
ASSEMBLE_VECTOR_VV(vmsltu_vv, RV_V_OPIVV, 0x1a)
ASSEMBLE_VECTOR_VV(vmslt_vv, RV_V_OPIVV, 0x1b)
ASSEMBLE_VECTOR_VV(vmsleu_vv, RV_V_OPIVV, 0x1c)
ASSEMBLE_VECTOR_VV(vmsle_vv, RV_V_OPIVV, 0x1d)
ASSEMBLE_VECTOR_VV(vmul_vv, RV_V_OPMVV, 0x25)
ASSEMBLE_VECTOR_VV(vdivu_vv, RV_V_OPMVV, 0x20)
ASSEMBLE_VECTOR_VV(vdiv_vv, RV_V_OPMVV, 0x21)
ASSEMBLE_VECTOR_VV(vremu_vv, RV_V_OPMVV, 0x22)
ASSEMBLE_VECTOR_VV(vrem_vv, RV_V_OPMVV, 0x23)
ASSEMBLE_VECTOR_VV(vfadd_vv, RV_V_OPFVV, 0x00)
ASSEMBLE_VECTOR_VV(vfsub_vv, RV_V_OPFVV, 0x02)
ASSEMBLE_VECTOR_VV(vfmul_vv, RV_V_OPFVV, 0x24)
ASSEMBLE_VECTOR_VV(vfdiv_vv, RV_V_OPFVV, 0x20)

#undef ASSEMBLE_VECTOR_VV

static void AssembleVectorLoadStore(RVAssembler* assembler, bool is_load,
                                    int width) {
  int vd_or_vs3 = Register(assembler, kRVRegTypeVector, "vector");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (!LexMatch(&ASM.lex, TOK(lparen))) {
    AssemblerError(&ASM, "Expected (rs1)");
    return;
  }
  int rs1 = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(rparen))) {
    AssemblerError(&ASM, "Missing close paren");
    return;
  }
  // Unit-stride, unmasked (vm=1), lumop/sumop=0, mew=0, nf=0.
  uint32_t inst = (1u << 25) | ((uint32_t)rs1 << 15) |
                  ((uint32_t)width << 12) | ((uint32_t)vd_or_vs3 << 7) |
                  (is_load ? RV_OPCODE(load_fp) : RV_OPCODE(store_fp));
  AssemblerEmitWord(&ASM, ASMO.current_section, (int32_t)inst);
}

#define ASSEMBLE_VLE(name, width)                                 \
  static void Assemble_##name(RVAssembler* assembler) {           \
    AssembleVectorLoadStore(assembler, true, width);              \
  }
#define ASSEMBLE_VSE(name, width)                                 \
  static void Assemble_##name(RVAssembler* assembler) {           \
    AssembleVectorLoadStore(assembler, false, width);             \
  }

ASSEMBLE_VLE(vle8_v, 0)
ASSEMBLE_VLE(vle16_v, 5)
ASSEMBLE_VLE(vle32_v, 6)
ASSEMBLE_VLE(vle64_v, 7)
ASSEMBLE_VSE(vse8_v, 0)
ASSEMBLE_VSE(vse16_v, 5)
ASSEMBLE_VSE(vse32_v, 6)
ASSEMBLE_VSE(vse64_v, 7)

#undef ASSEMBLE_VLE
#undef ASSEMBLE_VSE

static void Assemble_vsetivli(RVAssembler* assembler) {
  int rd = Register(assembler, kRVRegTypeInt, "integer");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  int avl = (int)AssemblerEvaluateExpression(&ASM);
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  if (!LexLookingAt(&ASM.lex, TOK(identifier))) {
    AssemblerError(&ASM, "Expected SEW (e8, e16, e32, e64)");
    return;
  }
  int sew = -1;
  if (strcmp(ASM.lex.spelling.value, "e8") == 0) {
    sew = 0;
  } else if (strcmp(ASM.lex.spelling.value, "e16") == 0) {
    sew = 1;
  } else if (strcmp(ASM.lex.spelling.value, "e32") == 0) {
    sew = 2;
  } else if (strcmp(ASM.lex.spelling.value, "e64") == 0) {
    sew = 3;
  } else {
    AssemblerError(&ASM, "Invalid SEW: %s", ASM.lex.spelling.value);
    return;
  }
  LexNextToken(&ASM.lex);
  // Optional , m1, ta, ma — ignored; we always encode m1, ta, ma.
  while (LexMatch(&ASM.lex, TOK(comma))) {
    if (LexLookingAt(&ASM.lex, TOK(identifier))) {
      LexNextToken(&ASM.lex);
    } else {
      break;
    }
  }
  int vtype = 0xc0 | (sew << 3);  // vma=1, vta=1, vlmul=m1
  uint32_t inst = (1u << 31) | ((uint32_t)(vtype & 0x7ff) << 20) |
                  ((uint32_t)(avl & 0x1f) << 15) | (7u << 12) |
                  ((uint32_t)rd << 7) | RV_OPCODE(op_v);
  AssemblerEmitWord(&ASM, ASMO.current_section, (int32_t)inst);
}

static void Assemble_vmv_v_i(RVAssembler* assembler) {
  int vd = Register(assembler, kRVRegTypeVector, "vector");
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  int imm = (int)AssemblerEvaluateExpression(&ASM);
  // OPIVI vmv.v.i: funct6=010111, vm=1, vs2=0, simm5 in vs1.
  int regs[3] = {vd, imm & 0x1f, 0};
  AssembleALUReg(assembler, RV_OPCODE(op_v), RV_V_OPIVI, (0x17 << 1) | 1, regs);
}

static void Assemble_vmerge_vim(RVAssembler* assembler) {
  int regs[2];
  if (!ParseRegisterPair(assembler, kRVRegTypeVector, "vector", regs)) {
    return;
  }
  if (!LexMatch(&ASM.lex, TOK(comma))) {
    AssemblerError(&ASM, "Missing comma");
    return;
  }
  int imm = (int)AssemblerEvaluateExpression(&ASM);
  // OPIVI vmerge.vim: funct6=010111, vm=0, vs2=regs[1], simm5 in vs1.
  int encoded[3] = {regs[0], imm & 0x1f, regs[1]};
  AssembleALUReg(assembler, RV_OPCODE(op_v), RV_V_OPIVI, (0x17 << 1) | 0,
                 encoded);
}

#undef RV_V_OPIVV
#undef RV_V_OPFVV
#undef RV_V_OPMVV
#undef RV_V_OPIVI

UNDEFINED_INST(rcall);
UNDEFINED_INST(callf);
UNDEFINED_INST(rcallf);

#undef UNDEFINED_INST
#undef ASM
