//
//  linker.c
//  c_compiler
//
//  Created by David Allison on 1/9/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#include "linker.h"
#include "linker_script.h"
#include "linker_arch.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include "errors.h"
#include <assert.h>
#include "elf_reader.h"
#include "linker_reloc.h"
#include "linker_symbols.h"
#include "linker_file.h"
#include "linker_dynamic.h"
#include "linker_gc.h"
#include "linker_stacktrace.h"
#include <sys/stat.h>
#include <limits.h>

#define LINKER_ARRAY_DEFAULT_PRIORITY 65535

// Supported architectures.
#include "linker_arch_pcode.h"
#include "linker_arch_riscv.h"
#include "linker_arch_6502.h"
#include "linker_arch_aarch64.h"
#include "linker_arch_arm.h"
#include "linker_arch_x86_64.h"
#include "linker_arch_x86.h"
#include "linker_arch_xtensa.h"
#include "linker_arch_bpf.h"

void LinkerError(ObjectFile* file, const char* error, ...) {
  va_list ap;
  va_start(ap, error);
  VLinkerError(file, error, ap);
  va_end(ap);
}

void VLinkerError(ObjectFile* file, const char* error, va_list ap) {
  const char* filename = "";
  if (file != NULL) {
    filename = file->elf_file->filename.value;
  }
  char buf[1024];
  vsnprintf(buf, sizeof(buf), error, ap);
  fprintf(stderr, "%s%slinker error: %s\n", filename, file == NULL ? "" : ": ",
          buf);
  if (file != NULL && file->linker != NULL) {
    file->linker->num_errors++;
  }
}

void LinkerWarning(ObjectFile* file, const char* warn, const char* error, ...) {
  va_list ap;
  va_start(ap, error);
  VLinkerWarning(file, warn, error, ap);
  va_end(ap);

}

void VLinkerWarning(ObjectFile* file, const char* warn, const char* error, va_list ap) {
  const char* filename = "";
  if (file != NULL) {
    filename = file->elf_file->filename.value;
  }
  char buf[1024];
  vsnprintf(buf, sizeof(buf), error, ap);
  fprintf(stderr, "%s: linker warning: %s: %s\n", filename, warn, buf);

}


void LinkerInitConfigLayout(Linker* linker,
                            const char* config_file,
                            const char* layout_type_name) {
  bool ok;
  if (config_file != NULL) {
    linker->custom_linker_script = true;
    ok = LinkerScriptParseFile(config_file, linker->elf_machine_type,
                               &linker->config);
    if (!ok) {
      fprintf(stderr, "Failed to parse linker script %s\n", config_file);
      exit(1);
    }
  } else {
    ok = LinkerScriptLoadBuiltin(linker->elf_machine_type,
                                 linker->ops->is_64_bit, layout_type_name,
                                 &linker->config);
    if (!ok) {
      fprintf(stderr, "Failed to load built-in linker script for layout %s\n",
              layout_type_name);
      exit(1);
    }
  }
  if (linker->config.errors != 0) {
    fprintf(stderr, "Exiting due to linker script errors\n");
    exit(1);
  }
  if (linker->config.entry_symbol.length > 0 &&
      StringEqual(&linker->entry_symbol, "_start")) {
    StringSet(&linker->entry_symbol, linker->config.entry_symbol.value);
  }
}


void LinkerInit(Linker* linker) {
  StringInit(&linker->output_filename, "a.out");
  StringInit(&linker->soname, "");
  StringInit(&linker->version_script, "");
  VectorInit(&linker->files);
  VectorInit(&linker->architectures);
  HashTableInit(&linker->global_symbol_table, "global-symbol-table", 1009,
                LinkerSymbolHash, LinkerSymbolInsertInHashTable, LinkerSymbolFindInHashTable);
  VectorInit(&linker->section_groups);
  VectorInit(&linker->library_search_path);
  VectorInit(&linker->static_libraries);
  VectorInit(&linker->dynamic_libraries);
  VectorInit(&linker->needed_libraries);
  VectorInit(&linker->rpath);
  linker->rpath_is_rpath = false;
  linker->no_undefined = false;
  linker->origin_flag = false;
  VectorInit(&linker->tls_abs_fixups);
  StringInit(&linker->interpreter, "/lib/ld.so");
  StringInit(&linker->entry_symbol, "_start");
  
  // Create the initial library search path.
  VectorAppend(&linker->library_search_path, NewString("/usr/lib"));
  VectorAppend(&linker->library_search_path, NewString("/lib"));
  
  linker->elf_machine_type = 0;
  linker->elf_flags = 0;
  // Default to ELF64; overridden from the first object file read.
  linker->ops = ELFFormatOpsFor(true);
  linker->tls_align = 0;
  linker->tls_tcb_base = 0;
  linker->building_dso = false;
  linker->building_pie = false;
  linker->custom_linker_script = false;
  linker->relocatable = false;
  linker->so_name = -1;
  linker->fully_static = false;
  linker->bind_now = false;
  linker->defer_program_init = false;
  linker->origin = 0;
  linker->stacktrace_info = NULL;
  linker->num_errors = 0;

  linker->gc_sections = false;
  linker->print_gc_sections = false;
  linker->print_relocations = false;
  linker->print_symbol_tables = false;
  linker->print_sections = false;
  LinkerConfigInitEmpty(&linker->config);

  // Initialize and add the architectures.
  VectorAppend(&linker->architectures, NewPCodeLinkerArchitecture());
  VectorAppend(&linker->architectures, NewRISCVLinkerArchitecture());
  VectorAppend(&linker->architectures, New6502LinkerArchitecture());
  VectorAppend(&linker->architectures, NewAARCH64LinkerArchitecture());
  VectorAppend(&linker->architectures, NewARMLinkerArchitecture());
  VectorAppend(&linker->architectures, NewX86_64LinkerArchitecture());
  VectorAppend(&linker->architectures, NewX86LinkerArchitecture());
  VectorAppend(&linker->architectures, NewXtensaLinkerArchitecture());
  VectorAppend(&linker->architectures, NewBPFLinkerArchitecture());

  // Add the contents of LD_LIBRARY_PATH to the library search path.
  char* ld_library_path = getenv("LD_LIBRARY_PATH");
  if (ld_library_path != NULL) {
    char* start = ld_library_path;
    while (*start != '\0') {
      char* p = start;
      while (*p != ':' && *p != '\0') {
        p++;
      }
      String* dir = NewStringWithLength(start, p - start);
      VectorAppend(&linker->library_search_path, dir);
      start = p;
      if (*start == ':') {
        start++;
      }
    }
  }
}

void LinkerInitDynamic(Linker* linker) {
  linker->dynamic_linker = NewDynamicLinker(linker);
}


void LinkerDestruct(Linker* linker) {
  StringDestruct(&linker->output_filename);
  StringDestruct(&linker->soname);
  StringDestruct(&linker->version_script);
  StringDestruct(&linker->entry_symbol);
  VectorDestructWithContents(&linker->files, (VectorElementDestructor)ObjectFileDestruct, /*free_element=*/true);
  VectorDestructWithContents(&linker->architectures, NULL, /*free_element=*/true);
  LinkerClearSymbolTable(&linker->global_symbol_table);
  HashTableDestruct(&linker->global_symbol_table);
  LinkerStacktraceDestruct(linker);
  VectorDestructWithContents(&linker->section_groups, (VectorElementDestructor)SectionGroupDestruct, /*free_element=*/true);
  VectorDestructWithContents(&linker->static_libraries, (VectorElementDestructor)ARArchiveDestruct, /*free_element=*/true);
  VectorDestructWithContents(&linker->dynamic_libraries, (VectorElementDestructor)LoadedDynamicLibraryDestruct, /*free_element=*/true);
  VectorDestructWithContents(&linker->library_search_path, (VectorElementDestructor)StringDestruct, /*free_element=*/true);
  VectorDestructWithContents(&linker->needed_libraries, (VectorElementDestructor)StringDestruct, /*free_element=*/true);
  VectorDestructWithContents(&linker->rpath, (VectorElementDestructor)StringDestruct, /*free_element=*/true);
  VectorDestructWithContents(&linker->tls_abs_fixups, NULL, /*free_element=*/true);
  LinkerConfigDestruct(&linker->config);
}

void LinkerRecordTlsAbsoluteFixup(Linker* linker, uint64_t place,
                                  uint64_t tls_offset, bool place_is_tls,
                                  uint32_t pointer_size) {
  TlsAbsoluteFixup* fixup = calloc(1, sizeof(TlsAbsoluteFixup));
  fixup->place = place;
  fixup->tls_offset = tls_offset;
  fixup->place_is_tls = place_is_tls ? 1 : 0;
  fixup->pointer_size = pointer_size;
  VectorAppend(&linker->tls_abs_fixups, fixup);
}

void LinkerInitArchitecture(Linker* linker) {
  for (size_t i = 0; i < linker->architectures.length; i++) {
    LinkerArchitecture* arch = linker->architectures.value.p[i];
    if (arch->machine_type == linker->elf_machine_type) {
      linker->arch = arch;
      arch->check_options(linker);
      return;
    }
  }
  fprintf(stderr, "Unsupported linker architecture %d\n",
          linker->elf_machine_type);
  exit(1);
}

void LinkerAddLibrarySearchDir(Linker* linker, String* dir) {
  VectorAppend(&linker->library_search_path, dir);
}

// Find a library in the search path given its name and a file suffix.  The filename
// will be formed by prepending "lib" and appending the suffix (.a or .so).  Returns
// true if the library was found, in which case the filename will be set the full path
// name of the file.
static bool FindLibrary(Linker* linker, const char* name, const char* suffix, String* filename) {
  // Search the library search path for the library with the prefix
  // "lib" and the suffix.
  bool found = false;
  for (size_t i = 0; i < linker->library_search_path.length; i++) {
    String pathname;
    String* dir = linker->library_search_path.value.p[i];
    StringInit(&pathname, "");
    StringPrintf(&pathname, "%s/lib%s%s", dir->value, name, suffix);
    struct stat st;
    int e = stat(pathname.value, &st);
    if (e == 0) {
      // Found.
      StringSet(filename, pathname.value);
      found = true;
      break;
    }
    StringDestruct(&pathname);
  }
  return found;
}

/* Linker-invented image bounds. Each ELF image defines its own; a shared
 * library must neither import nor satisfy another object's copies. */
static bool LinkerIsImageBoundSymbol(const char* name) {
  static const char* const kNames[] = {
      "__preinit_array_start", "__preinit_array_end",
      "__init_array_start",    "__init_array_end",
      "__fini_array_start",    "__fini_array_end",
      "__eh_frame_start",      "__eh_frame_end",
      "__gcc_except_table_start", "__gcc_except_table_end",
      "__davecc_except_table_start", "__davecc_except_table_end",
      "__exidx_start",         "__exidx_end",
      "__extab_start",         "__extab_end",
      "_end",
  };
  if (name == NULL) {
    return false;
  }
  for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); i++) {
    if (strcmp(name, kNames[i]) == 0) {
      return true;
    }
  }
  return false;
}

/* libc.so and libc.a are symlinks to libcdaveos. A link line that names
 * both should open the file once. */
static bool SameLibraryFile(const char* a, const char* b) {
  char ra[PATH_MAX];
  char rb[PATH_MAX];
  if (realpath(a, ra) == NULL || realpath(b, rb) == NULL) {
    return strcmp(a, b) == 0;
  }
  return strcmp(ra, rb) == 0;
}

void LinkerAddStaticLibrary(Linker* linker, const char* name) {
  for (size_t i = 0; i < linker->static_libraries.length; i++) {
    ARArchive* existing = linker->static_libraries.value.p[i];
    if (SameLibraryFile(existing->filename.value, name)) {
      return;
    }
  }
  ARArchive* archive = NewARArchive(name);
  FILE* fp = fopen(name, "r");
  if (fp == NULL) {
    return;
  }
  
  bool ok = ARArchiveOpen(archive, fp);
  if (!ok) {
    return;
  }
  VectorAppend(&linker->static_libraries, archive);
  fclose(fp);
}

void LinkerAddDynamicLibrary(Linker* linker, const char* name) {
  for (size_t i = 0; i < linker->dynamic_libraries.length; i++) {
    LoadedDynamicLibrary* existing = linker->dynamic_libraries.value.p[i];
    if (SameLibraryFile(existing->libname.value, name)) {
      return;
    }
  }
  String libname;
  StringInit(&libname, name);
  LoadedDynamicLibrary* lib = DynamicLoaderFindLibrary(
                                                       &linker->dynamic_linker->loaded_dynamic_libraries,
                                                       &libname);
  if (lib == NULL) {
    lib = NewLoadedDynamicLibrary(name, NULL);
    DynamicLibraryRegistryInsert(&linker->dynamic_linker->loaded_dynamic_libraries, lib);

    bool ok = LoadedDynamicLibraryLoad(lib, &linker->dynamic_linker->loaded_dynamic_libraries,
                             &linker->library_search_path, 0, NULL);
    if (!ok) {
      LinkerError(NULL, "Cannot load shared library %s", name);
      StringDestruct(&libname);
      return;
    }
  }
  /* A dependency may already have loaded this DSO (libpthread.so NEEDED
   * libcdaveos.so). Still record an explicit link so DT_NEEDED names libc. */
  VectorAppend(&linker->dynamic_libraries, lib);
  StringDestruct(&libname);
}

bool LinkerAddLibrary(Linker* linker, const char* name) {
  String filename;
  StringInit(&filename, "");
  /* A dynamic link prefers libfoo.so so -lgpio uses /lib/libgpio.so when
   * both forms exist. A static link still takes the archive first. */
  if (!linker->fully_static) {
    bool shared = FindLibrary(linker, name, ".so", &filename);
    if (shared) {
      LinkerAddDynamicLibrary(linker, filename.value);
      return true;
    }
  }
  bool found = FindLibrary(linker, name, ".a", &filename);
  if (found) {
    LinkerAddStaticLibrary(linker, filename.value);
    return true;
  }
  if (linker->fully_static) {
    found = FindLibrary(linker, name, ".so", &filename);
    if (found) {
      LinkerAddDynamicLibrary(linker, filename.value);
      return true;
    }
  }
  return false;
}

bool LinkerFindSymbolInStaticLibraries(Linker* linker, const char* name,
                                 ARArchive** archive,
                                 ARFile** file) {
  for (size_t i = 0; i < linker->static_libraries.length; i++) {
    *archive = linker->static_libraries.value.p[i];
    ARSymbol* sym = ARArchiveFindSymbol(*archive, name);
    if (sym != NULL) {
      *file = sym->file;
      return true;
    }
  }
  return false;
}

LinkerSymbol* LinkerFindSymbol(HashTable* symbol_table,
                               const char* name) {
  return HashTableSearch(symbol_table, (void*)name);
}

void LinkerInsertSymbol(HashTable* symbol_table,
                        LinkerSymbol* sym) {
  HashTableInsert(symbol_table, sym);
}

SectionGroup* NewSectionGroup(const String* name, int32_t type,
                              int64_t flags, int64_t alignment) {
  SectionGroup* group = malloc(sizeof(SectionGroup));
  StringInit(&group->name, name->value);
  VectorInit(&group->components);
  group->type = type;
  group->flags = flags;
  group->alignment = alignment;
  group->segment = NULL;
  group->address = 0;
  group->region = NULL;
  group->script_output = NULL;
  return group;
}

void SectionGroupDestruct(SectionGroup* group) {
  StringDestruct(&group->name);
  VectorDestructWithContents(&group->components,
                             (VectorElementDestructor)GroupedSectionDestruct, /*free_element=*/true);
}

void SectionGroupDelete(SectionGroup* group) {
  SectionGroupDestruct(group);
  free(group);
}

// Grouped sections, new or existing sections in a SectionGroup.
GroupedSection* NewExistingGroupedSection(ELFReaderSection* section) {
  GroupedSection* sect = malloc(sizeof(GroupedSection));
  sect->source = kGroupedSectionExisting;
  sect->section.existing = section;
  return sect;
}

GroupedSection* NewGroupedSection(ELFWriterSection* section) {
  GroupedSection* sect = malloc(sizeof(GroupedSection));
  sect->source = kGroupedSectionNew;
  sect->section.new = section;
  return sect;
}

GroupedSection* NewGroupedSectionPadding(ELFWriterSectionContents* contents) {
  GroupedSection* sect = malloc(sizeof(GroupedSection));
  sect->source = kGroupedSectionPadding;
  sect->section.padding = contents;
  return sect;
}

void GroupedSectionDestruct(GroupedSection* g) {
  switch (g->source) {
    case kGroupedSectionNew:
      ELFWriterSectionDelete(g->section.new);
      break;
    case kGroupedSectionExisting:
      break;
    case kGroupedSectionPadding:
      break;
  }
}

void SegmentMemoryRegionInit(SegmentMemoryRegion* region, ConfigRegion* config) {
  StringInit(&region->name, config->name.value);
  region->start = config->start_addr;
  region->config_end =  config->size == 0 ? 0 : region->start + config->size;
  region->actual_end = 0;
  region->next = region->start;
  region->falign = config->falign;
  region->trailing_align = config->trailing_align;
  VectorInit(&region->sections);
  for (size_t i = 0; i < config->sections.length; i++) {
    String* section = config->sections.value.p[i];
    VectorAppend(&region->sections, NewString(section->value));
  }
}

SegmentMemoryRegion* NewSegmentMemoryRegion(ConfigRegion* config) {
  SegmentMemoryRegion* r = malloc(sizeof(SegmentMemoryRegion));
  SegmentMemoryRegionInit(r, config);
  return r;
}

void SegmentMemoryRegionDestruct(SegmentMemoryRegion* region) {
  StringDestruct(&region->name);
  VectorDestructWithContents(&region->sections, (VectorElementDestructor)StringDestruct, /*free_element=*/true);
}

void SegmentMemoryRegionDelete(SegmentMemoryRegion* region) {
  SegmentMemoryRegionDestruct(region);
  free(region);
}

SegmentMemoryRegion* NewInternalSegmentMemoryRegion(void) {
  SegmentMemoryRegion* r = malloc(sizeof(SegmentMemoryRegion));
  VectorInit(&r->sections);
  r->start = 0;
  r->actual_end = r->config_end = 0;
  r->next = 0;
  r->falign = false;
  r->trailing_align = 0;
  return r;
}

void SegmentInit(Segment* segment, ConfigSegment* config) {
  segment->config = config;
  VectorInit(&segment->sections);
  VectorInit(&segment->regions);
  
  if (config != NULL) {
    // Build regions.
    for (size_t i = 0; i < config->regions.length; i++) {
      ConfigRegion* rconfig = config->regions.value.p[i];
      SegmentMemoryRegion* region = NewSegmentMemoryRegion(rconfig);
      VectorAppend(&segment->regions, region);
    }
  }
}

void SegmentDestruct(Segment* segment) {
  VectorDestruct(&segment->sections);
  VectorDestructWithContents(&segment->regions, (VectorElementDestructor)SegmentMemoryRegionDestruct, /*free_element=*/true);
}

SegmentMemoryRegion* SegmentDefaultRegion(Segment* segment) {
  if (segment->regions.length == 1) {
    return segment->regions.value.p[0];
  }
  SegmentMemoryRegion* r = NewInternalSegmentMemoryRegion();
  VectorAppend(&segment->regions, r);
  return r;
}

// Assign a memory region to a segment group.
static void AssignGroupRegion(Segment* segment, SectionGroup* group) {
  int region_index = -1;
   String* section_name = &group->name;
   for (size_t i = 0; region_index == -1 && i < segment->regions.length; i++) {
     SegmentMemoryRegion* region = segment->regions.value.p[i];
     for (size_t j = 0; j < region->sections.length; j++) {
       String* pattern = region->sections.value.p[j];
       if (LinkerConfigPatternMatch(pattern->value, section_name->value)) {
         region_index = (int)i;
         break;
       }
     }
   }
  if (region_index == -1) {
    if (segment->regions.length != 1) {
      // No region for this section.  Ignore.
      return;
    }
    region_index = 0;
  }
  SegmentMemoryRegion* region = segment->regions.value.p[region_index];
  group->region = region;
}

static uint64_t RegionAllocateAddress(Linker* linker, SectionGroup* group,
                                uint64_t size, uint64_t last_segment_end) {
  SegmentMemoryRegion* region = group->region;
  assert(region != NULL);
  if (region->next == 0) {
    region->next = last_segment_end;
  }
  // The ELF writer aligns each output section's file offset.  Apply the same
  // alignment to its virtual address so the offset-to-address delta remains
  // constant throughout the containing PT_LOAD segment.
  if (region->next == group->address && group->alignment > 1) {
    region->next =
        ((region->next + group->alignment - 1) / group->alignment) *
        group->alignment;
    group->address = region->next;
  }
  // Make sure we have enough space in the region, including alignment.
  if (region->config_end != 0) {
    uint64_t next = region->next + size;
    if (next > region->config_end) {
      LinkerError(NULL, "Cannot add contents of section '%s' with size %zd to memory region '%s'",
                  group->name.value, (size_t)size, region->name.value);
      return 0;
    }
  }
  uint64_t addr = region->next;
  region->next += size;
  return addr;
}

uint64_t SegmentEndAddress(Segment* segment) {
  uint64_t end = 0;
  for (size_t i = 0; i < segment->regions.length; i++) {
    SegmentMemoryRegion* region = segment->regions.value.p[i];
    uint64_t region_end =
        region->falign ? region->next : region->config_end;
    if (region->next > region_end) {
      region_end = region->next;
    }
    if (region->actual_end > region_end) {
      region_end = region->actual_end;
    }
    if (region->start > region_end) {
      region_end = region->start;
    }
    if (region_end > end) {
      end = region_end;
    }
  }
  return end;
}


void SetSegmentStartAddress(Segment* segment, uint64_t addr) {
  for (size_t i = 0; i < segment->regions.length; i++) {
    SegmentMemoryRegion* region = segment->regions.value.p[i];
    if (region->start == 0) {
      region->start = addr;
      return;
    }
  }
}

void SetSegmentEndAddress(Segment* segment, uint64_t addr) {
  for (ssize_t i = segment->regions.length-1; i >= 0; i--) {
    SegmentMemoryRegion* region = segment->regions.value.p[i];
    if (region->start != 0) {
      region->actual_end = addr;
      return;
    }
  }
}

uint64_t RegionNextAddress(SectionGroup* group) {
  SegmentMemoryRegion* region = group->region;
  assert(region != NULL);
  return region->next;
}

uint64_t RegionPadding(SectionGroup* group) {
  SegmentMemoryRegion* region = group->region;
  assert(region != NULL);
  // Byte-addressed ELF load regions use LENGTH as a capacity limit, not as a
  // request to materialize the unused address space in the output file.
  // Non-file-aligned regions are fixed images (notably 6502 ROMs) and retain
  // the historical fill-to-end behavior.
  if (region->config_end != 0 && !region->falign) {
    return region->config_end - region->next;
  }
  return 0;
}

// Data for passing to map traverse function to build the section groups.
struct SectionGroupingData {
  Linker* linker;
  int32_t section_type;
};

typedef enum {
  kLinkerArrayKindNone,
  kLinkerArrayKindPreinit,
  kLinkerArrayKindInit,
  kLinkerArrayKindFini,
} LinkerArrayKind;

typedef struct LinkerArraySectionEntry {
  ELFReaderSection* section;
  size_t file_index;
  size_t section_index;
  int32_t priority;
} LinkerArraySectionEntry;

static bool LinkerParseArrayPrioritySuffix(const char* name, const char* base,
                                           int32_t default_priority,
                                           int32_t* priority) {
  size_t base_len = strlen(base);
  if (strcmp(name, base) == 0) {
    *priority = default_priority;
    return true;
  }
  if (strncmp(name, base, base_len) != 0 || name[base_len] != '.') {
    return false;
  }
  const char* suffix = name + base_len + 1;
  if (*suffix == '\0') {
    return false;
  }
  char* end = NULL;
  unsigned long value = strtoul(suffix, &end, 10);
  if (end == suffix || *end != '\0' || value > 65535) {
    return false;
  }
  *priority = (int32_t)value;
  return true;
}

static bool LinkerClassifyArraySection(ELFReaderSection* section,
                                       LinkerArrayKind* kind,
                                       int32_t* priority) {
  int32_t type = section->header->type;
  const char* name = section->name.value;

  if (type == SHT(preinit_array)) {
    *kind = kLinkerArrayKindPreinit;
    if (!LinkerParseArrayPrioritySuffix(name, ".preinit_array", 0, priority)) {
      *priority = 0;
    }
    return true;
  }
  if (type == SHT(init_array)) {
    *kind = kLinkerArrayKindInit;
    if (!LinkerParseArrayPrioritySuffix(name, ".init_array",
                                        LINKER_ARRAY_DEFAULT_PRIORITY,
                                        priority)) {
      *priority = LINKER_ARRAY_DEFAULT_PRIORITY;
    }
    return true;
  }
  if (type == SHT(fini_array)) {
    *kind = kLinkerArrayKindFini;
    if (!LinkerParseArrayPrioritySuffix(name, ".fini_array",
                                        LINKER_ARRAY_DEFAULT_PRIORITY,
                                        priority)) {
      *priority = LINKER_ARRAY_DEFAULT_PRIORITY;
    }
    return true;
  }
  if (type == SHT(progbits)) {
    if (LinkerParseArrayPrioritySuffix(name, ".ctors",
                                       LINKER_ARRAY_DEFAULT_PRIORITY,
                                       priority)) {
      *kind = kLinkerArrayKindInit;
      return true;
    }
    if (LinkerParseArrayPrioritySuffix(name, ".dtors",
                                       LINKER_ARRAY_DEFAULT_PRIORITY,
                                       priority)) {
      *kind = kLinkerArrayKindFini;
      return true;
    }
  }
  *kind = kLinkerArrayKindNone;
  return false;
}

static bool LinkerIsArrayInputSection(ELFReaderSection* section) {
  LinkerArrayKind kind;
  int32_t priority;
  return LinkerClassifyArraySection(section, &kind, &priority);
}

static int32_t LinkerArrayOutputType(LinkerArrayKind kind) {
  switch (kind) {
    case kLinkerArrayKindPreinit:
      return SHT(preinit_array);
    case kLinkerArrayKindInit:
      return SHT(init_array);
    case kLinkerArrayKindFini:
      return SHT(fini_array);
    default:
      abort();
  }
}

static const char* LinkerArrayCanonicalName(LinkerArrayKind kind) {
  switch (kind) {
    case kLinkerArrayKindPreinit:
      return ".preinit_array";
    case kLinkerArrayKindInit:
      return ".init_array";
    case kLinkerArrayKindFini:
      return ".fini_array";
    default:
      abort();
  }
}

static int64_t LinkerArrayDefaultFlags(void) {
  return SHF(alloc) | SHF(write);
}

static int64_t LinkerPointerSize(const Linker* linker) {
  if (linker->arch != NULL &&
      linker->arch->machine_type == ELF_MACHINE_TYPEW65C02) {
    return 2;
  }
  return linker->ops->is_64_bit ? 8 : 4;
}

static bool LinkerIsArrayOutputType(int32_t type) {
  return type == SHT(preinit_array) || type == SHT(init_array) ||
         type == SHT(fini_array);
}

static int CompareLinkerArraySectionEntries(const void* a, const void* b) {
  const LinkerArraySectionEntry* e1 = *(const LinkerArraySectionEntry* const*)a;
  const LinkerArraySectionEntry* e2 = *(const LinkerArraySectionEntry* const*)b;
  if (e1->priority != e2->priority) {
    return e1->priority - e2->priority;
  }
  if (e1->file_index != e2->file_index) {
    return (int)(e1->file_index - e2->file_index);
  }
  return (int)(e1->section_index - e2->section_index);
}

static void LinkerBuildArraySectionGroup(Linker* linker, LinkerArrayKind kind,
                                         Vector* entries) {
  if (entries->length == 0) {
    return;
  }

  VectorSortPointers(entries, CompareLinkerArraySectionEntries);

  ELFReaderSection* first = ((LinkerArraySectionEntry*)entries->value.p[0])->section;
  int64_t flags = first->header->flags != 0 ? first->header->flags
                                              : LinkerArrayDefaultFlags();
  int64_t alignment = first->header->addralign;
  int64_t pointer_size = LinkerPointerSize(linker);

  String canonical_name;
  StringInit(&canonical_name, LinkerArrayCanonicalName(kind));
  SectionGroup* group =
      NewSectionGroup(&canonical_name, LinkerArrayOutputType(kind), flags,
                      alignment > pointer_size ? alignment : pointer_size);
  StringDestruct(&canonical_name);

  for (size_t i = 0; i < entries->length; i++) {
    LinkerArraySectionEntry* entry = entries->value.p[i];
    ELFReaderSection* section = entry->section;
    if (section->header->addralign > group->alignment) {
      group->alignment = section->header->addralign;
    }
    if (section->header->flags != 0) {
      flags = section->header->flags;
      group->flags = flags;
    }
    GroupedSection* gsection = NewExistingGroupedSection(section);
    VectorAppend(&group->components, gsection);
  }

  VectorAppend(&linker->section_groups, group);
}

static void LinkerGroupArraySections(Linker* linker) {
  Vector preinit_entries;
  Vector init_entries;
  Vector fini_entries;
  VectorInit(&preinit_entries);
  VectorInit(&init_entries);
  VectorInit(&fini_entries);

  for (size_t file_index = 0; file_index < linker->files.length; file_index++) {
    ObjectFile* file = linker->files.value.p[file_index];
    for (size_t section_index = 0; section_index < file->elf_file->sections.length;
         section_index++) {
      ELFReaderSection* section =
          file->elf_file->sections.value.p[section_index];
      LinkerArrayKind kind;
      int32_t priority;
      if (section->discarded ||
          !LinkerClassifyArraySection(section, &kind, &priority)) {
        continue;
      }

      LinkerArraySectionEntry* entry = malloc(sizeof(LinkerArraySectionEntry));
      entry->section = section;
      entry->file_index = file_index;
      entry->section_index = section_index;
      entry->priority = priority;

      switch (kind) {
        case kLinkerArrayKindPreinit:
          VectorAppend(&preinit_entries, entry);
          break;
        case kLinkerArrayKindInit:
          VectorAppend(&init_entries, entry);
          break;
        case kLinkerArrayKindFini:
          VectorAppend(&fini_entries, entry);
          break;
        default:
          free(entry);
          break;
      }
    }
  }

  LinkerBuildArraySectionGroup(linker, kLinkerArrayKindPreinit, &preinit_entries);
  LinkerBuildArraySectionGroup(linker, kLinkerArrayKindInit, &init_entries);
  LinkerBuildArraySectionGroup(linker, kLinkerArrayKindFini, &fini_entries);

  VectorDestructWithContents(&preinit_entries, NULL, /*free_element=*/true);
  VectorDestructWithContents(&init_entries, NULL, /*free_element=*/true);
  VectorDestructWithContents(&fini_entries, NULL, /*free_element=*/true);
}

// Build the symbol tables.  There is probably only one in the file
// but we should find them all just in case.  Each symbol table section
// says where its string table is in the 'link' field in the header.
static void ReadSymbolTables(Linker* linker, ELFReaderFile* elf_file,
                             ObjectFile* file) {
  Vector symbol_tables;
  VectorInit(&symbol_tables);
  ELFReaderFileFindSectionsByType(elf_file, SHT(symtab), &symbol_tables);
  
  for (size_t sect = 0; sect < symbol_tables.length; sect++) {
    ELFReaderSection* symtab = symbol_tables.value.p[sect];
    if (symtab->header->link >= elf_file->sections.length) {
      LinkerError(file, "Corrupt symbol table link value");
      continue;
    }
    ELFReaderSection* strtab = elf_file->sections.value.p[symtab->header->link];
    size_t num_symbols = symtab->header->size / symtab->header->entsize;
    const char* symbol_addr = elf_file->base + symtab->header->offset;
    const ELFFormatOps* ops = elf_file->ops;
    
    // Now read the symbols and add them to the symbol tables in the file.
    for (size_t i = 0; i < num_symbols; i++) {
      // LinkerReadSymbol may retain the ELFSymbol pointer (via NewLinkerSymbol),
      // so for ELF32 we decode into a heap-allocated wide symbol.  For ELF64 the
      // on-disk layout matches the canonical struct and we alias it directly.
      ELFSymbol* elf_sym;
      if (ops->is_64_bit) {
        elf_sym = (ELFSymbol*)symbol_addr;
      } else {
        elf_sym = malloc(sizeof(ELFSymbol));
        ops->ReadSymbol(elf_sym, symbol_addr);
      }
      LinkerReadSymbol(linker, file, elf_file, strtab, elf_sym);
      symbol_addr += symtab->header->entsize;
    }
  }
  VectorDestruct(&symbol_tables);
}

static void ReadRelocations(Linker* linker, ELFReaderFile* elf_file,
                             ObjectFile* file) {
  // Build the relocation tables.
  Vector relocation_sections;
  VectorInit(&relocation_sections);
  
  // Find all relocation sections.  Finds both REL and RELA sections.
  ELFReaderFileFindSectionsByType(elf_file, SHT(rela), &relocation_sections);
  ELFReaderFileFindSectionsByType(elf_file, SHT(rel), &relocation_sections);
  
  // Process all relocation sections.
  for (size_t i = 0; i < relocation_sections.length; i++) {
    ELFReaderSection* reloc_section = relocation_sections.value.p[i];
    int32_t symtab_section_index = reloc_section->header->link;
    if (symtab_section_index >= elf_file->sections.length) {
      LinkerError(file, "Corrupt relocation symbol table section index");
      continue;
    }
    ELFReaderSection* symtab = elf_file->sections.value.p[symtab_section_index];
    
    if (symtab->header->link >= elf_file->sections.length) {
      LinkerError(file, "Corrupt relocation symbol section index");
      continue;
    }
    ELFReaderSection* strtab = elf_file->sections.value.p[symtab->header->link];
    const char* symbol_table_address = elf_file->base +
    symtab->header->offset;
    const ELFFormatOps* ops = elf_file->ops;
    
    int64_t num_relocations = reloc_section->header->size /
    reloc_section->header->entsize;
    
    const char* reloc_addr = elf_file->base +
    reloc_section->header->offset;
    ELFRelocation reloc_storage;
    for (int64_t ri = 0; ri < num_relocations; ri++) {
      // Decode the on-disk relocation into a canonical (wide) relocation.  The
      // relocation is consumed immediately, so a stack temporary suffices.
      ELFFormatReadRelocation(ops,
                              reloc_section->header->type == SHT(rela),
                              &reloc_storage, reloc_addr);
      LinkerReadRelocation(linker, file, elf_file, &reloc_storage,
                           symbol_table_address, reloc_section, symtab, strtab);
      reloc_addr += reloc_section->header->entsize;
    }
  }
  VectorDestruct(&relocation_sections);
}

static void ReadELFContents(Linker* linker, ELFReaderFile* elf_file,
                            ObjectFile* file) {
  // Build the sections_by_name map in the ObjectFile.  This is a map
  // whose key is the section name (String*) and the value is and ELFReaderSection*.
  // Also build the sections_by_type map.
  for (size_t i = 0; i < elf_file->sections.length; i++) {
    ELFReaderSection* section = elf_file->sections.value.p[i];
    int64_t grouping_type = section->header->type;
    MapKeyValue kv;
    kv.key.p = &section->name;
    kv.value.p = section;
    MapInsert(&file->sections_by_name, kv);
    
    // Clang/GCC use the processor-specific SHT_X86_64_UNWIND type for
    // .eh_frame. Treat it as PROGBITS for output grouping so it is merged with
    // DaveCC and archive-provided frame records.
    if (linker->elf_machine_type == ELF_MACHINE_TYPE_X86_64 &&
        grouping_type == 0x70000001 &&
        strcmp(section->name.value, ".eh_frame") == 0) {
      grouping_type = SHT(progbits);
    }
    Vector* type_list =
        MapFindInt64Key(&file->sections_by_type, grouping_type);
    if (type_list == NULL) {
      type_list = NewVector();
      MapKeyValue kv;
      kv.key.w = grouping_type;
      kv.value.p = type_list;
      MapInsert(&file->sections_by_type, kv);
    }
    VectorAppend(type_list, section);
  }
  
  // Read the symbol tables.
  ReadSymbolTables(linker, elf_file, file);
  
  // Read the relocations.
  ReadRelocations(linker, elf_file, file);
}

static bool CheckMachineType(Linker* linker, ObjectFile* file) {
  if (linker->files.length == 1) {
    // First file, record machine type and the ELF format (32 vs 64 bit) to
    // use for both decoding inputs and writing the output.
    linker->elf_machine_type = file->elf_file->header->machine;
    linker->elf_flags = file->elf_file->header->flags;
    linker->ops = file->elf_file->ops;
  } else {
    if (linker->elf_machine_type != file->elf_file->header->machine) {
      LinkerError(file, "Inconsistent ELF machine type");
      return false;
    }
  }
  return true;
}

// Read a complete ELF file and add the symbol tables and relocations
// to the linker's internal data.
static void LinkerDropFailedObject(Linker* linker, ObjectFile* file,
                                   ELFReaderFile* elf_file) {
  if (linker->files.length > 0 &&
      linker->files.value.p[linker->files.length - 1] == file) {
    VectorDeleteElement(&linker->files, linker->files.length - 1);
  }
  ObjectFileDelete(file);
  ELFReaderFileDelete(elf_file);
  linker->num_errors++;
}

bool LinkerReadObjectFile(Linker* linker, String* filename) {
  ELFReaderFile* elf_file = NewELFReaderFile(filename);
  ObjectFile* file = NewObjectFile(elf_file, linker, filename->value);
  VectorAppend(&linker->files, file);
  bool ok = ELFReaderFileRead(elf_file, 0, 0);
  if (!ok) {
    LinkerDropFailedObject(linker, file, elf_file);
    return false;
  }
  if (!CheckMachineType(linker, file)) {
    LinkerDropFailedObject(linker, file, elf_file);
    return false;
  }

  ReadELFContents(linker, elf_file, file);
  return true;
}

bool LinkerReadObjectFileFromArchive(Linker* linker, ARArchive* archive,
                                     ARFile* ar_file) {
  ELFReaderFile* elf_file = NewELFReaderFile(&archive->filename);
  ObjectFile* file = NewObjectFile(elf_file, linker, ar_file->filename.value);
  VectorAppend(&linker->files, file);
  
  bool ok = ELFReaderFileRead(elf_file, ar_file->size, ar_file->file_offset);
  if (!ok) {
    LinkerDropFailedObject(linker, file, elf_file);
    return false;
  }
  
  if (!CheckMachineType(linker, file)) {
    LinkerDropFailedObject(linker, file, elf_file);
    return false;
  }

  ReadELFContents(linker, elf_file, file);
  return true;
}

void LinkerAddWholeStaticLibrary(Linker* linker, const char* name) {
  size_t old_length = linker->static_libraries.length;
  LinkerAddStaticLibrary(linker, name);
  if (linker->static_libraries.length == old_length) {
    LinkerError(NULL, "Unable to read whole archive %s", name);
    return;
  }
  ARArchive* archive =
      linker->static_libraries.value.p[linker->static_libraries.length - 1];
  for (size_t i = 0; i < archive->files.length; i++) {
    ARFile* file = archive->files.value.p[i];
    if (strcmp(file->filename.value, "/") == 0 ||
        strcmp(file->filename.value, "//") == 0 ||
        strcmp(file->filename.value, "__.SYMDEF") == 0 ||
        strcmp(file->filename.value, "__.SYMDEF SORTED") == 0) {
      continue;
    }
    if (!LinkerReadObjectFileFromArchive(linker, archive, file)) {
      LinkerError(NULL, "Unable to read %s from whole archive %s",
                  file->filename.value, name);
      linker->num_errors++;
    }
  }
}

// Check if a symbol table bucket contains undefined symbola
// and if so, look for them in the libraries and if found
// link in the library file defining them.
static void ResolveUndefined(void* entry, void* data) {
  Vector* bucket = entry;
  Linker* linker = data;
  for (size_t i = 0; i < bucket->length; i++) {
    LinkerSymbol* symbol = bucket->value.p[i];
    if (!symbol->defined) {
      if (LinkerSymbolIsWeak(symbol)) {
        continue;
      }
      ARArchive* archive;
      ARFile* file;
      bool found = LinkerFindSymbolInStaticLibraries(linker, symbol->name.value,
                                               &archive, &file);
      if (found) {
        LinkerReadObjectFileFromArchive(linker, archive, file);
        continue;
      }
      
      // Look in dynamic libraries.  If it is found, mark it as
      // resolved externally but don't link in the library.  It will
      // be done at runtime.
      // Linker-invented bounds (__init_array_start, __eh_frame_start, …)
      // belong to this image. A DT_NEEDED DSO that exports the same names
      // must not satisfy them, or libc's lifecycle walks the main
      // executable's constructors a second time.
      if (LinkerIsImageBoundSymbol(symbol->name.value)) {
        continue;
      }
      const ELFSymbol* dynamic_sym;
      LoadedDynamicLibrary* found_lib;
      bool ok = DynamicLoaderFindSymbol(
                          &linker->dynamic_linker->loaded_dynamic_libraries,
                          symbol->name.value,
                                        &dynamic_sym,
                                        &found_lib);
      if (ok) {
        symbol->defined = true;
        symbol->from_dynamic_library = true;
      }
    }
  }
}

static void ResolveEntrySymbol(Linker* linker) {
  String* entry_name = &linker->entry_symbol;
  ARArchive* archive;
   ARFile* file;
   bool found = LinkerFindSymbolInStaticLibraries(linker, entry_name->value,
                                            &archive, &file);
   if (found) {
     LinkerReadObjectFileFromArchive(linker, archive, file);
     return;
   }
   
   // Look in dynamic libraries.  If it is found, mark it as
   // resolved externally but don't link in the library.  It will
   // be done at runtime.
   const ELFSymbol* dynamic_sym;
   LoadedDynamicLibrary* found_lib;
   DynamicLoaderFindSymbol(
                       &linker->dynamic_linker->loaded_dynamic_libraries,
                       entry_name->value,
                                     &dynamic_sym,
                                     &found_lib);

}

// Resolve all undefined symbols in the libraries.  Loop until we get no more
// symbols added to the global table from loaded libraries.
static void ResolveUndefinedSymbols(Linker* linker) {
  ResolveEntrySymbol(linker);
  size_t old_num_symbols, new_num_symbols;
  do {
    old_num_symbols = linker->global_symbol_table.object_count;
    HashTableTraverse(&linker->global_symbol_table, ResolveUndefined, linker);
    new_num_symbols = linker->global_symbol_table.object_count;
  } while (old_num_symbols != new_num_symbols);
}

// This is a map traversal function that is called for each entry in a
// mapping of section name to a vector of ELFReaderSection pointers, all
// of which share a common name and type.  We build a SectionGroup struct
// that contains the same ELFReaderSection pointers from the map entry held
// inside GroupedSection structs.
static void BuildSectionGroup(MapKeyValue* kv, void* data) {
  const String* name = kv->key.p;
  Vector* sections = kv->value.p;
  Linker* linker = ((struct SectionGroupingData*)data)->linker;
  int32_t section_type = ((struct SectionGroupingData*)data)->section_type;

  // Take the flags from the first section and preserve the strictest input
  // alignment on the combined output section.
  ELFReaderSection* first_section = sections->value.p[0];
  int64_t section_flags = first_section->header->flags;
  int64_t section_alignment = 1;
  for (size_t i = 0; i < sections->length; i++) {
    ELFReaderSection* section = sections->value.p[i];
    if (section->header->addralign > section_alignment) {
      section_alignment = section->header->addralign;
    }
  }

  SectionGroup* group = NewSectionGroup(name, section_type, section_flags,
                                        section_alignment);
  VectorAppend(&linker->section_groups, group);

  // Each input section must start at its own sh_addralign boundary inside the
  // combined output section. This is especially important for ARM atomics:
  // an unaligned 32-bit object in .bss makes ldrex/strex fault with SIGBUS.
  uint64_t group_offset = 0;
  for (size_t i = 0; i < sections->length; i++) {
    ELFReaderSection* s = sections->value.p[i];
    uint64_t alignment =
        s->header->addralign > 1 ? (uint64_t)s->header->addralign : 1;
    uint64_t aligned_offset =
        ((group_offset + alignment - 1) / alignment) * alignment;
    if (aligned_offset != group_offset) {
      ELFWriterSectionContents* padding =
          NewELFWriterSectionContents(kSectionContentsPad);
      padding->size = aligned_offset - group_offset;
      VectorAppend(&group->components, NewGroupedSectionPadding(padding));
      group_offset = aligned_offset;
    }
    GroupedSection* gsection = NewExistingGroupedSection(s);
    VectorAppend(&group->components, gsection);
    group_offset += s->header->size;
  }
}

// Print a section map key/value pair.
static void PrintSectionMapKV(MapKeyValue* kv, void* data) {
  const String* name = kv->key.p;
  const Vector* sections = kv->value.p;
  printf("Name: %s\n", name->value);
  for (size_t i = 0; i < sections->length; i++) {
    ELFReaderSection* section = sections->value.p[i];
    printf("  [%zd]: %s %p @%" PRIx64 "\n", i, section->name.value, section->contents, section->address);
  }
}

static void PrintSectionMap(Map* map) {
  MapTraverse(map, PrintSectionMapKV, NULL);
}

// Map per-function and per-object subsections onto the output section the
// linker config already knows about (.text.foo -> .text).
static const char* CanonicalSectionGroupName(const String* name) {
  if (name->length > 6 && strncmp(name->value, ".text.", 6) == 0) {
    return ".text";
  }
  if (name->length > 6 && strncmp(name->value, ".data.", 6) == 0) {
    return ".data";
  }
  if (name->length > 8 && strncmp(name->value, ".rodata.", 8) == 0) {
    return ".rodata";
  }
  if (name->length > 5 && strncmp(name->value, ".bss.", 5) == 0) {
    return ".bss";
  }
  return name->value;
}

// Group all sections with the given type into a the section_groups
// vector in the Linker.
static bool SegmentContainsSection(Segment* segment, String* section_name);

static void GroupSections(Linker* linker, int32_t section_type,
                          int32_t section_flags) {
  Map section_map;
  MapInitForStringKeys(&section_map);
  Vector owned_keys = {0};
  Vector startup = {0};
  Vector* text = NULL;

  // Build a map of section name vs vectors of pointers to ELFReaderSections
  // with the type given.  A traversal will be in alphabetic order by
  // section name.
  for (size_t i = 0; i < linker->files.length; i++) {
    ObjectFile* file = linker->files.value.p[i];

    Vector* sections = MapFindInt64Key(&file->sections_by_type,
                               section_type);
    if (sections == NULL) {
      continue;
    }
    for (size_t j = 0; j < sections->length; j++) {
      ELFReaderSection* section = sections->value.p[j];
      if (section->discarded) {
        continue;
      }
      if (section_flags != 0 && (section->header->flags & section_flags) == 0) {
        // An explicit linker-script placement is authoritative even for
        // metadata sections that are intentionally non-allocatable in input
        // objects (for example Xtensa's .xtensa.info).
        if (section_type != SHT(progbits) ||
            (!SegmentContainsSection(&linker->code_segment, &section->name) &&
             !SegmentContainsSection(&linker->data_segment, &section->name))) {
          continue;
        }
      }
      if (section_type == SHT(progbits) &&
          LinkerIsArrayInputSection(section)) {
        continue;
      }
      const char* group_name = CanonicalSectionGroupName(&section->name);
      String lookup;
      StringInit(&lookup, group_name);
      Vector* result_vec = MapFindPointerKey(&section_map, &lookup);
      if (result_vec == NULL) {
        String* key = NewString(group_name);
        VectorAppend(&owned_keys, key);
        result_vec = NewVector();
        MapKeyValue kv;
        kv.key.p = key;
        kv.value.p = result_vec;
        MapInsert(&section_map, kv);
      }
      StringDestruct(&lookup);
      if (section_type == SHT(progbits) &&
          StringEqual(&section->name, ".text.startup.davecc")) {
        text = result_vec;
        VectorAppend(&startup, section);
      } else {
        VectorAppend(result_vec, section);
      }
    }
  }

  // Append initializer code to .text before computing padding and addresses.
  // Leave entry code at the front and .init_array order/priority untouched.
  for (size_t i = 0; i < startup.length; ++i) {
    VectorAppend(text, startup.value.p[i]);
  }
  VectorDestruct(&startup);

  if (linker->print_sections) {
    PrintSectionMap(&section_map);
  }
  
  // The section_map contains a mapping of section name vs a vector of
  // ELFReaderSection pointers (all the sections with that name within the
  // files).
  //
  // Now convert the map to a Vector of SectionGroups inside the Linker.
  struct SectionGroupingData data = {
    .linker=linker,
    .section_type=section_type,
  };
  MapTraverse(&section_map, BuildSectionGroup, &data);

  // We don't need this section map now that we have the section groups.
  MapDestruct(&section_map);
  for (size_t i = 0; i < owned_keys.length; i++) {
    StringDelete(owned_keys.value.p[i]);
  }
  VectorDestruct(&owned_keys);
}

static bool SegmentContainsSection(Segment* segment, String* section_name) {
  for (size_t i = 0; i < segment->config->regions.length; i++) {
    ConfigRegion* region = segment->config->regions.value.p[i];
    for (size_t j = 0; j < region->sections.length; j++) {
      String* pattern = region->sections.value.p[j];
      if (LinkerConfigPatternMatch(pattern->value, section_name->value)) {
        return true;
      }
    }
  }
  return false;
}

// Emit the linker script's BYTE()/SHORT()/LONG()/QUAD() data.  The script
// lists each data section among its output section's inputs, so it is placed
// like any input section.
static void CreateScriptDataGroups(Linker* linker) {
  for (size_t i = 0; i < linker->config.script_data.length; i++) {
    ConfigScriptData* data = linker->config.script_data.value.p[i];
    ELFWriterSectionContents* contents =
        NewELFWriterSectionContents(kSectionContentsBuffered);
    BufferAppend(&contents->data.buffered, data->bytes.value,
                 data->bytes.length);
    contents->size = data->bytes.length;
    ELFWriterSection* section = calloc(1, sizeof(ELFWriterSection));
    StringInit(&section->name, data->name.value);
    section->header.type = SHT(progbits);
    section->header.flags = SHF(alloc);
    section->header.addralign = 1;
    section->contents = contents;
    section->relocations = NewVector();
    SectionGroup* group =
        NewSectionGroup(&data->name, SHT(progbits), SHF(alloc), 1);
    VectorAppend(&group->components, NewGroupedSection(section));
    VectorAppend(&linker->section_groups, group);
  }
}

static bool IsScriptDataGroup(Linker* linker, const SectionGroup* group) {
  for (size_t i = 0; i < linker->config.script_data.length; i++) {
    ConfigScriptData* data = linker->config.script_data.value.p[i];
    if (StringEqual(&group->name, data->name.value)) {
      return true;
    }
  }
  return false;
}

// The writer puts sections without SHF_WRITE in the read-only PT_LOAD and the
// rest in the writable one, and each PT_LOAD maps one contiguous run of the
// file.  Script data must therefore share the write flag of the section laid
// out just before it, or just after it when nothing precedes it.
static void SetScriptDataFlags(Linker* linker) {
  for (size_t i = 0; i < linker->section_groups.length; i++) {
    SectionGroup* group = linker->section_groups.value.p[i];
    if (group->region == NULL || !IsScriptDataGroup(linker, group)) {
      continue;
    }
    uint64_t start = group->address;
    uint64_t end = start + LinkerSectionGroupSize(group);
    SectionGroup* before = NULL;
    SectionGroup* after = NULL;
    for (size_t j = 0; j < linker->section_groups.length; j++) {
      SectionGroup* other = linker->section_groups.value.p[j];
      uint64_t other_size = LinkerSectionGroupSize(other);
      if (other == group || other->region == NULL || other_size == 0 ||
          (other->flags & SHF(alloc)) == 0 ||
          IsScriptDataGroup(linker, other)) {
        continue;
      }
      if (other->address + other_size <= start) {
        if (before == NULL || other->address > before->address) {
          before = other;
        }
      } else if (other->address >= end) {
        if (after == NULL || other->address < after->address) {
          after = other;
        }
      }
    }
    SectionGroup* neighbour = before != NULL ? before : after;
    if (neighbour == NULL) {
      continue;
    }
    group->flags = (group->flags & ~SHF(write)) | (neighbour->flags & SHF(write));
  }
}

static SegmentMemoryRegion* SegmentRegionForSection(Segment* segment,
                                                    const char* section_name) {
  for (size_t i = 0; i < segment->regions.length; i++) {
    SegmentMemoryRegion* region = segment->regions.value.p[i];
    for (size_t j = 0; j < region->sections.length; j++) {
      if (LinkerConfigPatternMatch(
              ((String*)region->sections.value.p[j])->value, section_name)) {
        return region;
      }
    }
  }
  return NULL;
}

// Now we have the sections grouped we can assign each section to its
// appropriate segment.  TLS are always in the tls_segment but other sections
// need to be assigned to a segment in the config file.
static void AssignSectionGroupsToSegments(Linker* linker) {
  SegmentMemoryRegion* code_default_region = NULL;
  SegmentMemoryRegion* data_default_region = NULL;
  for (size_t i = 0; i < linker->section_groups.length; i++) {
    SectionGroup* group = linker->section_groups.value.p[i];
    Segment* segment = NULL;
    bool use_default_region = false;
    if (LinkerConfigShouldDiscard(&linker->config, group->name.value)) {
      continue;
    }
    if ((group->flags & SHF(tls)) != 0) {
      segment = &linker->tls_segment;
    } else if (SegmentContainsSection(&linker->code_segment, &group->name)) {
      segment = &linker->code_segment;
    } else if (SegmentContainsSection(&linker->data_segment, &group->name)) {
      segment = &linker->data_segment;
    } else if ((group->flags & SHF(write)) != 0) {
      // Foreign compilers commonly use mergeable subsections such as
      // .data.DW.ref.* and .data.rel.ro.*.  Place otherwise-unconfigured
      // writable sections in the data segment.
      segment = &linker->data_segment;
      use_default_region = true;
    } else if ((group->flags & SHF(alloc)) != 0) {
      // Likewise, read-only allocatable subsections belong with code/rodata.
      segment = &linker->code_segment;
      use_default_region = true;
    }
    if (segment == NULL) {
      LinkerError(NULL, "Cannot find segment for section %s", group->name.value);
      return;
    }
    group->segment = segment;
    if (use_default_region) {
      SegmentMemoryRegion** default_region =
          segment == &linker->code_segment ? &code_default_region
                                           : &data_default_region;
      if (*default_region == NULL) {
        *default_region = SegmentRegionForSection(
            segment, segment == &linker->code_segment ? ".rodata" : ".data");
        if (*default_region == NULL) {
          *default_region = SegmentDefaultRegion(segment);
        }
      }
      group->region = *default_region;
    }
    VectorAppend(&segment->sections, group);
  }
}

static LinkerSymbol* InventSymbol(Linker* linker, const char* name, int size, uint64_t address) {
  LinkerSymbol* sym = LinkerFindSymbol(&linker->global_symbol_table, name);
  if (sym == NULL) {
    sym = LinkerInventSymbol(linker, name, size);
  }
  sym->defined = true;
  /* A DT_NEEDED DSO may already have supplied this name. The invented
   * definition is local to this image, so drop the external binding. */
  sym->from_dynamic_library = false;
  sym->invented = true;
  // A DSO symbol must have a regular section index so ld.so treats its value
  // as relative to the object's load bias. The precise section is immaterial
  // for these linker-computed absolute-within-image boundary values.
  sym->header->shndx = LinkerPositionIndependent(linker) ? 1 : SHN_ABS;
  sym->size = size;
  sym->address = address;
  return sym;
}

static uint64_t AlignUpU64(uint64_t value, uint64_t align) {
  if (align <= 1) {
    return value;
  }
  return ((value + align - 1) / align) * align;
}

static ConfigScriptOutput* ScriptOutputForSection(Linker* linker,
                                                  const char* name) {
  for (size_t i = 0; i < linker->config.script_outputs.length; i++) {
    ConfigScriptOutput* output = linker->config.script_outputs.value.p[i];
    for (size_t j = output->first_pattern; j < output->end_pattern; j++) {
      String* pattern = output->region->sections.value.p[j];
      if (LinkerConfigPatternMatch(pattern->value, name)) {
        return output;
      }
    }
  }
  return NULL;
}

static ConfigScriptOutput* ScriptBSSOutput(Linker* linker) {
  ConfigScriptOutput* output = ScriptOutputForSection(linker, ".bss");
  return output != NULL ? output : ScriptOutputForSection(linker, "COMMON");
}

// Consume each command exactly once, including commands around empty outputs.
// Capture symbol values here; publishing them still waits until after normal
// symbols have been assigned (in particular for PROVIDE).
static uint64_t AdvanceScriptDot(Linker* linker, size_t boundary, uint64_t dot) {
  Vector* assignments = &linker->config.script_symbols;
  while (linker->next_script_assignment < assignments->length) {
    ConfigScriptSymbol* spec =
        assignments->value.p[linker->next_script_assignment];
    if (spec->boundary > boundary) {
      break;
    }
    linker->next_script_assignment++;
    if (spec->boundary == 0) {
      continue;
    }
    uint64_t value = spec->has_absolute ? spec->absolute
                                        : AlignUpU64(dot, spec->align);
    value += spec->addend;
    if (StringEqual(&spec->name, ".")) {
      // An explicit initial address can replace the implicit header bias.
      if (value < dot && !(spec->boundary == 1 && spec->has_absolute)) {
        LinkerError(NULL, "location counter moved backwards from 0x%" PRIx64
                          " to 0x%" PRIx64, dot, value);
        linker->num_errors++;
        continue;
      }
      dot = value;
    } else {
      spec->absolute = value;
    }
  }
  return dot;
}

static void ApplyScriptSymbols(Linker* linker, uint64_t image_end) {
  for (size_t i = 0; i < linker->config.script_symbols.length; i++) {
    ConfigScriptSymbol* spec = linker->config.script_symbols.value.p[i];
    if (StringEqual(&spec->name, ".")) {
      continue;
    }
    LinkerSymbol* existing =
        LinkerFindSymbol(&linker->global_symbol_table, spec->name.value);
    if (spec->provide && existing != NULL && existing->defined) {
      continue;
    }
    uint64_t address = image_end;
    if (spec->boundary != 0 || spec->has_absolute) {
      address = spec->absolute;
    } else if (!spec->image_end && spec->patterns.length > 0) {
      bool found = false;
      uint64_t end = 0;
      for (size_t g = 0; g < linker->section_groups.length; g++) {
        SectionGroup* group = linker->section_groups.value.p[g];
        if (LinkerConfigSectionMatches(&spec->patterns, group->name.value)) {
          uint64_t group_end = group->address + LinkerSectionGroupSize(group);
          if (!found || group_end > end) {
            end = group_end;
            found = true;
          }
        }
      }
      if (found) {
        address = end;
      }
    } else if (!spec->image_end && spec->start_patterns.length > 0) {
      bool found = false;
      uint64_t start = 0;
      for (size_t g = 0; g < linker->section_groups.length; g++) {
        SectionGroup* group = linker->section_groups.value.p[g];
        if (group->region != NULL &&
            LinkerConfigSectionMatches(&spec->start_patterns,
                                       group->name.value)) {
          if (!found || group->address < start) {
            start = group->address;
            found = true;
          }
        }
      }
      if (found) {
        address = start;
      }
    }
    if (spec->boundary == 0) {
      address = AlignUpU64(address, spec->align);
    }
    InventSymbol(linker, spec->name.value, 8, address);
  }
}

static SectionGroup* FindSectionGroup(Linker* linker, const char* name) {
  return LinkerFindSectionGroup(linker, name);
}

SectionGroup* LinkerFindSectionGroup(Linker* linker, const char* name) {
  for (size_t i = 0; i < linker->section_groups.length; i++) {
    SectionGroup* group = linker->section_groups.value.p[i];
    if (strcmp(group->name.value, name) == 0) {
      return group;
    }
  }
  return NULL;
}

static uint64_t SectionGroupSize(SectionGroup* group) {
  return LinkerSectionGroupSize(group);
}

uint64_t LinkerSectionGroupSize(SectionGroup* group) {
  uint64_t size = 0;
  for (size_t i = 0; i < group->components.length; i++) {
    GroupedSection* section = group->components.value.p[i];
    switch (section->source) {
      case kGroupedSectionExisting:
        size += section->section.existing->header->size;
        break;
      case kGroupedSectionNew:
        size += section->section.new->contents->size;
        break;
      case kGroupedSectionPadding:
        size += section->section.padding->size;
        break;
    }
  }
  return size;
}

// The span of address space the TLS initialization image occupies inside the
// writable segment, measured from the end of the initialized data.
//
// Only the part of the TLS block that has file content counts.  The writer
// aligns each output section's file offset by that section's own alignment and
// gives a load segment's address and file offset the same residue modulo the
// segment alignment, so walking the TLS sections in address space reproduces
// the gaps the file layout will have.  A nobits section takes the current
// offset without advancing it, so it contributes nothing.  A block built from
// .tbss alone has no image at all, and gets no room: the writer leaves the load
// segment's file size alone in that case, which is what keeps it from copying
// the padding after the initialized sections over the start of .bss.
static uint64_t LinkerTLSImageSpan(Linker* linker, uint64_t data_end) {
  uint64_t file_backed = 0;
  for (size_t i = 0; i < linker->tls_segment.sections.length; i++) {
    SectionGroup* group = linker->tls_segment.sections.value.p[i];
    if (group->type != SHT(nobits)) {
      file_backed += LinkerSectionGroupSize(group);
    }
  }
  if (file_backed == 0) {
    return 0;
  }
  uint64_t addr = data_end;
  for (size_t i = 0; i < linker->tls_segment.sections.length; i++) {
    SectionGroup* group = linker->tls_segment.sections.value.p[i];
    if (group->type == SHT(nobits)) {
      continue;
    }
    uint64_t alignment = group->alignment > 1 ? (uint64_t)group->alignment : 1;
    addr = (addr + alignment - 1) & ~(alignment - 1);
    addr += LinkerSectionGroupSize(group);
  }
  return addr - data_end;
}

// Lays out every object's non-TLS .bss input section from |*addr| on.  They
// are not grouped like other sections, as .bss is written as one output
// section after the commons are placed.
static void AssignBSSInputSectionAddresses(Linker* linker, uint64_t* addr) {
  for (size_t i = 0; i < linker->files.length; i++) {
    ObjectFile* file = linker->files.value.p[i];
    Vector* sections = &file->elf_file->sections;
    for (size_t j = 0; j < sections->length; j++) {
      ELFReaderSection* section = sections->value.p[j];
      if (section == NULL || section->header == NULL ||
          section->discarded || section->header->type != SHT(nobits) ||
          (section->header->flags & SHF(alloc)) == 0 ||
          (section->header->flags & SHF(tls)) != 0) {
        continue;
      }
      uint64_t alignment =
          section->header->addralign > 1 ? section->header->addralign : 1;
      *addr = (*addr + alignment - 1) & ~(alignment - 1);
      section->address = *addr;
      *addr += section->header->size;
    }
  }
}

static void InventEHFrameBounds(Linker* linker) {
  SectionGroup* eh_frame = FindSectionGroup(linker, ".eh_frame");
  uint64_t start = 0;
  uint64_t end = 0;
  if (eh_frame != NULL && eh_frame->region != NULL) {
    start = eh_frame->address;
    end = start + SectionGroupSize(eh_frame);
  }
  InventSymbol(linker, "__eh_frame_start", 8, start);
  InventSymbol(linker, "__eh_frame_end", 8, end);
}

static void InventGccExceptTableBounds(Linker* linker) {
  SectionGroup* table = FindSectionGroup(linker, ".gcc_except_table");
  uint64_t start = 0;
  uint64_t end = 0;
  if (table != NULL && table->region != NULL) {
    start = table->address;
    end = start + SectionGroupSize(table);
  }
  InventSymbol(linker, "__gcc_except_table_start", 8, start);
  InventSymbol(linker, "__gcc_except_table_end", 8, end);
}

static void InventExceptionTableBounds(Linker* linker) {
  if (linker->elf_machine_type != ELF_MACHINE_TYPE_PCODE) {
    return;
  }
  SectionGroup* table = FindSectionGroup(linker, ".davecc_except_table");
  uint64_t start = 0;
  uint64_t end = 0;
  if (table != NULL && table->region != NULL) {
    start = table->address;
    end = start + SectionGroupSize(table);
  }
  InventSymbol(linker, "__davecc_except_table_start", 8, start);
  InventSymbol(linker, "__davecc_except_table_end", 8, end);
}

static void InventARMExidxBounds(Linker* linker) {
  if (linker->elf_machine_type != ELF_MACHINE_TYPE_ARM) {
    return;
  }
  SectionGroup* exidx = FindSectionGroup(linker, ".ARM.exidx");
  uint64_t start = 0;
  uint64_t end = 0;
  if (exidx != NULL && exidx->region != NULL) {
    start = exidx->address;
    end = start + SectionGroupSize(exidx);
  }
  InventSymbol(linker, "__exidx_start", 4, start);
  InventSymbol(linker, "__exidx_end", 4, end);

  SectionGroup* extab = FindSectionGroup(linker, ".ARM.extab");
  start = 0;
  end = 0;
  if (extab != NULL && extab->region != NULL) {
    start = extab->address;
    end = start + SectionGroupSize(extab);
  }
  InventSymbol(linker, "__extab_start", 4, start);
  InventSymbol(linker, "__extab_end", 4, end);
}

typedef struct {
  uint64_t function;
  uint64_t unwind;
  bool cant_unwind;
  bool compact_inline;
} ARMExidxRecord;

static COMPILER_UNUSED int CompareARMExidxRecord(const void* a, const void* b) {
  const ARMExidxRecord* left = a;
  const ARMExidxRecord* right = b;
  return left->function < right->function
             ? -1
             : (left->function > right->function ? 1 : 0);
}

static COMPILER_UNUSED uint64_t DecodeARMPrel31(uint64_t place,
                                                uint32_t value) {
  int32_t offset = (int32_t)(value << 1) >> 1;
  return place + (int64_t)offset;
}

static COMPILER_UNUSED uint32_t EncodeARMPrel31(uint64_t place,
                                                uint64_t target) {
  return (uint32_t)((int64_t)target - (int64_t)place) & 0x7fffffffu;
}

static void SortARMExidx(Linker* linker) {
  (void)linker;
  /* Relocations already produce correct PREL31 exidx entries.  Re-encoding
   * after qsort was scrambling compact-inline second words and mismapping
   * sorted records back onto component order.  Lookup scans all entries. */
}

static void LinkerInventArrayBoundsSymbols(Linker* linker) {
  static const struct {
    const char* section_name;
    const char* start_symbol;
    const char* end_symbol;
  } kArrayBounds[] = {
      {".preinit_array", "__preinit_array_start", "__preinit_array_end"},
      {".init_array", "__init_array_start", "__init_array_end"},
      {".fini_array", "__fini_array_start", "__fini_array_end"},
  };

  for (size_t i = 0; i < sizeof(kArrayBounds) / sizeof(kArrayBounds[0]); i++) {
    SectionGroup* group = LinkerFindSectionGroup(linker, kArrayBounds[i].section_name);
    uint64_t start = 0;
    uint64_t end = 0;
    if (group != NULL && group->region != NULL) {
      start = group->address;
      end = start + LinkerSectionGroupSize(group);
    }
    InventSymbol(linker, kArrayBounds[i].start_symbol, 8, start);
    InventSymbol(linker, kArrayBounds[i].end_symbol, 8, end);
  }
  if (linker->building_dso) {
    uint64_t empty_array_address = SegmentEndAddress(&linker->code_segment);
    SectionGroup* init = LinkerFindSectionGroup(linker, ".init_array");
    uint64_t init_start =
        init != NULL ? init->address : empty_array_address;
    uint64_t init_end =
        init != NULL ? init_start + LinkerSectionGroupSize(init)
                     : empty_array_address;
    InventSymbol(linker, "__davecc_dso_init_array_start", 8, init_start);
    InventSymbol(linker, "__davecc_dso_init_array_end", 8, init_end);

    SectionGroup* fini = LinkerFindSectionGroup(linker, ".fini_array");
    uint64_t fini_start =
        fini != NULL ? fini->address : empty_array_address;
    uint64_t fini_end =
        fini != NULL ? fini_start + LinkerSectionGroupSize(fini)
                     : empty_array_address;
    InventSymbol(linker, "__davecc_dso_fini_array_start", 8, fini_start);
    InventSymbol(linker, "__davecc_dso_fini_array_end", 8, fini_end);
  }
}

static int SectionOrderInRegion(const SectionGroup* group) {
  if (group->region == NULL) {
    return INT_MAX;
  }
  for (size_t i = 0; i < group->region->sections.length; i++) {
    String* configured_name = group->region->sections.value.p[i];
    if (LinkerConfigPatternMatch(configured_name->value, group->name.value)) {
      return (int)i;
    }
  }
  return INT_MAX;
}

static int CompareGroupRegion(const void* a, const void* b) {
  const SectionGroup* g1 = *(const SectionGroup**)a;
  const SectionGroup* g2 = *(const SectionGroup**)b;
  uint64_t start1 = g1->region != NULL ? g1->region->start : 0;
  uint64_t start2 = g2->region != NULL ? g2->region->start : 0;
  if (start1 != start2) {
    if (start1 < start2) {
      return -1;
    }
    return 1;
  }
  if (g1->script_output != g2->script_output) {
    if (g1->script_output == NULL) {
      return 1;
    }
    if (g2->script_output == NULL) {
      return -1;
    }
    return g1->script_output->index < g2->script_output->index ? -1 : 1;
  }
  return SectionOrderInRegion(g1) - SectionOrderInRegion(g2);
}

static uint64_t AlignedStartAddress(SegmentMemoryRegion* region, uint64_t file_offset) {
  uint64_t start_addr = region->start;
  if (region->falign) {
    start_addr += file_offset;
    region->next += file_offset;
  }
  return start_addr;
}

// Assign addresses to all the sections held within the segment.
// The starting address is passed.
static void AssignSegmentSectionAddresses(Linker* linker, Segment* segment, uint64_t last_segment_end, uint64_t file_offset) {
  ConfigScriptOutput* bss = ScriptBSSOutput(linker);
  for (size_t i = 0; i < segment->sections.length; i++) {
    SectionGroup* group = segment->sections.value.p[i];
    AssignGroupRegion(segment, group);
    if (linker->custom_linker_script && group->region != NULL) {
      group->script_output = ScriptOutputForSection(linker, group->name.value);
    }
  }
  // Sort regions in address order.
  VectorSortPointers(&segment->sections, CompareGroupRegion);
  SectionGroup* first_output_group = NULL;
  int64_t segment_section_alignment = 1;
  for (size_t i = 0; i < segment->sections.length; i++) {
    SectionGroup* group = segment->sections.value.p[i];
    if (group->region == NULL && (group->flags & SHF(tls)) == 0) {
      continue;
    }
    if (first_output_group == NULL) {
      first_output_group = group;
    }
    if (group->alignment > segment_section_alignment) {
      segment_section_alignment = group->alignment;
    }
  }
  if (first_output_group != NULL &&
      first_output_group->alignment < segment_section_alignment) {
    // Give the segment's file offset and virtual address the same residue for
    // every alignment required by a section later in the segment.
    first_output_group->alignment = segment_section_alignment;
  }
  uint64_t addr = last_segment_end;
  if (addr != 0) {
    // If we know the start address, set it now.  Otherwise we delay until we
    // know it.
    // See if we have a start address in the group's regions.  If so
    // we need to use that.
    uint64_t start_addr = 0;
    for (size_t i = 0; i < segment->sections.length; i++) {
      SectionGroup* group = segment->sections.value.p[i];
      if (group->region != NULL && group->region->start != 0) {
        start_addr = AlignedStartAddress(group->region, file_offset);
        break;
      }
    }
    // 6502 has the start_addr as zero here because the data segment is
    // placed immediately after the code segment.
    // TODO: does this break other configs?
    if (start_addr != 0) {
      SetSegmentStartAddress(segment, start_addr);
      addr = start_addr;
    }
  }
  
  int64_t offset = 0;
  for (size_t i = 0; i < segment->sections.length; i++) {
    SectionGroup* group = segment->sections.value.p[i];
    if (group->region == NULL) {
      if ((group->flags & SHF(tls)) == 0) {
        // No region for this group, it's not in the output.
        continue;
      }
      // TLS template sections are not mapped into a PT_LOAD region, but they
      // still need consecutive offsets for local-exec relocations and PT_TLS.
      group->address = (uint64_t)offset;
      uint64_t tls_addr = (uint64_t)offset;
      for (size_t j = 0; j < group->components.length; j++) {
        GroupedSection* gsect = group->components.value.p[j];
        switch (gsect->source) {
          case kGroupedSectionExisting: {
            ELFReaderSection* section = gsect->section.existing;
            section->address = tls_addr;
            section->offset = offset;
            offset += section->header->size;
            tls_addr += section->header->size;
            break;
          }
          case kGroupedSectionNew: {
            ELFWriterSection* section = gsect->section.new;
            section->address = tls_addr;
            tls_addr += section->contents->size;
            break;
          }
          case kGroupedSectionPadding: {
            uint64_t size = gsect->section.padding->size;
            offset += size;
            tls_addr += size;
            break;
          }
        }
      }
      continue;
    }
    if (addr == 0) {
      uint64_t start_addr = AlignedStartAddress(group->region, file_offset);
      SetSegmentStartAddress(segment, start_addr);
      addr = start_addr;
    }
    group->address = RegionNextAddress(group);
    if (group->address == 0) {
      group->address = addr != 0 ? addr : last_segment_end;
    }
    ConfigScriptOutput* output = group->script_output;
    if (output != NULL) {
      group->address = AdvanceScriptDot(linker, output->index, group->address);
      group->region->next = group->address;
    }
    // Concatenate all the component sections, assigning
    // consecutive addresses.
    for (size_t j = 0; j < group->components.length; j++) {
      GroupedSection* gsect = group->components.value.p[j];
      switch (gsect->source) {
        case kGroupedSectionExisting: {
          ELFReaderSection* section = gsect->section.existing;
          section->address = RegionAllocateAddress(linker,
                                                    group,
                                                    section->header->size,
                                                    addr);
          section->offset = offset;
          offset += section->header->size;
          addr = section->address + section->header->size;
          break;
        }
        case kGroupedSectionNew: {
          ELFWriterSection* section = gsect->section.new;
          section->address = RegionAllocateAddress(linker,
                                                    group,
                                                    section->contents->data.buffered.length,
                                                    addr);
          addr = section->address + section->contents->size;
          break;
        }
        case kGroupedSectionPadding: {
          uint64_t size = gsect->section.padding->size;
          uint64_t padding_address =
              RegionAllocateAddress(linker, group, size, addr);
          offset += size;
          addr = padding_address + size;
          break;
        }
        
      }
    }
    // A boundary belongs to the preceding output, before any implicit
    // alignment or MEMORY change for the next one. Defer boundaries around
    // BSS until its separate pass, after the TLS image has been reserved.
    SectionGroup* next = i + 1 < segment->sections.length
                             ? segment->sections.value.p[i + 1] : NULL;
    if (output != NULL && (next == NULL || next->script_output != output) &&
        output != bss && (bss == NULL || output->index + 1 != bss->index)) {
      addr = AdvanceScriptDot(linker, output->index + 1, group->region->next);
      group->region->next = addr;
    }
    uint64_t padding = RegionPadding(group);
    if (padding == 0) {
      continue;
    }
    
    // Need some padding for this output section.  Add a padding section.
    ELFWriterSectionContents* pad = NewELFWriterSectionContents(kSectionContentsPad);
    pad->size = padding;
    addr += padding;
    GroupedSection* pad_group = NewGroupedSectionPadding(pad);
    VectorAppend(&group->components, pad_group);
 }
  
  for (size_t i = 0; i < segment->regions.length; i++) {
    SegmentMemoryRegion* region = segment->regions.value.p[i];
    if (region->trailing_align > 1) {
      uint64_t aligned =
          ((region->next + region->trailing_align - 1) /
           region->trailing_align) *
          region->trailing_align;
      region->next = aligned;
      if (aligned > region->actual_end) {
        region->actual_end = aligned;
      }
      if (aligned > addr) {
        addr = aligned;
      }
    }
  }
  SetSegmentEndAddress(segment, addr);
}

static ConfigSegment* FakeConfigSegment() {
  ConfigSegment* s = calloc(1, sizeof(ConfigSegment));
  VectorInit(&s->regions);
  /* Match LinkerConfigApplyTargetDefaults for ELF targets: DSOs page-align
   * the writable/dynamic load using data_segment.config->alignment. A zero
   * alignment makes (start + align - 1) & ~(align - 1) collapse to 0. */
  s->alignment = 0x1000;
  return s;
}

static void ClearSegmentFixedAddresses(Segment* segment) {
  for (size_t i = 0; i < segment->regions.length; i++) {
    SegmentMemoryRegion* region = segment->regions.value.p[i];
    region->start = 0;
    region->next = 0;
    region->actual_end = 0;
    region->config_end = 0;
  }
}

// Place each input section at its offset inside the concatenated output
// section.  The output section itself stays at address 0 so symbol values
// remain section-relative, which is what a later link of the -r object
// expects.
static void AssignRelocatableSectionAddresses(Linker* linker) {
  for (size_t i = 0; i < linker->section_groups.length; i++) {
    SectionGroup* group = linker->section_groups.value.p[i];
    uint64_t offset = 0;
    for (size_t j = 0; j < group->components.length; j++) {
      GroupedSection* gsect = group->components.value.p[j];
      switch (gsect->source) {
        case kGroupedSectionExisting: {
          ELFReaderSection* section = gsect->section.existing;
          section->address = offset;
          section->offset = offset;
          offset += section->header->size;
          break;
        }
        case kGroupedSectionNew: {
          ELFWriterSection* section = gsect->section.new;
          section->address = offset;
          offset += ELFWriterSectionContentsGetLength(section->contents);
          break;
        }
        case kGroupedSectionPadding:
          offset += gsect->section.padding->size;
          break;
      }
    }
    group->address = 0;
  }
}

// Relocatable (-r) link: merge same-named sections and keep relocations.
// Commons stay COMMON.  Undefined symbols stay undefined.
static void LinkerLinkRelocatable(Linker* linker) {
  linker->fully_static = true;
  ResolveUndefinedSymbols(linker);
  LinkerGarbageCollectSections(linker);

  GroupSections(linker, SHT(progbits), 0);
  GroupSections(linker, SHT(nobits), 0);
  GroupSections(linker, SHT(note), 0);
  if (linker->elf_machine_type == ELF_MACHINE_TYPE_ARM) {
    GroupSections(linker, SHT(ARM_EXIDX), 0);
  }
  LinkerGroupArraySections(linker);

  AssignRelocatableSectionAddresses(linker);
  LinkerAssignSymbolAddresses(linker);
  LinkerAssignSectionSymbolAddresses(linker);

  if (linker->print_symbol_tables) {
    LinkerPrintSymbolTables(linker);
  }
}

// with the same names into the same place and assigns addresses to the
// sections and symbols.
// AArch64 static TLS layout (ELF TLS ABI, variant I).  The TLS block starts
// at TP + B, where B = align_up(16, A) and A is the largest TLS alignment.
// A section's offset S is measured from the block start, and B + S meets the
// section's own alignment, so every TLS object is aligned when TP is.  Local
// exec relocations use TP + B + S (linker_arch_aarch64.c), and the loader lays
// out the block the same way.  Padding is redone here against B: grouping
// padded against offset 0, which only matches when B is a multiple of the
// alignment.
// Names copied into the output by AddDebugSections. The address layout
// reserves a section header for each one that is actually present; a short
// reservation pushes the file image a page ahead of the linked addresses
// and drops the ELF header out of the first PT_LOAD.
static const char* kDebugSectionNames[] = {
    ".debug_abbrev", ".debug_info",   ".debug_line",  ".debug_str",
    ".debug_loc",    ".debug_ranges", ".debug_frame", ".debug_aranges",
};

static bool ObjectHasDebugSection(ObjectFile* file, const char* name) {
  if (file == NULL || file->elf_file == NULL) {
    return false;
  }
  ELFReaderSection* section = ELFReaderFileFindSection(file->elf_file, name);
  return section != NULL && !section->discarded && section->contents != NULL &&
         section->header->size != 0;
}

static int CountOutputDebugSections(Linker* linker) {
  int count = 0;
  for (size_t n = 0; n < sizeof(kDebugSectionNames) / sizeof(kDebugSectionNames[0]);
       n++) {
    if (LinkerConfigShouldDiscard(&linker->config, kDebugSectionNames[n])) {
      continue;
    }
    for (size_t i = 0; i < linker->files.length; i++) {
      if (ObjectHasDebugSection(linker->files.value.p[i], kDebugSectionNames[n])) {
        count++;
        break;
      }
    }
  }
  return count;
}

static void AssignAArch64TLSLayout(Linker* linker) {
  Segment* segment = &linker->tls_segment;
  uint64_t max_align = 1;
  for (size_t i = 0; i < segment->sections.length; i++) {
    SectionGroup* group = segment->sections.value.p[i];
    if (group->alignment > max_align) {
      max_align = group->alignment;
    }
  }
  uint64_t base = max_align > 16 ? max_align : 16;
  linker->tls_align = max_align;
  linker->tls_tcb_base = base;

  uint64_t offset = 0;
  for (size_t i = 0; i < segment->sections.length; i++) {
    SectionGroup* group = segment->sections.value.p[i];
    Vector components;
    VectorInit(&components);
    group->address = offset;
    for (size_t j = 0; j < group->components.length; j++) {
      GroupedSection* gsect = group->components.value.p[j];
      if (gsect->source == kGroupedSectionPadding) {
        free(gsect);
        continue;
      }
      uint64_t alignment = 1;
      if (gsect->source == kGroupedSectionExisting) {
        alignment = gsect->section.existing->header->addralign;
      } else {
        alignment = gsect->section.new->header.addralign;
      }
      if (alignment < 1) {
        alignment = 1;
      }
      uint64_t at = base + offset;
      uint64_t pad = ((at + alignment - 1) & ~(alignment - 1)) - at;
      if (pad != 0) {
        ELFWriterSectionContents* padding =
            NewELFWriterSectionContents(kSectionContentsPad);
        padding->size = pad;
        VectorAppend(&components, NewGroupedSectionPadding(padding));
        offset += pad;
      }
      if (gsect->source == kGroupedSectionExisting) {
        ELFReaderSection* section = gsect->section.existing;
        section->address = offset;
        section->offset = offset;
        offset += section->header->size;
      } else {
        ELFWriterSection* section = gsect->section.new;
        section->address = offset;
        offset += section->contents->size;
      }
      VectorAppend(&components, gsect);
    }
    VectorDestruct(&group->components);
    group->components = components;
  }
}

void LinkerLinkAllFiles(Linker* linker) {
  if (linker->relocatable) {
    LinkerLinkRelocatable(linker);
    return;
  }
  // Create the segments from the config.
  bool code_init_done = false;
  bool data_init_done = false;

  for (size_t i = 0; i < linker->config.segments.length; i++) {
    ConfigSegment* seg = linker->config.segments.value.p[i];
    switch (seg->type) {
      case kConfigSegmentTypeText:
        SegmentInit(&linker->code_segment, seg);
        code_init_done = true;
        break;
      case kConfigSegmentTypeData:
        SegmentInit(&linker->data_segment, seg);
        data_init_done = true;
         break;
      case kConfigSegmentTypeDynamic:
        if (!linker->fully_static) {
          SegmentInit(&linker->dynamic_segment, seg);
        }
        break;
      case kConfigSegmentTypeInterp:
        if (!linker->fully_static && !linker->building_dso) {
           SegmentInit(&linker->interpreter_segment, seg);
         }
        break;
      default:
        break;
    }
  }
  SegmentInit(&linker->tls_segment, FakeConfigSegment());
  if (!code_init_done) {
    SegmentInit(&linker->code_segment, FakeConfigSegment());
  }
  if (!data_init_done) {
    SegmentInit(&linker->data_segment, FakeConfigSegment());
  }
  if (LinkerPositionIndependent(linker) && !linker->custom_linker_script) {
    // Shared objects and PIE executables use position-independent virtual
    // addresses. The default program layouts contain fixed executable
    // addresses, so discard those bases and lay the segments out
    // consecutively from the ELF headers. User -T/--script layouts keep
    // their ORIGIN values (e.g. a fixed vDSO).
    ClearSegmentFixedAddresses(&linker->code_segment);
    ClearSegmentFixedAddresses(&linker->dynamic_segment);
    ClearSegmentFixedAddresses(&linker->data_segment);
  }
  // Resolve all undefined symbols in libraries.
  ResolveUndefinedSymbols(linker);
  // Archive members are only materialized while resolving undefined
  // symbols, so collect their GOT and PLT relocations afterward.  A static
  // link needs this too: position-independent code reads variable addresses
  // out of the GOT whether or not there is a loader to relocate them.
  // Symbols the version script hides must be hidden before this decides which
  // calls need a PLT slot.
  if (!linker->fully_static) {
    LinkerApplyVersionScript(linker);
  }
  DynamicLinkerGatherDynamicRelocations(linker);
  bool static_got = DynamicLinkerNeedsStaticGOT(linker);

  // Drop unreferenced allocatable input sections before they are merged
  // into output section groups.  Per-function .text.* pieces stay distinct
  // until this point so an unused function can be discarded on its own.
  LinkerGarbageCollectSections(linker);
  
  // Find all PROGBITS sections and group by name.  These are sections
  // that have data associated with them in the ELF file.  This also
  // adds the grouped sections to the appropriate segment (code, data or tls).
  GroupSections(linker, SHT(progbits), SHF(alloc));

  if (linker->elf_machine_type == ELF_MACHINE_TYPE_XTENSA) {
    // Xtensa objects carry ABI and literal-pool policy in .xtensa.info.
    // Preserve that non-allocatable NOTE section in linked output.
    GroupSections(linker, SHT(note), 0);
  }

  if (linker->elf_machine_type == ELF_MACHINE_TYPE_ARM) {
    GroupSections(linker, SHT(ARM_EXIDX), 0);
  }

  // Group init/fini/preinit array sections (including legacy .ctors/.dtors).
  LinkerGroupArraySections(linker);
  
  // Group the TLS nobits sections.
  GroupSections(linker, SHT(nobits), SHF(tls));

  CreateScriptDataGroups(linker);

  // Add compact runtime symbol metadata only when stacktrace support is linked.
  LinkerStacktracePrepare(linker);

  // Scripted static GOTs are inputs like any other: the script may place
  // them before .data, even in the same MEMORY region as .text.
  if (static_got && linker->custom_linker_script) {
    DynamicLinkerCreateStaticGOTGroups(linker);
  }

  // Assign all section groups to their appropriate segments.
  AssignSectionGroupsToSegments(linker);
  
  // Create all the loadable sections for a dynamic library.  We need
  // to do this now so that the addresses of the sections can be calculated.
  // However, not all the information is available at this point so we
  // put placeholders in the section contents.
  if (!linker->fully_static) {
    // Make linker-defined boundary symbols visible while the dynamic symbol
    // table is collected. Their addresses are refreshed after layout.
    InventEHFrameBounds(linker);
    InventGccExceptTableBounds(linker);
    InventExceptionTableBounds(linker);
    InventARMExidxBounds(linker);
    LinkerInventArrayBoundsSymbols(linker);
    // Again, for the boundary symbols just added.
    LinkerApplyVersionScript(linker);
    DynamicLinkerCreateDynamicLinkerGroups(linker);
  } else if (static_got && !linker->custom_linker_script) {
    DynamicLinkerCreateStaticGOTGroups(linker);
  }
  
  // Assign addresses to all sections.
  linker->next_script_assignment = 0;
 
  int num_program_headers = 2;  // Code and data PT_LOAD segments.
  if (linker->fully_static && linker->custom_linker_script &&
      linker->config.script_load_count != 0) {
    num_program_headers = (int)linker->config.script_load_count;
  }
  if (!linker->building_dso) {
    num_program_headers++;  // PT_PHDR.
  }
  if (linker->tls_segment.sections.length != 0) {
    num_program_headers++;
  }
  if (!linker->fully_static) {
    num_program_headers++;  // PT_DYNAMIC.
    if (!linker->building_dso) {
      num_program_headers++;  // PT_INTERP.
    }
  }
  // NULL, .bss, .symtab, .strtab, and .shstrtab are not represented by
  // section groups. Debug sections and the TLS absolute-fixup section are
  // added the same way, and each one needs a header slot so the first
  // loadable section keeps file offset == address.
  int num_sections = (int)linker->section_groups.length + 5 +
                     CountOutputDebugSections(linker);
  if (linker->tls_abs_fixups.length != 0) {
    num_sections++;
  }
  
  uint64_t text_file_offset = linker->ops->header_size +
  linker->ops->program_header_size * num_program_headers +
  linker->ops->section_header_size * num_sections;
  
  // Assign code segment addresses.
  AssignSegmentSectionAddresses(linker, &linker->code_segment, 0, text_file_offset);

  uint64_t end_of_segments = SegmentEndAddress(&linker->code_segment);
  // A PIE keeps the interpreter in the executable load, then starts the
  // writable load on the next page. That is the same split a shared object
  // uses, so the two PT_LOAD ranges do not share a page.
  if (!linker->fully_static && linker->building_pie) {
    AssignSegmentSectionAddresses(linker, &linker->interpreter_segment,
                                  end_of_segments, 0);
    end_of_segments = SegmentEndAddress(&linker->interpreter_segment);
  }
  if (!linker->fully_static) {
    // Assign addresses to the dynamic section.
    uint64_t dynamic_start = end_of_segments;
    if (LinkerPositionIndependent(linker)) {
      uint64_t alignment = linker->data_segment.config != NULL
                               ? linker->data_segment.config->alignment
                               : 0;
      if (alignment < 2) {
        alignment = (uint64_t)LINKER_DYNAMIC_SEGMENT_ALIGNMENT;
      }
      dynamic_start = (dynamic_start + alignment - 1) & ~(alignment - 1);
    }
    AssignSegmentSectionAddresses(linker, &linker->dynamic_segment,
                                  dynamic_start, 0);
    /* Never let an empty/miswired dynamic segment rewind past code. That
     * previously produced PT_LOAD/PT_DYNAMIC with p_vaddr==0 and p_offset
     * past the text image when a script omitted a data MEMORY region. */
    uint64_t dyn_end = SegmentEndAddress(&linker->dynamic_segment);
    if (dyn_end > end_of_segments) {
      end_of_segments = dyn_end;
    } else if (LinkerPositionIndependent(linker) &&
               dynamic_start > end_of_segments) {
      end_of_segments = dynamic_start;
    }
  }
  
  if (!linker->fully_static && !linker->building_dso && !linker->building_pie) {
    // Assign addresses to the interpreter section.
    AssignSegmentSectionAddresses(linker, &linker->interpreter_segment, end_of_segments, 0);
    end_of_segments = SegmentEndAddress(&linker->interpreter_segment);
  }
  
  // Define the '_etext' symbol for the last assigned address.
  InventSymbol(linker, "_etext", 8, end_of_segments);
  uint64_t addr = end_of_segments;

  // Assign addresses to sections in the data segment.  This must be
  // last since it also needs to contain the .bss section.
  uint64_t data_file_offset = text_file_offset ;

  // The dynamic and data section groups share one writable PT_LOAD. Keep
  // their addresses contiguous with their file contents; page-aligning the
  // data groups here would create an unmapped virtual/file offset gap inside
  // that segment.
  uint64_t data_alignment = 8;
  AssignSegmentSectionAddresses(
      linker, &linker->data_segment,
      (end_of_segments + data_alignment - 1) & ~(data_alignment - 1),
      data_file_offset);

  // The TLS segment starts at address 0 and doesn't increment the current
  // address.
  if (linker->arch != NULL &&
      linker->arch->machine_type == ELF_MACHINE_TYPE_AARCH64) {
    AssignAArch64TLSLayout(linker);
  } else {
    AssignSegmentSectionAddresses(linker, &linker->tls_segment, SegmentEndAddress(&linker->data_segment), 0);
  }
 
  // A single MEMORY region can contain both code and writable loads. In
  // that case the code region owns the cursor even after initialized data.
  Segment* image_tail = SegmentEndAddress(&linker->data_segment) != 0
                            ? &linker->data_segment : &linker->code_segment;
  uint64_t data_end = SegmentEndAddress(image_tail);
  InventSymbol(linker, "_edata", 8, data_end);

  // A TLS symbol's value is its offset within the TLS block, which is what a
  // local-exec relocation needs, so the TLS sections cannot also carry a load
  // address and are skipped when addresses are handed out.  Their file content
  // is still written immediately after the initialized data, and an executable
  // stretches the writable PT_LOAD to cover it so a native loader can reach the
  // image, so the loader copies the image to whatever address that file offset
  // maps to.  Nothing claimed that address, and .bss started there, so the
  // image landed on the first bytes of .bss.  Reserve the image its own range
  // here, before .bss is placed.  Executables and DSOs both remap PT_TLS this
  // way (see elf_writer.c), so a DSO's TLS image needs the same room.
  {
    uint64_t tls_image_span = LinkerTLSImageSpan(linker, data_end);
    if (tls_image_span != 0) {
      linker->tls_image_address = data_end;
      for (size_t i = 0; i < linker->tls_segment.sections.length; i++) {
        SectionGroup* group = linker->tls_segment.sections.value.p[i];
        if (group->type != SHT(nobits)) {
          uint64_t align =
              group->alignment > 1 ? (uint64_t)group->alignment : 1;
          linker->tls_image_address =
              ((data_end + align - 1) & ~(align - 1)) - group->address;
          break;
        }
      }
      SetSegmentEndAddress(image_tail, data_end + tls_image_span);
    }
  }

  linker->nobits_address = SegmentEndAddress(image_tail);
  ConfigScriptOutput* bss_output = ScriptBSSOutput(linker);
  if (bss_output != NULL) {
    linker->nobits_address = AdvanceScriptDot(linker, bss_output->index,
                                              linker->nobits_address);
  }
  addr = linker->nobits_address;
  // Each object's own .bss comes first: its symbols are offsets into it.
  AssignBSSInputSectionAddresses(linker, &addr);

  // Now that we know the addresses of the sections we can work
  // out the values of the symbols within those sections.
  LinkerAssignSymbolAddresses(linker);
  
  // Assign section symbol addresses.
  LinkerAssignSectionSymbolAddresses(linker);

  // Function addresses are now final, so materialize the stacktrace table.
  LinkerStacktraceFinalize(linker);

  LinkerAssignCommonSymbolAddresses(linker, &addr);
  linker->nobit_size = addr - linker->nobits_address;
  addr = AdvanceScriptDot(linker, linker->config.script_outputs.length + 1, addr);

  // Define the '_end' symbol for the last assigned address.
  InventSymbol(linker, "_end", 8, addr);
  ApplyScriptSymbols(linker, addr);
  SetScriptDataFlags(linker);

  // Expose the linked .eh_frame range to the in-process unwind runtime.
  InventEHFrameBounds(linker);
  InventGccExceptTableBounds(linker);
  InventExceptionTableBounds(linker);
  InventARMExidxBounds(linker);
  LinkerInventArrayBoundsSymbols(linker);
  
  if (!linker->fully_static) {
    // Define the dynamic linker symbols.  This includes
    // _GLOBAL_OFFSET_TABLE_ and _DYNAMIC_.
    DynamicLinkerDefineSymbols(linker);
    
    // Fixup the GOT and PLT now that we have all the addresses.
    DynamicLinkerFixupGOT(linker);
    DynamicLinkerResolveDataGOT(linker);
    DynamicLinkerFixupPLT(linker);
    // PLT entries use .dynsym indexes, already assigned by PackDynamicNames.
    // Diagnose missing entries before the caller opens the output file.
    DynamicLinkerBuildPLTRelocations(linker);
  } else if (static_got) {
    // No loader will relocate these slots, so give them their final values.
    DynamicLinkerDefineStaticGOTSymbol(linker);
    DynamicLinkerResolveDataGOT(linker);
  }
  
  if (linker->print_symbol_tables) {
    LinkerPrintSymbolTables(linker);
  }
  
  if (linker->elf_machine_type == ELF_MACHINE_TYPEW65C02) {
    uint64_t image_end = SegmentEndAddress(&linker->code_segment);
    uint64_t data_end = SegmentEndAddress(&linker->data_segment);
    if (data_end > image_end) {
      image_end = data_end;
    }
    if (addr > image_end) {
      image_end = addr;
    }
    if (image_end > 0x10000) {
      ObjectFile* file =
          linker->files.length == 0 ? NULL : linker->files.value.p[0];
      LinkerError(file,
                  "65C02 image ends at 0x%" PRIx64
                  " and exceeds the 64 KiB address space",
                  image_end);
      if (file == NULL) {
        linker->num_errors++;
      }
      return;
    }
  }

  // We have all the values of the symbols, apply those values to
  // all the relocations in the files.
  LinkerApplyAllRelocations(linker);
  SortARMExidx(linker);

  if (!linker->building_dso || linker->no_undefined) {
    // Check if we have any undefined symbols and report errors if found.
    // Shared libraries allow undefined symbols unless -z defs is set.
    LinkerCheckForUndefinedSymbols(linker);
  }
}

// Build an output section from a group of sections.  Each component of the
// group is a GroupedSection that can come from an existing file or can
// be generated by the linker.
static void BuildOutputSection(Linker* linker, ELFWriterFile* elf, Segment* segment,
                                            SectionGroup* group) {
  (void)segment;
  if (group->region == NULL && (group->flags & SHF(tls)) == 0) {
    return;
  }
  ELFWriterSectionContents* contents = NewELFWriterSectionContents(kSectionContentsMulti);
  // AArch64 TLS sections are aligned by the TP-relative layout, not by file
  // offset, so the file gets no extra padding for them.
  uint64_t out_alignment = group->alignment;
  if ((group->flags & SHF(tls)) != 0 && linker->tls_tcb_base != 0) {
    out_alignment = 1;
  }
  ELFWriterSection* section = ELFWriterAddSection(elf, &group->name,
                      group->type,
                      group->flags,
                      out_alignment,
                      contents, group->address);
  if (LinkerIsArrayOutputType(group->type)) {
    section->header.entsize = LinkerPointerSize(linker);
  }
  for (size_t i = 0; i < group->components.length; i++) {
    GroupedSection* gsect = group->components.value.p[i];
    ELFWriterSectionContents* part_contents;
    switch (gsect->source) {
      case kGroupedSectionExisting: {
        ELFReaderSection* part = gsect->section.existing;
        if (part->header->type != SHT(nobits)) {
          part_contents = NewELFWriterSectionContents(kSectionContentsRaw);
          part_contents->size = part->header->size;
          part_contents->data.raw = part->contents;
        } else {
          part_contents = NewELFWriterSectionContents(kSectionContentsNobits);
          part_contents->size = part->header->size;
        }
        break;
      }
      case kGroupedSectionNew: {
        part_contents = gsect->section.new->contents;
        // Propagate entry size from component section if it is set.
        ELF_Xword entsize = gsect->section.new->header.entsize;
        if (entsize != 0) {
          section->header.entsize = entsize;
        }
        if (gsect->section.new->header.info != 0) {
          section->header.info = gsect->section.new->header.info;
        }
        // Propagate user data if it is set.
        if (gsect->section.new->user_data != NULL) {
          section->user_data = gsect->section.new->user_data;
        }
        break;
      }
      case kGroupedSectionPadding:
        part_contents = gsect->section.padding;
        break;
    }

    VectorAppend(&contents->data.multi, part_contents);
  }
}

// Find the buffer containing the .dynsym section contents.  This
// is in an output section which means its contents is a vector
// of ELFWriterSectionContents pointers. There will be only
// one of them and it will be a buffered one.
static Buffer* FindDynamicSymbolTableBuffer(ELFWriterFile* elf) {
  ELFWriterSection* section = ELFWriterFindSection(elf, ".dynsym");
  assert(section != NULL);
  ELFWriterSectionContents* contents = section->contents->data.multi.value.p[0];
  return &contents->data.buffered;
}

static void AssignGroupSectionIndexes(SectionGroup* group, int32_t* index_ptr) {
  if (group->components.length == 0 ||
      (group->region == NULL && (group->flags & SHF(tls)) == 0)) {
    return;
  }
  for (size_t i = 0; i < group->components.length; i++) {
    GroupedSection* gsect = group->components.value.p[i];
    switch (gsect->source) {
      case kGroupedSectionExisting: {
        ELFReaderSection* section = gsect->section.existing;
        section->output_section_index = *index_ptr;
        break;
      case kGroupedSectionNew:
        gsect->section.new->index = *index_ptr;
        break;
      case kGroupedSectionPadding:
        break;
      }
        
    }
  }
  // Move the index on.
  (*index_ptr)++;
}

// Add a bucket of symbols to the output ELF file.
static void AddSymbolListToOutput(void* entry, void* data) {
  Vector* bucket = entry;
  ELFWriterFile* elf = data;
  for (size_t i = 0; i < bucket->length; i++) {
    LinkerSymbol* sym = bucket->value.p[i];
    int32_t type = ELF_ST_TYPE(sym->header->info);
    int32_t binding = ELF_ST_BIND(sym->header->info);
    int32_t section_index;
    if (sym->section != NULL && sym->section->discarded) {
      continue;
    }
    if (!sym->defined || sym->from_dynamic_library) {
      // A symbol a shared library defines is undefined in this file, as it
      // is in .dynsym.
      section_index = 0;
    } else if (sym->section != NULL &&
               sym->section->output_section_index != 0) {
      section_index = sym->section->output_section_index;
    } else if (sym->section != NULL &&
               sym->section->header->type == SHT(nobits) &&
               (sym->section->header->flags & SHF(tls)) == 0) {
      ELFWriterSection* bss = ELFWriterFindSection(elf, ".bss");
      section_index = bss != NULL ? bss->index : 0;
    } else if (sym->section != NULL) {
      section_index = sym->section->output_section_index;
    } else if (sym->header->shndx == SHN_ABS ||
               (sym->invented && sym->header->shndx != SHN_COM)) {
      // Linker-made symbols keep the index they were made with.
      section_index = sym->header->shndx;
    } else {
      // Common symbol. It lives in .bss, which is no longer the last
      // section once debug info is appended.
      ELFWriterSection* bss = ELFWriterFindSection(elf, ".bss");
      section_index = bss != NULL ? bss->index : 0;
    }
    ELFSymbol* out = ELFWriterAddSymbol(elf, &sym->name, section_index, type,
                                        binding, sym->header->size, sym->address,
                                        &sym->index);
    if (sym->header != NULL) {
      out->other = sym->header->other;
    }
  }
}

static ELFReaderSection* ObjectDebugSection(ObjectFile* file, const char* name) {
  if (!ObjectHasDebugSection(file, name)) {
    return NULL;
  }
  return ELFReaderFileFindSection(file->elf_file, name);
}

static uint64_t DebugSectionSize(ObjectFile* file, const char* name) {
  ELFReaderSection* section = ObjectDebugSection(file, name);
  return section == NULL ? 0 : section->header->size;
}

// Patch one object's .debug_info so its section offsets point into the
// concatenated output. Addresses were already relocated in place.
static bool PatchDebugInfoContribution(uint8_t* info, size_t info_size,
                                       const uint8_t* abbrev, size_t abbrev_size,
                                       uint32_t abbrev_base, uint32_t str_base,
                                       uint32_t line_base, uint32_t loc_base) {
  if (abbrev_base == 0 && str_base == 0 && line_base == 0 && loc_base == 0) {
    return true;
  }
  size_t cursor = 0;
  while (cursor + 11 <= info_size) {
    uint32_t unit_length;
    memcpy(&unit_length, info + cursor, 4);
    if (unit_length == 0xffffffffu ||
        cursor + 4 + (size_t)unit_length > info_size) {
      return false;
    }
    size_t unit = cursor + 4;
    size_t unit_end = unit + unit_length;
    uint16_t version;
    memcpy(&version, info + unit, 2);
    if (version < 2 || version > 4) {
      cursor = unit_end;
      continue;
    }
    uint32_t abbrev_off;
    memcpy(&abbrev_off, info + unit + 2, 4);
    uint32_t patched_abbrev = abbrev_off + abbrev_base;
    memcpy(info + unit + 2, &patched_abbrev, 4);
    uint8_t address_size = info[unit + 6];
    if (address_size != 4 && address_size != 8) {
      return false;
    }
    if (abbrev == NULL || (size_t)abbrev_off >= abbrev_size) {
      return false;
    }
    // Forms are read from this object's abbreviation table, before the base
    // is applied. A failed walk leaves already-relocated addresses intact.
    const uint8_t* ap = abbrev + abbrev_off;
    const uint8_t* aend = abbrev + abbrev_size;
    // code -> (children, attr stream). Codes are small; skip the unit if not.
    const uint8_t* attr_at[512];
    uint8_t children_at[512];
    memset(attr_at, 0, sizeof(attr_at));
    size_t ac = 0;
    while (ap < aend) {
      uint64_t code = 0;
      int shift = 0;
      for (;;) {
        if (ap >= aend) {
          return false;
        }
        uint8_t b = *ap++;
        code |= (uint64_t)(b & 0x7f) << shift;
        if ((b & 0x80) == 0) {
          break;
        }
        shift += 7;
      }
      if (code == 0) {
        break;
      }
      // tag
      do {
        if (ap >= aend) {
          return false;
        }
      } while ((*ap++ & 0x80) != 0);
      if (ap >= aend) {
        return false;
      }
      uint8_t children = *ap++;
      const uint8_t* attrs = ap;
      for (;;) {
        if (ap + 1 >= aend) {
          return false;
        }
        uint8_t n0 = *ap++;
        while ((n0 & 0x80) != 0) {
          if (ap >= aend) {
            return false;
          }
          n0 = *ap++;
        }
        uint8_t f0 = *ap++;
        while ((f0 & 0x80) != 0) {
          if (ap >= aend) {
            return false;
          }
          f0 = *ap++;
        }
        if (n0 == 0 && f0 == 0) {
          break;
        }
      }
      if (code < 512) {
        attr_at[code] = attrs;
        children_at[code] = children;
      }
      (void)ac;
    }
    size_t ip = unit + 7;
    int depth = 0;
    while (ip < unit_end) {
      uint64_t die = 0;
      int shift = 0;
      for (;;) {
        if (ip >= unit_end) {
          return false;
        }
        uint8_t b = info[ip++];
        die |= (uint64_t)(b & 0x7f) << shift;
        if ((b & 0x80) == 0) {
          break;
        }
        shift += 7;
      }
      if (die == 0) {
        if (depth == 0) {
          break;
        }
        depth--;
        continue;
      }
      if (die >= 512 || attr_at[die] == NULL) {
        return false;
      }
      const uint8_t* formp = attr_at[die];
      if (children_at[die]) {
        depth++;
      }
      for (;;) {
        uint64_t attr = 0;
        uint64_t form = 0;
        int sh = 0;
        for (;;) {
          uint8_t b = *formp++;
          attr |= (uint64_t)(b & 0x7f) << sh;
          if ((b & 0x80) == 0) {
            break;
          }
          sh += 7;
        }
        sh = 0;
        for (;;) {
          uint8_t b = *formp++;
          form |= (uint64_t)(b & 0x7f) << sh;
          if ((b & 0x80) == 0) {
            break;
          }
          sh += 7;
        }
        if (attr == 0 && form == 0) {
          break;
        }
        size_t n = 0;
        bool strp = false;
        bool sec = false;
        switch (form) {
          case 0x01:
            n = address_size;
            break;
          case 0x03:
            if (ip + 2 > unit_end) {
              return false;
            }
            {
              uint16_t l;
              memcpy(&l, info + ip, 2);
              n = l;
            }
            ip += 2;
            break;
          case 0x04:
            if (ip + 4 > unit_end) {
              return false;
            }
            {
              uint32_t l;
              memcpy(&l, info + ip, 4);
              n = l;
            }
            ip += 4;
            break;
          case 0x05:
          case 0x12:
            n = 2;
            break;
          case 0x06:
          case 0x13:
            n = 4;
            break;
          case 0x07:
          case 0x14:
          case 0x20:
            n = 8;
            break;
          case 0x08:
            while (ip < unit_end && info[ip] != 0) {
              ip++;
            }
            n = 1;
            break;
          case 0x09:
          case 0x18: {
            uint64_t l = 0;
            int lsh = 0;
            for (;;) {
              if (ip >= unit_end) {
                return false;
              }
              uint8_t b = info[ip++];
              l |= (uint64_t)(b & 0x7f) << lsh;
              if ((b & 0x80) == 0) {
                break;
              }
              lsh += 7;
            }
            n = (size_t)l;
            break;
          }
          case 0x0a:
            if (ip >= unit_end) {
              return false;
            }
            n = info[ip++];
            break;
          case 0x0b:
          case 0x0c:
          case 0x11:
            n = 1;
            break;
          case 0x0d:
          case 0x0f:
          case 0x15: {
            for (;;) {
              if (ip >= unit_end) {
                return false;
              }
              if ((info[ip++] & 0x80) == 0) {
                break;
              }
            }
            n = 0;
            break;
          }
          case 0x0e:
            n = 4;
            strp = true;
            break;
          case 0x10:
          case 0x17:
            n = 4;
            sec = true;
            break;
          case 0x19:
            n = 0;
            break;
          default:
            return false;
        }
        if (ip + n > unit_end) {
          return false;
        }
        if (strp && str_base != 0) {
          uint32_t off;
          memcpy(&off, info + ip, 4);
          off += str_base;
          memcpy(info + ip, &off, 4);
        } else if (sec && (line_base != 0 || loc_base != 0)) {
          uint32_t add = 0;
          if (attr == 0x10) {
            add = line_base;
          } else if (attr == 0x02) {
            add = loc_base;
          }
          if (add != 0) {
            uint32_t off;
            memcpy(&off, info + ip, 4);
            off += add;
            memcpy(info + ip, &off, 4);
          }
        }
        ip += n;
      }
    }
    cursor = unit_end;
  }
  return true;
}

static void AddOneDebugSection(Linker* linker, ELFWriterFile* elf,
                               const char* name) {
  bool any = false;
  for (size_t i = 0; i < linker->files.length; i++) {
    if (ObjectDebugSection(linker->files.value.p[i], name) != NULL) {
      any = true;
      break;
    }
  }
  if (!any) {
    return;
  }
  ELFWriterSectionContents* contents =
      NewELFWriterSectionContents(kSectionContentsBuffered);
  Buffer* buf = &contents->data.buffered;
  uint32_t abbrev_base = 0;
  uint32_t str_base = 0;
  uint32_t line_base = 0;
  uint32_t loc_base = 0;
  for (size_t i = 0; i < linker->files.length; i++) {
    ObjectFile* file = linker->files.value.p[i];
    ELFReaderSection* section = ObjectDebugSection(file, name);
    if (section == NULL) {
      abbrev_base += (uint32_t)DebugSectionSize(file, ".debug_abbrev");
      str_base += (uint32_t)DebugSectionSize(file, ".debug_str");
      line_base += (uint32_t)DebugSectionSize(file, ".debug_line");
      loc_base += (uint32_t)DebugSectionSize(file, ".debug_loc");
      continue;
    }
    size_t at = buf->length;
    BufferAppend(buf, section->contents, (size_t)section->header->size);
    if (strcmp(name, ".debug_info") == 0) {
      ELFReaderSection* abbrev = ObjectDebugSection(file, ".debug_abbrev");
      (void)PatchDebugInfoContribution(
          (uint8_t*)buf->value + at, (size_t)section->header->size,
          abbrev == NULL ? NULL : (const uint8_t*)abbrev->contents,
          abbrev == NULL ? 0 : (size_t)abbrev->header->size, abbrev_base,
          str_base, line_base, loc_base);
    }
    abbrev_base += (uint32_t)DebugSectionSize(file, ".debug_abbrev");
    str_base += (uint32_t)DebugSectionSize(file, ".debug_str");
    line_base += (uint32_t)DebugSectionSize(file, ".debug_line");
    loc_base += (uint32_t)DebugSectionSize(file, ".debug_loc");
  }
  contents->size = buf->length;
  String section_name;
  StringInit(&section_name, name);
  ELFWriterAddSection(elf, &section_name, SHT(progbits), 0, 1, contents, 0);
  StringDestruct(&section_name);
}

// DWARF is not allocatable. Copy the relocated section bytes into the linked
// file so a debugger can read them. Several objects are concatenated, and
// .debug_info offsets into the other debug sections are slid to match.
static void AddDebugSections(Linker* linker, ELFWriterFile* elf) {
  for (size_t i = 0; i < sizeof(kDebugSectionNames) / sizeof(kDebugSectionNames[0]);
       i++) {
    if (LinkerConfigShouldDiscard(&linker->config, kDebugSectionNames[i])) {
      continue;
    }
    AddOneDebugSection(linker, elf, kDebugSectionNames[i]);
  }
}

static void BuildSections(Linker* linker, ELFWriterFile* elf) {
  // Add NULL section.
  ELFWriterSectionContents* null_contents = NewELFWriterSectionContents(kSectionContentsRaw);
  ELFWriterAddSection(elf, NULL,
                      SHT(null), 0, 8, null_contents, 0);
  
  // Build output sections in code segment.
  for (size_t i = 0; i < linker->code_segment.sections.length; i++) {
    BuildOutputSection(linker, elf, &linker->code_segment, linker->code_segment.sections.value.p[i]);
  }
  
  if (!linker->fully_static && linker->building_pie) {
    for (size_t i = 0; i < linker->interpreter_segment.sections.length; i++) {
      BuildOutputSection(linker, elf, &linker->interpreter_segment,
                         linker->interpreter_segment.sections.value.p[i]);
    }
  }

  if (!linker->fully_static) {
    for (size_t i = 0; i < linker->dynamic_segment.sections.length; i++) {
      BuildOutputSection(linker, elf, &linker->dynamic_segment, linker->dynamic_segment.sections.value.p[i]);
    }
  }
  
  if (!linker->fully_static && !linker->building_dso && !linker->building_pie) {
    for (size_t i = 0; i < linker->interpreter_segment.sections.length; i++) {
      BuildOutputSection(linker, elf, &linker->interpreter_segment, linker->interpreter_segment.sections.value.p[i]);
    }
  }
  
  // Build output sections in data segment.
  for (size_t i = 0; i < linker->data_segment.sections.length; i++) {
    BuildOutputSection(linker, elf, &linker->data_segment, linker->data_segment.sections.value.p[i]);
  }
  
  // Build output sections in tls segment.
  for (size_t i = 0; i < linker->tls_segment.sections.length; i++) {
    BuildOutputSection(linker, elf, &linker->tls_segment, linker->tls_segment.sections.value.p[i]);
  }

  // Add BSS section.
  ELFWriterSectionContents* bss_contents =
    NewELFWriterSectionContents(kSectionContentsNobits);
  bss_contents->size = linker->nobit_size;
  String bss_name;
  StringInit(&bss_name, ".bss");
  ELFWriterAddSection(elf, &bss_name,
                      SHT(nobits),
                      SHF(alloc) | SHF(write),
                      8,
                      bss_contents, linker->nobits_address);
  StringDestruct(&bss_name);

  // Not allocated: the loader reads it from the file and patches the running
  // thread's copy. Putting it in a load segment would change addresses.
  if (linker->tls_abs_fixups.length != 0) {
    ELFWriterSectionContents* contents =
        NewELFWriterSectionContents(kSectionContentsBuffered);
    for (size_t i = 0; i < linker->tls_abs_fixups.length; i++) {
      TlsAbsoluteFixup* fixup = linker->tls_abs_fixups.value.p[i];
      BufferAppendLongLE(&contents->data.buffered, fixup->place);
      BufferAppendLongLE(&contents->data.buffered, fixup->tls_offset);
      BufferAppendWordLE(&contents->data.buffered, fixup->place_is_tls);
      BufferAppendWordLE(&contents->data.buffered, fixup->pointer_size);
    }
    String name;
    StringInit(&name, ".davecc_tls_abs");
    ELFWriterAddSection(elf, &name, SHT(progbits), 0, 8, contents, 0);
    StringDestruct(&name);
  }

  AddDebugSections(linker, elf);
}

// The indexes are those of the section headers, so the segments are walked
// in the order BuildSections adds them. .interp in particular sits after the
// code sections (PIE) or after the dynamic sections; counting it first gave
// every symbol in those sections the index of the section after its own.
static void AssignSectionIndexes(Linker* linker, ELFWriterFile* elf) {
  int32_t section_index = 1;
  for (size_t i = 0; i < linker->code_segment.sections.length; i++) {
    AssignGroupSectionIndexes(linker->code_segment.sections.value.p[i], &section_index);
  }

  if (!linker->fully_static && linker->building_pie) {
    for (size_t i = 0; i < linker->interpreter_segment.sections.length; i++) {
      AssignGroupSectionIndexes(linker->interpreter_segment.sections.value.p[i], &section_index);
    }
  }
  
  if (!linker->fully_static) {
    for (size_t i = 0; i < linker->dynamic_segment.sections.length; i++) {
      AssignGroupSectionIndexes(linker->dynamic_segment.sections.value.p[i], &section_index);
    }

    if (!linker->building_dso && !linker->building_pie) {
      for (size_t i = 0; i < linker->interpreter_segment.sections.length; i++) {
        AssignGroupSectionIndexes(linker->interpreter_segment.sections.value.p[i], &section_index);
      }
    }
    
    ELFWriterAddSectionFixupByName(elf, kFixupFieldLink, ".dynsym", ".dynstr");
    ELFWriterAddSectionFixupByName(elf, kFixupFieldLink, ".gnu_hash",
                                   ".dynsym");
    ELFWriterAddSectionFixupByName(elf, kFixupFieldLink, ".dynamic",
                                   ".dynstr");
    bool uses_rel = linker->elf_machine_type == ELF_MACHINE_TYPE_ARM ||
                    linker->elf_machine_type == ELF_MACHINE_TYPE_X86;
    const char* dyn_relocations = uses_rel ? ".rel.dyn" : ".rela.dyn";
    const char* plt_relocations = uses_rel ? ".rel.plt" : ".rela.plt";
    ELFWriterAddSectionFixupByName(elf, kFixupFieldLink, dyn_relocations,
                                   ".dynsym");
    ELFWriterAddSectionFixupByName(elf, kFixupFieldLink, plt_relocations,
                                   ".dynsym");
    ELFWriterAddSectionFixupByName(elf, kFixupFieldInfo, plt_relocations,
                                   ".plt");
  }
  
  for (size_t i = 0; i < linker->data_segment.sections.length; i++) {
    AssignGroupSectionIndexes(linker->data_segment.sections.value.p[i], &section_index);
  }
  
  for (size_t i = 0; i < linker->tls_segment.sections.length; i++) {
    AssignGroupSectionIndexes(linker->tls_segment.sections.value.p[i], &section_index);
  }

  if (!linker->fully_static) {
    // Dynamic symbols need the final output indexes of data and TLS sections,
    // so populate .dynsym only after every allocatable group is indexed.
    ELFWriterSection* bss = ELFWriterFindSection(elf, ".bss");
    int32_t bss_section_index =
        bss != NULL ? bss->index : 0;
    DynamicLinkerFixupDynamicSymbolTable(
        linker, FindDynamicSymbolTableBuffer(elf), bss_section_index);
  }
}

// Now that we have all the sections assigned to their segments, insert
// the segments into the ELF file.
static void InsertSegments(Linker* linker, ELFWriterFile* elf) {
  // Dynamic metadata is assigned to the linker's own loads after script
  // placement. Regrouping it by pattern here would put RX-resident dynsym
  // in the writable load, spanning the entire gap between MEMORY regions.
  size_t load_count = linker->fully_static && linker->custom_linker_script
                          ? linker->config.script_load_count : 0;
  ELFWriterSegment** loads = calloc(load_count + 1, sizeof(*loads));
  ELFWriterSegment* code_segment = NewELFWriterSegment(PT(load),
                                                       PF(r) | PF(x),
                                                       linker->code_segment.config->alignment);
  ELFWriterSegment* data_segment = NewELFWriterSegment(PT(load),
                                                       PF(r) | PF(w),
                                                       linker->data_segment.config->alignment);
  // PT_TLS alignment is the TLS block's alignment (AArch64: A), not the data
  // segment's page size.
  uint64_t tls_p_align = linker->tls_align != 0
                             ? linker->tls_align
                             : linker->data_segment.config->alignment;
  ELFWriterSegment* tls_segment = NewELFWriterSegment(PT(tls),
                                                       PF(r),
                                                       tls_p_align);
  ELFWriterSegment* dynamic_segment = NULL;
  ELFWriterSegment* interpreter_segment = NULL;
  if (!linker->fully_static) {
    dynamic_segment = NewELFWriterSegment(PT(dynamic), PF(r) | PF(w), 8);
  }
  if (!linker->fully_static && !linker->building_dso) {
    interpreter_segment = NewELFWriterSegment(PT(interp), PF(r), 1);
  }
  
  // We have added all output sections to the ELF file.  Now we can
  // add them all to the code and data segments in the ELF file.
  // NOTE: the first section is a NULL section so we don't count that.
  for (size_t i = 1; i < elf->sections.length; i++) {
    ELFWriterSection* section = elf->sections.value.p[i];
    ELFWriterSegment* load = (section->header.flags & SHF(write)) != 0
                                 ? data_segment : code_segment;
    if (section->header.type == SHT(dynamic)) {
      ELFWriterSegmentAddSection(dynamic_segment, section);
      load = LinkerPositionIndependent(linker) ? data_segment : code_segment;
    } else if (StringEqual(&section->name, ".interp")) {
      ELFWriterSegmentAddSection(interpreter_segment, section);
      load = code_segment;
    } else if ((section->header.flags & SHF(tls)) != 0) {
      ELFWriterSegmentAddSection(tls_segment, section);
      continue;
    } else if ((section->header.flags & SHF(alloc)) == 0) {
      // File-only sections (debug info, tls absolute fixups) are not mapped.
      continue;
    }
    if (load_count != 0) {
      ConfigScriptOutput* output = StringEqual(&section->name, ".bss")
                                       ? ScriptBSSOutput(linker)
                                       : ScriptOutputForSection(linker, section->name.value);
      if (output != NULL && output->load_id != 0) {
        ELFWriterSegment** slot = &loads[output->load_id];
        if (*slot == NULL) {
          int flags = output->load_flags == -1 ? PF(r) : output->load_flags;
          *slot = NewELFWriterSegment(PT(load), flags, load->header.align);
        }
        load = *slot;
        if (output->load_flags == -1) {
          if (section->header.flags & SHF(write)) {
            load->header.flags |= PF(w);
          }
          if (section->header.flags & SHF(execinstr)) {
            load->header.flags |= PF(x);
          }
        }
      } else if (elf->segments.length != 0) {
        // Orphans such as .gcc_except_table can share the last page of
        // the preceding output. Do not emit a second overlapping PT_LOAD
        // for them when its access permissions would be identical.
        ELFWriterSegment* prev = elf->segments.value.p[elf->segments.length - 1];
        if (prev->header.flags == load->header.flags) {
          load = prev;
        }
      }
      // First use is in address order and excludes empty scripted loads.
      if (load->sections.length == 0) {
        VectorAppend(&elf->segments, load);
      }
    }
    if (linker->custom_linker_script && load->sections.length != 0) {
      section->load_start = load->sections.value.p[0];
    }
    ELFWriterSegmentAddSection(load, section);
  }
  free(loads);
  if (load_count == 0) {
    VectorAppend(&elf->segments, code_segment);
    VectorAppend(&elf->segments, data_segment);
  } else {
    if (code_segment->sections.length == 0) {
      ELFWriterSegmentDelete(code_segment);
    }
    if (data_segment->sections.length == 0) {
      ELFWriterSegmentDelete(data_segment);
    }
  }
  
  // If we have any TLS sections add the tls segment to the output
  // file.  Otherwise we can delete the empty segment.
  if (tls_segment->sections.length > 0) {
    VectorAppend(&elf->segments, tls_segment);
  } else {
    ELFWriterSegmentDelete(tls_segment);
  }
  
  if (!linker->fully_static) {
    VectorAppend(&elf->segments, dynamic_segment);
  }
  if (!linker->fully_static && !linker->building_dso) {
    VectorAppend(&elf->segments, interpreter_segment);
  }
}

static bool SetEntryAddress(Linker* linker, ELFWriterFile* elf) {
  /* Prefer -e / ENTRY() even for DSOs (e.g. ld.so / PT_INTERP images). */
  LinkerSymbol* entry = LinkerFindSymbol(&linker->global_symbol_table,
                                        linker->entry_symbol.value);
  if (entry != NULL) {
    elf->header.entry = entry->address;
    return true;
  }
  if (linker->building_dso) {
    /* No named entry: use the start of .text (historical DSO default). */
    ELFWriterSection* text = ELFWriterFindSection(elf, ".text");
    if (text == NULL) {
      return false;
    }
    elf->header.entry = text->address;
    return true;
  }
  LinkerError(NULL, "Cannot find entry symbol '%s'",
              linker->entry_symbol.value);
  return false;
}

static void BuildRelocatableOutputSection(Linker* linker, ELFWriterFile* elf,
                                          SectionGroup* group) {
  ELFWriterSectionContents* contents =
      NewELFWriterSectionContents(kSectionContentsMulti);
  ELFWriterSection* section = ELFWriterAddSection(elf, &group->name,
                                                  group->type,
                                                  group->flags,
                                                  group->alignment,
                                                  contents, 0);
  if (LinkerIsArrayOutputType(group->type)) {
    section->header.entsize = LinkerPointerSize(linker);
  }
  for (size_t i = 0; i < group->components.length; i++) {
    GroupedSection* gsect = group->components.value.p[i];
    ELFWriterSectionContents* part_contents;
    switch (gsect->source) {
      case kGroupedSectionExisting: {
        ELFReaderSection* part = gsect->section.existing;
        if (part->header->type != SHT(nobits)) {
          part_contents = NewELFWriterSectionContents(kSectionContentsRaw);
          part_contents->size = part->header->size;
          part_contents->data.raw = part->contents;
        } else {
          part_contents = NewELFWriterSectionContents(kSectionContentsNobits);
          part_contents->size = part->header->size;
        }
        part->output_section_index = section->index;
        break;
      }
      case kGroupedSectionNew: {
        part_contents = gsect->section.new->contents;
        gsect->section.new->index = section->index;
        break;
      }
      case kGroupedSectionPadding:
        part_contents = gsect->section.padding;
        break;
    }
    VectorAppend(&contents->data.multi, part_contents);
  }
}

static int32_t RelocatableSymbolSectionIndex(const LinkerSymbol* sym) {
  if (sym->header != NULL && sym->header->shndx == SHN_ABS) {
    return SHN_ABS;
  }
  if (sym->header != NULL && sym->header->shndx == SHN_COM) {
    return SHN_COM;
  }
  if (!sym->defined) {
    return 0;
  }
  if (sym->section == NULL) {
    return SHN_COM;
  }
  if (sym->section->discarded) {
    return -1;
  }
  return sym->section->output_section_index;
}

static uint64_t RelocatableSymbolValue(const LinkerSymbol* sym,
                                       int32_t section_index) {
  if (section_index == SHN_COM && sym->header != NULL) {
    return sym->header->value;
  }
  if (section_index == 0) {
    return 0;
  }
  return sym->address;
}

static void AddRelocatableSymbol(ELFWriterFile* elf, LinkerSymbol* sym) {
  if (sym->header != NULL && ELF_ST_TYPE(sym->header->info) == STT(section)) {
    return;
  }
  if (sym->section != NULL && sym->section->discarded) {
    return;
  }
  int32_t section_index = RelocatableSymbolSectionIndex(sym);
  if (section_index < 0) {
    return;
  }
  bool is_local = sym->header != NULL &&
                  ELF_ST_BIND(sym->header->info) == STB(local);
  if (is_local && section_index == 0 && sym->header != NULL &&
      sym->header->shndx != 0 && sym->header->shndx < SHN_LORESERVE) {
    return;
  }
  int32_t type = STT(notype);
  int32_t binding = is_local ? STB(local) : STB(global);
  if (sym->header != NULL) {
    type = ELF_ST_TYPE(sym->header->info);
    binding = ELF_ST_BIND(sym->header->info);
  }
  ELFSymbol* out =
      ELFWriterAddSymbol(elf, &sym->name, section_index, type, binding, sym->size,
                         RelocatableSymbolValue(sym, section_index), &sym->index);
  if (sym->header != NULL) {
    out->other = sym->header->other;
  }
}

static void AddRelocatableSymbolList(void* entry, void* data) {
  Vector* bucket = entry;
  ELFWriterFile* elf = data;
  for (size_t i = 0; i < bucket->length; i++) {
    AddRelocatableSymbol(elf, bucket->value.p[i]);
  }
}

static void AddRelocatableSectionSymbols(Linker* linker, ELFWriterFile* elf) {
  int synthetic = 0;
  for (size_t i = 0; i < linker->section_groups.length; i++) {
    SectionGroup* group = linker->section_groups.value.p[i];
    if (group->components.length == 0) {
      continue;
    }
    int32_t output_index = -1;
    for (size_t j = 0; j < group->components.length; j++) {
      GroupedSection* gsect = group->components.value.p[j];
      if (gsect->source == kGroupedSectionExisting) {
        output_index = gsect->section.existing->output_section_index;
        break;
      }
      if (gsect->source == kGroupedSectionNew) {
        output_index = gsect->section.new->index;
        break;
      }
    }
    if (output_index <= 0) {
      continue;
    }
    int32_t unused_index;
    ELFWriterAddSymbol(elf, &group->name, output_index, STT(section),
                       STB(local), 0, 0, &unused_index);
    for (size_t j = 0; j < group->components.length; j++) {
      GroupedSection* gsect = group->components.value.p[j];
      if (gsect->source != kGroupedSectionExisting) {
        continue;
      }
      ELFReaderSection* section = gsect->section.existing;
      String name = {0};
      StringPrintf(&name, ".Lsec.%d", synthetic++);
      ELFWriterAddSymbol(elf, &name, output_index, STT(notype), STB(local), 0,
                         section->address, &section->section_symbol_index);
      StringDestruct(&name);
    }
  }
}

static void EmitRelocatableRelocations(Linker* linker, ELFWriterFile* elf) {
  for (size_t i = 0; i < linker->files.length; i++) {
    ObjectFile* file = linker->files.value.p[i];
    for (size_t j = 0; j < file->relocations.length; j++) {
      Relocation* reloc = file->relocations.value.p[j];
      if (reloc->section == NULL || reloc->section->discarded ||
          reloc->section->output_section_index <= 0) {
        continue;
      }
      int32_t symbol_index = -1;
      int64_t addend = reloc->addend;
      if (reloc->symbol_section != NULL) {
        if (reloc->symbol_section->discarded) {
          continue;
        }
        symbol_index = reloc->symbol_section->section_symbol_index;
        addend += (int64_t)reloc->symbol_value;
      } else {
        LinkerSymbol* symbol =
            ObjectFileFindSymbol(file, reloc->symbol_name.value);
        if (symbol == NULL || symbol->index < 0) {
          LinkerError(file, "Undefined symbol %s used in relocation",
                      reloc->symbol_name.value);
          continue;
        }
        symbol_index = symbol->index;
      }
      if (symbol_index < 0) {
        LinkerError(file, "Cannot emit relocation for %s",
                    reloc->symbol_name.value);
        continue;
      }
      ELFWriterAddRelocationWithAddend(
          elf, reloc->section->output_section_index,
          reloc->offset + (int64_t)reloc->section->address, symbol_index,
          addend, reloc->type);
    }
  }
}

static bool WriteRelocatableOutput(Linker* linker, FILE* output) {
  ELFWriterFile elf;
  ELFWriterFileInit(&elf, ET(rel), linker->elf_machine_type, linker->elf_flags,
                    NULL, linker->ops->is_64_bit, true);
  elf.header.entry = 0;

  ELFWriterSectionContents* null_contents =
      NewELFWriterSectionContents(kSectionContentsRaw);
  ELFWriterAddSection(&elf, NULL, SHT(null), 0, 8, null_contents, 0);

  for (size_t i = 0; i < linker->section_groups.length; i++) {
    SectionGroup* group = linker->section_groups.value.p[i];
    if (group->components.length == 0) {
      continue;
    }
    BuildRelocatableOutputSection(linker, &elf, group);
  }

  AddRelocatableSectionSymbols(linker, &elf);
  for (size_t i = 0; i < linker->files.length; i++) {
    ObjectFile* file = linker->files.value.p[i];
    HashTableTraverse(&file->local_symbol_table, AddRelocatableSymbolList,
                       &elf);
  }
  elf.last_local_symbol_index = (int32_t)elf.symbol_table.length - 1;
  HashTableTraverse(&linker->global_symbol_table, AddRelocatableSymbolList,
                     &elf);

  EmitRelocatableRelocations(linker, &elf);

  ELFWriterFileWrite(&elf, output);
  ELFWriterFileDestruct(&elf);
  return linker->num_errors == 0;
}

// Write the output file.
bool LinkerWriteOutput(Linker* linker, FILE* output) {
  if (linker->relocatable) {
    return WriteRelocatableOutput(linker, output);
  }

  ELFWriterFile elf;

  ELFWriterFileInit(&elf,
                    LinkerPositionIndependent(linker) ? ET(dyn) : ET(exec),
                    linker->elf_machine_type,
                    linker->elf_flags,
                    linker->fully_static ? NULL :
                      DynamicLinkerFixupDynamicSectionContents,
                    linker->ops->is_64_bit, true);
  
  // Build all output sections.
  BuildSections(linker, &elf);
  
  // Set the entry address in the ELF header.
  if (!SetEntryAddress(linker, &elf)) {
    ELFWriterFileDestruct(&elf);
    return false;
  }
  
  // Assign the section indexes for the output sections.
  AssignSectionIndexes(linker, &elf);

  // Add symbols to the ELF symbol table.
  HashTableTraverse(&linker->global_symbol_table, AddSymbolListToOutput, &elf);

  // Now thet we know all the symbol indexes we can create the dynamic
  // relocations.
  if (!linker->fully_static) {
    DynamicLinkerBuildDynamicRelocations(linker);
  }
  
  // Now build the code and data segments in the ELF output file.
  InsertSegments(linker, &elf);
  
  // Write the ELF file.
  ELFWriterFileWrite(&elf, output);
  
  // We're done with ELF file now.
  ELFWriterFileDestruct(&elf);
  return true;
}

static bool VersionPatternMatch(const char* pat, const char* name) {
  while (*pat != '\0') {
    if (*pat == '*') {
      while (pat[1] == '*') {
        pat++;
      }
      if (pat[1] == '\0') {
        return true;
      }
      for (const char* n = name;; n++) {
        if (VersionPatternMatch(pat + 1, n)) {
          return true;
        }
        if (*n == '\0') {
          return false;
        }
      }
    }
    if (*name == '\0') {
      return false;
    }
    if (*pat != '?' && *pat != *name) {
      return false;
    }
    pat++;
    name++;
  }
  return *name == '\0';
}

static bool VersionPatternListMatch(Vector* patterns, const char* name) {
  for (size_t i = 0; i < patterns->length; i++) {
    const char* pat = patterns->value.p[i];
    if (VersionPatternMatch(pat, name)) {
      return true;
    }
  }
  return false;
}

static void VersionSkipSpace(const char** p) {
  for (;;) {
    while (isspace((unsigned char)**p)) {
      (*p)++;
    }
    if ((*p)[0] == '/' && (*p)[1] == '*') {
      *p += 2;
      while (**p != '\0' && !((*p)[0] == '*' && (*p)[1] == '/')) {
        (*p)++;
      }
      if (**p != '\0') {
        *p += 2;
      }
      continue;
    }
    if (**p == '#') {
      while (**p != '\0' && **p != '\n') {
        (*p)++;
      }
      continue;
    }
    return;
  }
}

static bool VersionReadPattern(const char** p, String* out) {
  VersionSkipSpace(p);
  if (**p == '\0' || **p == ';' || **p == '}' || **p == '{') {
    return false;
  }
  StringClear(out);
  if (**p == '"') {
    (*p)++;
    while (**p != '\0' && **p != '"') {
      StringAppendChar(out, **p);
      (*p)++;
    }
    if (**p == '"') {
      (*p)++;
    }
    return out->length > 0;
  }
  while (**p != '\0' && !isspace((unsigned char)**p) && **p != ';' &&
         **p != '}' && **p != '{' && **p != ':') {
    StringAppendChar(out, **p);
    (*p)++;
  }
  return out->length > 0;
}

static bool VersionPeekLabel(const char** p, const char* label) {
  VersionSkipSpace(p);
  const char* s = *p;
  size_t n = strlen(label);
  if (strncmp(s, label, n) != 0) {
    return false;
  }
  s += n;
  while (isspace((unsigned char)*s)) {
    s++;
  }
  return *s == ':';
}

static void VersionReadPatterns(const char** p, Vector* patterns) {
  String pat;
  StringInit(&pat, NULL);
  for (;;) {
    VersionSkipSpace(p);
    // GNU version scripts end each pattern with `;` and keep the current
    // `global:` or `local:` list open until the next label or `}`.
    if (**p == ';') {
      (*p)++;
      continue;
    }
    if (**p == '\0' || **p == '}') {
      break;
    }
    if (VersionPeekLabel(p, "global") || VersionPeekLabel(p, "local")) {
      break;
    }
    if (!VersionReadPattern(p, &pat)) {
      break;
    }
    // `extern "C++"` introduces a nested pattern block.  The language tag is
    // not a symbol pattern; the patterns inside the braces are.
    if (strcmp(pat.value, "extern") == 0) {
      VersionSkipSpace(p);
      if (**p == '"') {
        VersionReadPattern(p, &pat);
      }
      VersionSkipSpace(p);
      if (**p == '{') {
        (*p)++;
        VersionReadPatterns(p, patterns);
        VersionSkipSpace(p);
        if (**p == '}') {
          (*p)++;
        }
        VersionSkipSpace(p);
        if (**p == ';') {
          (*p)++;
        }
      }
      continue;
    }
    VectorAppend(patterns, strdup(pat.value));
  }
  StringDestruct(&pat);
}

static void HideLocalVersionSymbols(void* entry, void* data) {
  Vector* bucket = entry;
  Vector** lists = data;
  Vector* globals = lists[0];
  Vector* locals = lists[1];
  for (size_t i = 0; i < bucket->length; i++) {
    LinkerSymbol* sym = bucket->value.p[i];
    // Definitions supplied by a dependency are imports of this output.
    // Applying local: * to those would discard the names needed by its PLT.
    if (LinkerSymbolNeedsRuntimeLookup(sym) || sym->header == NULL ||
        sym->name.length == 0) {
      continue;
    }
    if (VersionPatternListMatch(globals, sym->name.value)) {
      continue;
    }
    if (!VersionPatternListMatch(locals, sym->name.value)) {
      continue;
    }
    sym->header->other = (uint8_t)((sym->header->other & ~3) | 2);
  }
}

// GNU ld --version-script.  A defined symbol that matches a `global:` pattern
// stays exported.  A defined symbol that matches only a `local:` pattern is
// given hidden visibility and is left out of the dynamic symbol table.
void LinkerApplyVersionScript(Linker* linker) {
  if (linker->version_script.length == 0) {
    return;
  }
  FILE* fp = fopen(linker->version_script.value, "r");
  if (fp == NULL) {
    LinkerError(NULL, "cannot open version script %s",
                linker->version_script.value);
    return;
  }
  String text;
  StringInit(&text, NULL);
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
    StringAppendSegment(&text, buf, n);
  }
  fclose(fp);

  Vector globals = {0};
  Vector locals = {0};
  VectorInit(&globals);
  VectorInit(&locals);
  const char* p = text.value;
  while (*p != '\0') {
    VersionSkipSpace(&p);
    if (*p == '\0') {
      break;
    }
    if (*p == ';') {
      p++;
      continue;
    }
    if (*p == '{') {
      p++;
    } else {
      String word;
      StringInit(&word, NULL);
      if (!VersionReadPattern(&p, &word)) {
        StringDestruct(&word);
        break;
      }
      StringDestruct(&word);
      VersionSkipSpace(&p);
      // Optional parent version name before the node body.
      if (*p != '{' && *p != '\0') {
        String parent;
        StringInit(&parent, NULL);
        VersionReadPattern(&p, &parent);
        StringDestruct(&parent);
        VersionSkipSpace(&p);
      }
      if (*p == '{') {
        p++;
      }
    }
    for (;;) {
      VersionSkipSpace(&p);
      if (*p == '\0' || *p == '}') {
        if (*p == '}') {
          p++;
        }
        VersionSkipSpace(&p);
        // `} PARENT;` closes a version node.  PARENT can contain spaces when
        // a preprocessor split a name such as ALSA_0.9.0rc4.
        if (*p != '\0' && *p != ';' && *p != '{') {
          while (*p != '\0' && *p != ';' && *p != '{') {
            p++;
          }
          VersionSkipSpace(&p);
        }
        if (*p == ';') {
          p++;
        }
        break;
      }
      String kind;
      StringInit(&kind, NULL);
      if (!VersionReadPattern(&p, &kind)) {
        StringDestruct(&kind);
        break;
      }
      VersionSkipSpace(&p);
      if (*p == ':') {
        p++;
      }
      if (strcmp(kind.value, "global") == 0) {
        VersionReadPatterns(&p, &globals);
      } else if (strcmp(kind.value, "local") == 0) {
        VersionReadPatterns(&p, &locals);
      } else {
        VectorAppend(&globals, strdup(kind.value));
        VersionReadPatterns(&p, &globals);
      }
      StringDestruct(&kind);
    }
  }

  Vector* lists[2] = {&globals, &locals};
  HashTableTraverse(&linker->global_symbol_table, HideLocalVersionSymbols,
                    lists);

  for (size_t i = 0; i < globals.length; i++) {
    free(globals.value.p[i]);
  }
  for (size_t i = 0; i < locals.length; i++) {
    free(locals.value.p[i]);
  }
  VectorDestruct(&globals);
  VectorDestruct(&locals);
  StringDestruct(&text);
}

