//
//  assembler.h
//  c_compiler
//
//  Created by David Allison on 1/1/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

// This is a general assembler.  It is intended that instruction-set specific
// assemblers be derived from this.  This handles things are common to all
// assemblers, such as directives, symbols, sections, debug output, etc.
//
// It generates ELF64 output from a text input file.

#ifndef assembler_h
#define assembler_h

#include <stdarg.h>
#include <stdio.h>
#include "asm_object.h"
#include "buffer.h"
#include "dstring.h"
#include "hashtable.h"
#include "lex.h"
#include "map.h"
#include "preprocessor.h"
#include "syntax.h"
#include "binary_tree.h"
#include "vector.h"

typedef struct Assembler {
  AsmObject object;
  Preprocessor preprocessor;
  Lex lex;
  Syntax syntax;
  FILE* out;
  Map directives;
  int num_errors;
  bool parsing_layout_expression;
  // Set when a parsed expression names a symbol or `Nb` / `Nf` local label,
  // so its value is an address rather than a plain number.  Never cleared by
  // the parser; a caller resets it before the expression it asks about.
  bool expression_names_symbol;
  AssemblerSymbol* (*define_label)(struct Assembler*, String*);
  // GNU `N:` / `Nb` / `Nf` local labels.  Counts reset each assembly pass.
  int* local_label_count;
  size_t local_label_cap;
  // GNU as macros (.macro / .rept / .irp / .irpc) and conditional assembly.
  // Macro names are stored lowercased, matching gas.  Counts reset each pass
  // so `\@`, `\+`, and LOCAL symbols stay stable across layout passes.
  Map macros;
  bool altmacro;
  int macro_invocation_count;
  int macro_local_count;
  Vector expansion_frames;
  Vector cond_stack;
  // .include files pushed above the current source.  Popped before macro
  // frames so an include inside a macro returns to that macro.
  Vector include_frames;
  // .pushsection / .popsection.  Elements are heap pairs of section index
  // and subsection number.
  Vector section_stack;
  int previous_section;
  int previous_subsection;
  // .exitm replayed the rest of the invocation line; Assemble should tokenise
  // it instead of reading the next physical line.
  bool replay_current_line;
  // .abort stops the rest of this pass.
  bool stop_assembly;
  // Call frame information being collected by .cfi_* directives, or NULL.
  struct AssemblerCfi* cfi;
  // Assembling text the compiler produced, including inline assembly.
  bool compiler_input;
} Assembler;

struct AsmModule;

typedef void (*AssemblerRecordedEmitter)(Assembler* assembler, void* context);

typedef enum {
  kAssemblerRecordedText,
  kAssemblerRecordedEmitter,
} AssemblerRecordedInputKind;

typedef struct {
  AssemblerRecordedInputKind kind;
  const char* name;
  union {
    String* text;
    struct {
      AssemblerRecordedEmitter emit;
      void* context;
    } emitter;
  } value;
} AssemblerRecordedInput;

static inline AsmObject* AssemblerGetObject(Assembler* assembler) {
  return &assembler->object;
}

bool AssemblerInit(Assembler* assembler, int16_t elf_machine_type,
                   uint16_t elf_flags, int* reloc_types, String* infile,
                   String* outfile);
bool AssemblerInitFromString(Assembler* assembler, int16_t elf_machine_type,
                             uint16_t elf_flags, int* reloc_types,
                             const char* name, String* input,
                             String* outfile);
void AssemblerDestruct(Assembler* assembler);
AssemblerSymbol* AssemblerFindSymbol(Assembler* assembler, const char* name);
void AssemblerInsertSymbol(Assembler* assembler, AssemblerSymbol* sym);
void AssemblerTrackOrphanSymbol(Assembler* assembler, AssemblerSymbol* sym);
void AssemblerReset(Assembler* assembler, bool clear_symbols);
// Switches to `.text`, creating it in pass 1.  Source assembly starts every
// pass there, as GNU as does.
void AssemblerSelectTextSection(Assembler* assembler);
void AssemblerClearSymbols(Assembler* assembler);

int AssemblerAddSection(Assembler* assembler, String* name, int32_t type,
                        int32_t flags, int32_t alignment);
int AssemblerFindSection(Assembler* assembler, String* name);
void AssemblerSetSectionSize(Assembler* assembler, size_t index, size_t size);
// `.local x` then `.comm x,size,align`: ELF has no local common symbols, so x
// is a local object of |size| zero bytes in .bss.
void AssemblerAllocateLocalCommon(Assembler* assembler, AssemblerSymbol* sym,
                                  int32_t size, int32_t alignment);

void AssemblerAddRelocation(Assembler* assembler, AssemblerRelocation* reloc);
void AssemblerAddRelocationForSymbol(Assembler* assembler,
                                     AssemblerSymbol* symbol, int32_t type,
                                     int32_t section, int32_t offset,
                                     int64_t addend);

void AssemblerRun(Assembler* assembler, void (*run_func)(Assembler*, String*));
void AssemblerAssembleInput(Assembler* assembler, const char* name, String* input,
                            void (*run_func)(Assembler*, String*));
void AssemblerRunRecordedOperations(Assembler* assembler, Vector* inputs,
                                    void (*run_func)(Assembler*, String*));
void AssemblerRunModule(Assembler* assembler, struct AsmModule* module);
int AssemblerRelocTypeForWord(Assembler* assembler);

void AssemblerEmitWord(Assembler* assembler, int section, int32_t word);
void AssemblerEmitByte(Assembler* assembler, int section, uint8_t byte);
void AssemblerEmitHalf(Assembler* assembler, int section, uint16_t half);
void AssemblerEmitLong(Assembler* assembler, int section, uint64_t l);
int64_t AssemblerEvaluateKnownExpression(Assembler* assembler, bool* known);
int64_t AssemblerEvaluateExpression(Assembler* assembler);
// Evaluates an expression of the form `symbol + constant` (in any order, with
// constant subexpressions and same-section label differences folded) into
// `*sym` and `*addend`.  *sym is NULL when the value is absolute.
bool AssemblerEvaluateRelocatableExpression(Assembler* assembler,
                                            AssemblerSymbol** sym,
                                            int64_t* addend);
double AssemblerGetDoubleConst(Assembler* assembler);

void AssemblerError(Assembler* assembler, const char* format, ...);
void AssemblerErrorAtLocation(Assembler* assembler, SourceLocation location,
                              const char* format, ...);
void AssemblerWarning(Assembler* assembler, const char* warn,
                      const char* format, ...);

int64_t AssemblerCurrentAddress(Assembler* assembler);
void AssemblerExtractSymbolSuffix(String* symbol, String* name, String* suffix);

// True when the current token names a symbol.  As in GNU as, a symbol name
// may be written in double quotes (`.global "f"`, `"f":`, `call "f"`); such a
// token is turned into the identifier it spells.
bool AssemblerLookingAtSymbol(Assembler* assembler);

// Defines the assembler-generated label `name` at the current address, or
// refreshes it on a later pass.
void AssemblerDefineLabelHere(Assembler* assembler, String* name);

void AssemblerNoteNumericLocalLabel(Assembler* assembler, int number);
AssemblerSymbol* AssemblerLookupNumericLocalLabel(Assembler* assembler,
                                                 int number, bool backward);

#endif /* assembler_h */
