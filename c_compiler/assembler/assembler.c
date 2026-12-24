//
//  assembler.c
//  c_compiler
//
//  Created by David Allison on 1/1/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#include "assembler.h"
#include "asm_cfi.h"
#include "asm_macro.h"
#include "asm_module.h"
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include "compiler.h"
#include "elf_writer.h"
#include "asm_expr.h"
#include "errors.h"
#include "macho_object.h"

#define ASM_OBJECT_FINAL_PASS 3

static void AssemblerWriteObject(Assembler* assembler) {
  AsmObjectFinishSubsections(&assembler->object);
  if (assembler->object.write_macho) {
    if (!AsmObjectWriteMachO(&assembler->object, assembler->out)) {
      assembler->num_errors++;
    }
    return;
  }
  AsmObjectWriteELF(&assembler->object, assembler->out);
}

// Default label defining function.
static AssemblerSymbol* DefineLabel(Assembler* assembler, String* spelling);

//
// Forward declaration of static assembler directive handlers.
//
#define DECLARE_DIRECTIVE_FUNC(spelling) \
  static void HandleDirective_##spelling(Assembler*)

DECLARE_DIRECTIVE_FUNC(globl);
DECLARE_DIRECTIVE_FUNC(global);
DECLARE_DIRECTIVE_FUNC(symver);
DECLARE_DIRECTIVE_FUNC(type);
DECLARE_DIRECTIVE_FUNC(size);
DECLARE_DIRECTIVE_FUNC(align);
DECLARE_DIRECTIVE_FUNC(byte);
DECLARE_DIRECTIVE_FUNC(short);
DECLARE_DIRECTIVE_FUNC(2byte);
DECLARE_DIRECTIVE_FUNC(hword);
DECLARE_DIRECTIVE_FUNC(word);
DECLARE_DIRECTIVE_FUNC(prel31);
DECLARE_DIRECTIVE_FUNC(4byte);
DECLARE_DIRECTIVE_FUNC(long);
DECLARE_DIRECTIVE_FUNC(int);
DECLARE_DIRECTIVE_FUNC(8byte);
DECLARE_DIRECTIVE_FUNC(quad);
DECLARE_DIRECTIVE_FUNC(space);
DECLARE_DIRECTIVE_FUNC(zero);
DECLARE_DIRECTIVE_FUNC(skip);
DECLARE_DIRECTIVE_FUNC(balign);
DECLARE_DIRECTIVE_FUNC(p2align);
DECLARE_DIRECTIVE_FUNC(ascii);
DECLARE_DIRECTIVE_FUNC(asciz);
DECLARE_DIRECTIVE_FUNC(string);
DECLARE_DIRECTIVE_FUNC(set);
DECLARE_DIRECTIVE_FUNC(section);
DECLARE_DIRECTIVE_FUNC(text);
DECLARE_DIRECTIVE_FUNC(data);
DECLARE_DIRECTIVE_FUNC(comm);
DECLARE_DIRECTIVE_FUNC(local);
DECLARE_DIRECTIVE_FUNC(weak);
DECLARE_DIRECTIVE_FUNC(hidden);
DECLARE_DIRECTIVE_FUNC(protected);
DECLARE_DIRECTIVE_FUNC(internal);
DECLARE_DIRECTIVE_FUNC(file);
DECLARE_DIRECTIVE_FUNC(loc);
DECLARE_DIRECTIVE_FUNC(option);
DECLARE_DIRECTIVE_FUNC(set);
DECLARE_DIRECTIVE_FUNC(chkaddr);
DECLARE_DIRECTIVE_FUNC(uleb128);
DECLARE_DIRECTIVE_FUNC(sleb128);
DECLARE_DIRECTIVE_FUNC(syntax);
DECLARE_DIRECTIVE_FUNC(arm);
DECLARE_DIRECTIVE_FUNC(equ);
DECLARE_DIRECTIVE_FUNC(equiv);
DECLARE_DIRECTIVE_FUNC(eqv);
DECLARE_DIRECTIVE_FUNC(org);
DECLARE_DIRECTIVE_FUNC(fill);
DECLARE_DIRECTIVE_FUNC(pushsection);
DECLARE_DIRECTIVE_FUNC(popsection);
DECLARE_DIRECTIVE_FUNC(previous);
DECLARE_DIRECTIVE_FUNC(subsection);
DECLARE_DIRECTIVE_FUNC(err);
DECLARE_DIRECTIVE_FUNC(error);
DECLARE_DIRECTIVE_FUNC(warning);
DECLARE_DIRECTIVE_FUNC(fail);
DECLARE_DIRECTIVE_FUNC(print);
DECLARE_DIRECTIVE_FUNC(abort);

#undef DECLARE_DIRECTIVE_FUNC

// Add all directives to the map of directive name vs handling function.
#define DIRECTIVE(spelling) \
  do { \
    MapKeyValue kv; \
    kv.key.p = "." #spelling;\
    kv.value.p = HandleDirective_##spelling;\
    MapInsert(directives, kv); \
    } while(0)

static void InitializeDirectives(Map* directives) {
  DIRECTIVE(cfi_startproc);
  DIRECTIVE(cfi_endproc);
  DIRECTIVE(cfi_sections);
  DIRECTIVE(cfi_def_cfa);
  DIRECTIVE(cfi_def_cfa_register);
  DIRECTIVE(cfi_def_cfa_offset);
  DIRECTIVE(cfi_adjust_cfa_offset);
  DIRECTIVE(cfi_offset);
  DIRECTIVE(cfi_rel_offset);
  DIRECTIVE(cfi_register);
  DIRECTIVE(cfi_restore);
  DIRECTIVE(cfi_undefined);
  DIRECTIVE(cfi_same_value);
  DIRECTIVE(cfi_remember_state);
  DIRECTIVE(cfi_restore_state);
  DIRECTIVE(cfi_return_column);
  DIRECTIVE(cfi_signal_frame);
  DIRECTIVE(cfi_window_save);
  DIRECTIVE(cfi_negate_ra_state);
  DIRECTIVE(cfi_escape);
  DIRECTIVE(cfi_personality);
  DIRECTIVE(cfi_lsda);
  DIRECTIVE(globl);
  DIRECTIVE(global);
  DIRECTIVE(symver);
  DIRECTIVE(type);
  DIRECTIVE(size);
  DIRECTIVE(align);
  DIRECTIVE(byte);
  DIRECTIVE(short);
  DIRECTIVE(2byte);
  DIRECTIVE(hword);
  DIRECTIVE(word);
  DIRECTIVE(prel31);
  DIRECTIVE(4byte);
  DIRECTIVE(long);
  DIRECTIVE(int);
  DIRECTIVE(8byte);
  DIRECTIVE(quad);
  DIRECTIVE(space);
  DIRECTIVE(zero);
  DIRECTIVE(skip);
  DIRECTIVE(balign);
  DIRECTIVE(p2align);
  DIRECTIVE(ascii);
  DIRECTIVE(asciz);
  DIRECTIVE(string);
  DIRECTIVE(set);
  DIRECTIVE(section);
  DIRECTIVE(text);
  DIRECTIVE(data);
  DIRECTIVE(comm);
  DIRECTIVE(local);
  DIRECTIVE(weak);
  DIRECTIVE(hidden);
  DIRECTIVE(protected);
  DIRECTIVE(internal);
  DIRECTIVE(file);
  DIRECTIVE(loc);
  DIRECTIVE(option);
  DIRECTIVE(set);
  DIRECTIVE(chkaddr);
  DIRECTIVE(uleb128);
  DIRECTIVE(sleb128);
  DIRECTIVE(syntax);
  DIRECTIVE(arm);
  DIRECTIVE(macro);
  DIRECTIVE(endm);
  DIRECTIVE(exitm);
  DIRECTIVE(purgem);
  DIRECTIVE(rept);
  DIRECTIVE(irp);
  DIRECTIVE(irpc);
  DIRECTIVE(endr);
  DIRECTIVE(altmacro);
  DIRECTIVE(noaltmacro);
  DIRECTIVE(if);
  DIRECTIVE(ifdef);
  DIRECTIVE(ifndef);
  DIRECTIVE(ifb);
  DIRECTIVE(ifnb);
  DIRECTIVE(ifc);
  DIRECTIVE(ifnc);
  DIRECTIVE(ifeq);
  DIRECTIVE(ifne);
  DIRECTIVE(ifgt);
  DIRECTIVE(ifge);
  DIRECTIVE(iflt);
  DIRECTIVE(ifle);
  DIRECTIVE(ifeqs);
  DIRECTIVE(ifnes);
  DIRECTIVE(else);
  DIRECTIVE(elseif);
  DIRECTIVE(endif);
  DIRECTIVE(ifnotdef);
  DIRECTIVE(include);
  DIRECTIVE(incbin);
  DIRECTIVE(equ);
  DIRECTIVE(equiv);
  DIRECTIVE(eqv);
  DIRECTIVE(org);
  DIRECTIVE(fill);
  DIRECTIVE(pushsection);
  DIRECTIVE(popsection);
  DIRECTIVE(previous);
  DIRECTIVE(subsection);
  DIRECTIVE(err);
  DIRECTIVE(error);
  DIRECTIVE(warning);
  DIRECTIVE(fail);
  DIRECTIVE(print);
  DIRECTIVE(abort);
}

static void* FindDirective(Assembler* assembler, const char* spelling) {
  void* handler = MapFindPointerKey(&assembler->directives, spelling);
  if (handler != NULL) {
    return handler;
  }
  bool folded = false;
  for (const char* p = spelling; *p != '\0'; p++) {
    if (isupper((unsigned char)*p)) {
      folded = true;
      break;
    }
  }
  if (!folded) {
    return NULL;
  }
  String lower;
  StringInit(&lower, spelling);
  for (size_t i = 0; i < lower.length; i++) {
    lower.value[i] = (char)tolower((unsigned char)lower.value[i]);
  }
  handler = MapFindPointerKey(&assembler->directives, lower.value);
  StringDestruct(&lower);
  return handler;
}

#undef DIRECTIVE

int64_t AssemblerEvaluateExpression(Assembler* assembler) {
  return AssemblerEvaluateKnownExpression(assembler, NULL);
}

int64_t AssemblerEvaluateKnownExpression(Assembler* assembler, bool* known) {
  int64_t value = 0;
  bool ok = AssemblerEvaluateExpressionInternal(assembler, &value);
  if (known != NULL) {
    *known = ok;
  }
  if (!ok && assembler->object.pass == ASM_OBJECT_FINAL_PASS) {
    AssemblerError(assembler, "Invalid expression");
  }
  return value;
}

double AssemblerGetDoubleConst(Assembler* assembler) {
  double v = 0;
  bool negative = LexMatch(&assembler->lex, TOK(minus));
  if (LexLookingAt(&assembler->lex, TOK(fnumber))) {
    v = assembler->lex.fnumber;
    LexNextToken(&assembler->lex);
  } else if (LexLookingAt(&assembler->lex, TOK(number))) {
    v = (double)assembler->lex.number;
    LexNextToken(&assembler->lex);
  } else if (LexLookingAt(&assembler->lex, TOK(identifier))) {
    const char* name = assembler->lex.spelling.value;
    union {
      uint64_t bits;
      double value;
    } converted;
    if (strcmp(name, "inf") == 0 || strcmp(name, "infinity") == 0) {
      converted.bits = 0x7ff0000000000000ULL;
      v = converted.value;
      LexNextToken(&assembler->lex);
    } else if (strcmp(name, "nan") == 0) {
      converted.bits = 0x7ff8000000000000ULL;
      v = converted.value;
      LexNextToken(&assembler->lex);
    } else {
      AssemblerError(assembler, "Floating point constant expected");
    }
  } else {
    AssemblerError(assembler, "Floating point constant expected");
  }
  if (negative) {
    v = -v;
  }
  return v;
}

LocationEntry* NewLocationEntry(int file, int line, int col, int section,
                                uint64_t address) {
  LocationEntry* loc = malloc(sizeof(LocationEntry));
  loc->file = file;
  loc->line = line;
  loc->col = col;
  loc->section = section;
  loc->address = address;
  return loc;
}

static int CompareCharPointer(const void* a, const void* b) {
  MapKeyValue* s1 = (MapKeyValue*)a;
  MapKeyValue* s2 = (MapKeyValue*)b;
  return strcmp(s1->key.p, s2->key.p);
}

static bool AssemblerInitCommon(Assembler* assembler, int16_t elf_machine_type,
                                uint16_t elf_flags, int* reloc_types,
                                String* outfile) {
  assembler->out = fopen(outfile->value, "wb");
  if (assembler->out == NULL) {
    fprintf(stderr, "Cannot open object file %s\n", outfile->value);
    return false;
  }

  PreprocessorInit(&assembler->preprocessor);
  AsmObjectInit(&assembler->object, elf_machine_type, elf_flags, reloc_types);
  if (compiler != NULL && compiler->native_object) {
    assembler->object.write_macho = true;
    assembler->object.pic = true;
  }
  MapInit(&assembler->directives, CompareCharPointer);
  InitializeDirectives(&assembler->directives);
  AssemblerMacroInit(assembler);
  assembler->num_errors = 0;
  assembler->parsing_layout_expression = false;
  assembler->define_label = DefineLabel;
  assembler->local_label_count = NULL;
  assembler->local_label_cap = 0;
  return true;
}

bool AssemblerInit(Assembler* assembler, int16_t elf_machine_type,
                   uint16_t elf_flags, int* reloc_types, String* infile,
                   String* outfile) {
  if (!AssemblerInitCommon(assembler, elf_machine_type, elf_flags, reloc_types,
                           outfile)) {
    return false;
  }
  if (!LexInitFromFile(&assembler->lex, infile->value,
                       &assembler->preprocessor)) {
    AssemblerMacroShutdown(assembler);
    MapDestruct(&assembler->directives);
    AsmObjectDestruct(&assembler->object);
    PreprocessorDestruct(&assembler->preprocessor);
    fclose(assembler->out);
    return false;
  }
  assembler->lex.assembler_mode = true;
  assembler->lex.dollar_is_hex =
      assembler->object.elf_machine_type == ELF_MACHINE_TYPEW65C02;
  SyntaxInit(&assembler->syntax, &assembler->lex);
  SyntaxOpenScope(&assembler->syntax);
  return true;
}

bool AssemblerInitFromString(Assembler* assembler, int16_t elf_machine_type,
                             uint16_t elf_flags, int* reloc_types,
                             const char* name, String* input,
                             String* outfile) {
  if (!AssemblerInitCommon(assembler, elf_machine_type, elf_flags, reloc_types,
                           outfile)) {
    return false;
  }
  String* owned_input = malloc(sizeof(String));
  if (owned_input == NULL) {
    AssemblerMacroShutdown(assembler);
    MapDestruct(&assembler->directives);
    AsmObjectDestruct(&assembler->object);
    PreprocessorDestruct(&assembler->preprocessor);
    fclose(assembler->out);
    return false;
  }
  StringInitFromSegment(owned_input, input->value, input->length);
  if (!LexInitFromString(&assembler->lex, name, owned_input,
                         &assembler->preprocessor)) {
    StringDestruct(owned_input);
    free(owned_input);
    AssemblerMacroShutdown(assembler);
    MapDestruct(&assembler->directives);
    AsmObjectDestruct(&assembler->object);
    PreprocessorDestruct(&assembler->preprocessor);
    fclose(assembler->out);
    return false;
  }
  assembler->lex.assembler_mode = true;
  assembler->lex.dollar_is_hex =
      assembler->object.elf_machine_type == ELF_MACHINE_TYPEW65C02;
  SyntaxInit(&assembler->syntax, &assembler->lex);
  SyntaxOpenScope(&assembler->syntax);
  return true;
}

void AssemblerDestruct(Assembler* assembler) {
  AssemblerMacroShutdown(assembler);
  fclose(assembler->out);
  SyntaxCloseScope(&assembler->syntax);
  SyntaxDestruct(&assembler->syntax);
  LexDestruct(&assembler->lex);
  PreprocessorDestruct(&assembler->preprocessor);
  MapDestruct(&assembler->directives);
  AsmObjectDestruct(&assembler->object);
  free(assembler->local_label_count);
  assembler->local_label_count = NULL;
  assembler->local_label_cap = 0;
}

AssemblerSymbol* AssemblerFindSymbol(Assembler* assembler, const char* name) {
  return AsmObjectFindSymbol(&assembler->object, name);
}

void AssemblerTrackOrphanSymbol(Assembler* assembler, AssemblerSymbol* sym) {
  AsmObjectTrackOrphanSymbol(&assembler->object, sym);
}

void AssemblerInsertSymbol(Assembler* assembler, AssemblerSymbol* sym) {
  AsmObjectInsertSymbol(&assembler->object, sym);
}

void AssemblerClearSymbols(Assembler* assembler) {
  AsmObjectClearSymbols(&assembler->object);
}

void AssemblerEmitWord(Assembler* assembler, int section, int32_t word) {
  AsmObjectEmitWord(&assembler->object, section, word);
}

void AssemblerEmitByte(Assembler* assembler, int section, uint8_t byte) {
  AsmObjectEmitByte(&assembler->object, section, byte);
}

void AssemblerEmitHalf(Assembler* assembler, int section, uint16_t half) {
  AsmObjectEmitHalf(&assembler->object, section, half);
}

void AssemblerEmitLong(Assembler* assembler, int section, uint64_t l) {
  AsmObjectEmitLong(&assembler->object, section, l);
}

void AssemblerAddRelocation(Assembler* assembler, AssemblerRelocation* reloc) {
  AsmObjectAddRelocation(&assembler->object, reloc);
}

void AssemblerAddRelocationForSymbol(Assembler* assembler,
                                     AssemblerSymbol* symbol, int32_t type,
                                     int32_t section, int32_t offset,
                                     int64_t addend) {
  AsmObjectAddRelocationForSymbol(&assembler->object, symbol, type, section,
                                  offset, addend);
}

int AssemblerAddSection(Assembler* assembler, String* name, int32_t type,
                        int32_t flags, int32_t alignment) {
  return AsmObjectAddSection(&assembler->object, name, type, flags, alignment);
}

int AssemblerFindSection(Assembler* assembler, String* name) {
  return AsmObjectFindSection(&assembler->object, name);
}

void AssemblerSetSectionSize(Assembler* assembler, size_t index, size_t size) {
  AsmObjectSetSectionSize(&assembler->object, index, size);
}

void AssemblerAllocateLocalCommon(Assembler* assembler, AssemblerSymbol* sym,
                                  int32_t size, int32_t alignment) {
  AsmObject* object = &assembler->object;
  int saved_section = object->current_section;
  int bss = AsmObjectEnsureSection(object, NewString(".bss"), SHT(nobits),
                                   SHF(alloc) | SHF(write), 8);
  AsmObjectSwitchSection(object, bss);
  AsmObjectAlignCurrentSection(object, alignment);
  sym->section = bss;
  sym->value = AsmObjectCurrentAddress(object);
  sym->defined = true;
  sym->binding = SYM_BIND(local);
  sym->type = SYM_TYPE(object);
  sym->size = size;
  if (alignment > sym->alignment) {
    sym->alignment = alignment;
  }
  AsmObjectEmitFill(object, bss, size, 0);
  AsmObjectSwitchSection(object, saved_section);
}

int64_t AssemblerCurrentAddress(Assembler* assembler) {
  return AsmObjectCurrentAddress(&assembler->object);
}

void AssemblerExtractSymbolSuffix(String* symbol, String* name, String* suffix) {
  size_t index = StringIndexOf(symbol, "@");
  if (index == -1) {
    StringSetString(name, symbol);
    return;
  }
  StringAppendSegment(name, symbol->value, index);
  StringSet(suffix, symbol->value + index + 1);
}

static AssemblerSymbol* DefineLabel(Assembler* assembler, String* spelling) {
  return AsmObjectDefineLabel(&assembler->object, assembler, spelling);
}

static void LocalLabelName(char* buf, size_t buflen, int number, int instance) {
  snprintf(buf, buflen, ".Lnl_%d_%d", number, instance);
}

static void EnsureLocalLabelCap(Assembler* assembler, int number) {
  if (number < 0) {
    return;
  }
  size_t need = (size_t)number + 1;
  if (need <= assembler->local_label_cap) {
    return;
  }
  size_t new_cap = assembler->local_label_cap == 0 ? 16 : assembler->local_label_cap;
  while (new_cap < need) {
    new_cap *= 2;
  }
  int* grown = realloc(assembler->local_label_count, new_cap * sizeof(int));
  if (grown == NULL) {
    AssemblerError(assembler, "Out of memory for local labels");
    return;
  }
  memset(grown + assembler->local_label_cap, 0,
         (new_cap - assembler->local_label_cap) * sizeof(int));
  assembler->local_label_count = grown;
  assembler->local_label_cap = new_cap;
}

bool AssemblerLookingAtSymbol(Assembler* assembler) {
  Lex* lex = &assembler->lex;
  if (lex->current_token == TOK(string) && lex->spelling.length > 0) {
    lex->current_token = TOK(identifier);
  }
  return LexLookingAt(lex, TOK(identifier));
}

void AssemblerNoteNumericLocalLabel(Assembler* assembler, int number) {
  EnsureLocalLabelCap(assembler, number);
  if (number < 0 || assembler->local_label_count == NULL) {
    AssemblerError(assembler, "Invalid local label %d", number);
    return;
  }
  assembler->local_label_count[number]++;
  char name[64];
  LocalLabelName(name, sizeof(name), number, assembler->local_label_count[number]);
  String spelling;
  StringInit(&spelling, name);
  if (assembler->object.pass == 1) {
    assembler->define_label(assembler, &spelling);
  } else {
    AssemblerSymbol* symbol = AssemblerFindSymbol(assembler, spelling.value);
    if (symbol != NULL) {
      symbol->section = assembler->object.current_section;
      symbol->value = AssemblerCurrentAddress(assembler);
    }
  }
  StringDestruct(&spelling);
}

AssemblerSymbol* AssemblerLookupNumericLocalLabel(Assembler* assembler,
                                                 int number, bool backward) {
  EnsureLocalLabelCap(assembler, number);
  if (number < 0 || assembler->local_label_count == NULL) {
    AssemblerError(assembler, "Invalid local label %d", number);
    return NULL;
  }
  int instance = backward ? assembler->local_label_count[number]
                          : assembler->local_label_count[number] + 1;
  if (instance <= 0) {
    AssemblerError(assembler, "No previous local label %d", number);
    return NULL;
  }
  char name[64];
  LocalLabelName(name, sizeof(name), number, instance);
  AssemblerSymbol* symbol = AssemblerFindSymbol(assembler, name);
  if (symbol == NULL) {
    symbol = NewAssemblerSymbol(name, assembler->object.current_section,
                                SYM_TYPE(none), SYM_BIND(local),
                                AssemblerCurrentAddress(assembler));
    symbol->is_forward_declared = true;
    AssemblerInsertSymbol(assembler, symbol);
  }
  return symbol;
}

void AssemblerDefineLabelHere(Assembler* assembler, String* name) {
  if (assembler->object.pass == 1) {
    assembler->define_label(assembler, name);
    return;
  }
  // Variable-length directives can make later offsets differ from the
  // provisional pass-one layout.  Refresh labels as they are encountered so
  // following relocations use the emitted location.
  AssemblerSymbol* symbol = AssemblerFindSymbol(assembler, name->value);
  if (symbol != NULL) {
    symbol->section = assembler->object.current_section;
    symbol->value = AssemblerCurrentAddress(assembler);
    symbol->defined_pass = assembler->object.pass;
  }
}

// GNU `as` separates statements on a line with `;`, which starts a comment
// in 6502 syntax.
static bool MatchStatementSeparator(Assembler* assembler) {
  return assembler->object.elf_machine_type != ELF_MACHINE_TYPEW65C02 &&
         LexMatch(&assembler->lex, TOK(semicolon));
}

static void AssembleStatement(Assembler* assembler, String* word,
                              void (*run_func)(Assembler*, String*)) {
  bool active = AssemblerCondActive(assembler);
  void* dir_func = FindDirective(assembler, word->value);
  if (!active) {
    if (dir_func != NULL && AssemblerIsConditionalDirective(word->value)) {
      void (*func)(Assembler*) = dir_func;
      func(assembler);
    } else {
      AssemblerSkipInactiveStatement(assembler);
    }
    return;
  }
  if (dir_func != NULL) {
    void (*func)(Assembler*) = dir_func;
    func(assembler);
    return;
  }
  if (AssemblerMacroTryInvoke(assembler, word->value)) {
    return;
  }
  run_func(assembler, word);
}

static void Assemble(Assembler* assembler,
                     void (*run_func)(Assembler*, String*)) {
  String word = {0};
  // LexEof is already true while the tokens of a last line without a
  // trailing newline are being read.
  while (!assembler->stop_assembly &&
         (!LexEof(&assembler->lex) || AssemblerLookingAtSymbol(assembler) ||
          LexLookingAt(&assembler->lex, TOK(number)))) {
    if (MatchStatementSeparator(assembler)) {
      continue;
    }
    if (AssemblerLookingAtSymbol(assembler)) {
      // Starts with identifier.  Could be a symbol definition
      // or instruction.  A symbol definition is followed by a colon.
      StringClear(&word);
      StringSetString(&word, &assembler->lex.spelling);
      LexNextToken(&assembler->lex);
      if (LexMatch(&assembler->lex, TOK(colon))) {
        // Defining a label.  A label in a skipped conditional is not defined.
        if (AssemblerCondActive(assembler)) {
          AssemblerDefineLabelHere(assembler, &word);
        }
        // `label: insn` continues on the same line.
        if (AssemblerLookingAtSymbol(assembler) ||
            LexLookingAt(&assembler->lex, TOK(number))) {
          continue;
        }
      } else {
        AssembleStatement(assembler, &word, run_func);
      }
    } else if (LexLookingAt(&assembler->lex, TOK(number))) {
      int number = (int)assembler->lex.number;
      LexNextToken(&assembler->lex);
      if (LexMatch(&assembler->lex, TOK(colon))) {
        if (AssemblerCondActive(assembler)) {
          AssemblerNoteNumericLocalLabel(assembler, number);
        }
        if (AssemblerLookingAtSymbol(assembler) ||
            LexLookingAt(&assembler->lex, TOK(number))) {
          continue;
        }
      } else if (AssemblerCondActive(assembler)) {
        AssemblerError(assembler, "Unexpected numeric token");
      } else {
        AssemblerSkipInactiveStatement(assembler);
      }
    }
    if (assembler->stop_assembly) {
      break;
    }
    if (assembler->replay_current_line) {
      assembler->replay_current_line = false;
      LexNextToken(&assembler->lex);
      continue;
    }
    if (MatchStatementSeparator(assembler)) {
      continue;
    }
    // In assembler mode the lexical analyzer doesn't read past the
    // end of line.  Read another line now.  Macro expansions are nested
    // sources; AssemblerReadAssemblyLine returns to the caller when one ends.
    AssemblerReadAssemblyLine(assembler);
    LexNextToken(&assembler->lex);
  }
  if (assembler->cond_stack.length > 0 && assembler->num_errors == 0) {
    AssemblerError(assembler, "unclosed conditional");
  }
  StringDestruct(&word);
}

void AssemblerReset(Assembler* assembler, bool clear_symbols) {
  AssemblerMacroReset(assembler);
  AsmObjectReset(&assembler->object, clear_symbols);
  PreprocessorReset(&assembler->preprocessor);
  // Reset restores only the standard predefined macros.  Command-line -D
  // macros and the target architecture macros live on the compiler
  // preprocessor and have to be put back, or a later pass treats
  // `#if defined(__aarch64__)` as false and drops the whole file.
  if (compiler != NULL) {
    PreprocessorCopyMacros(&assembler->preprocessor, &compiler->preprocessor);
  }
  if (assembler->local_label_count != NULL && assembler->local_label_cap > 0) {
    memset(assembler->local_label_count, 0,
           assembler->local_label_cap * sizeof(int));
  }
  LexRewind(&assembler->lex);
  LexNextToken(&assembler->lex);
}

static void AssemblerAdvancePass(Assembler* assembler) {
  AssemblerCfiFinishPass(assembler);
  if (assembler->object.pass == 1 && assembler->object.allow_layout_pass_skip &&
      !assembler->object.requires_layout_pass) {
    assembler->object.pass = ASM_OBJECT_FINAL_PASS;
  } else {
    assembler->object.pass++;
  }
}

void AssemblerAssembleInput(Assembler* assembler, const char* name, String* input,
                            void (*run_func)(Assembler*, String*)) {
  if (input == NULL || input->length == 0) {
    return;
  }

  String owned;
  StringInitFromSegment(&owned, input->value, input->length);
  LexCheckpoint checkpoint;
  LexCheckpointSave(&assembler->lex, &checkpoint);
  LexInitFromString(&assembler->lex, name, &owned, &assembler->preprocessor);
  assembler->lex.assembler_mode = true;
  assembler->lex.dollar_is_hex =
      assembler->object.elf_machine_type == ELF_MACHINE_TYPEW65C02;
  assembler->lex.suppress_preprocessing = true;
  bool saved_compiler_input = assembler->compiler_input;
  assembler->compiler_input = true;
  LexNextToken(&assembler->lex);
  Assemble(assembler, run_func);
  assembler->compiler_input = saved_compiler_input;
  LexCheckpointRestore(&assembler->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  StringDestruct(&owned);
}

void AssemblerRunRecordedOperations(Assembler* assembler, Vector* inputs,
                                    void (*run_func)(Assembler*, String*)) {
  assembler->object.pass = 1;
  while (assembler->num_errors == 0 &&
         assembler->object.pass <= ASM_OBJECT_FINAL_PASS) {
    AssemblerSelectTextSection(assembler);
    for (size_t i = 0; i < inputs->length; i++) {
      AssemblerRecordedInput* input = inputs->value.p[i];
      if (input->kind == kAssemblerRecordedText) {
        AssemblerAssembleInput(
            assembler, input->name != NULL ? input->name : "<generated>",
            input->value.text, run_func);
      } else {
        input->value.emitter.emit(assembler, input->value.emitter.context);
      }
    }
    AssemblerAdvancePass(assembler);
    if (assembler->object.pass <= ASM_OBJECT_FINAL_PASS) {
      AssemblerReset(assembler, false);
    }
  }

  AssemblerWriteObject(assembler);
}

void AssemblerRunModule(Assembler* assembler, AsmModule* module) {
  AsmObjectReserveSymbols(&assembler->object, module->names.count);
  assembler->object.pass = 1;
  while (!module->failed && assembler->num_errors == 0 &&
         assembler->object.pass <= ASM_OBJECT_FINAL_PASS) {
    AsmModuleEmit(module, assembler);
    AssemblerAdvancePass(assembler);
    if (assembler->object.pass <= ASM_OBJECT_FINAL_PASS) {
      AssemblerReset(assembler, false);
    }
  }
  if (!module->failed && assembler->num_errors == 0) {
    AssemblerWriteObject(assembler);
  }
}

void AssemblerRun(Assembler* assembler, void (*run_func)(Assembler*, String*)) {
  // Pass 1 discovers symbols, pass 2 converges variable-length directive
  // offsets, and pass 3 emits the final contents.
  assembler->object.pass = 1;
  LexNextToken(&assembler->lex);
  while (assembler->num_errors == 0 &&
         assembler->object.pass <= ASM_OBJECT_FINAL_PASS) {
    AssemblerSelectTextSection(assembler);
    Assemble(assembler, run_func);  // Run the assembly pass.
    AssemblerAdvancePass(assembler);
    if (assembler->object.pass <= ASM_OBJECT_FINAL_PASS) {
      AssemblerReset(assembler, false);
    }
  }

  AssemblerWriteObject(assembler);
}

void AssemblerError(Assembler* assembler, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  VLexError(&assembler->lex, format, ap);
  va_end(ap);
  assembler->num_errors++;
}

void AssemblerErrorAtLocation(Assembler* assembler, SourceLocation location, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  VReportErrorAtLocation(location, format, ap);
  va_end(ap);
  assembler->num_errors++;
}

void AssemblerWarning(Assembler* assembler, const char* warn,
                      const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  VLexWarning(&assembler->lex, warn, format, ap);
  va_end(ap);
}

//
// Directive implementation.
//

#define UNDEFINED_DIRECTIVE(spelling) \
  static void HandleDirective_##spelling(Assembler* assembler) {}

static bool AssemblerTargetIsX86(Assembler* assembler) {
  return assembler->object.elf_machine_type == ELF_MACHINE_TYPE_X86_64 ||
         assembler->object.elf_machine_type == ELF_MACHINE_TYPE_X86;
}

// The alignment amount has been read; parses the optional `, fill, max_skip`.
static void AlignDirective(Assembler* assembler, int64_t alignment) {
  if (alignment <= 0 || alignment > (1 << 30) ||
      (alignment & (alignment - 1)) != 0) {
    AssemblerError(assembler, "Alignment %" PRId64 " is not a power of 2",
                   alignment);
    return;
  }
  bool has_fill = false;
  int64_t fill = 0;
  int64_t max_skip = -1;
  if (LexMatch(&assembler->lex, TOK(comma))) {
    if (!LexEof(&assembler->lex) &&
        !LexLookingAt(&assembler->lex, TOK(comma))) {
      fill = AssemblerEvaluateExpression(assembler) & 0xff;
      has_fill = true;
    }
    if (LexMatch(&assembler->lex, TOK(comma))) {
      max_skip = AssemblerEvaluateExpression(assembler);
    }
  }
  int section = assembler->object.current_section;
  uint16_t machine = assembler->object.elf_machine_type;
  bool pads_code_with_nops = AssemblerTargetIsX86(assembler) ||
                             machine == ELF_MACHINE_TYPE_AARCH64 ||
                             machine == ELF_MACHINE_TYPE_RISC_V;
  if (!has_fill && pads_code_with_nops && section >= 0 &&
      (size_t)section < assembler->object.sections.length) {
    AssemblerSection* sect = assembler->object.sections.value.p[section];
    if ((sect->flags & SHF(execinstr)) != 0) {
      fill = -1;   // NOPs: padding inside code may be executed.
    }
  }
  AsmObjectAlignCurrentSectionWithFill(&assembler->object, (int)alignment,
                                       (int)fill, max_skip);
}

static int64_t EvaluateAlignmentAmount(Assembler* assembler) {
  assembler->parsing_layout_expression = true;
  int64_t amount = AssemblerEvaluateExpression(assembler);
  assembler->parsing_layout_expression = false;
  return amount;
}

static void HandleDirective_p2align(Assembler* assembler) {
  int64_t power = EvaluateAlignmentAmount(assembler);
  if (power < 0 || power > 30) {
    AssemblerError(assembler, "Invalid .p2align power %" PRId64, power);
    return;
  }
  AlignDirective(assembler, (int64_t)1 << power);
}

static void HandleDirective_balign(Assembler* assembler) {
  AlignDirective(assembler, EvaluateAlignmentAmount(assembler));
}

static void HandleDirective_align(Assembler* assembler) {
  // GNU `as` takes a byte count on x86 ELF and a power of 2 elsewhere.
  if (AssemblerTargetIsX86(assembler)) {
    HandleDirective_balign(assembler);
  } else {
    HandleDirective_p2align(assembler);
  }
}

static void SymbolDirective(Assembler* assembler,
                            AssemblerSymbolBinding binding) {
  if (AssemblerLookingAtSymbol(assembler)) {
    AssemblerSymbol* sym =
    AssemblerFindSymbol(assembler, assembler->lex.spelling.value);
    if (sym != NULL) {
      // A later reference can emit `.global name` after an inline definition
      // has already emitted `.weak name`.  ELF weak binding must survive that
      // redundant global declaration; otherwise two translation units that
      // use the same inline function become strong duplicate definitions.
      if (binding != SYM_BIND(global) ||
          sym->binding != SYM_BIND(weak)) {
        sym->binding = binding;
      }
      sym->exported = true;
    } else {
      // No symbol, add it as a global, but undefined.
      sym = NewAssemblerSymbol(assembler->lex.spelling.value,
                               assembler->object.current_section, SYM_TYPE(none),
                               binding, 0);
      AssemblerInsertSymbol(assembler, sym);
      sym->exported = true;
    }
    sym->explicit_local = binding == SYM_BIND(local);
    LexNextToken(&assembler->lex);
  } else {
    AssemblerError(assembler, "Symbol name expected");
  }
}

static void HandleDirective_globl(Assembler* assembler) {
  SymbolDirective(assembler, SYM_BIND(global));
}

static void HandleDirective_global(Assembler* assembler) {
  HandleDirective_globl(assembler);
}

static void DefineSymbolAlias(Assembler* assembler, const char* name,
                              AssemblerSymbol* real) {
  AssemblerSymbol* sym = AssemblerFindSymbol(assembler, name);
  if (sym == NULL) {
    sym = NewAssemblerSymbol(name, real->section, real->type, SYM_BIND(global),
                             real->value);
    AssemblerInsertSymbol(assembler, sym);
  }
  sym->defined = real->defined;
  sym->defined_pass = assembler->object.pass;
  sym->section = real->section;
  sym->value = real->value;
  sym->size = real->size;
  sym->type = real->type;
  sym->binding = SYM_BIND(global);
  sym->exported = true;
  sym->visibility = real->visibility;
}

// `.symver real, name@VER` and `.symver real, name@@VER`.
// The default version (`@@`) also publishes the unversioned name.
static void HandleDirective_symver(Assembler* assembler) {
  if (!AssemblerLookingAtSymbol(assembler)) {
    AssemblerError(assembler, "Symbol name expected in .symver");
    return;
  }
  String real_name;
  StringInit(&real_name, assembler->lex.spelling.value);
  LexNextToken(&assembler->lex);
  if (!LexMatch(&assembler->lex, TOK(comma))) {
    AssemblerError(assembler, "Missing comma in .symver");
    StringDestruct(&real_name);
    return;
  }
  String versioned;
  StringInit(&versioned, NULL);
  bool default_version = false;
  // The assembler lexes one line at a time.  After the last token,
  // LexNextToken reports TOK(bad) and leaves the previous spelling in
  // place, so the scan stops there.  `@` and `.` are identifier
  // characters, so `name@@VER` is normally one token.
  while (assembler->lex.current_token != TOK(eof) &&
         assembler->lex.current_token != TOK(bad) &&
         assembler->lex.current_token != TOK(semicolon)) {
    String piece = {0};
    LexCurrentTokenSpelling(&assembler->lex, &piece);
    if (piece.length > 0) {
      StringAppendString(&versioned, &piece);
    } else if (assembler->lex.current_token == TOK(number)) {
      StringAppendInt64(&versioned, assembler->lex.number);
    }
    StringDestruct(&piece);
    if (strstr(versioned.value, "@@") != NULL) {
      default_version = true;
    }
    LexNextToken(&assembler->lex);
  }
  AssemblerSymbol* real = AssemblerFindSymbol(assembler, real_name.value);
  if (real == NULL || !real->defined) {
    if (assembler->object.pass == 2) {
      AssemblerError(assembler, "Undefined symbol %s in .symver",
                     real_name.value);
    }
    StringDestruct(&real_name);
    StringDestruct(&versioned);
    return;
  }
  if (versioned.length == 0 || strchr(versioned.value, '@') == NULL) {
    AssemblerError(assembler, "Invalid version name in .symver");
  } else {
    DefineSymbolAlias(assembler, versioned.value, real);
    if (default_version) {
      char* at = strchr(versioned.value, '@');
      *at = '\0';
      DefineSymbolAlias(assembler, versioned.value, real);
    }
  }
  StringDestruct(&real_name);
  StringDestruct(&versioned);
}

static void HandleDirective_local(Assembler* assembler) {
  SymbolDirective(assembler, SYM_BIND(local));
}

static void HandleDirective_weak(Assembler* assembler) {
  SymbolDirective(assembler, SYM_BIND(weak));
}

// `.hidden`, `.protected`, and `.internal` take a comma-separated symbol list
// and set ELF visibility.  The symbol keeps its binding.
static void VisibilityDirective(Assembler* assembler, int visibility) {
  if (!AssemblerLookingAtSymbol(assembler)) {
    AssemblerError(assembler, "Symbol name expected");
    return;
  }
  for (;;) {
    if (!AssemblerLookingAtSymbol(assembler)) {
      AssemblerError(assembler, "Symbol name expected");
      return;
    }
    AssemblerSymbol* sym =
        AssemblerFindSymbol(assembler, assembler->lex.spelling.value);
    if (sym == NULL) {
      sym = NewAssemblerSymbol(assembler->lex.spelling.value,
                               assembler->object.current_section, SYM_TYPE(none),
                               SYM_BIND(local), 0);
      AssemblerInsertSymbol(assembler, sym);
    }
    sym->visibility = visibility;
    sym->exported = true;
    LexNextToken(&assembler->lex);
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      break;
    }
  }
}

static void HandleDirective_hidden(Assembler* assembler) {
  VisibilityDirective(assembler, 2);
}

static void HandleDirective_protected(Assembler* assembler) {
  VisibilityDirective(assembler, 3);
}

static void HandleDirective_internal(Assembler* assembler) {
  VisibilityDirective(assembler, 1);
}

static void HandleDirective_comm(Assembler* assembler) {
  if (AssemblerLookingAtSymbol(assembler)) {
    String name;
    StringInit(&name, assembler->lex.spelling.value);
    LexNextToken(&assembler->lex);
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      AssemblerError(assembler, "Missing size in .comm directive");
      StringDestruct(&name);
      return;
    }
    int32_t size = 0;
    if (LexLookingAt(&assembler->lex, TOK(number))) {
      size = (int32_t)assembler->lex.number;
      LexNextToken(&assembler->lex);
    }
    int32_t alignment = 1;
    if (LexMatch(&assembler->lex, TOK(comma))) {
      if (LexLookingAt(&assembler->lex, TOK(number))) {
        alignment = (int32_t)assembler->lex.number;
        LexNextToken(&assembler->lex);
      }
    }
    AssemblerSymbol* sym = AssemblerFindSymbol(assembler, name.value);
    if (sym != NULL && sym->explicit_local) {
      StringDestruct(&name);
      AssemblerAllocateLocalCommon(assembler, sym, size, alignment);
      return;
    }
    if (sym != NULL) {
      StringDestruct(&name);
      if (assembler->object.pass == 1 && sym->defined && sym->section != SHN_COM) {
        AssemblerError(assembler, "Duplicate common symbol %s", sym->name.value);
        return;
      }
      sym->exported = true;
      sym->defined = true;
      sym->defined_pass = assembler->object.pass;
      sym->section = SHN_COM;
      sym->value = 0;
      // Preserve a preceding `.weak`; do not promote weak commons to global.
      if (sym->binding != SYM_BIND(weak)) {
        sym->binding = SYM_BIND(global);
      }
    } else {
      // No symbol, add it as a global in the COM section..
      sym = NewAssemblerSymbol(name.value, SHN_COM,
                               SYM_TYPE(object), SYM_BIND(global), 0);
      StringDestruct(&name);
      sym->defined = true;
      sym->defined_pass = assembler->object.pass;
      AssemblerInsertSymbol(assembler, sym);
      sym->exported = true;
    }
    if (size > sym->size) {
      sym->size = size;
    }
    if (alignment > sym->alignment) {
      sym->alignment = alignment;
    }
  } else {
    AssemblerError(assembler, "Symbol name expected");
  }
}

// GNU as writes symbol and section types as @function or, on ARM where @
// starts a comment, %function.  AArch64 also accepts #function.  The lexer
// keeps '@' inside the identifier and returns '%' and '#' as their own tokens.
static bool ReadGasTypeName(Assembler* assembler, char* buf, size_t buflen) {
  bool percent = LexMatch(&assembler->lex, TOK(percent));
  bool hash = !percent && LexMatch(&assembler->lex, TOK(hash));
  if (!LexLookingAt(&assembler->lex, TOK(identifier))) {
    return false;
  }
  const char* spelling = assembler->lex.spelling.value;
  if (percent) {
    snprintf(buf, buflen, "%%%s", spelling);
  } else if (hash) {
    snprintf(buf, buflen, "#%s", spelling);
  } else {
    snprintf(buf, buflen, "%s", spelling);
  }
  LexNextToken(&assembler->lex);
  return true;
}

static bool GasTypeEquals(const char* token, const char* name) {
  if (strcmp(token, name) == 0) {
    return true;
  }
  return (token[0] == '@' || token[0] == '%' || token[0] == '#') &&
         strcmp(token + 1, name) == 0;
}

static void HandleDirective_syntax(Assembler* assembler) {
  // `.syntax unified` is the syntax this assembler already parses.
  if (LexLookingAt(&assembler->lex, TOK(identifier))) {
    LexNextToken(&assembler->lex);
  }
}

static void HandleDirective_arm(Assembler* assembler) {
  (void)assembler;
}

static void HandleDirective_type(Assembler* assembler) {
  if (AssemblerLookingAtSymbol(assembler)) {
    String name;
    StringInit(&name, assembler->lex.spelling.value);
    LexNextToken(&assembler->lex);
    if (LexMatch(&assembler->lex, TOK(comma))) {
      AssemblerSymbol* sym = AssemblerFindSymbol(assembler, name.value);
      if (sym == NULL) {
        // No symbol, add it as a local, but undefined.
        sym = NewAssemblerSymbol(name.value, assembler->object.current_section,
                                 SYM_TYPE(none), SYM_BIND(local), 0);
        AssemblerInsertSymbol(assembler, sym);
      }

      // If the symbol has a .type then it is exported to the object file.
      sym->exported = true;
      char type[64];
      if (ReadGasTypeName(assembler, type, sizeof(type))) {
        AssemblerSection* sect = sym->section == SHN_COM ? NULL :
          assembler->object.sections.value.p[sym->section];
        if (GasTypeEquals(type, "function")) {
          sym->type = SYM_TYPE(func);
        } else if (GasTypeEquals(type, "tls_object")) {
          sym->type = SYM_TYPE(tls);
        } else if (GasTypeEquals(type, "object")) {
          // An object is TLS if the section it's in has the TLS flag.
          if (sect != NULL && (sect->flags & SHF(tls)) != 0) {
            sym->type = SYM_TYPE(tls);
          } else {
            sym->type = SYM_TYPE(object);
          }
        } else {
          AssemblerError(assembler, "Invalid .type syntax; unsupported type %s",
                         type);
        }
      } else {
        AssemblerError(assembler, "Invalid .type syntax; missing type");
      }
    } else {
      AssemblerError(assembler, "Invalid .type syntax; no comma");
    }
    StringDestruct(&name);
  } else {
    AssemblerError(assembler, "Symbol name expected");
  }
}

static void HandleDirective_size(Assembler* assembler) {
  if (AssemblerLookingAtSymbol(assembler)) {
    String name;
    StringInit(&name, assembler->lex.spelling.value);
    LexNextToken(&assembler->lex);
    if (LexMatch(&assembler->lex, TOK(comma))) {
      AssemblerSymbol* sym = AssemblerFindSymbol(assembler, name.value);
      if (sym == NULL) {
        AssemblerError(assembler, "Undefined symbol %s in .size", name.value);
      } else {
        sym->size = (int32_t)AssemblerEvaluateExpression(assembler);
        sym->exported = true;
      }
    } else {
      AssemblerError(assembler, "Invalid .size syntax; no comma");
    }
    StringDestruct(&name);
  } else {
    AssemblerError(assembler, "Symbol name expected");
  }
}

static AssemblerSymbol* ExpressionPrimary(Assembler* assembler) {
  if (AssemblerLookingAtSymbol(assembler)) {
    if (assembler->object.pass == 1 && assembler->parsing_layout_expression) {
      assembler->object.requires_layout_pass = true;
    }
    String spelling = assembler->lex.spelling;
    AssemblerSymbol* sym = AssemblerFindSymbol(assembler, spelling.value);
    LexNextToken(&assembler->lex);
    if (sym == NULL) {
      sym = NewAssemblerSymbol(spelling.value, 0, SYM_TYPE(none),
                               SYM_BIND(global), 0);
      if (strcmp(spelling.value, ".") == 0) {
        sym->is_label = true;
        sym->defined = true;
        sym->section = assembler->object.current_section;
        sym->value = AssemblerCurrentAddress(assembler);
      } else {
        sym->exported = true;
        sym->defined = false;
      }
      AssemblerInsertSymbol(assembler, sym);
    }
    return sym;
  }
  return NULL;
}

static int EhTableWordRelocType(Assembler* assembler) {
  switch (assembler->object.elf_machine_type) {
    case ELF_MACHINE_TYPE_X86_64:
      return R_X86_64_PC32;
    case ELF_MACHINE_TYPE_X86:
      return R_386_PC32;
    case ELF_MACHINE_TYPE_AARCH64:
      return R_AARCH64_PREL32;
    default:
      return assembler->object.reloc_types[kRelocSet32];
  }
}

static bool IsEhTableSection(const Assembler* assembler) {
  if (assembler->object.current_section < 0 ||
      (size_t)assembler->object.current_section >= assembler->object.sections.length) {
    return false;
  }
  AssemblerSection* section =
      assembler->object.sections.value.p[assembler->object.current_section];
  if (section->name == NULL) {
    return false;
  }
  if (assembler->object.elf_machine_type == ELF_MACHINE_TYPE_ARM &&
      (strcmp(section->name->value, ".ARM.exidx") == 0 ||
       strcmp(section->name->value, ".ARM.extab") == 0)) {
    return true;
  }
  return strcmp(section->name->value, ".gcc_except_table") == 0 ||
         strcmp(section->name->value, ".eh_frame") == 0;
}

int AssemblerRelocTypeForWord(Assembler* assembler) {
  if (IsEhTableSection(assembler)) {
    if (assembler->object.elf_machine_type == ELF_MACHINE_TYPE_ARM) {
      // EHABI prel31 fields must be written as `sym(prel31)`, as for GNU as.
      return R_ARM_REL32;
    }
    return EhTableWordRelocType(assembler);
  }
  return assembler->object.reloc_types[kRelocSet32];
}

// Parses an optional ARM `(prel31)` relocation operator after a symbol.
static bool MatchPrel31Operator(Assembler* assembler) {
  if (assembler->object.elf_machine_type != ELF_MACHINE_TYPE_ARM ||
      !LexLookingAt(&assembler->lex, TOK(lparen))) {
    return false;
  }
  LexNextToken(&assembler->lex);
  if (!LexLookingAt(&assembler->lex, TOK(identifier)) ||
      strcmp(assembler->lex.spelling.value, "prel31") != 0) {
    AssemblerError(assembler, "unsupported relocation operator");
    return false;
  }
  LexNextToken(&assembler->lex);
  if (!LexMatch(&assembler->lex, TOK(rparen))) {
    AssemblerError(assembler, "expected ')' after relocation operator");
  }
  return true;
}

// We only support simple expressions involving assembler symbols.  These can
// only be symbols separated by + or -.  They generate relocations for the
// symbols.
// If all symbols are labels we can do the calculations here since their
// values are known relative to their section at assembly time.
static int64_t SimpleSymbolExpression(Assembler* assembler, int bits) {
  AssemblerSymbol* left = ExpressionPrimary(assembler);
  if (left == NULL) {
    return 0;
  }
  bool prel31 = bits == 32 && MatchPrel31Operator(assembler);
  if (assembler->object.pass != ASM_OBJECT_FINAL_PASS) {
    while (!prel31 && (LexLookingAt(&assembler->lex, TOK(plus)) ||
                       LexLookingAt(&assembler->lex, TOK(minus)))) {
      LexNextToken(&assembler->lex);
      if (LexLookingAt(&assembler->lex, TOK(number))) {
        LexNextToken(&assembler->lex);
      } else if (ExpressionPrimary(assembler) == NULL) {
        break;
      }
    }
    return 0;
  }
  if (prel31) {
    AssemblerAddRelocation(
        assembler,
        NewAssemblerRelocation(left, R_ARM_PREL31,
                               assembler->object.current_section,
                               (int32_t)AssemblerCurrentAddress(assembler), 0));
    return 0;
  }
  int reloc_index = kRelocSet32;
  (void)reloc_index;
  switch (bits) {
    case 16:
      reloc_index = kRelocSet16;
      break;
    case 32:
      reloc_index = kRelocSet32;
      break;
    case 64:
      reloc_index = kRelocSet64;
      break;
    default:
      abort();
  }
  Vector relocations = {0};

  // TODO: an optimization here would be to check for an internal label
  // and use its section symbol plus an addend instead of exporting the
  // label.  Maybe later.  The problem is that the section symbols aren't
  // created until we add the sections to the ELF file.
  int initial_reloc_type =
      bits == 32 ? AssemblerRelocTypeForWord(assembler)
                 : assembler->object.reloc_types[reloc_index];
  AssemblerRelocation* reloc = NewAssemblerRelocation(
      left, initial_reloc_type, assembler->object.current_section,
      (int32_t)AssemblerCurrentAddress(assembler), 0);
  
  VectorAppend(&relocations, reloc);
  // Same-section label differences (e.g. `.func_end_add-add` or
  // `.PCend-.PCbegin`) are position-independent constants, even when the
  // expression is written into another section such as `.debug_info`.
  bool known_values =
      left->is_label && left->defined && !assembler->object.absolute;
  // A lone `label` (or otherwise unbalanced expression) is section-base
  // relative, so it MUST keep its relocation for the linker to patch in the
  // final address; folding it to the assembly-time section offset would leave
  // a bogus small value at run time.
  int additive_terms = 1;
  int subtractive_terms = 0;
  int64_t constant_addend = 0;
  // The labels' values with their signs.  Some targets give additions and
  // subtractions the same relocation type, so the sign is kept here.
  int64_t label_sum = left->value;

  while (LexLookingAt(&assembler->lex, TOK(plus)) ||
         LexLookingAt(&assembler->lex, TOK(minus))) {
    Token tok = assembler->lex.current_token;
    LexNextToken(&assembler->lex);
    if (LexLookingAt(&assembler->lex, TOK(number))) {
      int64_t value = assembler->lex.number;
      LexNextToken(&assembler->lex);
      constant_addend += tok == TOK(plus) ? value : -value;
      continue;
    }
    AssemblerSymbol* right = ExpressionPrimary(assembler);
    if (right == NULL) {
      break;
    }
    int reloc_type = 0;
    if (bits == 64) {
      reloc_type = tok == TOK(plus) ? kRelocAdd64 : kRelocSub64;
    } else if (bits == 32) {
      reloc_type = tok == TOK(plus) ? kRelocAdd32 : kRelocSub32;
    } else if (bits == 16) {
      reloc_type = tok == TOK(plus) ? kRelocAdd16 : kRelocSub16;
    } else {
      assert(false);
    }
    AssemblerRelocation* reloc = NewAssemblerRelocation(
                right, assembler->object.reloc_types[reloc_type], assembler->object.current_section,
                            (int32_t)AssemblerCurrentAddress(assembler), 0);
    known_values &= right->is_label && right->defined &&
                    right->section == left->section;
    if (tok == TOK(plus)) {
      additive_terms++;
      label_sum += right->value;
    } else {
      subtractive_terms++;
      label_sum -= right->value;
    }
    VectorAppend(&relocations, reloc);
  }
  ((AssemblerRelocation*)relocations.value.p[0])->addend += constant_addend;
  int64_t value = constant_addend;
  if (known_values && additive_terms == subtractive_terms) {
    value += label_sum;
    VectorDestructWithContents(&relocations,
                               (VectorElementDestructor)AssemblerRelocationDestruct, /*free_element=*/true);
  } else if (relocations.length == 2 && additive_terms == 1 &&
             subtractive_terms == 1) {
    AssemblerRelocation* add_reloc = relocations.value.p[0];
    AssemblerRelocation* sub_reloc = relocations.value.p[1];
    bool sub_is_dot = sub_reloc->symbol->name.value[0] == '.' &&
                      sub_reloc->symbol->name.value[1] == '\0';
    bool direct_pcrel32 =
        assembler->object.elf_machine_type == ELF_MACHINE_TYPE_X86_64 ||
        assembler->object.elf_machine_type == ELF_MACHINE_TYPE_X86 ||
        assembler->object.elf_machine_type == ELF_MACHINE_TYPE_AARCH64 ||
        assembler->object.elf_machine_type == ELF_MACHINE_TYPE_ARM;
    if (direct_pcrel32 &&
        (sub_is_dot ||
         (sub_reloc->symbol->is_label && sub_reloc->symbol->defined &&
          sub_reloc->symbol->section == assembler->object.current_section &&
          sub_reloc->type == assembler->object.reloc_types[kRelocSub32]))) {
      int64_t addend = add_reloc->addend;
      if (!sub_is_dot) {
        addend += (int64_t)AssemblerCurrentAddress(assembler) -
                  sub_reloc->symbol->value;
      }
      AssemblerRelocation* merged = NewAssemblerRelocation(
          add_reloc->symbol, AssemblerRelocTypeForWord(assembler),
          assembler->object.current_section,
          (int32_t)AssemblerCurrentAddress(assembler), addend);
      VectorDestructWithContents(
          &relocations, (VectorElementDestructor)AssemblerRelocationDestruct,
          /*free_element=*/true);
      AssemblerAddRelocation(assembler, merged);
    } else {
      // The two halves of an RISC-V .eh_frame PC delta must both be
      // arithmetic relocations. An absolute R_RISCV_32 would also request
      // a dynamic pointer relocation, overwriting the adjacent FDE range
      // on RV64. Keep the constant addend only in the field for ADD32.
      if (assembler->object.elf_machine_type == ELF_MACHINE_TYPE_RISC_V &&
          bits == 32 && IsEhTableSection(assembler)) {
        add_reloc->type = R_RISCV_ADD32;
        add_reloc->addend = 0;
      }
      for (size_t i = 0; i < relocations.length; i++) {
        AssemblerAddRelocation(assembler, relocations.value.p[i]);
      }
    }
    VectorDestruct(&relocations);
  } else {
    for (size_t i = 0; i < relocations.length; i++) {
      AssemblerAddRelocation(assembler, relocations.value.p[i]);
    }
    VectorDestruct(&relocations);
  }
  return value;
}

static int64_t EvaluateDataDirectiveValue(Assembler* assembler) {
  return AssemblerEvaluateExpression(assembler);
}

static void HandleDataDirective(Assembler* assembler, int bits) {
  while (!LexEof(&assembler->lex)) {
    int64_t value = EvaluateDataDirectiveValue(assembler);
    switch (bits) {
      case 8:
        AssemblerEmitByte(assembler, assembler->object.current_section,
                          (uint8_t)value);
        break;
      case 16:
        AssemblerEmitHalf(assembler, assembler->object.current_section,
                          (uint16_t)value);
        break;
      case 32:
        AssemblerEmitWord(assembler, assembler->object.current_section,
                          (uint32_t)value);
        break;
      case 64:
        // This is not handled here.
        assert(false);
        break;
      default:
        assert(false);
    }
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      break;
    }
  }
}

static void HandleDirective_space(Assembler* assembler) {
  assembler->parsing_layout_expression = true;
  int64_t num_bytes = AssemblerEvaluateExpression(assembler);
  assembler->parsing_layout_expression = false;
  if (num_bytes < 0) {
    AssemblerError(assembler, "Invalid .space size %" PRId64 "", num_bytes);
    return;
  }
  int value = 0;
  if (LexMatch(&assembler->lex, TOK(comma))) {
    value = (int)AssemblerEvaluateExpression(assembler);
  }
  AsmObjectEmitFill(&assembler->object, assembler->object.current_section,
                    num_bytes, value);
}

static void HandleDirective_zero(Assembler* assembler) {
  HandleDirective_space(assembler);
}

static void HandleDirective_skip(Assembler* assembler) {
  HandleDirective_space(assembler);
}

// A string output with optional \0 after the characters.
static void StringDirective(Assembler* assembler, bool append_zero) {
  for (;;) {
    if (LexLookingAt(&assembler->lex, TOK(string))) {
      String str;
      StringInit(&str, assembler->lex.spelling.value);
      for (size_t i = 0; i < str.length + append_zero; i++) {
        AssemblerEmitByte(assembler, assembler->object.current_section, str.value[i]);
      }
      StringDestruct(&str);
      LexNextToken(&assembler->lex);
    } else {
      AssemblerError(assembler, "Missing string for string directive");
    }
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      break;
    }
  }
}

static void HandleDirective_asciz(Assembler* assembler) {
  StringDirective(assembler, true);
}

static void AssemblerEmitUleb128(Assembler* assembler, uint64_t value) {
  do {
    uint8_t byte = (uint8_t)(value & 0x7f);
    value >>= 7;
    if (value != 0) {
      byte |= 0x80;
    }
    AssemblerEmitByte(assembler, assembler->object.current_section, byte);
  } while (value != 0);
}

static void AssemblerEmitSleb128(Assembler* assembler, int64_t value) {
  int more = 1;
  while (more) {
    uint8_t byte = (uint8_t)(value & 0x7f);
    value >>= 7;
    if ((value == 0 && (byte & 0x40) == 0) ||
        (value == -1 && (byte & 0x40) != 0)) {
      more = 0;
    } else {
      byte |= 0x80;
    }
    AssemblerEmitByte(assembler, assembler->object.current_section, byte);
  }
}

static void HandleDirective_uleb128(Assembler* assembler) {
  assembler->parsing_layout_expression = true;
  int64_t value = AssemblerEvaluateExpression(assembler);
  assembler->parsing_layout_expression = false;
  if (value < 0) {
    AssemblerError(assembler, "Invalid .uleb128 value %" PRId64 "", value);
    return;
  }
  AssemblerEmitUleb128(assembler, (uint64_t)value);
}

static void HandleDirective_sleb128(Assembler* assembler) {
  assembler->parsing_layout_expression = true;
  int64_t value = AssemblerEvaluateExpression(assembler);
  assembler->parsing_layout_expression = false;
  AssemblerEmitSleb128(assembler, value);
}

static void HandleDirective_string(Assembler* assembler) {
  StringDirective(assembler, true);
}

static void HandleDirective_ascii(Assembler* assembler) {
  StringDirective(assembler, false);
}

static void HandleDirective_byte(Assembler* assembler) {
  HandleDataDirective(assembler, 8);
}

static void HandleDirective_hword(Assembler* assembler) {
  while (!LexEof(&assembler->lex)) {
    if (AssemblerLookingAtSymbol(assembler)) {
      int16_t value = (int16_t)SimpleSymbolExpression(assembler, 16);
      AssemblerEmitHalf(assembler, assembler->object.current_section, value);
    } else {
      int16_t value = (int16_t)EvaluateDataDirectiveValue(assembler);
      AssemblerEmitHalf(assembler, assembler->object.current_section, value);
    }
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      break;
    }
  }}

static void HandleDirective_short(Assembler* assembler) {
  HandleDirective_hword(assembler);
}


// 32-bit values can refer to a symbol.  If this is case the lower 32 bits of
// the symbol will be used.  If a relocation is needed, the
// reloc_types[kRelocSet32] will be emitted.
static void Emit32BitValues(Assembler* assembler) {
  while (!LexEof(&assembler->lex)) {
    if (AssemblerLookingAtSymbol(assembler)) {
      size_t reloc_count = assembler->object.relocations.length;
      int32_t value = (int32_t)SimpleSymbolExpression(assembler, 32);
      AssemblerEmitWord(assembler, assembler->object.current_section, value);
      int32_t field_offset =
          (int32_t)AssemblerCurrentAddress(assembler) - (int32_t)sizeof(int32_t);
      for (size_t i = reloc_count; i < assembler->object.relocations.length; i++) {
        AssemblerRelocation* reloc =
            (AssemblerRelocation*)assembler->object.relocations.value.p[i];
        reloc->offset = field_offset;
      }
    } else {
      int32_t value = (int32_t)EvaluateDataDirectiveValue(assembler);
      AssemblerEmitWord(assembler, assembler->object.current_section, value);
    }
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      break;
    }
  }
}

static void HandleDirective_2byte(Assembler* assembler) {
  HandleDirective_short(assembler);
}

// As in GNU as, `.word` is the machine word: 2 bytes on x86, 4 elsewhere.
// `.prel31 symbol` is the EHABI 31-bit relative word.  It is not written as
// `symbol(prel31)` because that form is a function-like macro invocation when
// the symbol name is also a macro (`gzgetc` in zlib).
static void HandleDirective_prel31(Assembler* assembler) {
  AssemblerSymbol* symbol = ExpressionPrimary(assembler);
  if (symbol == NULL) {
    AssemblerError(assembler, "expected symbol after .prel31");
    return;
  }
  if (assembler->object.pass == ASM_OBJECT_FINAL_PASS) {
    AssemblerAddRelocation(
        assembler,
        NewAssemblerRelocation(symbol, R_ARM_PREL31,
                               assembler->object.current_section,
                               (int32_t)AssemblerCurrentAddress(assembler), 0));
  }
  AssemblerEmitWord(assembler, assembler->object.current_section, 0);
}

static void HandleDirective_word(Assembler* assembler) {
  if (assembler->object.elf_machine_type == ELF_MACHINE_TYPE_X86_64 ||
      assembler->object.elf_machine_type == ELF_MACHINE_TYPE_X86) {
    HandleDirective_hword(assembler);
  } else {
    Emit32BitValues(assembler);
  }
}

static void HandleDirective_4byte(Assembler* assembler) {
  Emit32BitValues(assembler);
}

static void HandleDirective_long(Assembler* assembler) {
  Emit32BitValues(assembler);
}

static void HandleDirective_int(Assembler* assembler) {
  Emit32BitValues(assembler);
}

static void HandleDirective_quad(Assembler* assembler) {
  HandleDirective_8byte(assembler);
}

static void HandleDirective_8byte(Assembler* assembler) {
  while (!LexEof(&assembler->lex)) {
    if (AssemblerLookingAtSymbol(assembler)) {
      int64_t value = SimpleSymbolExpression(assembler, 64);
      AssemblerEmitLong(assembler, assembler->object.current_section, value);
    } else {
      int64_t value = EvaluateDataDirectiveValue(assembler);
      AssemblerEmitLong(assembler, assembler->object.current_section, value);
    }
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      break;
    }
  }
}

static int DefaultSectionAlignment(const Assembler* assembler,
                                   const char* name) {
  // The 6502 can fetch instructions and data at any byte address.  Requiring
  // eight-byte input-section alignment only inserts unreachable zero padding
  // between linked objects.
  if (assembler->object.elf_machine_type == ELF_MACHINE_TYPEW65C02) {
    return 1;
  }
  // GNU ld parses .eh_frame as a packed list of CIEs and FDEs, so padding
  // between objects' contributions must stay within 4-byte alignment.
  return strcmp(name, ".eh_frame") == 0 ? 4 : 8;
}

static bool IsMachOSectionName(const char* name) {
  return name != NULL && name[0] == '_' && name[1] == '_';
}

static void MapMachOSectionName(String* name, const char* section,
                                int32_t* flags, int32_t* type) {
  const char* mapped = name->value;
  *flags = SHF(alloc);
  *type = SHT(progbits);
  if (strcmp(name->value, "__TEXT") == 0 &&
      (section == NULL || strcmp(section, "__text") == 0)) {
    mapped = ".text";
    *flags = SHF(alloc) | SHF(execinstr);
  } else if (strcmp(name->value, "__DATA") == 0 && section != NULL &&
             strcmp(section, "__bss") == 0) {
    mapped = ".bss";
    *flags = SHF(alloc) | SHF(write);
    *type = SHT(nobits);
  } else if (strcmp(name->value, "__DATA") == 0) {
    mapped = ".data";
    *flags = SHF(alloc) | SHF(write);
  } else if (section != NULL && strcmp(section, "__const") == 0) {
    mapped = ".rodata";
  }
  if (mapped != name->value) {
    StringSet(name, mapped);
  }
}

static void AssemblerUseSection(Assembler* assembler, int section,
                                int subsection);

static void HandleDirective_section(Assembler* assembler) {
  if (LexLookingAt(&assembler->lex, TOK(identifier)) ||
      LexLookingAt(&assembler->lex, TOK(string))) {
    String* name = NewString(assembler->lex.spelling.value);
    LexNextToken(&assembler->lex);

    int32_t flags = 0;
    int32_t type = SHT(null);
    int alignment = DefaultSectionAlignment(assembler, name->value);
    int subsection = 0;
    if (IsMachOSectionName(name->value) &&
        LexMatch(&assembler->lex, TOK(comma)) &&
        (LexLookingAt(&assembler->lex, TOK(identifier)) ||
         LexLookingAt(&assembler->lex, TOK(string)))) {
      String section;
      StringInit(&section, assembler->lex.spelling.value);
      LexNextToken(&assembler->lex);
      MapMachOSectionName(name, section.value, &flags, &type);
      StringDestruct(&section);
      while (LexMatch(&assembler->lex, TOK(comma))) {
        if (LexLookingAt(&assembler->lex, TOK(identifier)) ||
            LexLookingAt(&assembler->lex, TOK(string))) {
          LexNextToken(&assembler->lex);
        } else {
          break;
        }
      }
    } else if (LexMatch(&assembler->lex, TOK(comma))) {
      if (LexLookingAt(&assembler->lex, TOK(number))) {
        subsection = (int)AssemblerEvaluateExpression(assembler);
        if (LexMatch(&assembler->lex, TOK(comma)) &&
            (LexLookingAt(&assembler->lex, TOK(identifier)) ||
             LexLookingAt(&assembler->lex, TOK(string)))) {
          // Flags follow the subsection.
        } else {
          goto section_ready;
        }
      }
      if (LexLookingAt(&assembler->lex, TOK(identifier)) ||
          LexLookingAt(&assembler->lex, TOK(string))) {
        for (size_t i = 0; assembler->lex.spelling.value[i] != '\0'; i++) {
          switch (assembler->lex.spelling.value[i]) {
            case 'a':
              flags |= SHF(alloc);
              break;
            case 'w':
              flags |= SHF(write);
              break;
            case 'x':
              flags |= SHF(execinstr);
              break;
            case 'M':
              flags |= SHF(merge);
              break;
            case 'S':
              flags |= SHF(strings);
              break;
            case 'T':
              flags |= SHF(tls);
              break;
            case 'L':
              flags |= SHF(link_order);
              break;
          }
        }
        LexNextToken(&assembler->lex);
        if (LexMatch(&assembler->lex, TOK(comma))) {
          // Type argument.  ARM uses %progbits because @ starts a comment.
          char type_name[64];
          if (ReadGasTypeName(assembler, type_name, sizeof(type_name))) {
            if (GasTypeEquals(type_name, "progbits")) {
              type = SHT(progbits);
            } else if (GasTypeEquals(type_name, "nobits")) {
              type = SHT(nobits);
            } else if (GasTypeEquals(type_name, "init_array")) {
              type = SHT(init_array);
            } else if (GasTypeEquals(type_name, "fini_array")) {
              type = SHT(fini_array);
            } else if (GasTypeEquals(type_name, "preinit_array")) {
              type = SHT(preinit_array);
            } else if (GasTypeEquals(type_name, "note")) {
              type = SHT(note);
            } else if (GasTypeEquals(type_name, "unwind")) {
              type = SHT(ARM_EXIDX);
            }
          }
        }
      }
    }
    // Allow alignment (extension, not present in GNU as).
    if (LexMatch(&assembler->lex, TOK(comma))) {
      alignment = (int)AssemblerEvaluateExpression(assembler);
    }
  section_ready:;
    int section;
    if (assembler->object.pass == 1) {
      section = AssemblerFindSection(assembler, name);
      if (section == -1) {
        section = AssemblerAddSection(assembler, name, type, flags, alignment);
      } else {
        StringDelete(name);
      }
    } else {
      section = AssemblerFindSection(assembler, name);
      StringDelete(name);
    }
    if (section == -1) {
      AssemblerError(assembler, "Bad .section directive");
    } else {
      AssemblerUseSection(assembler, section, subsection);
    }
  } else {
    AssemblerError(assembler, "Missing section name");
  }
}

static int CurrentSubsection(const Assembler* assembler) {
  if (assembler->object.current_section < 0 ||
      (size_t)assembler->object.current_section >=
          assembler->object.sections.length) {
    return 0;
  }
  AssemblerSection* section =
      assembler->object.sections.value.p[assembler->object.current_section];
  return section->current_subsection;
}

static void AssemblerUseSection(Assembler* assembler, int section,
                                int subsection) {
  assembler->previous_section = assembler->object.current_section;
  assembler->previous_subsection = CurrentSubsection(assembler);
  assembler->object.current_section = section;
  if (!AsmObjectSelectSubsection(&assembler->object, subsection)) {
    AssemblerError(assembler, "subsection %d is out of range", subsection);
  }
}

static bool DirectiveHasArgument(const Assembler* assembler) {
  const Lex* lex = &assembler->lex;
  if (lex->current_token == TOK(eof) || lex->current_token == TOK(semicolon) ||
      lex->current_token == TOK(bad)) {
    return false;
  }
  return lex->pos < lex->line.length ||
         lex->current_token == TOK(number) ||
         lex->current_token == TOK(identifier) ||
         lex->current_token == TOK(string) ||
         lex->current_token == TOK(minus) ||
         lex->current_token == TOK(plus) ||
         lex->current_token == TOK(lparen);
}

static void HandleDirective_text(Assembler* assembler) {
  int subsection = 0;
  if (DirectiveHasArgument(assembler)) {
    subsection = (int)AssemblerEvaluateExpression(assembler);
  }
  int old_section = assembler->object.current_section;
  int old_subsection = CurrentSubsection(assembler);
  AssemblerSelectTextSection(assembler);
  assembler->previous_section = old_section;
  assembler->previous_subsection = old_subsection;
  if (!AsmObjectSelectSubsection(&assembler->object, subsection)) {
    AssemblerError(assembler, "subsection %d is out of range", subsection);
  }
}

void AssemblerSelectTextSection(Assembler* assembler) {
  String* name = NewString(".text");
  int section;
  if (assembler->object.pass == 1) {
    section = AssemblerFindSection(assembler, name);
    if (section == -1) {
      section = AssemblerAddSection(
          assembler, name, SHT(progbits), SHF(alloc) | SHF(execinstr),
          DefaultSectionAlignment(assembler, name->value));
    } else {
      StringDelete(name);
    }
  } else {
    section = AssemblerFindSection(assembler, name);
    StringDelete(name);
  }
  assert(section != -1);
  assembler->object.current_section = section;
}

static void HandleDirective_data(Assembler* assembler) {
  int subsection = 0;
  if (DirectiveHasArgument(assembler)) {
    subsection = (int)AssemblerEvaluateExpression(assembler);
  }
  int old_section = assembler->object.current_section;
  int old_subsection = CurrentSubsection(assembler);
  String* name = NewString(".data");
  int section;
  if (assembler->object.pass == 1) {
    section = AssemblerFindSection(assembler, name);
    if (section == -1) {
      section = AssemblerAddSection(
          assembler, name, SHT(progbits), SHF(write) | SHF(alloc),
          DefaultSectionAlignment(assembler, name->value));
    } else {
      StringDelete(name);
    }
  } else {
    section = AssemblerFindSection(assembler, name);
    StringDelete(name);
  }
  assert(section != -1);
  assembler->previous_section = old_section;
  assembler->previous_subsection = old_subsection;
  assembler->object.current_section = section;
  if (!AsmObjectSelectSubsection(&assembler->object, subsection)) {
    AssemblerError(assembler, "subsection %d is out of range", subsection);
  }
}

static void HandleDirective_file(Assembler* assembler) {
  int index = -1;
  if (LexLookingAt(&assembler->lex, TOK(number))) {
    // The index is optional.  In DWARF output format it will contain the
    // index into the file table in the debug_line section.
    index = (int)assembler->lex.number;
    LexNextToken(&assembler->lex);
  }

  String filename = {0};
  if (LexLookingAt(&assembler->lex, TOK(string))) {
    StringSet(&filename, assembler->lex.spelling.value);
    if (index == -1) {
      StringSet(&assembler->object.filename, assembler->lex.spelling.value);
    }
    LexNextToken(&assembler->lex);
  } else {
    AssemblerError(assembler, "Missing filename string in .file directive");
  }
  // A .file without an index only names the object for the assembler. A
  // numbered .file is a DWARF line-table entry. Adding both inserted the
  // primary source twice and shifted every .loc file number.
  if (assembler->object.pass == 1 && index != -1) {
    DwarfAddFile(&assembler->object.dwarf, &filename);
  }
  StringDestruct(&filename);
}

static void HandleDirective_loc(Assembler* assembler) {
  int file = 0;
  int line = 0;
  int col = 0;

  if (LexLookingAt(&assembler->lex, TOK(number))) {
    file = (int)assembler->lex.number;
    LexNextToken(&assembler->lex);
  }

  if (LexLookingAt(&assembler->lex, TOK(number))) {
    line = (int)assembler->lex.number;
    LexNextToken(&assembler->lex);
  }

  if (LexLookingAt(&assembler->lex, TOK(number))) {
    col = (int)assembler->lex.number;
    LexNextToken(&assembler->lex);
  }

  if (assembler->object.pass == 1) {
    DwarfAddLocation(&assembler->object.dwarf, file, line, col,
                     assembler->object.current_section,
                     AssemblerCurrentAddress(assembler));
  }
}

static void HandleDirective_option(Assembler* assembler) {
  while (LexLookingAt(&assembler->lex, TOK(identifier))) {
    if (StringEqual(&assembler->lex.spelling, "pic")) {
      assembler->object.pic = true;
    }
    LexNextToken(&assembler->lex);
    if (!LexMatch(&assembler->lex, TOK(comma))) {
      break;
    }
  }
}

typedef enum {
  kAssignSet,
  kAssignEquiv,
  kAssignEqv,
} SymbolAssignKind;

static void AssignSymbol(Assembler* assembler, SymbolAssignKind kind) {
  if (!AssemblerLookingAtSymbol(assembler)) {
    AssemblerError(assembler, "symbol name expected");
    return;
  }
  String name;
  StringInit(&name, assembler->lex.spelling.value);
  LexNextToken(&assembler->lex);
  LexMatch(&assembler->lex, TOK(comma));

  if (kind == kAssignEqv) {
    ASTNode* expression = AssemblerCaptureExpression(assembler);
    AssemblerSymbol* sym = AssemblerFindSymbol(assembler, name.value);
    if (sym != NULL && sym->defined && !sym->is_constant && !sym->is_eqv &&
        assembler->object.pass == 1) {
      AssemblerError(assembler, "symbol `%s' is already defined", name.value);
      AssemblerReleaseExpression(expression);
      StringDestruct(&name);
      return;
    }
    if (sym == NULL) {
      if (assembler->object.pass != 1) {
        AssemblerReleaseExpression(expression);
        StringDestruct(&name);
        return;
      }
      sym = NewAssemblerSymbol(name.value, assembler->object.current_section,
                               SYM_TYPE(none), SYM_BIND(local), 0);
      AssemblerInsertSymbol(assembler, sym);
    }
    AssemblerSetEqvExpression(sym, expression);
    sym->defined_pass = assembler->object.pass;
    StringDestruct(&name);
    return;
  }

  AssemblerSymbol* target = NULL;
  int64_t addend = 0;
  if (!AssemblerEvaluateRelocatableExpression(assembler, &target, &addend)) {
    if (assembler->object.pass == ASM_OBJECT_FINAL_PASS) {
      AssemblerError(assembler, "Invalid expression");
    }
    StringDestruct(&name);
    return;
  }
  AssemblerSymbol* sym = AssemblerFindSymbol(assembler, name.value);
  if (target != NULL) {
    // `.set alias, target` names the same address as `target`.  A later
    // pass fills in the value once the target label is defined.
    if (sym != NULL && sym->defined && !sym->is_constant && sym->is_label) {
      if (assembler->object.pass == 1) {
        AssemblerError(assembler, "symbol `%s' is already defined", name.value);
      }
      StringDestruct(&name);
      return;
    }
    if (sym == NULL) {
      if (assembler->object.pass != 1) {
        StringDestruct(&name);
        return;
      }
      sym = NewAssemblerSymbol(name.value, target->section, target->type,
                               SYM_BIND(local), target->value + addend);
      AssemblerInsertSymbol(assembler, sym);
    }
    if (target->defined) {
      sym->defined = true;
      sym->defined_pass = assembler->object.pass;
      sym->is_constant = false;
      sym->section = target->section;
      sym->value = target->value + addend;
      sym->size = target->size;
      if (target->type != SYM_TYPE(none)) {
        sym->type = target->type;
      }
    }
    StringDestruct(&name);
    return;
  }
  int64_t value = addend;
  if (sym != NULL && sym->defined && !sym->is_constant) {
    if (assembler->object.pass == 1) {
      AssemblerError(assembler, "symbol `%s' is already defined", name.value);
    }
    StringDestruct(&name);
    return;
  }
  if (sym != NULL && sym->defined && kind == kAssignEquiv) {
    if (assembler->object.pass == 1) {
      AssemblerError(assembler, "symbol `%s' is already defined", name.value);
      StringDestruct(&name);
      return;
    }
    sym->value = value;
    sym->defined_pass = assembler->object.pass;
    StringDestruct(&name);
    return;
  }
  if (sym == NULL) {
    sym = NewAssemblerSymbol(name.value, assembler->object.current_section,
                             SYM_TYPE(none), SYM_BIND(local), value);
    sym->defined = true;
    sym->defined_pass = assembler->object.pass;
    sym->is_constant = true;
    AssemblerInsertSymbol(assembler, sym);
  } else {
    sym->defined = true;
    sym->defined_pass = assembler->object.pass;
    sym->is_constant = true;
    sym->value = value;
    sym->section = assembler->object.current_section;
  }
  StringDestruct(&name);
}

static void HandleDirective_set(Assembler* assembler) {
  AssignSymbol(assembler, kAssignSet);
}

static void HandleDirective_equ(Assembler* assembler) {
  AssignSymbol(assembler, kAssignSet);
}

static void HandleDirective_equiv(Assembler* assembler) {
  AssignSymbol(assembler, kAssignEquiv);
}

static void HandleDirective_eqv(Assembler* assembler) {
  AssignSymbol(assembler, kAssignEqv);
}

typedef struct {
  int section;
  int subsection;
} SectionPlace;

static void HandleDirective_pushsection(Assembler* assembler) {
  int errors = assembler->num_errors;
  int old_section = assembler->object.current_section;
  int old_subsection = CurrentSubsection(assembler);
  HandleDirective_section(assembler);
  if (assembler->num_errors != errors) {
    return;
  }
  SectionPlace* place = malloc(sizeof(SectionPlace));
  if (place == NULL) {
    AssemblerError(assembler, "out of memory");
    return;
  }
  place->section = old_section;
  place->subsection = old_subsection;
  VectorAppend(&assembler->section_stack, place);
}

static void HandleDirective_popsection(Assembler* assembler) {
  if (assembler->section_stack.length == 0) {
    AssemblerError(assembler, ".popsection without .pushsection");
    return;
  }
  SectionPlace* place =
      assembler->section_stack.value.p[assembler->section_stack.length - 1];
  VectorPop(&assembler->section_stack);
  AssemblerUseSection(assembler, place->section, place->subsection);
  free(place);
}

static void HandleDirective_previous(Assembler* assembler) {
  if (assembler->previous_section < 0) {
    AssemblerError(assembler, "no previous section");
    return;
  }
  AssemblerUseSection(assembler, assembler->previous_section,
                      assembler->previous_subsection);
}

static void HandleDirective_subsection(Assembler* assembler) {
  int subsection = (int)AssemblerEvaluateExpression(assembler);
  AssemblerUseSection(assembler, assembler->object.current_section, subsection);
}

static bool ReadDirectiveString(Assembler* assembler, String* text) {
  if (!LexLookingAt(&assembler->lex, TOK(string))) {
    AssemblerError(assembler, "quoted string expected");
    return false;
  }
  StringInit(text, assembler->lex.spelling.value);
  LexNextToken(&assembler->lex);
  return true;
}

static void HandleDirective_err(Assembler* assembler) {
  AssemblerError(assembler, ".err encountered");
}

static void HandleDirective_error(Assembler* assembler) {
  String text;
  if (!ReadDirectiveString(assembler, &text)) {
    return;
  }
  AssemblerError(assembler, "%s", text.value);
  StringDestruct(&text);
}

static void HandleDirective_warning(Assembler* assembler) {
  String text;
  if (!ReadDirectiveString(assembler, &text)) {
    return;
  }
  if (assembler->object.pass == ASM_OBJECT_FINAL_PASS) {
    AssemblerWarning(assembler, "assembler", "%s", text.value);
  }
  StringDestruct(&text);
}

static void HandleDirective_fail(Assembler* assembler) {
  int64_t value = AssemblerEvaluateExpression(assembler);
  if (value >= 500) {
    if (assembler->object.pass == ASM_OBJECT_FINAL_PASS) {
      AssemblerWarning(assembler, "assembler", ".fail %" PRId64 " encountered",
                       value);
    }
  } else {
    AssemblerError(assembler, ".fail %" PRId64 " encountered", value);
  }
}

static void HandleDirective_print(Assembler* assembler) {
  String text;
  if (!ReadDirectiveString(assembler, &text)) {
    return;
  }
  if (assembler->object.pass == ASM_OBJECT_FINAL_PASS) {
    printf("%s\n", text.value);
  }
  StringDestruct(&text);
}

static void HandleDirective_abort(Assembler* assembler) {
  AssemblerError(assembler, ".abort encountered");
  assembler->stop_assembly = true;
}

static void HandleDirective_org(Assembler* assembler) {
  int64_t dest = AssemblerEvaluateExpression(assembler);
  int fill = 0;
  if (LexMatch(&assembler->lex, TOK(comma))) {
    fill = (int)AssemblerEvaluateExpression(assembler);
  }
  int64_t here = AssemblerCurrentAddress(assembler);
  if (dest < here) {
    AssemblerError(assembler, ".org moves the location counter backwards");
    return;
  }
  AsmObjectEmitFill(&assembler->object, assembler->object.current_section,
                    dest - here, fill);
}

static void HandleDirective_fill(Assembler* assembler) {
  int64_t repeat = AssemblerEvaluateExpression(assembler);
  int64_t size = 1;
  int64_t value = 0;
  if (LexMatch(&assembler->lex, TOK(comma))) {
    size = AssemblerEvaluateExpression(assembler);
    if (LexMatch(&assembler->lex, TOK(comma))) {
      value = AssemblerEvaluateExpression(assembler);
    }
  }
  if (repeat < 0 || size < 0) {
    AssemblerError(assembler, "negative .fill count");
    return;
  }
  if (size > 8) {
    size = 8;
  }
  uint64_t bits = (uint64_t)value;
  bool little = assembler->object.is_little_endian;
  for (int64_t n = 0; n < repeat; n++) {
    for (int64_t b = 0; b < size; b++) {
      int shift = little ? (int)(b * 8) : (int)((size - 1 - b) * 8);
      AssemblerEmitByte(assembler, assembler->object.current_section,
                        (uint8_t)(bits >> shift));
    }
  }
}

static void HandleDirective_chkaddr(Assembler* assembler) {
  if (LexLookingAt(&assembler->lex, TOK(number))) {
    int addr = (int)assembler->lex.number;
    LexNextToken(&assembler->lex);
    int curr = (int)AssemblerCurrentAddress(assembler);
    if (addr != curr) {
      AssemblerError(assembler, "Address mismatch: expected 0x%x(%d); got 0x%x(%d)", addr, addr, curr, curr);
    }
  }
}

