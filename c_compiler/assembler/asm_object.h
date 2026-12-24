//
//  asm_object.h
//  c_compiler
//
//  Target-neutral programmatic assembler object builder: sections, symbols,
//  relocations, byte emission, layout passes, and ELF finalization.
//

#ifndef asm_object_h
#define asm_object_h

#include <stdbool.h>
#include <stdio.h>
#include "buffer.h"
#include "binary_tree.h"
#include "dstring.h"
#include "dwarf.h"
#include "elf.h"
#include "elf_writer.h"
#include "hashtable.h"
#include "vector.h"

struct Assembler;

typedef struct {
  int32_t inst_address;
  void* label;
} AssemblerFixup;

#define SYM_TYPE(type) kAssemblerSymbolType_##type
typedef enum {
  SYM_TYPE(none),
  SYM_TYPE(func),
  SYM_TYPE(object),
  SYM_TYPE(common),
  SYM_TYPE(tls),
} AssemblerSymbolType;

#define SYM_BIND(b) kAssemblerSymbolBinding_##b
typedef enum {
  SYM_BIND(global),
  SYM_BIND(local),
  SYM_BIND(weak),
} AssemblerSymbolBinding;

typedef struct AssemblerSymbol {
  BinaryTreeNode header;
  String name;
  AssemblerSymbolType type;
  AssemblerSymbolBinding binding;
  int64_t value;
  int32_t size;
  bool defined;
  // Assembly pass that last saw this symbol's definition.  .ifdef follows
  // gas and is false until that definition is reached again on this pass.
  int defined_pass;
  int32_t section;
  int32_t index;
  bool exported;
  bool is_label;
  bool is_forward_declared;
  int32_t alignment;
  bool is_constant;
  // Named by a `.local` directive, as opposed to only being referenced.
  bool explicit_local;
  // ELF st_other visibility: 0 default, 1 internal, 2 hidden, 3 protected.
  int visibility;
  // `.eqv` stores the expression and evaluates it at each use.
  bool is_eqv;
  bool eqv_busy;
  void* eqv_ast;
} AssemblerSymbol;

AssemblerSymbol* NewAssemblerSymbol(const char* name, int32_t section,
                                    AssemblerSymbolType type,
                                    AssemblerSymbolBinding binding,
                                    int64_t value);
// Like NewAssemblerSymbol, but borrows `name`, which must stay unchanged until
// the symbol is deleted.
AssemblerSymbol* NewAssemblerSymbolWithStableName(
    const char* name, int32_t section, AssemblerSymbolType type,
    AssemblerSymbolBinding binding, int64_t value);
void AssemblerSymbolDelete(AssemblerSymbol* sym);

typedef struct AssemblerSection {
  String* name;
  ELFWriterSectionContents contents;
  uint64_t address;
  int32_t flags;
  int32_t type;
  int32_t alignment;
  // GNU as subsections.  Until one is selected, bytes live in `contents`.
  // After that, each subsection has its own buffer and the section is
  // concatenated in subsection order before the object is written.
  // `prev_sub_size` is the previous pass, so a label in a later subsection
  // gets a stable address on the next pass.
  bool has_subsections;
  int current_subsection;
  int subsection_cap;
  size_t* sub_size;
  size_t* prev_sub_size;
  Buffer* sub_bytes;
} AssemblerSection;

AssemblerSection* NewAssemblerSection(String* name, int32_t type, int32_t flags,
                                      int32_t alignment);
void AssemblerSectionDestruct(AssemblerSection* section);
void AssemblerSectionDelete(AssemblerSection* section);
void AssemblerSectionAlign(AssemblerSection* section, int alignment);

typedef struct AssemblerRelocation {
  AssemblerSymbol* symbol;
  int32_t type;
  int32_t section;
  int32_t offset;
  int64_t addend;
} AssemblerRelocation;

AssemblerRelocation* NewAssemblerRelocation(AssemblerSymbol* sym, int32_t type,
                                            int32_t section, int32_t offset,
                                            int64_t addend);
void AssemblerRelocationDestruct(AssemblerRelocation* reloc);
void AssemblerRelocationDelete(AssemblerRelocation* reloc);

typedef enum {
  kRelocSet16,
  kRelocSet32,
  kRelocSet64,
  kRelocAdd16,
  kRelocAdd32,
  kRelocAdd64,
  kRelocSub16,
  kRelocSub32,
  kRelocSub64,
  kNumRelocTypes,
} RelocationType;

#define ASM_OBJECT_FINAL_PASS 3

typedef enum {
  kAsmOpAlignSection,
  kAsmOpSpace,
  kAsmOpEmitUleb128,
  kAsmOpEmitSleb128,
} AsmOperationKind;

typedef struct AsmOperation {
  AsmOperationKind kind;
  int32_t section;
  union {
    struct {
      int alignment;
    } align;
    struct {
      int64_t size;
      int fill;
    } space;
    struct {
      int64_t value;
    } uleb128;
    struct {
      int64_t value;
    } sleb128;
  } u;
} AsmOperation;

typedef struct AsmObject {
  Vector sections;
  Vector relocations;
  HashTable symbol_table;
  // Unique among all objects and renewed whenever symbol_table is cleared, so
  // a cached AssemblerSymbol* tagged with it is valid while it matches.
  uint64_t symbol_epoch;
  Vector orphan_symbols;
  Vector operations;
  int pass;
  bool allow_layout_pass_skip;
  bool requires_layout_pass;
  int32_t current_section;
  uint16_t elf_machine_type;
  uint16_t elf_flags;
  bool is_64_bit;
  bool is_little_endian;
  int* reloc_types;
  bool pic;
  bool write_macho;
  bool absolute;
  Dwarf dwarf;
  String filename;
  bool recording_operations;
} AsmObject;

void AsmObjectInit(AsmObject* object, int16_t elf_machine_type,
                   uint16_t elf_flags, int* reloc_types);
void AsmObjectDestruct(AsmObject* object);
void AsmObjectReset(AsmObject* object, bool clear_symbols);
void AsmObjectClearSymbols(AsmObject* object);
// Grows the symbol table for about `count` symbols.  Existing symbols are kept.
void AsmObjectReserveSymbols(AsmObject* object, size_t count);

AssemblerSymbol* AsmObjectFindSymbol(AsmObject* object, const char* name);
void AsmObjectInsertSymbol(AsmObject* object, AssemblerSymbol* sym);
void AsmObjectTrackOrphanSymbol(AsmObject* object, AssemblerSymbol* sym);

// Section creation takes ownership of name.
int AsmObjectAddSection(AsmObject* object, String* name, int32_t type,
                        int32_t flags, int32_t alignment);
int AsmObjectFindSection(AsmObject* object, String* name);
// Ensure takes ownership of name whether or not it creates a section.
int AsmObjectEnsureSection(AsmObject* object, String* name, int32_t type,
                           int32_t flags, int32_t alignment);
void AsmObjectSwitchSection(AsmObject* object, int section);
void AsmObjectSetSectionSize(AsmObject* object, size_t index, size_t size);
void AsmObjectSetCurrentSection(AsmObject* object, int32_t section);
// GNU as numbers subsections from 0 through 8192.  Returns false when
// `subsection` is outside that range.
bool AsmObjectSelectSubsection(AsmObject* object, int subsection);
// Concatenate subsection buffers into each section's contents.
void AsmObjectFinishSubsections(AsmObject* object);
int64_t AsmObjectCurrentAddress(AsmObject* object);

void AsmObjectEmitWord(AsmObject* object, int section, int32_t word);
void AsmObjectEmitByte(AsmObject* object, int section, uint8_t byte);
void AsmObjectEmitHalf(AsmObject* object, int section, uint16_t half);
void AsmObjectEmitLong(AsmObject* object, int section, uint64_t l);
void AsmObjectEmitFill(AsmObject* object, int section, int64_t num_bytes,
                        int fill);
void AsmObjectEmitUleb128(AsmObject* object, int section, uint64_t value);
void AsmObjectEmitSleb128(AsmObject* object, int section, int64_t value);
void AsmObjectAlignCurrentSection(AsmObject* object, int alignment);
// Pads with `fill` bytes, or with the target's NOP instructions if `fill` is
// negative (x86, AArch64 and RISC-V);
// skips the alignment entirely if it needs more than `max_skip` bytes (no
// limit if negative).
void AsmObjectAlignCurrentSectionWithFill(AsmObject* object, int alignment,
                                          int fill, int64_t max_skip);

void AsmObjectAddRelocation(AsmObject* object, AssemblerRelocation* reloc);
void AsmObjectAddRelocationForSymbol(AsmObject* object, AssemblerSymbol* symbol,
                                     int32_t type, int32_t section,
                                     int32_t offset, int64_t addend);

AssemblerSymbol* AsmObjectDefineLabel(AsmObject* object, struct Assembler* assembler,
                                      String* spelling);
// Defines a label at the current address for a `name` that is not yet a
// symbol.  The symbol borrows `name`, which must stay unchanged until the
// object's symbols are deleted.
AssemblerSymbol* AsmObjectNewLabelWithStableName(AsmObject* object,
                                                 const char* name);

void AsmObjectBeginRecording(AsmObject* object);
void AsmObjectEndRecording(AsmObject* object);
void AsmObjectRecordOperation(AsmObject* object, const AsmOperation* op);
void AsmObjectReplayOperations(AsmObject* object, struct Assembler* assembler);

void AsmObjectWriteELF(AsmObject* object, FILE* out);
bool AsmObjectWriteMachO(AsmObject* object, FILE* out);

#endif /* asm_object_h */
