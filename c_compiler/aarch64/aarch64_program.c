//
//  aarch64_program.c
//  c_compiler
//

#include "aarch64_program.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aarch64_assembler.h"
#include "aarch64_encode.h"
#include "asm_object.h"
#include "assembler.h"
#include "disassembler.h"
#include "dwarf.h"
#include "elf.h"

// True while a layout probe is marking branches that need expansion.
static bool relax_probe;

static void DestroyInstruction(void* value) {
  AARCH64ProgramInstruction* instruction = value;
  free(instruction->symbolic_text);
  free(instruction);
}

static AssemblerSymbol* GetOrCreateSymbol(Assembler* assembler,
                                          const char* name) {
  AssemblerSymbol* symbol = AsmModuleFindSymbol(assembler, name);
  if (symbol == NULL && assembler->object.pass == 1) {
    symbol = NewAssemblerSymbolWithStableName(name, 0, SYM_TYPE(none),
                                              SYM_BIND(global), 0);
    AssemblerInsertSymbol(assembler, symbol);
  }
  return symbol;
}

static bool FixupOffsetFits(AARCH64FixupKind kind, int64_t offset) {
  int bits;
  switch (kind) {
    case kAARCH64FixupRelocationOnly:
      return true;
    case kAARCH64FixupBranch26:
      bits = 28;
      break;
    case kAARCH64FixupBranch19:
      bits = 21;
      break;
    case kAARCH64FixupTestBranch14:
      bits = 16;
      break;
    case kAARCH64FixupADR21:
      bits = 21;
      break;
    case kAARCH64FixupADRP21:
      bits = 32;
      break;
    case kAARCH64FixupNone:
      return true;
  }
  int64_t minimum = -(1LL << (bits - 1));
  int64_t maximum = (1LL << (bits - 1)) - 1;
  if (offset < minimum || offset > maximum ||
      (kind != kAARCH64FixupADR21 && (offset & 3) != 0)) {
    return false;
  }
  return true;
}

static bool FixupRangeValid(Assembler* assembler, AARCH64FixupKind kind,
                            int64_t offset) {
  if (FixupOffsetFits(kind, offset)) {
    return true;
  }
  AssemblerError(assembler,
                 "AArch64 branch/address offset out of range (%lld)",
                 (long long)offset);
  return false;
}

static bool FixupCanRelax(AARCH64FixupKind kind) {
  return kind == kAARCH64FixupTestBranch14 || kind == kAARCH64FixupBranch19;
}

static uint32_t ApplyFixup(Assembler* assembler, uint32_t word,
                           AARCH64FixupKind kind, int64_t offset) {
  if (!FixupRangeValid(assembler, kind, offset)) {
    return word;
  }
  switch (kind) {
    case kAARCH64FixupNone:
    case kAARCH64FixupRelocationOnly:
      return word;
    case kAARCH64FixupBranch26:
      return (word & ~0x03ffffffu) |
             ((uint32_t)(offset >> 2) & 0x03ffffffu);
    case kAARCH64FixupBranch19:
      return (word & ~(0x7ffffu << 5)) |
             (((uint32_t)(offset >> 2) & 0x7ffffu) << 5);
    case kAARCH64FixupTestBranch14:
      return (word & ~(0x3fffu << 5)) |
             (((uint32_t)(offset >> 2) & 0x3fffu) << 5);
    case kAARCH64FixupADR21: {
      uint32_t immediate = (uint32_t)offset & 0x1fffffu;
      return (word & ~((3u << 29) | (0x7ffffu << 5))) |
             ((immediate & 3u) << 29) |
             (((immediate >> 2) & 0x7ffffu) << 5);
    }
    case kAARCH64FixupADRP21:
      // ADRP depends on final load addresses and is always linker-resolved.
      return word;
  }
  return word;
}

static void EmitInstruction(Assembler* assembler, const void* value) {
  AARCH64ProgramInstruction* instruction = (AARCH64ProgramInstruction*)value;
  uint32_t word = instruction->word;
  if (instruction->fixup != kAARCH64FixupNone) {
    AssemblerSymbol* symbol =
        GetOrCreateSymbol(assembler, instruction->symbol);
    int32_t address = (int32_t)AssemblerCurrentAddress(assembler);
    // A Mach-O object is split into atoms at every symbol-table entry
    // (MH_SUBSECTIONS_VIA_SYMBOLS); the linker may drop or move the atom
    // holding the target, so a reference to one needs a relocation.
    bool target_is_atom =
        assembler->object.write_macho && symbol != NULL && symbol->exported;
    bool known =
        symbol != NULL && symbol->defined && !target_is_atom &&
        symbol->section == assembler->object.current_section &&
        symbol->binding != SYM_BIND(weak) &&
        !instruction->force_relocation &&
        instruction->fixup != kAARCH64FixupADRP21 &&
        instruction->fixup != kAARCH64FixupRelocationOnly;
    if (known) {
      int64_t offset = symbol->value + instruction->addend - address;
      if (!FixupOffsetFits(instruction->fixup, offset)) {
        if (relax_probe && FixupCanRelax(instruction->fixup) &&
            (offset & 3) == 0) {
          instruction->needs_relax = true;
        } else if (assembler->object.pass == ASM_OBJECT_FINAL_PASS &&
                   !relax_probe) {
          AssemblerError(assembler,
                         "AArch64 branch/address offset out of range for %s "
                         "(offset %lld)",
                         instruction->symbol != NULL ? instruction->symbol
                                                     : "?",
                         (long long)offset);
        }
      } else {
        word = ApplyFixup(assembler, word, instruction->fixup, offset);
      }
    } else if (assembler->object.pass == ASM_OBJECT_FINAL_PASS &&
               symbol != NULL) {
      AssemblerAddRelocationForSymbol(
          assembler, symbol, instruction->relocation_type,
          assembler->object.current_section, address, instruction->addend);
    }
  }
  AssemblerEmitWord(assembler, assembler->object.current_section,
                    (int32_t)word);
}

static bool WriteInstruction(FILE* out, const void* value) {
  const AARCH64ProgramInstruction* instruction = value;
  if (instruction->symbolic_text != NULL) {
    return fprintf(out, "\t%s\n", instruction->symbolic_text) >= 0;
  }
  DAsmInstruction decoded;
  if (!DAsmDisassembleInstruction(kDAsmAArch64, &instruction->word,
                                  sizeof(instruction->word), 0, &decoded) ||
      !decoded.known) {
    return fprintf(out, "\t.word 0x%08x\n", instruction->word) >= 0;
  }
  return fprintf(out, "\t%s\n", decoded.text) >= 0;
}

static const AsmModuleTargetOps kTargetOps = {
    .destroy_instruction = DestroyInstruction,
    .emit_instruction = EmitInstruction,
    .write_instruction = WriteInstruction,
    .assemble_text = AssembleAARCH64Instruction,
};

const AsmModuleTargetOps* AARCH64ProgramTargetOps(void) {
  return &kTargetOps;
}

void AARCH64ProgramEmitWord(AsmModule* module, uint32_t word) {
  AARCH64ProgramEmitFixup(module, word, kAARCH64FixupNone, 0, NULL, 0, false,
                          NULL);
}

void AARCH64ProgramEmitWordText(AsmModule* module, uint32_t word,
                                const char* symbolic_text) {
  AARCH64ProgramEmitFixup(module, word, kAARCH64FixupNone, 0, NULL, 0, false,
                          symbolic_text);
}

void AARCH64ProgramEmitFixup(AsmModule* module, uint32_t word,
                             AARCH64FixupKind fixup, int32_t relocation_type,
                             const char* symbol, int32_t addend,
                             bool force_relocation,
                             const char* symbolic_text) {
  if (fixup == kAARCH64FixupNone && symbol == NULL && !module->keep_text) {
    AsmModuleWord(module, word);
    return;
  }
  AARCH64ProgramInstruction* instruction =
      calloc(1, sizeof(*instruction));
  if (instruction == NULL) {
    module->failed = true;
    return;
  }
  instruction->word = word;
  instruction->fixup = fixup;
  instruction->relocation_type = relocation_type;
  instruction->force_relocation = force_relocation;
  bool copied = true;
  if (symbol != NULL) {
    AsmExpr expression;
    AsmExprInitSymbol(&expression, symbol, addend);
    instruction->addend = (int32_t)expression.addend;
    instruction->symbol = AsmModuleInternName(module, expression.symbol.value);
    copied = instruction->symbol != NULL;
    AsmExprDestruct(&expression);
  } else {
    instruction->addend = addend;
  }
  if (module->keep_text && symbolic_text != NULL &&
      symbolic_text[0] != '\0') {
    instruction->symbolic_text = strdup(symbolic_text);
    copied = copied && instruction->symbolic_text != NULL;
  }
  if (!copied) {
    DestroyInstruction(instruction);
    module->failed = true;
    return;
  }
  AsmModuleInstruction(module, instruction);
}

static AsmModuleOp* NewRelaxOperation(AsmModule* module, AsmModuleOpKind kind) {
  AsmModuleOp* op = calloc(1, sizeof(*op));
  if (op == NULL) {
    module->failed = true;
    return NULL;
  }
  op->kind = kind;
  return op;
}

static AARCH64ProgramInstruction* NewRelaxInstruction(
    AsmModule* module, uint32_t word, AARCH64FixupKind fixup,
    int32_t relocation_type, const char* symbol, int32_t addend,
    const char* symbolic_text) {
  AARCH64ProgramInstruction* instruction = calloc(1, sizeof(*instruction));
  if (instruction == NULL) {
    module->failed = true;
    return NULL;
  }
  instruction->word = word;
  instruction->fixup = fixup;
  instruction->relocation_type = relocation_type;
  instruction->addend = addend;
  instruction->symbol = symbol != NULL ? AsmModuleInternName(module, symbol)
                                       : NULL;
  if (symbol != NULL && instruction->symbol == NULL) {
    free(instruction);
    module->failed = true;
    return NULL;
  }
  if (module->keep_text && symbolic_text != NULL) {
    instruction->symbolic_text = strdup(symbolic_text);
    if (instruction->symbolic_text == NULL) {
      free(instruction);
      module->failed = true;
      return NULL;
    }
  }
  return instruction;
}

static bool InsertRelaxLabel(AsmModule* module, size_t index,
                             const char* name) {
  AsmModuleOp* op = NewRelaxOperation(module, kAsmModuleOpLabel);
  if (op == NULL) {
    return false;
  }
  op->u.label.name = AsmModuleInternName(module, name);
  if (op->u.label.name == NULL) {
    free(op);
    module->failed = true;
    return false;
  }
  VectorInsertAfter(&module->operations, index, op);
  return true;
}

static bool InsertRelaxInstruction(AsmModule* module, size_t index,
                                   AARCH64ProgramInstruction* instruction) {
  AsmModuleOp* op = NewRelaxOperation(module, kAsmModuleOpInstruction);
  if (op == NULL) {
    DestroyInstruction(instruction);
    return false;
  }
  op->u.instruction.value = instruction;
  VectorInsertAfter(&module->operations, index, op);
  return true;
}

// Rewrites an out-of-range short branch into an inverted short branch over a
// `b` to the original target:
//   tbz rt, #bit, dest   =>  tbnz rt, #bit, 1f; b dest; 1:
static bool ExpandLongBranch(AsmModule* module, size_t index,
                             unsigned* relax_id) {
  AsmModuleOp* op = module->operations.value.p[index];
  AARCH64ProgramInstruction* branch = op->u.instruction.value;
  const char* target = branch->symbol;
  int32_t addend = branch->addend;
  char skip[64];
  snprintf(skip, sizeof(skip), ".Lrelax_branch_%u", (*relax_id)++);
  const char* skip_name = AsmModuleInternName(module, skip);
  if (skip_name == NULL || target == NULL) {
    module->failed = true;
    return false;
  }

  char inverted_text[160];
  char branch_text[160];
  inverted_text[0] = '\0';
  snprintf(branch_text, sizeof(branch_text), "b %s", target);

  if (branch->fixup == kAARCH64FixupTestBranch14) {
    int rt = (int)(branch->word & 0x1fu);
    int bit = (int)(((branch->word >> 19) & 0x1fu) |
                    (((branch->word >> 31) & 1u) << 5));
    bool nonzero = ((branch->word >> 24) & 1u) != 0;
    branch->word = AARCH64EncodeTestBranch(bit, !nonzero, rt);
    snprintf(inverted_text, sizeof(inverted_text), "%s %c%d, #%d, %s",
             nonzero ? "tbz" : "tbnz", bit >= 32 ? 'x' : 'w', rt, bit,
             skip_name);
  } else if ((branch->word & 0x7e000000u) == 0x34000000u) {
    // cbz / cbnz
    int rt = (int)(branch->word & 0x1fu);
    bool is_64 = (branch->word >> 31) != 0;
    bool nonzero = ((branch->word >> 24) & 1u) != 0;
    branch->word = AARCH64EncodeCompareBranch(is_64, !nonzero, rt);
    snprintf(inverted_text, sizeof(inverted_text), "%s %c%d, %s",
             nonzero ? "cbz" : "cbnz", is_64 ? 'x' : 'w', rt, skip_name);
  } else {
    // b.cond
    unsigned cond = branch->word & 0xfu;
    if (cond >= 14) {
      return false;
    }
    branch->word = AARCH64EncodeConditionalBranch(
        0, (AARCH64AsmCondition)(cond ^ 1u), false);
    static const char* const kCond[] = {
        "eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc",
        "hi", "ls", "ge", "lt", "gt", "le"};
    snprintf(inverted_text, sizeof(inverted_text), "b.%s %s", kCond[cond ^ 1u],
             skip_name);
  }

  branch->symbol = skip_name;
  branch->addend = 0;
  branch->needs_relax = false;
  if (module->keep_text) {
    free(branch->symbolic_text);
    branch->symbolic_text = strdup(inverted_text);
    if (branch->symbolic_text == NULL) {
      module->failed = true;
      return false;
    }
  }

  AARCH64ProgramInstruction* jump = NewRelaxInstruction(
      module, AARCH64EncodeUnconditionalBranchImmediate(0, false),
      kAARCH64FixupBranch26, R_AARCH64_JUMP26, target, addend, branch_text);
  if (jump == NULL) {
    return false;
  }
  if (!InsertRelaxInstruction(module, index, jump)) {
    return false;
  }
  return InsertRelaxLabel(module, index + 1, skip_name);
}

static void ClearRelaxFlags(AsmModule* module) {
  for (size_t i = 0; i < module->operations.length; i++) {
    AsmModuleOp* op = module->operations.value.p[i];
    if (op->kind == kAsmModuleOpInstruction) {
      AARCH64ProgramInstruction* instruction = op->u.instruction.value;
      instruction->needs_relax = false;
    }
  }
}

static bool ModuleNeedsRelax(const AsmModule* module) {
  for (size_t i = 0; i < module->operations.length; i++) {
    const AsmModuleOp* op = module->operations.value.p[i];
    if (op->kind == kAsmModuleOpInstruction) {
      const AARCH64ProgramInstruction* instruction = op->u.instruction.value;
      if (instruction->needs_relax) {
        return true;
      }
    }
  }
  return false;
}

static bool LayoutModule(AsmModule* module, Assembler* assembler) {
  assembler->object.pass = 1;
  assembler->object.requires_layout_pass = false;
  AsmModuleEmit(module, assembler);
  if (module->failed || assembler->num_errors != 0) {
    return false;
  }
  if (assembler->object.requires_layout_pass) {
    AssemblerReset(assembler, false);
    assembler->object.pass = 2;
    AsmModuleEmit(module, assembler);
    if (module->failed || assembler->num_errors != 0) {
      return false;
    }
  }
  return true;
}

static void ResetAssemblerAfterRelax(Assembler* assembler) {
  AssemblerReset(assembler, true);
  DwarfDestruct(&assembler->object.dwarf);
  DwarfInit(&assembler->object.dwarf);
  assembler->num_errors = 0;
  assembler->object.pass = 0;
  assembler->object.requires_layout_pass = false;
}

bool AARCH64ProgramRelaxLongBranches(AsmModule* module, Assembler* assembler) {
  if (module == NULL || assembler == NULL || module->failed) {
    return false;
  }
  unsigned relax_id = 0;
  // Each expansion can push a previously reachable branch out of range, so
  // repeat until a layout probe finds nothing left to expand.
  size_t limit = module->operations.length + 8;
  for (size_t iteration = 0; iteration < limit; iteration++) {
    // Each layout pass defines labels. Start from a clean symbol table so a
    // later pass does not see the previous pass's definitions.
    ResetAssemblerAfterRelax(assembler);
    if (!LayoutModule(module, assembler)) {
      relax_probe = false;
      ResetAssemblerAfterRelax(assembler);
      return false;
    }
    ClearRelaxFlags(module);
    AssemblerReset(assembler, false);
    assembler->object.pass = 2;
    relax_probe = true;
    AsmModuleEmit(module, assembler);
    relax_probe = false;
    if (module->failed || assembler->num_errors != 0) {
      ResetAssemblerAfterRelax(assembler);
      return false;
    }
    if (!ModuleNeedsRelax(module)) {
      ResetAssemblerAfterRelax(assembler);
      return true;
    }
    for (size_t i = module->operations.length; i > 0; i--) {
      AsmModuleOp* op = module->operations.value.p[i - 1];
      if (op->kind != kAsmModuleOpInstruction) {
        continue;
      }
      AARCH64ProgramInstruction* instruction = op->u.instruction.value;
      if (!instruction->needs_relax) {
        continue;
      }
      if (!ExpandLongBranch(module, i - 1, &relax_id)) {
        ResetAssemblerAfterRelax(assembler);
        return false;
      }
    }
    limit = module->operations.length + 8;
  }
  ResetAssemblerAfterRelax(assembler);
  module->failed = true;
  return false;
}
