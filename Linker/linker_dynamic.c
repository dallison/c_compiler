//
//  linker_dynamic.c
//  p_code_linker
//
//  Created by David Allison on 7/6/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#include "linker.h"
#include "linker_arch.h"
#include "linker_dynamic.h"
#include <stdlib.h>
#include "linker_file.h"
#include "linker_symbols.h"
#include "linker_reloc.h"
#include "linker.h"
#include "elf_writer.h"
#include "p_code_machine.h"
#include "risc_v_machine.h"
#include <assert.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

/* Host-side .dynsym build record (not the on-disk ELF symbol). */
typedef struct DynamicSymbolFixup {
  ELF_Word name_offset;
  uint32_t hash;
  LinkerSymbol* symbol;
} DynamicSymbolFixup;

static int DynamicPointerSize(const Linker* linker) {
  return linker->ops->is_64_bit ? 8 : 4;
}

static bool DynamicUsesRel(const Linker* linker) {
  return linker->elf_machine_type == ELF_MACHINE_TYPE_ARM ||
         linker->elf_machine_type == ELF_MACHINE_TYPE_X86;
}

static size_t DynamicRelocationSize(const Linker* linker) {
  if (DynamicUsesRel(linker)) {
    return 2 * sizeof(ELF32_Word);
  }
  // ELF32 objects use SHT_REL, so ops->relocation_size is 8.  RISC-V
  // (and other ELF32 RELA targets) emit SHT_RELA, whose entries are 12
  // bytes.  Sizing the buffer from the REL width packed those stores on
  // top of each other and dropped every addend.
  if (!linker->ops->is_64_bit) {
    return sizeof(ELF32Relocation);
  }
  return linker->ops->relocation_size;
}

void DynamicLinkerInit(DynamicLinker* s, Linker* linker) {
  assert(linker->arch != NULL);

  // Initialize architecture specific info.
  linker->arch->init_dynamic_linker(s);
  if (linker->elf_machine_type == ELF_MACHINE_TYPE_RISC_V &&
      linker->ops != NULL && !linker->ops->is_64_bit) {
    s->global_offset_table.entry_size = 4;
  }

  VectorInit(&s->global_offset_table.data_entries);
  VectorInit(&s->global_offset_table.tls_ie_entries);
  VectorInit(&s->global_offset_table.tls_gd_entries);
  VectorInit(&s->global_offset_table.function_entries);
  VectorInit(&s->procedure_linkage_table.trampolines);
  VectorInit(&s->got_relocations);
  VectorInit(&s->plt_relocations);
  VectorInit(&s->data_relocations);
  VectorInit(&s->needed_libraries);
  VectorInit(&s->dynamic_symbol_fixups);
  s->rpath = 0;
  s->plt_group = NULL;
  s->got_group = NULL;
  s->got_plt_group = NULL;
  // Only a dynamic link invents these up front, so a static link has to see
  // them as absent rather than as uninitialized.
  s->global_offset_table_symbol = NULL;
  s->dynamic_symbol = NULL;

  DynamicLibraryRegistryInit(&s->loaded_dynamic_libraries);
}

DynamicLinker* NewDynamicLinker(Linker* linker) {
  DynamicLinker* s = malloc(sizeof(DynamicLinker));
  DynamicLinkerInit(s, linker);
  return s;
}

void DynamicLinkerDestruct(DynamicLinker* s) {
  // TODO: vector contents.
  VectorDestruct(&s->global_offset_table.data_entries);
  VectorDestruct(&s->global_offset_table.tls_ie_entries);
  VectorDestruct(&s->global_offset_table.tls_gd_entries);
  VectorDestruct(&s->global_offset_table.function_entries);
  VectorDestruct(&s->procedure_linkage_table.trampolines);
  VectorDestruct(&s->got_relocations);
  VectorDestruct(&s->plt_relocations);
  VectorDestruct(&s->data_relocations);
  VectorDestruct(&s->needed_libraries);
  VectorDestructWithContents(&s->dynamic_symbol_fixups, NULL,
                             /*free_element=*/true);
  DynamicLibraryRegistryDestruct(&s->loaded_dynamic_libraries);
}

void DynamicLinkerDelete(DynamicLinker* s) {
  DynamicLinkerDestruct(s);
  free(s);
}

void DynamicLinkerInventSymbols(Linker* linker, DynamicLinker* s) {
  s->global_offset_table_symbol = LinkerInventSymbol(linker, "_GLOBAL_OFFSET_TABLE_", 8);
  s->dynamic_symbol = LinkerInventSymbol(linker, "_DYNAMIC_", 8);
}

void DynamicLinkerDefineSymbols(Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;

  // _GLOBAL_OFFSET_TABLE_
  dynamic->global_offset_table_symbol->address = dynamic->got_plt_group->address;
  dynamic->global_offset_table_symbol->defined = true;
  dynamic->global_offset_table_symbol->invented = true;

  // _DYNAMIC_
  dynamic->dynamic_symbol->address = dynamic->dynamic_group->address;
  dynamic->dynamic_symbol->defined = true;
  dynamic->dynamic_symbol->invented = true;
}



//
// DSO building functions.
//

static int GetDataGOTOffset(DynamicLinker* s, LinkerSymbol* symbol) {
  if (symbol->got_index == -1) {
    // LinkerSymbol is not in Global Offset Table, add it.
    VectorAppend(&s->global_offset_table.data_entries, symbol);
    symbol->got_index = (int)s->global_offset_table.data_entries.length - 1;
  }
  return symbol->got_index;
}

void DynamicLinkerNoteTLSGD(DynamicLinker* dynamic, LinkerSymbol* symbol) {
  if (dynamic == NULL || symbol == NULL) {
    return;
  }
  Vector* entries = &dynamic->global_offset_table.tls_gd_entries;
  for (size_t i = 0; i < entries->length; i++) {
    if (entries->value.p[i] == symbol) {
      return;
    }
  }
  VectorAppend(entries, symbol);
}

static void AssignTLSGOTIndices(DynamicLinker* dynamic) {
  int index = (int)dynamic->global_offset_table.data_entries.length;
  Vector* ie = &dynamic->global_offset_table.tls_ie_entries;
  for (size_t i = 0; i < ie->length; i++) {
    ((LinkerSymbol*)ie->value.p[i])->got_index = index++;
  }
  Vector* gd = &dynamic->global_offset_table.tls_gd_entries;
  for (size_t i = 0; i < gd->length; i++) {
    ((LinkerSymbol*)gd->value.p[i])->got_index = index;
    index += 2;
  }
}

// NOTE: function entries live in .got.plt, separate from .got data entries.
// Track them in got_plt_index so taking the address of a PLT-called function
// (ADR_GOT_PAGE / GOTPCREL) gets its own .got slot rather than indexing .got
// with a .got.plt index.
static int GetFunctionGOTOffset(DynamicLinker* s, LinkerSymbol* symbol) {
  if (symbol->got_plt_index == -1) {
    // LinkerSymbol is not in .got.plt, add it.
    VectorAppend(&s->global_offset_table.function_entries, symbol);
    symbol->got_plt_index = (int)s->global_offset_table.function_entries.length - 1 +
      s->global_offset_table.num_resolver_data_entries;
  }
  return symbol->got_plt_index;
}

static int GetPLTOffset(DynamicLinker* s, LinkerSymbol* symbol) {
  if (symbol->plt_index == -1) {
    VectorAppend(&s->procedure_linkage_table.trampolines, symbol);
    symbol->plt_index = (int)s->procedure_linkage_table.trampolines.length - 1 +
      s->procedure_linkage_table.num_reserved_entries;
  }
  return symbol->plt_index;
}



static void AddGOTEntry(Linker* linker, LinkerSymbol* symbol,
                        ELFWriterSectionContents* contents,
                        Vector* relocs,
                        GOTRelocation relocation_type) {
  linker->arch->add_got_entry(linker, symbol, contents, relocs, relocation_type);
}

// Build the .got section contents.
static void BuildGlobalOffsetTableContents(struct Linker* linker,
                            ELFWriterSectionContents* got_contents,
                            ELFWriterSectionContents* got_plt_contents) {
  DynamicLinker* dynamic = linker->dynamic_linker;

  AssignTLSGOTIndices(dynamic);

  // Add data entries.
  Vector* data_entries = &dynamic->global_offset_table.data_entries;
  for (size_t i = 0; i < data_entries->length; i++) {
    AddGOTEntry(linker, data_entries->value.p[i], got_contents,
                &dynamic->got_relocations, kGOTRelocationVariable);
  }

  // TLS Initial Exec entries.
  Vector* tls_ie_entries = &dynamic->global_offset_table.tls_ie_entries;
  for (size_t i = 0; i < tls_ie_entries->length; i++) {
    AddGOTEntry(linker, tls_ie_entries->value.p[i], got_contents,
                &dynamic->got_relocations, kGOTRelocationTLSOffset);
  }

  // TLS Global Dynamic entries.
  Vector* tls_gd_entries = &dynamic->global_offset_table.tls_gd_entries;
  for (size_t i = 0; i < tls_gd_entries->length; i++) {
    // Global Dynamic entries have 2 slots in the GOT.  The first is the
    // module id and the second is the TLS offset.
    AddGOTEntry(linker, tls_gd_entries->value.p[i], got_contents,
                &dynamic->got_relocations, kGOTRelocationTLSModuleId);
    AddGOTEntry(linker, tls_gd_entries->value.p[i], got_contents,
                &dynamic->got_relocations, kGOTRelocationTLSOffset);
  }

  // Add space for resolver data entries.
  BufferAddSpace(&got_plt_contents->data.buffered,
                 dynamic->global_offset_table.num_resolver_data_entries *
                 dynamic->global_offset_table.entry_size);

  // Add function entries.
  
  Vector* func_entries = &dynamic->global_offset_table.function_entries;
  for (size_t i = 0; i < func_entries->length; i++) {
    LinkerSymbol* symbol = func_entries->value.p[i];
    AddGOTEntry(linker, symbol, got_plt_contents,
                &dynamic->plt_relocations, kGOTRelocationFunction);
  }
}

// Given a SectionGroup containing a single output section, get the
// Buffer corresponding to the data contained in that section.  The
// asserts make sure this is the correct format.
static Buffer* GetSectionContentsBuffer(SectionGroup* group) {
  assert(group->components.length == 1);
  GroupedSection* sect = group->components.value.p[0];
  assert(sect->source == kGroupedSectionNew);
  assert(sect->section.new->contents->data_location == kSectionContentsBuffered);
  ELFWriterSectionContents* contents = sect->section.new->contents;
  assert(contents->data_location == kSectionContentsBuffered);
  return &contents->data.buffered;
}

// The GOT entries for the PLT (function entries) are set
// to contain an address inside the PLT trampoline for the
// given symbol.
//
// The address inside the trampoline depends on the architecture.
// For P-Code, the address is 12 bytes after the trampoline start - the
// address of the movxc instruction for the dynamic symbol resolver.
void DynamicLinkerFixupGOT(Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  Buffer* got_plt_buffer = GetSectionContentsBuffer(dynamic->got_plt_group);
  uint64_t plt_address = dynamic->plt_group->address;
  
  Vector* func_entries = &dynamic->global_offset_table.function_entries;
  for (size_t i = 0; i < func_entries->length; i++) {
    LinkerSymbol* symbol = func_entries->value.p[i];
    // The got_index inside the symbol is the absolute index
    // into the GOT.  The plt_index is the absolute index
    // into the PLT.
    //
    linker->arch->fixup_got_entry(linker, symbol, got_plt_buffer, plt_address,
                                  dynamic->procedure_linkage_table.entry_size);
  }
}

static void AddPLTEntry(Linker* linker, LinkerSymbol* symbol,
                        ELFWriterSectionContents* contents) {
  linker->arch->add_plt_entry(linker, symbol, contents);
}

// Buid the architecture-specific symbol resolution entry at the
// start of the PLT.
static void BuildPLTResolveSymbolEntry(Linker* linker,
                                       ELFWriterSectionContents* contents) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  
  BufferAddSpace(&contents->data.buffered,
                 dynamic->procedure_linkage_table.num_reserved_entries *
                 dynamic->procedure_linkage_table.entry_size);
}

static void BuildProcedureLinkageTableContents(Linker* linker,
                                               ELFWriterSectionContents* contents) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  
  // Table begins with symbol resolution code.
  BuildPLTResolveSymbolEntry(linker, contents);
  
  // Add plt entries, one entry per called procedure.
  for (size_t i = 0;
       i < dynamic->procedure_linkage_table.trampolines.length;
       i++) {
    AddPLTEntry(linker,
                dynamic->procedure_linkage_table.trampolines.value.p[i],
                contents);
  }
}

// The PLT needs to contain the address of the GOT entry for the symbol
// to which the trampoline jumps.  This is dependent on the architecture.
void DynamicLinkerFixupPLT(Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  ProcedureLinkageTable* plt = &dynamic->procedure_linkage_table;
  GlobalOffsetTable* got = &dynamic->global_offset_table;
  Buffer* plt_buffer = GetSectionContentsBuffer(dynamic->plt_group);
  uint64_t got_address = dynamic->got_plt_group->address;
  uint64_t plt_address = dynamic->plt_group->address;
  
  // Add the first entry to the PLT.  This is a call to the dynamic loader's
  // symbol resolver.
  linker->arch->setup_resolver_plt_entry(linker, plt, plt_buffer, got_address,
                                         plt_address);
  
  // Fixup the actual PLT trampolines now.
  for (size_t i = 0; i < plt->trampolines.length; i++) {
    LinkerSymbol* sym = plt->trampolines.value.p[i];
    linker->arch->fixup_plt_entry(plt, got,
                                  sym, plt_buffer,
                                  got_address, plt_address);
  }
}

// Build the dynamic relocation for a data word that holds the address of
// 'symbol', as an initialized pointer does.  A symbol satisfied by a shared
// object has no address until the loader resolves it, so the entry has to name
// it; anything defined in this link has its whole value known, and a relative
// entry the loader only rebases is cheaper and needs no dynamic symbol.
//
// Getting this wrong is silent: a relative entry for an imported or undefined
// symbol carries an addend of 0, and the loader dutifully writes the load base
// into the slot. Undefined weak addresses must stay 0 when nothing supplies
// them (zstd's ZSTD_trace_* hooks).
Relocation* NewDataAddressRelocation(LinkerSymbol* symbol, Relocation* reloc,
                                     int32_t relative_type,
                                     int32_t symbol_type) {
  bool by_symbol = LinkerSymbolNeedsRuntimeLookup(symbol);
  Relocation* dyn_reloc = NewRelativeRelocation(
      symbol, reloc->offset, reloc->section,
      by_symbol ? symbol_type : relative_type, reloc->addend);
  dyn_reloc->resolve_by_symbol = by_symbol;
  return dyn_reloc;
}

// A fully static link has no runtime resolver, so there is nothing for a PLT
// entry or a function GOT slot to indirect through.  Passing this in place of
// the two PLT appenders leaves got_index and plt_index unset, which every
// architecture's relocation code reads as "the address is final, use it
// directly".  Variable entries are still collected, because that is what
// position-independent code reads out of the GOT.
static int NoGOTOffset(DynamicLinker* s, LinkerSymbol* symbol) {
  (void)s;
  (void)symbol;
  return -1;
}

// Look at a relocation and see if it's a PIC relocation,
// that references a GOT or PLT entry.  Use the information
// to build the GOT and PLT.  The symbol is given two
// fields:
// got_index: index into the GOT
// plt_index: index into the PLT.
static void ProcessPossibleDynamicRelocation(struct Linker* linker,
                                             struct ObjectFile* file,
                                             Relocation* reloc) {
  if (reloc->section != NULL &&
      (reloc->section->header->flags & SHF(alloc)) == 0) {
    // Debug and other non-loaded sections are never patched at load time, so
    // they need neither GOT entries nor dynamic relocations.
    return;
  }
  LinkerSymbol* symbol = ObjectFileFindSymbol(file, reloc->symbol_name.value);
  // A hidden function has no .dynsym entry for a PLT slot to name, and nothing
  // can interpose it, so calls go straight to the definition.
  bool no_resolver = linker->fully_static || LinkerSymbolBindsLocally(symbol);
  linker->arch->handle_pic_relocation(linker->dynamic_linker,
                                        symbol,
                                        reloc,
                                        GetDataGOTOffset,
                                        no_resolver ? NoGOTOffset
                                                    : GetFunctionGOTOffset,
                                        no_resolver ? NoGOTOffset
                                                    : GetPLTOffset);
}

// This also runs for a static link, which needs the variable GOT entries.  The
// relative relocations the architectures record alongside them are left unused:
// only .rel.dyn and the .dynamic entries sized from it read that vector, and a
// static executable has neither.
void DynamicLinkerGatherDynamicRelocations(Linker* linker) {
  for (size_t file_index = 0; file_index < linker->files.length; file_index++) {
    ObjectFile* file = linker->files.value.p[file_index];
    for (size_t reloc_index = 0; reloc_index < file->relocations.length; reloc_index++) {
      ProcessPossibleDynamicRelocation(linker, file, file->relocations.value.p[reloc_index]);
    }
  }
}

// True when position-independent code in a fully static link loaded a variable
// address out of the GOT.  A static link has no loader to fill those slots, so
// the table has to be built and resolved here; when no relocation asked for one
// the link is left exactly as it was before, without an empty .got.
bool DynamicLinkerNeedsStaticGOT(Linker* linker) {
  return linker->fully_static &&
         linker->dynamic_linker != NULL &&
         linker->dynamic_linker->global_offset_table.data_entries.length != 0;
}

// Point _GLOBAL_OFFSET_TABLE_ at .got.  A dynamic link aims it at .got.plt
// because that is the table the resolver walks, but in a static link .got.plt
// is empty and .got holds every entry, so GOT-relative addressing has to be
// based there.
void DynamicLinkerDefineStaticGOTSymbol(Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  if (dynamic->global_offset_table_symbol == NULL) {
    // A static link does not invent the dynamic-linking symbols up front, so
    // the one that describes the table we just built is created here.
    dynamic->global_offset_table_symbol =
        LinkerInventSymbol(linker, "_GLOBAL_OFFSET_TABLE_", 8);
  }
  dynamic->global_offset_table_symbol->address = dynamic->got_group->address;
  dynamic->global_offset_table_symbol->defined = true;
  dynamic->global_offset_table_symbol->invented = true;
}

// Give each data GOT slot the link-time address of the symbol it holds.  Every
// address is known once layout is done, and the value is needed in the slot
// whether or not a loader is involved: a static link has nothing to relocate it
// later, and a relative dynamic relocation on an architecture whose entries
// carry no addend rebases whatever it finds there.
//
// A slot the loader resolves by name is skipped.  The loader supplies the whole
// address for those, and several of the relocation types add the slot's existing
// contents to it, which would double the address.  That covers both a symbol
// another image defines and the GOT-based TLS models, whose slots hold an offset
// or a module id rather than an address.  A static link has neither: it can have
// no shared objects, and those TLS models need __tls_get_addr and a loaded module
// list so are rejected outright, leaving local-exec, which needs no GOT slot.
void DynamicLinkerResolveDataGOT(Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  if (dynamic->got_group == NULL) {
    // Nothing asked for a GOT, so there are no slots to fill.
    return;
  }
  Buffer* got = GetSectionContentsBuffer(dynamic->got_group);
  size_t entry_size = (size_t)dynamic->global_offset_table.entry_size;
  Vector* data_entries = &dynamic->global_offset_table.data_entries;
  for (size_t i = 0; i < data_entries->length; i++) {
    size_t offset = i * entry_size;
    if (offset + entry_size > got->length) {
      // The entries were emitted from this vector, so the table always covers
      // them; stop rather than write past it if that ever stops holding.
      break;
    }
    LinkerSymbol* symbol = data_entries->value.p[i];
    if (LinkerSymbolNeedsRuntimeLookup(symbol) || LinkerSymbolIsTLS(symbol)) {
      // AddGOTEntry left the slot zeroed, which is what these need.
      continue;
    }
    uint64_t value = symbol->address;
    for (size_t byte = 0; byte < entry_size; byte++) {
      got->value[offset + byte] = (char)(value & 0xff);
      value >>= 8;
    }
  }
}

// We don't have all the information we need for the dynamic relocations
// yet but we need to allocate the space for it inside the text segment.
// This allocates the buffer space.
static void AllocateDynamicRelocations(struct Linker* linker,
                             struct ELFWriterSectionContents* contents) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  
  // The .rela.dyn section contains both GOT and data reloacations.
  size_t length = (dynamic->got_relocations.length +
                   dynamic->data_relocations.length) *
                  DynamicRelocationSize(linker);
  BufferAddSpace(&contents->data.buffered, length);
}

// We don't have all the information we need for the plt relocations
// yet but we need to allocate the space for it inside the text segment.
// This allocates the buffer space.
static void AllocatePLTRelocations(struct Linker* linker,
                                       struct ELFWriterSectionContents* contents) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  BufferAddSpace(&contents->data.buffered,
                 dynamic->plt_relocations.length *
                     DynamicRelocationSize(linker));
}

static void StoreDynamicRelocation(Linker* linker, Buffer* buffer,
                                   size_t index, int64_t offset,
                                   int32_t symbol_index, int64_t addend,
                                   int32_t type) {
  ELFRelocation relocation;
  ELFWriterInitRelocation(&relocation, offset, symbol_index, addend, type);
  char* destination =
      buffer->value + index * DynamicRelocationSize(linker);
  if (DynamicUsesRel(linker)) {
    ELF32_Word out[2] = {
        (ELF32_Addr)relocation.offset,
        ELF32_R_INFO((uint32_t)symbol_index, (uint32_t)type),
    };
    memcpy(destination, out, sizeof(out));
  } else if (linker->ops->is_64_bit) {
    memcpy(destination, &relocation, sizeof(ELF64Relocation));
  } else {
    ELF32Relocation out = {
        .offset = (ELF32_Addr)relocation.offset,
        .info = ELF32_R_INFO((uint32_t)symbol_index, (uint32_t)type),
        .addend = (ELF32_Sword)relocation.addend,
    };
    memcpy(destination, &out, sizeof(out));
  }
}


// Write one entry for a word that holds an address, either a data word or a GOT
// slot.  Which of the two forms it takes was decided when the relocation was
// created; see NewDataAddressRelocation.
static void StoreAddressRelocation(Linker* linker, Buffer* contents,
                                   size_t index, int64_t offset,
                                   Relocation* reloc) {
  if (reloc->resolve_by_symbol) {
    // The loader supplies the address, so the entry names the symbol and the
    // addend stays whatever the source relocation asked for.  Nothing sets
    // resolve_by_symbol without a symbol to name.
    assert(reloc->symbol != NULL);
    int symbol_index = reloc->symbol->dynamic_index;
    int64_t addend = reloc->addend;
    if (symbol_index == -1) {
      // Only a thread-local definition private to this image gets here without
      // a dynsym entry.  Symbol index 0 means "this object" to the loader, so
      // the variable's offset in the TLS block has to be in the addend.
      // (LinkerSymbol.index is the static symbol table's and never applies.)
      symbol_index = 0;
      if (reloc->is_tls_offset) {
        addend += (int64_t)reloc->symbol->address;
      }
    }
    StoreDynamicRelocation(linker, contents, index, offset, symbol_index,
                           addend, reloc->type);
    return;
  }
  // The whole link-time value goes in the entry for the loader to rebase.
  int64_t addend = reloc->addend;
  if (reloc->symbol != NULL) {
    addend += (int64_t)reloc->symbol->address;
  }
  StoreDynamicRelocation(linker, contents, index, offset, 0, addend,
                         reloc->type);
}

// Build the dynamic relocation section contents now that we know all
// the information for the relocations.
// The relocations have an offset from the start of the library, not
// the start of the .got section.
void DynamicLinkerBuildDynamicRelocations(struct Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  GroupedSection* gsect = dynamic->dyn_rela_group->components.value.p[0];
  Buffer* contents = &gsect->section.new->contents->data.buffered;
  
  // The buffer already has all the space we need but it is not populated.
  // Since we now know the symbol indexes we can create the relocation
  // entries in the table, overwriting the memory previously allocated.
  
  // The relative entries come first, from both tables, because DT_RELACOUNT
  // says how many entries from the start are relative and a native ld.so
  // relocates exactly that many without consulting a symbol.  Anything naming a
  // symbol appearing before the end of that run would be handled as relative.
  int32_t index = 0;
  for (int pass = 0; pass < 2; pass++) {
    bool want_by_symbol = pass == 1;
    for (size_t i = 0; i < dynamic->data_relocations.length; i++) {
      Relocation* reloc = dynamic->data_relocations.value.p[i];
      if (reloc->resolve_by_symbol != want_by_symbol) {
        continue;
      }
      uint64_t section_address = reloc->section->address;
      if (linker->arch->machine_type == ELF_MACHINE_TYPE_AARCH64 &&
          (reloc->section->header->flags & SHF(tls)) != 0) {
        // This word is in the TLS template, and the section's address is its
        // offset there.
        section_address += linker->tls_image_address;
      }
      StoreAddressRelocation(linker, contents, (size_t)index,
                             reloc->offset + section_address, reloc);
      index++;
    }
    // GOT slots are the same kind of word, just in a section whose address the
    // relocation's offset is measured from.
    for (size_t i = 0; i < dynamic->got_relocations.length; i++) {
      Relocation* reloc = dynamic->got_relocations.value.p[i];
      if (reloc->resolve_by_symbol != want_by_symbol) {
        continue;
      }
      StoreAddressRelocation(linker, contents, (size_t)index,
                             reloc->offset + dynamic->got_group->address,
                             reloc);
      index++;
    }
  }
}

// The relocations into the PLT have an offset from the start address
// of the library, not from the start of the .got.plt section.
void DynamicLinkerBuildPLTRelocations(struct Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  GroupedSection* gsect = dynamic->plt_rela_group->components.value.p[0];
  Buffer* contents = &gsect->section.new->contents->data.buffered;
  
  // The buffer already has all the space we need but it is not populated.
  // Since we now know the symbol indexes we can create the relocation
  // entries in the table, overwriting the memory previously allocated.
  Vector* fixups = &dynamic->dynamic_symbol_fixups;
  for (size_t i = 0; i < dynamic->plt_relocations.length; i++) {
    Relocation* reloc = dynamic->plt_relocations.value.p[i];
    int symbol_index = reloc->symbol->dynamic_index;
    /*
     * PLT/JUMP_SLOT must name a .dynsym entry. Duplicate LinkerSymbol
     * objects (COMDAT / invented templates) can leave the PLT's copy
     * without dynamic_index while a same-named entry sits in fixups.
     * A raw -1 used to become r_info symbol 0xffffffff and crash ld.so.
     */
    if (symbol_index < 0 && reloc->symbol != NULL &&
        reloc->symbol->name.value != NULL) {
      for (size_t fi = 1; fi < fixups->length; fi++) {
        DynamicSymbolFixup* f = fixups->value.p[fi];
        if (f->symbol != NULL && f->symbol->name.value != NULL &&
            strcmp(f->symbol->name.value, reloc->symbol->name.value) == 0) {
          symbol_index = (int)fi;
          reloc->symbol->dynamic_index = symbol_index;
          break;
        }
      }
    }
    if (symbol_index < 0) {
      /*
       * Local/invented symbols can get a PLT slot without a .dynsym row.
       * Prefer a relative reloc to the known definition over a poison
       * JUMP_SLOT (sym 0xffffffff) or a null-symbol JUMP_SLOT (sym 0).
       */
      if (reloc->symbol != NULL && reloc->symbol->defined &&
          !reloc->symbol->from_dynamic_library) {
        StoreDynamicRelocation(
            linker, contents, i,
            reloc->offset + dynamic->got_plt_group->address, 0,
            (int64_t)reloc->symbol->address, R_AARCH64_RELATIVE);
        continue;
      }
      LinkerError(NULL, "PLT relocation for '%s' has no dynsym index",
                  reloc->symbol->name.value);
      linker->num_errors++;  // No input file for LinkerError to charge.
      continue;
    }
    StoreDynamicRelocation(
        linker, contents, i,
        reloc->offset + dynamic->got_plt_group->address, symbol_index, 0,
        reloc->type);
  }
}


// Build a new ELFWriterSection with a given name for later addition to the
// ELF file.
// This is not suitable for writing directly to an ELF file.  In particular the
// following things still need to be done.
// 1.  The name field needs to be added to a string table.
// 2.  There is no address assigned.
// 3.  There is no section index assigned.
static ELFWriterSection* NewELFSection(const char* name, int32_t type,
                                       int64_t flags,
                                       int64_t alignment,
                                       ELFWriterSectionContents* contents) {
  ELFWriterSection* section = calloc(sizeof(ELFWriterSection), 1);
  StringInit(&section->name, name);
  section->header.type = type;
  section->header.flags = flags;
  section->header.addralign = alignment;
  section->header.addr = 0;
  section->contents = contents;
  section->relocations = NewVector();
  section->index = 0;
  section->address = 0;
  section->user_data = NULL;
  return section;
}

// Given a section, build a SectionGroup containing it and add
// it to a given segment.  Return the group.
static SectionGroup* NewDynamicLinkerGroup(Linker* linker,
                                            ELFWriterSection* section,
                                            Segment* segment) {
  SectionGroup* group = NewSectionGroup(&section->name,
                                        section->header.type,
                                        section->header.flags,
                                        section->header.addralign);
  VectorAppend(&group->components, NewGroupedSection(section));
  VectorAppend(&linker->section_groups, group);
  if (linker->fully_static && linker->custom_linker_script) {
    // Static GOT groups participate in normal script input placement.
    return group;
  }
  group->segment = segment;
  VectorAppend(&segment->sections, group);
  SegmentMemoryRegion* region = SegmentDefaultRegion(segment);
  VectorAppend(&region->sections, NewString(section->name.value));
  return group;
}

// Add the Global Offset Table (.got) section and group.  Also
// add a .got.plt section that contains the GOT entries for functions.
// The .got section contains the addresses of symbols used as variables
// and have a relocation to set the absolute address at load time.
//
// The .got.plt section starts with some reserved runtime resolver
// data and then contains entries for functions.  These are initially
// set to refer to the PLT entry for that function and will be relocated
// at runtime (on first call) to point to the absolute address of the
// function.  The .dynamic section's DT(pltgot) will contain the address
// of the start of the .got.plt section so that the loader can find
// it easily.
static void AddGlobalOffsetTable(Linker* linker, SectionGroup** got_group,
                                          SectionGroup** got_plt_group) {
   ELFWriterSectionContents* got_contents =
      NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* got_section = NewELFSection(".got",
                                                SHT(progbits),
                                                SHF(write) | SHF(alloc),
                                                8, got_contents);
  
  
  ELFWriterSectionContents* got_plt_contents =
    NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* got_plt_section = NewELFSection(".got.plt",
                                            SHT(progbits),
                                            SHF(write) | SHF(alloc),
                                            8, got_plt_contents);

  got_section->header.entsize =
    linker->dynamic_linker->global_offset_table.entry_size;
  got_plt_section->header.entsize =
    linker->dynamic_linker->global_offset_table.entry_size;
  
  BuildGlobalOffsetTableContents(linker, got_contents, got_plt_contents);
 
  // Align length.
  BufferAlignLength(&got_contents->data.buffered, 8);
  BufferAlignLength(&got_plt_contents->data.buffered, 8);
  
  *got_group = NewDynamicLinkerGroup(linker,
                               got_section,
                               &linker->data_segment);

  *got_plt_group = NewDynamicLinkerGroup(linker,
                                got_plt_section,
                                &linker->data_segment);
}

// Add the Procedure Linkage Table (.plt) offset and group.
static SectionGroup* AddProcedureLinkageTable(Linker* linker) {
  ELFWriterSectionContents* contents =
    NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* section = NewELFSection(".plt",
                                            SHT(progbits),
                                            SHF(alloc),
                                            8, contents);
  section->header.entsize =
  linker->dynamic_linker->procedure_linkage_table.entry_size;
  
  BuildProcedureLinkageTableContents(linker, contents);
 
  // Align length.
  BufferAlignLength(&contents->data.buffered, 8);

  return NewDynamicLinkerGroup(linker,
                                section,
                                &linker->code_segment);
}

// Add a section for the relocations for the .got section.
static SectionGroup* AddDynamicRelocationsSection(Linker* linker) {
  ELFWriterSectionContents* contents =
  NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* section = NewELFSection(DynamicUsesRel(linker)
                                                ? ".rel.dyn"
                                                : ".rela.dyn",
                                            DynamicUsesRel(linker)
                                                ? SHT(rel)
                                                : SHT(rela),
                                            SHF(alloc),
                                            DynamicPointerSize(linker), contents);
  section->header.entsize = DynamicRelocationSize(linker);
  
  // Allocate space for the relocations but we don't know the
  // contents yet.
  AllocateDynamicRelocations(linker, contents);
  
  return NewDynamicLinkerGroup(linker,
                                section,
                                &linker->code_segment);
}

// The .rela.plt contains the runtime reloations for the .got.plt
// section.
static SectionGroup* AddPLTRelocationsSection(Linker* linker) {
  ELFWriterSectionContents* contents =
  NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* section = NewELFSection(DynamicUsesRel(linker)
                                                ? ".rel.plt"
                                                : ".rela.plt",
                                            DynamicUsesRel(linker)
                                                ? SHT(rel)
                                                : SHT(rela),
                                            SHF(alloc),
                                            DynamicPointerSize(linker), contents);
  section->header.entsize = DynamicRelocationSize(linker);
  
  // Allocate space for the relocations but we don't know the
  // contents yet.
  AllocatePLTRelocations(linker, contents);
  
  return NewDynamicLinkerGroup(linker,
                               section,
                               &linker->code_segment);
}

#if 0
static SectionGroup* AddDataRelocationsSection(Linker* linker) {
  ELFWriterSectionContents* contents =
  NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* section = NewELFSection(".rela.data",
                                            SHT(rela),
                                            SHF(alloc),
                                            8, contents);
  section->header.entsize = sizeof(ELFRelocation);

  // Allocate space for the relocations but we don't know the
  // contents yet.
  AllocateDataRelocations(linker, contents);
  
  return NewDynamicLinkerGroup(linker,
                                section,
                                &linker->code_segment);
}
#endif

// The .interp section (and segment) is for finding the dynamic
// loader at runtime.
static SectionGroup* AddInterpreterSection(Linker* linker) {
  ELFWriterSectionContents* contents =
  NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* section = NewELFSection(".interp",
                                            SHT(progbits),
                                            SHF(alloc),
                                            8, contents);

  BufferAppend(&contents->data.buffered,
                linker->interpreter.value,
                linker->interpreter.length + 1);
  
  return NewDynamicLinkerGroup(linker,
                               section,
                               &linker->interpreter_segment);
}

// Write a new ELFDynamicSectionEntry in the given buffer with the
// given value.
static void WriteDynamicSectionEntryWithValue(Linker* linker, Buffer* buffer,
                                              ELF_Xword tag,
                                              ELF_Xword value) {
  if (linker->ops->is_64_bit) {
    ELF64DynamicSectionEntry entry = {
        .tag = tag,
        .un.val = value,
    };
    BufferAppend(buffer, (char*)&entry, sizeof(entry));
  } else {
    ELF32DynamicSectionEntry entry = {
        .tag = (ELF32_Sword)tag,
        .un.val = (ELF32_Word)value,
    };
    BufferAppend(buffer, (char*)&entry, sizeof(entry));
  }
}

// Create the .dynamic section contents for a shared object.  There's
// a chicken-n-egg issue here as this section contains entries whose
// values are offsets into the final file but we don't know what those
// are until the section is created and we have all the information
// to write the file.
static void CreateDynamicSectionContents(Linker* linker, Buffer* buffer) {
  // Write out DT_NEEDED entries
  for (size_t i = 0; i < linker->dynamic_linker->needed_libraries.length; i++) {
    ELF_Word str_offset = (int)linker->dynamic_linker->needed_libraries.value.w[i];
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(needed), str_offset);
  }
  
  // Write out the runtime search path.  --disable-new-dtags selects the
  // older DT_RPATH tag; the default is DT_RUNPATH.
  if (linker->dynamic_linker->rpath != 0) {
    WriteDynamicSectionEntryWithValue(
        linker, buffer, linker->rpath_is_rpath ? DT(rpath) : DT(runpath),
        linker->dynamic_linker->rpath);
  }
  
  if (linker->building_dso && linker->so_name != -1) {
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(soname),
                                      linker->so_name);
  }

  ELF_Xword dynamic_flags = 0;
  bool needs_textrel = linker->elf_machine_type != ELF_MACHINE_TYPE_X86;
  if (!needs_textrel) {
    for (size_t i = 0;
         i < linker->dynamic_linker->data_relocations.length; i++) {
      Relocation* reloc =
          linker->dynamic_linker->data_relocations.value.p[i];
      if (reloc->section != NULL &&
          (reloc->section->header->flags & SHF(write)) == 0) {
        needs_textrel = true;
        break;
      }
    }
  }
  // Some targets still carry base-relative unwind fixups in a read-only load
  // segment. i386's GOT-based PIC path normally has no such relocation.
  if (needs_textrel) {
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(textrel), 0);
    dynamic_flags |= DF_TEXTREL;
  }
  if (linker->bind_now) {
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(bind_now), 0);
    dynamic_flags |= DF_BIND_NOW;
  }
  if (linker->origin_flag) {
    dynamic_flags |= DF_ORIGIN;
  }
  if (dynamic_flags != 0) {
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(flags),
                                      dynamic_flags);
  }
  
  // Known entries.  If the value is not available until later we
  // write a zero as the entry value here.  It will be overwritten
  // when we know the actual value to use.
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(gnu_hash), 0);
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(strtab), 0);
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(strsz), 0);
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(symtab), 0);
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(syment),
                                    linker->ops->symbol_size);
  if (DynamicUsesRel(linker)) {
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(rel), 0);
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(relsz), 0);
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(relcount), 0);
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(relent),
                                      DynamicRelocationSize(linker));
  } else {
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(rela), 0);
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(relasz), 0);
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(relacount), 0);
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(relaent),
                                      DynamicRelocationSize(linker));
  }

  WriteDynamicSectionEntryWithValue(linker, buffer, DT(pltgot), 0);
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(pltrelsz), 0);
  WriteDynamicSectionEntryWithValue(
      linker, buffer, DT(pltrel),
      DynamicUsesRel(linker) ? DT(rel) : DT(rela));
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(jmprel), 0);

  if (!linker->defer_program_init) {
    SectionGroup* preinit = LinkerFindSectionGroup(linker, ".preinit_array");
    if (preinit != NULL && LinkerSectionGroupSize(preinit) > 0) {
      WriteDynamicSectionEntryWithValue(linker, buffer, DT(preinit_array), 0);
      WriteDynamicSectionEntryWithValue(linker, buffer, DT(preinit_arraysz), 0);
    }

    SectionGroup* init_array = LinkerFindSectionGroup(linker, ".init_array");
    if (init_array != NULL && LinkerSectionGroupSize(init_array) > 0) {
      WriteDynamicSectionEntryWithValue(linker, buffer, DT(init_array), 0);
      WriteDynamicSectionEntryWithValue(linker, buffer, DT(init_arraysz), 0);
    }

    SectionGroup* fini_array = LinkerFindSectionGroup(linker, ".fini_array");
    if (fini_array != NULL && LinkerSectionGroupSize(fini_array) > 0) {
      WriteDynamicSectionEntryWithValue(linker, buffer, DT(fini_array), 0);
      WriteDynamicSectionEntryWithValue(linker, buffer, DT(fini_arraysz), 0);
    }
  }

  SectionGroup* eh_frame = LinkerFindSectionGroup(linker, ".eh_frame");
  if (eh_frame != NULL && LinkerSectionGroupSize(eh_frame) > 0) {
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(davecc_eh_frame), 0);
    WriteDynamicSectionEntryWithValue(linker, buffer, DT(davecc_eh_framesz), 0);
  }

  // TODO: STATIC_TLS flag
  // TODO: text relocations flag.
  
  // Write out DT(null) to terminate section.
  WriteDynamicSectionEntryWithValue(linker, buffer, DT(null), 0);
}

// Given a dynamic section entry tag, replace its value in the buffer
// with the new value.  Returns false if the tag is not present.
static bool FixupDynamicSectionEntryValue(const ELFFormatOps* ops,
                                          Buffer* buffer,
                                          ELF_Xword tag, ELF_Xword value) {
  size_t index = 0;
  while (index < buffer->length) {
    ELF_Xword entry_tag;
    if (ops->is_64_bit) {
      ELF64DynamicSectionEntry* entry =
          (ELF64DynamicSectionEntry*)&buffer->value[index];
      entry_tag = entry->tag;
      if (entry_tag == tag) {
        entry->un.val = value;
        return true;
      }
    } else {
      ELF32DynamicSectionEntry* entry =
          (ELF32DynamicSectionEntry*)&buffer->value[index];
      entry_tag = (ELF_Xword)entry->tag;
      if (entry_tag == tag) {
        entry->un.val = (ELF32_Word)value;
        return true;
      }
    }
    if (entry_tag == DT(null)) {
      break;
    }
    index += ops->dynamic_entry_size;
  }
  return false;
}

static void FixupArrayDynamicTags(ELFWriterFile* elf, Buffer* buffer,
                                  const char* section_name,
                                  ELF_Xword tag_addr, ELF_Xword tag_size) {
  ELFWriterSection* section = ELFWriterFindSection(elf, section_name);
  if (section == NULL || section->header.size == 0) {
    return;
  }
  FixupDynamicSectionEntryValue(elf->ops, buffer, tag_addr,
                                section->header.addr);
  FixupDynamicSectionEntryValue(elf->ops, buffer, tag_size,
                                section->header.size);
}

// Now that we have the offsets for all the sections we can set the values
// of the entries that were now known when the section was populated.
void DynamicLinkerFixupDynamicSectionContents(ELFWriterFile* elf) {
  ELFWriterSection* dynamic = ELFWriterFindSection(elf, ".dynamic");
  assert(dynamic != NULL);
  DynamicLinker* dynamic_linker = dynamic->user_data;
  assert(dynamic_linker != NULL);
  
  // Dynamic sections contents buffer.  At this point the section is an
  // output section with mutliple contents, however there is only
  // one section contents in it.
  ELFWriterSectionContents* contents = dynamic->contents->data.multi.value.p[0];
  Buffer* buffer = &contents->data.buffered;
  
  // String table.
  ELFWriterSection* strtab = ELFWriterFindSection(elf, ".dynstr");
  assert(strtab != NULL);
  FixupDynamicSectionEntryValue(elf->ops, buffer, DT(strtab),
                                strtab->header.addr);
  FixupDynamicSectionEntryValue(elf->ops, buffer, DT(strsz),
                                strtab->header.size);
  
  // LinkerSymbol table.
  ELFWriterSection* symtab = ELFWriterFindSection(elf, ".dynsym");
  assert(symtab != NULL);
  FixupDynamicSectionEntryValue(elf->ops, buffer, DT(symtab),
                                symtab->header.addr);

  // ARM EABI and i386 use REL; their addends live in the relocated words.
  bool uses_rel = elf->header.machine == ELF_MACHINE_TYPE_ARM ||
                  elf->header.machine == ELF_MACHINE_TYPE_X86;
  ELFWriterSection* dynamic_relocations =
      ELFWriterFindSection(elf, uses_rel ? ".rel.dyn" : ".rela.dyn");
  assert(dynamic_relocations != NULL);
  FixupDynamicSectionEntryValue(
      elf->ops, buffer, uses_rel ? DT(rel) : DT(rela),
      dynamic_relocations->header.addr);
  FixupDynamicSectionEntryValue(
      elf->ops, buffer, uses_rel ? DT(relsz) : DT(relasz),
      dynamic_relocations->header.size);
  // DT_RELACOUNT counts only the leading run of relative entries, which is why
  // DynamicLinkerBuildDynamicRelocations emits those before the ones naming a
  // symbol.
  int64_t relative_count = 0;
  Vector* address_tables[] = {&dynamic_linker->data_relocations,
                              &dynamic_linker->got_relocations};
  for (size_t t = 0; t < sizeof(address_tables) / sizeof(address_tables[0]);
       t++) {
    for (size_t i = 0; i < address_tables[t]->length; i++) {
      Relocation* reloc = address_tables[t]->value.p[i];
      if (!reloc->resolve_by_symbol) {
        relative_count++;
      }
    }
  }
  FixupDynamicSectionEntryValue(
      elf->ops, buffer, uses_rel ? DT(relcount) : DT(relacount),
      relative_count);
  
  // GNU Hash.
  ELFWriterSection* hash = ELFWriterFindSection(elf, ".gnu_hash");
  assert(hash != NULL);
  FixupDynamicSectionEntryValue(elf->ops, buffer, DT(gnu_hash),
                                hash->header.addr);
  
  // PLT part of the GOT.
  ELFWriterSection* got_plt = ELFWriterFindSection(elf, ".got.plt");
  assert(got_plt != NULL);
  
  FixupDynamicSectionEntryValue(elf->ops, buffer, DT(pltgot),
                                got_plt->header.addr);
  
   // Relocations for GOT PLT entries.
  ELFWriterSection* jmp_rel =
      ELFWriterFindSection(elf, uses_rel ? ".rel.plt" : ".rela.plt");
  assert(jmp_rel != NULL);
  
  // Address of .rela.plt section.
  FixupDynamicSectionEntryValue(elf->ops, buffer, DT(jmprel),
                                jmp_rel->header.addr);
  
  // Size of .rela.plt section.
  FixupDynamicSectionEntryValue(elf->ops, buffer, DT(pltrelsz),
                                jmp_rel->header.size);

  FixupArrayDynamicTags(elf, buffer, ".preinit_array",
                        DT(preinit_array), DT(preinit_arraysz));
  FixupArrayDynamicTags(elf, buffer, ".init_array",
                        DT(init_array), DT(init_arraysz));
  FixupArrayDynamicTags(elf, buffer, ".fini_array",
                        DT(fini_array), DT(fini_arraysz));
  FixupArrayDynamicTags(elf, buffer, ".eh_frame",
                        DT(davecc_eh_frame), DT(davecc_eh_framesz));
}

static SectionGroup* AddDynamicSection(Linker* linker) {
  ELFWriterSectionContents* contents =
     NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* dynamic = NewELFSection(".dynamic",
                                            SHT(dynamic),
                                            SHF(alloc),
                                            DynamicPointerSize(linker), contents);
  // Set user data to the dynamic_linker info so we can find it
  // during fixup.
  dynamic->user_data = linker->dynamic_linker;
  dynamic->header.entsize = linker->ops->dynamic_entry_size;
  
  // Create the contents of the section.  This will contain values
  // to be fixed up when the information is known.
  CreateDynamicSectionContents(linker, &contents->data.buffered);
  
  return NewDynamicLinkerGroup(linker,
                                dynamic,
                                &linker->dynamic_segment);
}

// Info passed to hash table traversal function for dynamic symbol
// and string tables.
typedef struct  {
  Buffer* dynsym;
  Buffer* dynstr;
  Vector* fixups;
  size_t symbol_size;
  bool building_dso;
} DynamicSymbolTableInfo;

/* DynamicSymbolFixup is defined near the top of this file. */



// The qsort function doesn't have any way to get user data into the
// comparison function so the only way for it to know the number
// of buckets is to use a static variable.
static int32_t num_gnu_buckets;

// Compare SymbolFixup based on the hash value mod hash table size.
// For GNU hash, the symbol table is sorted by hash bucket.
static int CompareSymbolFixup(const void* a, const void* b) {
  const DynamicSymbolFixup* f1 =
      *(const DynamicSymbolFixup* const*)a;
  const DynamicSymbolFixup* f2 =
      *(const DynamicSymbolFixup* const*)b;
  return (f1->hash % num_gnu_buckets) -
         (f2->hash % num_gnu_buckets);
}

// Sort the dynamic symbol table by hash bucket.  Also, divide the
// symbols into two parts, with undefined symbols before the
// defined ones.  The undefined symbols do not need to be sorted
// by hash bucket.  The division is done by swapping all undefined
// symbols to the start of the table.
//
// We are using the GNU hash table format because it's much
// more modern than the original DT_HASH format.  It requires
// that the symbol table is sorted in the same order as the
// chains in the hash table.  It also contains a symoffset
// that tells it how many symbols are not to be searched.  These
// are the undefined symbols.
static size_t SortDynamicSymbolTable(Vector* fixups) {
  assert(num_gnu_buckets > 0);
  size_t num_symbols = fixups->length;
  DynamicSymbolFixup** symbols =
      (DynamicSymbolFixup**)fixups->value.p;
  size_t def_index = -1;    // LinkerSymbol of first defined symbol.
  
  // Find the first defined symbol and set def_index to the
  // index of the first defined symbol.  We start at symbol index
  // 1 since 0 is always the NULL symbol.
  for (size_t i = 1; i < num_symbols; i++) {
    DynamicSymbolFixup* symbol = symbols[i];
    if (symbol->symbol->header->shndx != 0) {
      def_index = i;
      break;
    }
  }
  
  if (def_index == -1) {
    // No defined symbols are searchable through GNU hash.  symoffset points
    // one past the final dynamic symbol and the hash has no chains.
    return num_symbols;
  }
  
  // Now def_index contains the index of the first symbol in the
  // buffer that is defined.  We now proceed through the table and
  // any symbols found to be undefined are swapped with the last_def
  // index and it is moved on to the next index.
  for (size_t i = def_index + 1; i < num_symbols; i++) {
    DynamicSymbolFixup* symbol = symbols[i];
    if (symbol->symbol->header->shndx == 0) {
      // Swap undefined symbol with first defined symbol and
      // move the def_index on (since def_index now refers
      // to an undefined symbol).
      DynamicSymbolFixup* tmp;
      tmp = symbols[i];
      symbols[i] = symbols[def_index];
      symbols[def_index] = tmp;
      def_index++;
    }
  }
  
  // Sort only the defined symbols, which begin at def_index.
  qsort(symbols + def_index, num_symbols - def_index,
        sizeof(*symbols),
        CompareSymbolFixup);
#if 0
  for (size_t i = def_index; i < num_symbols; i++) {
    DynamicSymbolFixup* symbol = symbols[i];
    printf("symbol %s %x is in bucket %d\n", symbol->symbol->name.value,
           symbol->hash, symbol->hash % num_gnu_buckets);
  }
#endif
  // Return the index of the first defined symbol.
  return def_index;
}

// Add a bucket of global symbols to the dynamic symbol table.
static void AddSymbolListToDynamicSymbolTable(void* entry, void* data) {
  Vector* bucket = entry;
  DynamicSymbolTableInfo* info = data;
  for (size_t i = 0; i < bucket->length; i++) {
    LinkerSymbol* sym = bucket->value.p[i];
    // Export linker-defined boundaries, but keep internal anchors private.
    if (sym->name.length == 0 ||
        (sym->invented &&
         (StringEqual(&sym->name, "_DYNAMIC_") ||
          StringEqual(&sym->name, "_GLOBAL_OFFSET_TABLE_")))) {
      continue;
    }
    // A version script hides symbols by giving them hidden visibility.
    if (!LinkerSymbolNeedsRuntimeLookup(sym) && sym->header != NULL &&
        (sym->header->other & 3) == 2) {
      continue;
    }
    /* Image bounds are local to this DSO. Exporting them lets a consumer
     * bind __init_array_start to the wrong object. */
    if (info->building_dso &&
        (StringEqual(&sym->name, "__preinit_array_start") ||
         StringEqual(&sym->name, "__preinit_array_end") ||
         StringEqual(&sym->name, "__init_array_start") ||
         StringEqual(&sym->name, "__init_array_end") ||
         StringEqual(&sym->name, "__fini_array_start") ||
         StringEqual(&sym->name, "__fini_array_end") ||
         StringEqual(&sym->name, "__eh_frame_start") ||
         StringEqual(&sym->name, "__eh_frame_end"))) {
      continue;
    }
    DynamicSymbolFixup* fixup = malloc(sizeof(*fixup));
    fixup->name_offset = 0;
    fixup->symbol = sym;
    fixup->hash = DynamicLoaderGNUHash(sym->name.value);
    VectorAppend(info->fixups, fixup);
    BufferAddSpace(info->dynsym, info->symbol_size);
  }
}

static void AppendDynamicName(Buffer* strings, DynamicSymbolFixup* fixup) {
  // Zero is reserved for the null symbol, so it also marks pending names.
  if (fixup->name_offset != 0) {
    return;
  }
  const String* name = &fixup->symbol->name;
  fixup->name_offset = (ELF_Word)strings->length;
  BufferAppend(strings, name->value, name->length + 1);
}

// Keep the names used during relocation on the first few .dynstr pages.
// GNU hash dictates .dynsym order, but not where each st_name points.
static void PackDynamicNames(Linker* linker, DynamicSymbolTableInfo* info,
                             size_t first_def_index) {
  Vector* fixups = info->fixups;
  for (size_t i = 1; i < fixups->length; ++i) {
    DynamicSymbolFixup* fixup = fixups->value.p[i];
    fixup->symbol->dynamic_index = (int)i;
    if (i < first_def_index) {
      AppendDynamicName(info->dynstr, fixup);
    }
  }

  // A dependency may refer back to the main image, including when it has
  // its own definition. Walk each dependency once, not once per export.
  for (size_t i = 0; i < linker->dynamic_libraries.length; ++i) {
    LoadedDynamicLibrary* lib = linker->dynamic_libraries.value.p[i];
    int64_t size = DynamicLoaderFindDynamicSectionOffsetEntry(lib, DT(strsz));
    uintptr_t start = (uintptr_t)lib->dynstr - (uintptr_t)lib->addr;
    if (size <= 0 || !lib->dynsym || start > lib->length ||
        (uint64_t)size > lib->length - start) {
      continue;
    }
    for (int64_t j = 1; j < lib->num_dynamic_symbols; ++j) {
      ELF_Word offset = lib->dynsym[j].name;
      if (!offset || offset >= size ||
          !memchr(lib->dynstr + offset, 0, (size_t)size - offset)) {
        continue;
      }
      LinkerSymbol* sym = LinkerFindSymbol(&linker->global_symbol_table,
                                           lib->dynstr + offset);
      if (sym && sym->dynamic_index > 0) {
        AppendDynamicName(info->dynstr, fixups->value.p[sym->dynamic_index]);
      }
    }
  }
  for (size_t i = first_def_index; i < fixups->length; ++i) {
    AppendDynamicName(info->dynstr, fixups->value.p[i]);
  }
}

// Next power of 2 greater than v.
// See https://graphics.stanford.edu/~seander/bithacks.html#RoundUpPowerOf2
static uint64_t NextPowerOf2(uint64_t v) {
  v |= v >> 1;
  v |= v >> 2;
  v |= v >> 4;
  v |= v >> 8;
  v |= v >> 16;
  v |= v >> 32;
  return v + 1;
}

#if 0
static void DebugPrintHashTable(Buffer* hashtable, size_t num_symbols) {
  DynamicLoaderGNUHashTableHeader* header = (DynamicLoaderGNUHashTableHeader*)hashtable->value;
  printf("nbuckets: %d\n", header->num_buckets);
  printf("symoffset: %d\n", header->symoffset);
  printf("bloom_shift: %d\n", header->bloom_shift);
  printf("bloom_size: %d\n", header->bloom_size);
  uint64_t* bloom_filter = (uint64_t*)(header + 1);
  uint32_t* buckets = (uint32_t*)(bloom_filter + header->bloom_size);
  uint32_t* chains = buckets + header->num_buckets;
  
  for (int i = 0; i < header->bloom_size; i++) {
    printf("bloom[%d] = %" PRIx64 "\n", i, bloom_filter[i]);
  }
  for (int i = 0; i < header->num_buckets; i++) {
    printf("bucket[%d]: %d\n", i, buckets[i]);
  }
  for (int i = 0; i < num_symbols - header->symoffset; i++) {
    printf("chain[%d]: %x\n", i, chains[i]);
  }
}
#endif

static DynamicLoaderGNUHashTableHeader WriteHeader(
    Linker* linker, Vector* fixups, Buffer* hashtable,
    size_t first_def_index) {
  DynamicLoaderGNUHashTableHeader header;
  header.num_buckets = num_gnu_buckets;
  header.symoffset = (int32_t)first_def_index;
  size_t num_symbols = fixups->length;
  
  int64_t num_bits = (num_symbols - first_def_index) * 12;
  int word_bits = linker->ops->is_64_bit ? 64 : 32;
  uint64_t bloom_words =
      (uint64_t)(num_bits + word_bits - 1) / (uint64_t)word_bits;
  header.bloom_size =
      bloom_words == 0 ? 1 : (int32_t)NextPowerOf2(bloom_words - 1);
  header.bloom_shift = 26;
  
  // Write header.
  BufferAppend(hashtable, (char*)&header, sizeof(header));
  return header;
}

static void WriteBloomFilter(Linker* linker,
                             Vector* fixups,
                             Buffer* hashtable,
                             size_t first_def_index,
                             DynamicLoaderGNUHashTableHeader* header) {
  // Write Bloom filter.
  // Byte index into buffer value for start of bloom filter.
  size_t bloom_index = hashtable->length;
  size_t word_size = linker->ops->is_64_bit ? sizeof(uint64_t)
                                             : sizeof(uint32_t);
  BufferAddSpace(hashtable, header->bloom_size * word_size);
  memset(&hashtable->value[bloom_index], 0,
         header->bloom_size * word_size);

  for (size_t i = first_def_index; i < fixups->length; i++) {
    DynamicSymbolFixup* sym = fixups->value.p[i];
    if (linker->ops->is_64_bit) {
      uint64_t* bloom_filter =
          (uint64_t*)&hashtable->value[bloom_index];
      int index = (sym->hash / 64) % header->bloom_size;
      bloom_filter[index] |=
          DynamicLoaderBloomBits64(sym->hash, header->bloom_shift);
    } else {
      uint32_t* bloom_filter =
          (uint32_t*)&hashtable->value[bloom_index];
      int index = (sym->hash / 32) % header->bloom_size;
      uint32_t bits = (1u << (sym->hash % 32)) |
                      (1u << ((sym->hash >> header->bloom_shift) % 32));
      bloom_filter[index] |= bits;
    }
  }
}

static void WriteHashTable(Vector* fixups,
                           Buffer* hashtable,
                           size_t first_def_index,
                           DynamicLoaderGNUHashTableHeader* header) {
  // Indexes into hashtable buffer for buckets and chain (byte index).
  size_t bucket_index = hashtable->length;
  size_t chain_index = bucket_index + header->num_buckets * sizeof(uint32_t);

  size_t num_symbols = fixups->length;
  size_t num_chains = num_symbols - first_def_index;

  // Allocate space for buckets and chain.  This will ensure that the
  // memory doesn't move and we can simply use pointers into the
  // buffer data to set the values.
  BufferAddSpace(hashtable,
                 (header->num_buckets + num_chains) * sizeof(uint32_t));
  
  // Pointers to buckets and chains.  These address memory inside
  // the hashtable buffer, which won't move because we are not
  // adding anything to it now.
  uint32_t* buckets = (uint32_t*)&hashtable->value[bucket_index];
  uint32_t* chains = (uint32_t*)&hashtable->value[chain_index];
  memset(buckets, 0,
         (header->num_buckets + num_chains) * sizeof(uint32_t));
  
  int curr_bucket = -1;
  int last_chain = -1;
  
  for (size_t i = first_def_index; i < num_symbols; i++) {
    DynamicSymbolFixup* sym = fixups->value.p[i];
    // Value to insert into chain entry is the hash with the
    // bottom bit cleared.
    uint32_t hash = sym->hash & ~1;
#if 0
    printf("adding %s to hash with value %x bucket %d\n",
           sym->symbol->name.value, hash, curr_bucket);
#endif
    // Moving to next bucket?
    if ((sym->hash % num_gnu_buckets) != curr_bucket) {
      if (last_chain != -1) {
        // Set bottom bit of last chain entry set.
        chains[last_chain] |= 1;
      }
      curr_bucket = sym->hash % num_gnu_buckets;
      buckets[curr_bucket] = (uint32_t)i;
    }
    
    // Add chain entry.
    last_chain = (int)(i - first_def_index);
    chains[last_chain] = hash;
  }
  
  // Set bottom bit of last chain entry.
  if (last_chain != -1) {
    chains[last_chain] |= 1;
  }
}

// A 2-bit Bloom filter is used to quickly determine the presence of a
// hash value in the table.  Apparently this make a lot of difference
// to the speed (saves over 80% of string comparisons over the old hash
// system).
//
// The llvm system uses 12 bits per symbol in the bloom filter.  Two
// parts of the hash value are used to set the bits of a single bloom
// filter word: bits 5:0 and bits 31:26.
//
static void CreateGNUHashTable(Linker* linker,
                               Vector* fixups,
                               Buffer* hashtable,
                               size_t first_def_index) {
  // Create hash table header and write it.
  DynamicLoaderGNUHashTableHeader header =
      WriteHeader(linker, fixups, hashtable, first_def_index);
  // Write Bloom filter.
  WriteBloomFilter(linker, fixups, hashtable, first_def_index, &header);
  
  // Write the hash table buckets and chains.
  WriteHashTable(fixups, hashtable, first_def_index, &header);

#if 0
  DebugPrintHashTable(hashtable,
                      fixups->length);
#endif
}

// We know the address and section indexes for the symbols now, so go
// through the dynamic symbol table and apply the information to the
// ELFSymbols held therein.
void DynamicLinkerFixupDynamicSymbolTable(Linker* linker, Buffer* dynsym,
                                          int32_t bss_section_index) {
  Vector* fixups = &linker->dynamic_linker->dynamic_symbol_fixups;
  memset(dynsym->value, 0, dynsym->length);
  for (size_t index = 1; index < fixups->length; index++) {
    DynamicSymbolFixup* fixup = fixups->value.p[index];
    LinkerSymbol* sym = fixup->symbol;
    ELFSymbol elfsym;
    int32_t type = ELF_ST_TYPE(sym->header->info);
    int32_t binding = ELF_ST_BIND(sym->header->info);
    int32_t section_index;
    if (!sym->defined || sym->from_dynamic_library) {
      section_index = 0;
    } else if (sym->section != NULL &&
               sym->section->output_section_index != 0) {
      section_index = sym->section->output_section_index;
    } else if (sym->section != NULL &&
               sym->section->header->type == SHT(nobits) &&
               (sym->section->header->flags & SHF(tls)) == 0) {
      section_index = bss_section_index;
    } else if (sym->section != NULL) {
      section_index = sym->section->output_section_index;
    } else if (sym->header->shndx == SHN_ABS ||
               (sym->invented && sym->header->shndx != SHN_COM)) {
      section_index = sym->header->shndx;
    } else {
      section_index = bss_section_index;
    }
    ELFSymbolInit(&elfsym, fixup->name_offset,
                  section_index,
                  type, binding, sym->header->size,
                  sym->address);
    char* destination =
        dynsym->value + index * linker->ops->symbol_size;
    if (linker->ops->is_64_bit) {
      memcpy(destination, &elfsym, sizeof(ELF64Symbol));
    } else {
      ELF32Symbol out = {
          .name = elfsym.name,
          .value = (ELF32_Addr)elfsym.value,
          .size = (ELF32_Word)elfsym.size,
          .info = elfsym.info,
          .other = elfsym.other,
          .shndx = elfsym.shndx,
      };
      memcpy(destination, &out, sizeof(out));
    }
  }
}

static char* Basename(String* pathname) {
  char* leaf = strrchr(pathname->value, '/');
  if (leaf != NULL) {
    leaf++;     // Skip /.
  } else {
    leaf = pathname->value;   // Whole name.
  }
  return leaf;
}

static void InsertDynamicStrings(Linker* linker, ELFWriterSection* strtab,
                                 ELFWriterSectionContents* strtab_contents) {
  // Write so_name as the second entry in the dynstr.
  linker->so_name = (int)strtab->contents->data.buffered.length;
  const char* soname = linker->soname.length > 0
                           ? linker->soname.value
                           : Basename(&linker->output_filename);
  BufferAppend(&strtab_contents->data.buffered, (char*)soname,
               strlen(soname) + 1);
  
  // We always need libc.so, so add that now.
#if 0
  const char libc[] = "libc.so";
  VectorAppend(&linker->dynamic_linker->needed_libraries,
               (void*)strtab_contents->data.buffered.length);
  BufferAppend(&strtab_contents->data.buffered,
               (char*)libc,
               sizeof(libc));
#endif
  
  // Now add all the names for the dynamic libraries to the string
  // table, recording their offsets in the needed_libraries vector.
  for (size_t i = 0; i < linker->dynamic_libraries.length; i++) {
    LoadedDynamicLibrary* lib = linker->dynamic_libraries.value.p[i];
    VectorAppend(&linker->dynamic_linker->needed_libraries,
                 (void*)strtab_contents->data.buffered.length);
    // Prefer the DSO's ABI name over its link-time filename.
    int64_t soname_offset =
        DynamicLoaderFindDynamicSectionOffsetEntry(lib, DT(soname));
    const char* needed_name =
        soname_offset >= 0 ? lib->dynstr + soname_offset
                           : Basename(&lib->libname);
    BufferAppend(&strtab_contents->data.buffered, (char*)needed_name,
                 strlen(needed_name) + 1);
  }
  
  // Add rpath only when one was requested.
  linker->dynamic_linker->rpath = 0;
  if (linker->rpath.length != 0) {
    String rpath;
    StringInit(&rpath, NULL);
    char* sep = "";
    for (size_t i = 0; i < linker->rpath.length; i++) {
      String* path = linker->rpath.value.p[i];
      StringAppend(&rpath, sep);
      StringAppend(&rpath, path->value);
      sep = ":";
    }
    linker->dynamic_linker->rpath = strtab_contents->data.buffered.length;
    BufferAppend(&strtab_contents->data.buffered, rpath.value,
                 rpath.length + 1);
    StringDestruct(&rpath);
  }
}

// Create the dynamic symbol and string tables.  Returns the
// string table since we need that again.  Adds the section
// groups to the code segment.
static void AddDynamicSymbolTable(Linker* linker) {
  ELFWriterSectionContents* strtab_contents =
    NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* strtab = NewELFSection(".dynstr",
                                           SHT(strtab),
                                           SHF(alloc) | SHF(strings),
                                           DynamicPointerSize(linker),
                                           strtab_contents);
  // Write NULL symbol name as the first entry in dynstr.
  BufferAppend(&strtab_contents->data.buffered, "", 1);
  
  InsertDynamicStrings(linker, strtab, strtab_contents);
  
  ELFWriterSectionContents* symtab_contents =
  NewELFWriterSectionContents(kSectionContentsBuffered);
  ELFWriterSection* symtab = NewELFSection(".dynsym",
                                           SHT(dynsym),
                                           SHF(alloc),
                                           DynamicPointerSize(linker),
                                           symtab_contents);
  symtab->header.entsize = linker->ops->symbol_size;
  // The null symbol is the only local dynamic symbol.
  symtab->header.info = 1;
  
  NewDynamicLinkerGroup(linker, symtab,
                        &linker->code_segment);

  // Collect dynamic symbols first. Their string offsets depend on the
  // final order, not the global hash table's traversal order.
  DynamicSymbolTableInfo info = {
    .dynsym = &symtab_contents->data.buffered,
    .dynstr = &strtab_contents->data.buffered,
    .fixups = &linker->dynamic_linker->dynamic_symbol_fixups,
    .symbol_size = linker->ops->symbol_size,
    .building_dso = linker->building_dso,
  };
  
  // Add NULL symbol to the start of the dynamic symbol table.
  DynamicSymbolFixup* null_symbol = calloc(1, sizeof(*null_symbol));
  VectorAppend(info.fixups, null_symbol);
  BufferAddSpace(info.dynsym, info.symbol_size);

  HashTableTraverse(&linker->global_symbol_table,
                    AddSymbolListToDynamicSymbolTable, &info);
  
  NewDynamicLinkerGroup(linker,
                        strtab,
                        &linker->code_segment);

  // GNU hash table.
  ELFWriterSectionContents* gnu_hash_contents =
    NewELFWriterSectionContents(kSectionContentsBuffered);
  Buffer* hashtable = &gnu_hash_contents->data.buffered;
  
  ELFWriterSection* gnu_hashtable = NewELFSection(".gnu_hash",
                                           SHT(gnu_hash),
                                           SHF(alloc),
                                           DynamicPointerSize(linker),
                                           gnu_hash_contents);
  
  NewDynamicLinkerGroup(linker, gnu_hashtable,
                        &linker->code_segment);

  // Number of buckets in the GNU hash table, chosen to give 4 symbols
  // per bucket, assuming an even distribution.
  // NOTE: this is a static variable, defined above the sort function.
  num_gnu_buckets = (int32_t)linker->global_symbol_table.object_count / 4;
  if (num_gnu_buckets == 0) {
    num_gnu_buckets = 1;
  }
  
  // Sort the symbol table by hash buckets.
  size_t first_def_index = SortDynamicSymbolTable(info.fixups);

  PackDynamicNames(linker, &info, first_def_index);

  // Create the GNU hash table section and group.
  CreateGNUHashTable(linker, info.fixups, hashtable, first_def_index);
  
  // Align buffer sizes.
  size_t alignment = (size_t)DynamicPointerSize(linker);
  BufferAlignLength(info.dynsym, alignment);
  BufferAlignLength(info.dynstr, alignment);
  BufferAlignLength(hashtable, alignment);
}


// Create all the sections groups for the dynamic library
// sections.  Why groups?  The linker groups all the sections
// it links together into a number of SectionGroup structs.  A
// SectionGroup contains a set of components that will all end
// up in the same section in the output file.  Even if there is
// only one section in the group, we stil need to have the
// group.
void DynamicLinkerCreateDynamicLinkerGroups(Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  // Add dynamic symbol table and get string table.
  AddDynamicSymbolTable(linker);
  
  // Add the global offset table.
  AddGlobalOffsetTable(linker, &dynamic->got_group, &dynamic->got_plt_group);
  
  // Add the procedure linkage table.
  dynamic->plt_group = AddProcedureLinkageTable(linker);
  
  // Add the dynamic section.
  dynamic->dynamic_group = AddDynamicSection(linker);
  
  // Add dynamic relocations.
  dynamic->dyn_rela_group = AddDynamicRelocationsSection(linker);

  // Add PLT relocations.
  dynamic->plt_rela_group = AddPLTRelocationsSection(linker);

  // Interpreter.
  if (!linker->building_dso) {
    dynamic->interpreter_group = AddInterpreterSection(linker);
  }
}

// Create just the GOT for a static position-independent link.  None of the
// other dynamic-linking sections (.dynsym, .dynamic, .rel.dyn, .plt, .interp)
// have any meaning without a runtime loader.
void DynamicLinkerCreateStaticGOTGroups(Linker* linker) {
  DynamicLinker* dynamic = linker->dynamic_linker;
  AddGlobalOffsetTable(linker, &dynamic->got_group, &dynamic->got_plt_group);
}
