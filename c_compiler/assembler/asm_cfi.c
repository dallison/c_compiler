#include "asm_cfi.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "asm_macro.h"
#include "elf.h"

enum {
  kCfaAdvanceLoc4 = 0x04,
  kCfaOffsetExtended = 0x05,
  kCfaRestoreExtended = 0x06,
  kCfaUndefined = 0x07,
  kCfaSameValue = 0x08,
  kCfaRegister = 0x09,
  kCfaRememberState = 0x0a,
  kCfaRestoreState = 0x0b,
  kCfaDefCfa = 0x0c,
  kCfaDefCfaRegister = 0x0d,
  kCfaDefCfaOffset = 0x0e,
  kCfaOffsetExtendedSf = 0x11,
  kCfaWindowSave = 0x2d,
  kCfaOffset = 0x80,
  kCfaRestore = 0xc0,
};

enum {
  kEhPePcrelSdata4 = 0x1b,
  kEhPeIndirectPcrelSdata4 = 0x9b,
  kEhPeOmit = 0xff,
};

#define CFI_MAX_REMEMBERED_STATES 32

// The unwind conventions of a target at a function's first instruction.
typedef struct {
  int16_t machine;
  int cfa_register;
  int cfa_offset;
  int return_register;
  // Where the return address is saved relative to the CFA, or 0 if it is
  // still in its register.
  int return_offset;
  int data_alignment;
} CfiTarget;

static const CfiTarget kCfiTargets[] = {
    {ELF_MACHINE_TYPE_AARCH64, 31, 0, 30, 0, -8},
    {ELF_MACHINE_TYPE_X86_64, 7, 8, 16, -8, -8},
    {ELF_MACHINE_TYPE_X86, 4, 4, 8, -4, -4},
    {ELF_MACHINE_TYPE_RISC_V, 2, 0, 1, 0, -4},
};

typedef struct {
  const char* name;
  int number;
} CfiRegisterName;

static const CfiRegisterName kAArch64Registers[] = {
    {"sp", 31}, {"wsp", 31}, {"fp", 29}, {"lr", 30}};
static const CfiRegisterName kX86_64Registers[] = {
    {"rax", 0}, {"rdx", 1}, {"rcx", 2}, {"rbx", 3},
    {"rsi", 4}, {"rdi", 5}, {"rbp", 6}, {"rsp", 7}, {"rip", 16}};
static const CfiRegisterName kX86Registers[] = {
    {"eax", 0}, {"ecx", 1}, {"edx", 2}, {"ebx", 3}, {"esp", 4},
    {"ebp", 5}, {"esi", 6}, {"edi", 7}, {"eip", 8}};
static const CfiRegisterName kRiscVRegisters[] = {
    {"zero", 0}, {"ra", 1}, {"sp", 2}, {"gp", 3}, {"tp", 4}, {"fp", 8}};

typedef struct AssemblerCfi {
  // The procedure's instructions as assembler source, and their encoded size.
  String program;
  size_t program_size;
  // Procedures started in this pass; numbers the labels of the current one.
  int procedure;
  int label;
  int64_t last_address;
  int section;
  bool open;
  bool simple;
  bool signal_frame;
  int return_register;
  int64_t cfa_offset;
  int64_t remembered[CFI_MAX_REMEMBERED_STATES];
  int remembered_count;
  int personality_encoding;
  int lsda_encoding;
  String personality;
  String lsda;
} AssemblerCfi;

static AssemblerCfi* CfiState(Assembler* assembler) {
  if (assembler->cfi == NULL) {
    assembler->cfi = calloc(1, sizeof(AssemblerCfi));
    StringInit(&assembler->cfi->program, NULL);
    StringInit(&assembler->cfi->personality, NULL);
    StringInit(&assembler->cfi->lsda, NULL);
  }
  return assembler->cfi;
}

void AssemblerCfiReset(Assembler* assembler) {
  AssemblerCfi* cfi = assembler->cfi;
  if (cfi == NULL) {
    return;
  }
  StringDestruct(&cfi->program);
  StringDestruct(&cfi->personality);
  StringDestruct(&cfi->lsda);
  free(cfi);
  assembler->cfi = NULL;
}

void AssemblerCfiFinishPass(Assembler* assembler) {
  if (assembler->cfi != NULL && assembler->cfi->open) {
    AssemblerError(assembler,
                   "open CFI at the end of file; missing .cfi_endproc");
  }
}

static const CfiTarget* FindCfiTarget(Assembler* assembler) {
  for (size_t i = 0; i < sizeof(kCfiTargets) / sizeof(kCfiTargets[0]); i++) {
    if (kCfiTargets[i].machine == assembler->object.elf_machine_type) {
      return &kCfiTargets[i];
    }
  }
  return NULL;
}

static int DataAlignment(Assembler* assembler) {
  const CfiTarget* target = FindCfiTarget(assembler);
  return target != NULL ? target->data_alignment : -8;
}

static size_t UlebSize(uint64_t value) {
  size_t size = 1;
  while (value >>= 7) {
    size++;
  }
  return size;
}

static size_t SlebSize(int64_t value) {
  size_t size = 1;
  while (value < -64 || value > 63) {
    value >>= 7;
    size++;
  }
  return size;
}

static void AddByte(AssemblerCfi* cfi, int value) {
  StringPrintf(&cfi->program, "\t.byte %d\n", value & 0xff);
  cfi->program_size++;
}

static void AddUleb(AssemblerCfi* cfi, uint64_t value) {
  StringPrintf(&cfi->program, "\t.uleb128 %" PRIu64 "\n", value);
  cfi->program_size += UlebSize(value);
}

static void AddSleb(AssemblerCfi* cfi, int64_t value) {
  StringPrintf(&cfi->program, "\t.sleb128 %" PRId64 "\n", value);
  cfi->program_size += SlebSize(value);
}

// Returns the open procedure, diagnosing a directive outside one.  Inline
// assembly inside a function has no .cfi_startproc: the compiler describes
// that function's frame itself, and the directives add nothing to it.
static AssemblerCfi* OpenProcedure(Assembler* assembler) {
  AssemblerCfi* cfi = CfiState(assembler);
  if (!cfi->open) {
    if (assembler->compiler_input) {
      return NULL;
    }
    AssemblerError(assembler,
                   "CFI instruction used without previous .cfi_startproc");
    return NULL;
  }
  return cfi;
}

static void DefineCfiLabel(Assembler* assembler, AssemblerCfi* cfi) {
  String name;
  StringInit(&name, NULL);
  StringPrintf(&name, ".Lcfi_%d_%d", cfi->procedure, cfi->label);
  AssemblerDefineLabelHere(assembler, &name);
  StringDestruct(&name);
}

// Starts a call frame instruction that applies from the current address on.
static AssemblerCfi* BeginInstruction(Assembler* assembler) {
  AssemblerCfi* cfi = OpenProcedure(assembler);
  if (cfi == NULL) {
    return NULL;
  }
  if (assembler->object.current_section != cfi->section) {
    AssemblerError(assembler, "CFI instruction outside its procedure's section");
    return NULL;
  }
  if (AssemblerCurrentAddress(assembler) != cfi->last_address) {
    cfi->last_address = AssemblerCurrentAddress(assembler);
    cfi->label++;
    DefineCfiLabel(assembler, cfi);
    AddByte(cfi, kCfaAdvanceLoc4);
    StringPrintf(&cfi->program, "\t.4byte (.Lcfi_%d_%d-.Lcfi_%d_%d)\n",
                 cfi->procedure, cfi->label, cfi->procedure, cfi->label - 1);
    cfi->program_size += 4;
  }
  return cfi;
}

static int NumberedRegister(const char* name, const char* prefix, int count,
                            int first) {
  size_t length = strlen(prefix);
  if (strncmp(name, prefix, length) != 0 ||
      !isdigit((unsigned char)name[length])) {
    return -1;
  }
  char* end;
  long number = strtol(name + length, &end, 10);
  return *end == '\0' && number < count ? first + (int)number : -1;
}

static int NamedRegister(const CfiRegisterName* names, size_t count,
                         const char* name) {
  for (size_t i = 0; i < count; i++) {
    if (strcmp(names[i].name, name) == 0) {
      return names[i].number;
    }
  }
  return -1;
}

#define NAMED_REGISTER(table, name) \
  NamedRegister(table, sizeof(table) / sizeof((table)[0]), name)

static int FirstRegister(int a, int b) { return a >= 0 ? a : b; }

// The DWARF number of the register `name` on the assembler's target, or -1.
static int DwarfRegister(Assembler* assembler, const char* name) {
  int number = -1;
  switch (assembler->object.elf_machine_type) {
    case ELF_MACHINE_TYPE_AARCH64:
      number = NAMED_REGISTER(kAArch64Registers, name);
      number = FirstRegister(number, NumberedRegister(name, "x", 31, 0));
      number = FirstRegister(number, NumberedRegister(name, "w", 31, 0));
      for (const char* p = "bhsdqvz"; *p != '\0'; p++) {
        char prefix[2] = {*p, '\0'};
        number = FirstRegister(number, NumberedRegister(name, prefix, 32, 64));
      }
      return number;
    case ELF_MACHINE_TYPE_X86_64:
      number = NAMED_REGISTER(kX86_64Registers, name);
      number = FirstRegister(number, NumberedRegister(name, "r", 16, 0));
      return FirstRegister(number, NumberedRegister(name, "xmm", 16, 17));
    case ELF_MACHINE_TYPE_X86:
      return NAMED_REGISTER(kX86Registers, name);
    case ELF_MACHINE_TYPE_RISC_V: {
      number = NAMED_REGISTER(kRiscVRegisters, name);
      number = FirstRegister(number, NumberedRegister(name, "x", 32, 0));
      int saved = NumberedRegister(name, "s", 12, 0);
      if (saved >= 0) {
        return saved < 2 ? 8 + saved : 16 + saved;
      }
      int temporary = NumberedRegister(name, "t", 7, 0);
      if (temporary >= 0) {
        return temporary < 3 ? 5 + temporary : 25 + temporary;
      }
      number = FirstRegister(number, NumberedRegister(name, "a", 8, 10));
      return FirstRegister(number, NumberedRegister(name, "f", 32, 32));
    }
    default:
      return -1;
  }
}

static bool ParseRegister(Assembler* assembler, int* number) {
  if (LexLookingAt(&assembler->lex, TOK(number))) {
    *number = (int)AssemblerEvaluateExpression(assembler);
    return true;
  }
  LexMatch(&assembler->lex, TOK(percent));
  if (LexLookingAt(&assembler->lex, TOK(identifier))) {
    String name;
    StringInit(&name, assembler->lex.spelling.value);
    LexNextToken(&assembler->lex);
    for (size_t i = 0; i < name.length; i++) {
      name.value[i] = (char)tolower((unsigned char)name.value[i]);
    }
    *number = DwarfRegister(assembler, name.value);
    if (*number < 0) {
      AssemblerError(assembler, "bad register '%s' in CFI directive",
                     name.value);
    }
    StringDestruct(&name);
    return *number >= 0;
  }
  AssemblerError(assembler, "expected a register in CFI directive");
  return false;
}

static bool ParseComma(Assembler* assembler) {
  if (LexMatch(&assembler->lex, TOK(comma))) {
    return true;
  }
  AssemblerError(assembler, "expected ',' in CFI directive");
  return false;
}

void HandleDirective_cfi_sections(Assembler* assembler) {
  // `.eh_frame` is always written; `.debug_frame` would only repeat it.
  while (LexLookingAt(&assembler->lex, TOK(identifier)) ||
         LexLookingAt(&assembler->lex, TOK(comma))) {
    LexNextToken(&assembler->lex);
  }
}

void HandleDirective_cfi_startproc(Assembler* assembler) {
  AssemblerCfi* cfi = CfiState(assembler);
  if (cfi->open) {
    AssemblerError(assembler,
                   "previous CFI entry not closed (missing .cfi_endproc)");
    return;
  }
  const CfiTarget* target = FindCfiTarget(assembler);
  if (target == NULL) {
    AssemblerError(assembler, "CFI is not supported for this target");
    return;
  }
  cfi->simple = false;
  if (LexLookingAt(&assembler->lex, TOK(identifier)) &&
      strcmp(assembler->lex.spelling.value, "simple") == 0) {
    cfi->simple = true;
    LexNextToken(&assembler->lex);
  }
  StringClear(&cfi->program);
  StringClear(&cfi->personality);
  StringClear(&cfi->lsda);
  cfi->program_size = 0;
  cfi->procedure++;
  cfi->label = 0;
  cfi->section = assembler->object.current_section;
  cfi->last_address = AssemblerCurrentAddress(assembler);
  cfi->open = true;
  cfi->signal_frame = false;
  cfi->return_register = target->return_register;
  cfi->cfa_offset = cfi->simple ? 0 : target->cfa_offset;
  cfi->remembered_count = 0;
  cfi->personality_encoding = kEhPeOmit;
  cfi->lsda_encoding = kEhPeOmit;
  DefineCfiLabel(assembler, cfi);
}

static void AppendPadding(String* text, size_t size) {
  for (; size % 4 != 0; size++) {
    StringAppend(text, "\t.byte 0\n");
  }
}

static size_t RoundUp4(size_t size) { return (size + 3) & ~(size_t)3; }

// Appends the CIE and returns its size including the length field.
static size_t AppendCie(String* text, AssemblerCfi* cfi,
                        const CfiTarget* target) {
  bool personality = cfi->personality_encoding != kEhPeOmit;
  bool lsda = cfi->lsda_encoding != kEhPeOmit;
  size_t augmentation = 1 + (personality ? 5 : 0) + (lsda ? 1 : 0);
  // Id, version, augmentation string, alignment factors, return column.
  size_t size = 4 + 1 + 3 + (personality ? 1 : 0) + (lsda ? 1 : 0) +
                (cfi->signal_frame ? 1 : 0) + 1 +
                SlebSize(target->data_alignment) +
                UlebSize((uint64_t)cfi->return_register) + 1 + augmentation;
  if (!cfi->simple) {
    size += 1 + UlebSize((uint64_t)target->cfa_register) +
            UlebSize((uint64_t)target->cfa_offset);
    if (target->return_offset != 0) {
      size += 2;
    }
  }
  StringPrintf(text, "\t.4byte %zu\n\t.4byte 0\n\t.byte 1\n", RoundUp4(size));
  StringPrintf(text, "\t.asciz \"z%s%sR%s\"\n", personality ? "P" : "",
               lsda ? "L" : "", cfi->signal_frame ? "S" : "");
  StringPrintf(text, "\t.uleb128 1\n\t.sleb128 %d\n\t.uleb128 %d\n",
               target->data_alignment, cfi->return_register);
  StringPrintf(text, "\t.uleb128 %zu\n", augmentation);
  if (personality) {
    StringPrintf(text, "\t.byte %d\n.Lcfi_%d_personality:\n",
                 cfi->personality_encoding, cfi->procedure);
    StringPrintf(text, "\t.4byte %s-.Lcfi_%d_personality\n",
                 cfi->personality.value, cfi->procedure);
  }
  if (lsda) {
    StringPrintf(text, "\t.byte %d\n", cfi->lsda_encoding);
  }
  StringPrintf(text, "\t.byte %d\n", kEhPePcrelSdata4);
  if (!cfi->simple) {
    StringPrintf(text, "\t.byte %d\n\t.uleb128 %d\n\t.uleb128 %d\n",
                 kCfaDefCfa, target->cfa_register, target->cfa_offset);
    if (target->return_offset != 0) {
      StringPrintf(text, "\t.byte %d\n\t.uleb128 %d\n",
                   kCfaOffset | target->return_register,
                   target->return_offset / target->data_alignment);
    }
  }
  AppendPadding(text, size);
  return 4 + RoundUp4(size);
}

static void AppendFde(String* text, AssemblerCfi* cfi, size_t cie_size) {
  bool lsda = cfi->lsda_encoding != kEhPeOmit;
  // CIE pointer, start, range, augmentation size and data.
  size_t size = 4 + 4 + 4 + 1 + (lsda ? 4 : 0) + cfi->program_size;
  StringPrintf(text, "\t.4byte %zu\n\t.4byte %zu\n", RoundUp4(size),
               cie_size + 4);
  StringPrintf(text, ".Lcfi_%d_start:\n", cfi->procedure);
  StringPrintf(text, "\t.4byte .Lcfi_%d_0-.Lcfi_%d_start\n", cfi->procedure,
               cfi->procedure);
  StringPrintf(text, "\t.4byte (.Lcfi_%d_%d-.Lcfi_%d_0)\n", cfi->procedure,
               cfi->label, cfi->procedure);
  StringPrintf(text, "\t.uleb128 %d\n", lsda ? 4 : 0);
  if (lsda) {
    StringPrintf(text, ".Lcfi_%d_lsda:\n\t.4byte %s-.Lcfi_%d_lsda\n",
                 cfi->procedure, cfi->lsda.value, cfi->procedure);
  }
  StringAppendString(text, &cfi->program);
  AppendPadding(text, size);
}

void HandleDirective_cfi_endproc(Assembler* assembler) {
  AssemblerCfi* cfi = CfiState(assembler);
  if (!cfi->open) {
    AssemblerError(assembler, ".cfi_endproc without corresponding "
                              ".cfi_startproc");
    return;
  }
  cfi->open = false;
  if (assembler->object.current_section != cfi->section) {
    AssemblerError(assembler, ".cfi_endproc is not in the section of its "
                              ".cfi_startproc");
    return;
  }
  cfi->label++;
  DefineCfiLabel(assembler, cfi);
  if (assembler->object.write_macho) {
    // Mach-O unwinding goes through compact unwind information instead.
    return;
  }
  String* text = malloc(sizeof(String));
  StringInit(text, NULL);
  StringAppend(text, "\t.pushsection \".eh_frame\", \"a\", @progbits\n"
                     "\t.p2align 2\n");
  size_t cie_size = AppendCie(text, cfi, FindCfiTarget(assembler));
  AppendFde(text, cfi, cie_size);
  StringAppend(text, "\t.popsection\n");
  AssemblerReplayText(assembler, text);
}

static void DefineCfa(AssemblerCfi* cfi, int64_t offset) {
  cfi->cfa_offset = offset;
  AddByte(cfi, kCfaDefCfaOffset);
  AddUleb(cfi, (uint64_t)offset);
}

void HandleDirective_cfi_def_cfa(Assembler* assembler) {
  int reg;
  if (!ParseRegister(assembler, &reg) || !ParseComma(assembler)) {
    return;
  }
  int64_t offset = AssemblerEvaluateExpression(assembler);
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi != NULL) {
    cfi->cfa_offset = offset;
    AddByte(cfi, kCfaDefCfa);
    AddUleb(cfi, (uint64_t)reg);
    AddUleb(cfi, (uint64_t)offset);
  }
}

void HandleDirective_cfi_def_cfa_offset(Assembler* assembler) {
  int64_t offset = AssemblerEvaluateExpression(assembler);
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi != NULL) {
    DefineCfa(cfi, offset);
  }
}

void HandleDirective_cfi_adjust_cfa_offset(Assembler* assembler) {
  int64_t adjustment = AssemblerEvaluateExpression(assembler);
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi != NULL) {
    DefineCfa(cfi, cfi->cfa_offset + adjustment);
  }
}

// Instructions whose operands are registers alone.
static void RegisterInstruction(Assembler* assembler, int opcode,
                                int operand_count) {
  int regs[2];
  for (int i = 0; i < operand_count; i++) {
    if ((i > 0 && !ParseComma(assembler)) ||
        !ParseRegister(assembler, &regs[i])) {
      return;
    }
  }
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi == NULL) {
    return;
  }
  AddByte(cfi, opcode);
  for (int i = 0; i < operand_count; i++) {
    AddUleb(cfi, (uint64_t)regs[i]);
  }
}

void HandleDirective_cfi_def_cfa_register(Assembler* assembler) {
  RegisterInstruction(assembler, kCfaDefCfaRegister, 1);
}

void HandleDirective_cfi_register(Assembler* assembler) {
  RegisterInstruction(assembler, kCfaRegister, 2);
}

void HandleDirective_cfi_undefined(Assembler* assembler) {
  RegisterInstruction(assembler, kCfaUndefined, 1);
}

void HandleDirective_cfi_same_value(Assembler* assembler) {
  RegisterInstruction(assembler, kCfaSameValue, 1);
}

void HandleDirective_cfi_restore(Assembler* assembler) {
  do {
    int reg;
    if (!ParseRegister(assembler, &reg)) {
      return;
    }
    AssemblerCfi* cfi = BeginInstruction(assembler);
    if (cfi == NULL) {
      return;
    }
    if (reg < 64) {
      AddByte(cfi, kCfaRestore | reg);
    } else {
      AddByte(cfi, kCfaRestoreExtended);
      AddUleb(cfi, (uint64_t)reg);
    }
  } while (LexMatch(&assembler->lex, TOK(comma)));
}

static void OffsetInstruction(Assembler* assembler, bool from_cfa_register) {
  int reg;
  if (!ParseRegister(assembler, &reg) || !ParseComma(assembler)) {
    return;
  }
  int64_t offset = AssemblerEvaluateExpression(assembler);
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi == NULL) {
    return;
  }
  if (from_cfa_register) {
    offset -= cfi->cfa_offset;
  }
  int alignment = DataAlignment(assembler);
  if (offset % alignment != 0) {
    AssemblerError(assembler, "register save offset is not a multiple of %d",
                   -alignment);
    return;
  }
  int64_t factored = offset / alignment;
  if (factored < 0) {
    AddByte(cfi, kCfaOffsetExtendedSf);
    AddUleb(cfi, (uint64_t)reg);
    AddSleb(cfi, factored);
  } else if (reg < 64) {
    AddByte(cfi, kCfaOffset | reg);
    AddUleb(cfi, (uint64_t)factored);
  } else {
    AddByte(cfi, kCfaOffsetExtended);
    AddUleb(cfi, (uint64_t)reg);
    AddUleb(cfi, (uint64_t)factored);
  }
}

void HandleDirective_cfi_offset(Assembler* assembler) {
  OffsetInstruction(assembler, /*from_cfa_register=*/false);
}

void HandleDirective_cfi_rel_offset(Assembler* assembler) {
  OffsetInstruction(assembler, /*from_cfa_register=*/true);
}

void HandleDirective_cfi_remember_state(Assembler* assembler) {
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi == NULL) {
    return;
  }
  if (cfi->remembered_count == CFI_MAX_REMEMBERED_STATES) {
    AssemblerError(assembler, ".cfi_remember_state is nested too deeply");
    return;
  }
  cfi->remembered[cfi->remembered_count++] = cfi->cfa_offset;
  AddByte(cfi, kCfaRememberState);
}

void HandleDirective_cfi_restore_state(Assembler* assembler) {
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi == NULL) {
    return;
  }
  if (cfi->remembered_count == 0) {
    AssemblerError(assembler,
                   "CFI state restore without previous remember");
    return;
  }
  cfi->cfa_offset = cfi->remembered[--cfi->remembered_count];
  AddByte(cfi, kCfaRestoreState);
}

void HandleDirective_cfi_return_column(Assembler* assembler) {
  int reg;
  if (!ParseRegister(assembler, &reg)) {
    return;
  }
  AssemblerCfi* cfi = OpenProcedure(assembler);
  if (cfi != NULL) {
    cfi->return_register = reg;
  }
}

void HandleDirective_cfi_signal_frame(Assembler* assembler) {
  AssemblerCfi* cfi = OpenProcedure(assembler);
  if (cfi != NULL) {
    cfi->signal_frame = true;
  }
}

void HandleDirective_cfi_window_save(Assembler* assembler) {
  AssemblerCfi* cfi = BeginInstruction(assembler);
  if (cfi != NULL) {
    AddByte(cfi, kCfaWindowSave);
  }
}

// AArch64 reuses the opcode to toggle whether the return address is signed.
void HandleDirective_cfi_negate_ra_state(Assembler* assembler) {
  HandleDirective_cfi_window_save(assembler);
}

void HandleDirective_cfi_escape(Assembler* assembler) {
  AssemblerCfi* cfi = BeginInstruction(assembler);
  do {
    int64_t value = AssemblerEvaluateExpression(assembler);
    if (cfi != NULL) {
      AddByte(cfi, (int)value);
    }
  } while (LexMatch(&assembler->lex, TOK(comma)));
}

static void ParseEncodedSymbol(Assembler* assembler, int* encoding,
                               String* symbol) {
  int64_t value = AssemblerEvaluateExpression(assembler);
  if (value == kEhPeOmit) {
    *encoding = kEhPeOmit;
    return;
  }
  if (value != kEhPePcrelSdata4 && value != kEhPeIndirectPcrelSdata4) {
    AssemblerError(assembler, "unsupported CFI pointer encoding 0x%" PRIx64,
                   (uint64_t)value);
    return;
  }
  if (!ParseComma(assembler)) {
    return;
  }
  if (!AssemblerLookingAtSymbol(assembler)) {
    AssemblerError(assembler, "expected a symbol in CFI directive");
    return;
  }
  *encoding = (int)value;
  StringSetString(symbol, &assembler->lex.spelling);
  LexNextToken(&assembler->lex);
}

void HandleDirective_cfi_personality(Assembler* assembler) {
  AssemblerCfi* cfi = OpenProcedure(assembler);
  if (cfi != NULL) {
    ParseEncodedSymbol(assembler, &cfi->personality_encoding,
                       &cfi->personality);
  }
}

void HandleDirective_cfi_lsda(Assembler* assembler) {
  AssemblerCfi* cfi = OpenProcedure(assembler);
  if (cfi != NULL) {
    ParseEncodedSymbol(assembler, &cfi->lsda_encoding, &cfi->lsda);
  }
}
