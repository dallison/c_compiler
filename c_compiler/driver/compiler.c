//
//  compiler.c
//  c_compiler
//
//  Created by David Allison on 11/1/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "compiler.h"
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <sys/sysctl.h>
#endif
#include "codegen.h"
#include "concepts.h"
#include "constexpr.h"
#include "constexpr_pcode.h"
#include "errors.h"
#include "expr_semantics.h"
#include "expr_evaluator.h"
#include "init_semantics.h"
#include "lex.h"
#include "listing.h"
#include "preprocessor.h"
#include "semantics.h"
#include "statement_semantics.h"
#include "syntax.h"
#include "debug.h"
#include "member_pointer.h"
#include "reflection.h"
#include "reflection_semantics.h"
#include "type_inheritance.h"
#include "type_compare.h"
#include "type_member.h"
#include "type_template.h"

#include "6502_target.h"
#include "p_code_target.h"
#include "risc_v_target.h"
#include "risc_v32_target.h"
#include "xtensa_target.h"
#include "aarch64_target.h"
#include "arm_target.h"
#include "bpf_target.h"
#include "common_emitter.h"
#include "x86_64_target.h"
#include "x86_target.h"
#include "wasm32_target.h"

void EmitInitFiniArrayEntries(Vector* functions, bool is_fini, FILE* fp);

// This is global to avoid having to pass it around everywhere.
Compiler* compiler;

static Vector cxx_init_array_functions;
static Vector cxx_fini_array_functions;

static bool CompilerStringIndexContains(struct CompilerStringIndex* index,
                                        const char* key);
static bool CompilerStringIndexContainsSegment(
    struct CompilerStringIndex* index, const char* key, size_t length);
static bool CompilerStringIndexInsert(struct CompilerStringIndex* index,
                                      const char* key, void* value);
static struct CompilerStringIndex* NewCompilerStringIndex(void);
static void CompilerStringIndexDelete(struct CompilerStringIndex* index);
static void* CompilerStringIndexFind(struct CompilerStringIndex* index,
                                     const char* key);
static void** CompilerStringIndexValueSlot(struct CompilerStringIndex* index,
                                           const char* key);

static CompilerOptionDefinition compiler_options[] = {
    {"-c", kCompilerOptionBool, kOptionCompileOnly, false,
     "Compile only to object file", kOptionGroupOverall},
    {"-S", kCompilerOptionBool, kOptionAssemblyOutput, false,
     "Generate assembly language", kOptionGroupOverall},
    {"-fsyntax-only", kCompilerOptionBool, kOptionSyntaxOnly, false,
     "Parse and semantically analyze only; do not generate code",
     kOptionGroupOverall},
    {"-E", kCompilerOptionBool, kOptionPreprocessOnly, false,
     "Preprocess only; write the expanded translation unit",
     kOptionGroupOverall},
    {"-o", kCompilerOptionString, kOptionOutputFile, false,
     "Write the output to <file>", kOptionGroupOverall, "file"},
    {"-target", kCompilerOptionString, kOptionTarget, false,
     "Compile for <name> (default: this host)",
     kOptionGroupOverall, "name"},
    {"-chdir", kCompilerOptionString, kOptionChdir, false,
     "Change to <dir> before compiling", kOptionGroupOverall, "dir"},

    {"-std", kCompilerOptionString, kOptionStandard, false,
     "Select language standard: c89, c99, c11, c17, c23, c++11, c++17, c++20, c++23, c++26, c++29",
     kOptionGroupLanguage, "standard"},
    {"-fexceptions", kCompilerOptionBool, kOptionExceptions, false,
     "Enable C++ exception handling (default)", kOptionGroupLanguage},
    {"-fno-exceptions", kCompilerOptionBool, kOptionNoExceptions, false,
     "Disable C++ exception handling", kOptionGroupLanguage},
    {"-frtti", kCompilerOptionBool, kOptionRtti, false,
     "Accept -frtti; run-time type information stays enabled",
     kOptionGroupLanguage},
    {"-fno-rtti", kCompilerOptionBool, kOptionNoRtti, false,
     "Accept -fno-rtti; run-time type information stays enabled",
     kOptionGroupLanguage},
    {"-fconstexpr-eval", kCompilerOptionString, kOptionConstexprEval, false,
     "Select constexpr evaluator: auto, pcode, ast, or audit",
     kOptionGroupLanguage, "mode"},
    {"-ftemplate-depth", kCompilerOptionInt, kOptionTemplateDepth, false,
     "Limit nested template instantiations to <n> (default: 1024)",
     kOptionGroupLanguage, "n"},
    {"-fcontracts", kCompilerOptionString, kOptionContracts, false,
     "Select contract semantic: ignore, observe, enforce, or quick-enforce",
     kOptionGroupLanguage, "semantic"},

    {"-I", kCompilerOptionString, kOptionIncludePath, true,
     "Add <dir> to the user include search path", kOptionGroupPreprocessor,
     "dir"},
    {"-isystem", kCompilerOptionString, kOptionSystemIncludePath, false,
     "Add <dir> to the system include search path", kOptionGroupPreprocessor,
     "dir"},
    {"-nostdinc", kCompilerOptionBool, kOptionNoStandardIncludes, false,
     "Do not use built-in system include paths", kOptionGroupPreprocessor},
    {"-D", kCompilerOptionString, kOptionDefineMacro, true,
     "Define <macro>, optionally as -Dmacro=value", kOptionGroupPreprocessor,
     "macro"},
    {"-U", kCompilerOptionString, kOptionUndefineMacro, true,
     "Undefine <macro>", kOptionGroupPreprocessor, "macro"},

    // All -W* flags are matched by this single prefix entry and interpreted in
    // InitComplexOptions: -W<name>/-Wno-<name> enable/disable, -Wall, -Werror,
    // -Wno-error, and the per-warning -Werror=<name>/-Wno-error=<name>.
    {"-W", kCompilerOptionString, kOptionWarning, true,
     "Control warnings: -W<name>, -Wno-<name>, -Wall, -Werror, -Werror=<name>, -Wno-error[=<name>]",
     kOptionGroupDiagnostics, "warning"},
    {"-error-limit", kCompilerOptionInt, kOptionErrorLimit, false,
     "Stop after <n> errors", kOptionGroupDiagnostics},

    {"-g", kCompilerOptionBool, kOptionDebug, false, "Generate debug info",
     kOptionGroupCodegen},
    {"-O", kCompilerOptionString, kOptionOptimize, true,
     "Optimize with level (-O0, -O1, -O2, -O3, -Os)", kOptionGroupCodegen,
     "level"},
    {"-fPIC", kCompilerOptionBool, kOptionPic, false,
     "Generate position independent code", kOptionGroupCodegen},
    {"-fPIE", kCompilerOptionBool, kOptionPic, false,
     "Generate position independent executable code", kOptionGroupCodegen},
    {"-fpie", kCompilerOptionBool, kOptionPic, false,
     "Generate position independent executable code", kOptionGroupCodegen},
    {"-fstrict-aliasing", kCompilerOptionBool, kOptionStrictAliasing, false,
     "Allow type-based alias analysis", kOptionGroupCodegen},
    {"-fno-strict-aliasing", kCompilerOptionBool, kOptionNoStrictAliasing, false,
     "Assume pointers of different types may alias", kOptionGroupCodegen},
    {"-fvisibility", kCompilerOptionString, kOptionVisibility, false,
     "Default ELF symbol visibility", kOptionGroupCodegen, "visibility"},
    {"-fvisibility-inlines-hidden", kCompilerOptionBool,
     kOptionVisibilityInlinesHidden, false,
     "Give inline functions hidden ELF visibility", kOptionGroupCodegen},
    {"-fno-visibility-inlines-hidden", kCompilerOptionBool,
     kOptionNoVisibilityInlinesHidden, false,
     "Keep the default visibility of inline functions", kOptionGroupCodegen},
    {"-fpic", kCompilerOptionBool, kOptionPic, false,
     "Generate position independent code", kOptionGroupCodegen},
    {"-fno-PIC", kCompilerOptionBool, kOptionNoPic, false,
     "Do not generate position independent code", kOptionGroupCodegen},
    {"-fno-pic", kCompilerOptionBool, kOptionNoPic, false,
     "Do not generate position independent code", kOptionGroupCodegen},
    {"-fno-PIE", kCompilerOptionBool, kOptionNoPic, false,
     "Do not generate position independent executable code", kOptionGroupCodegen},
    {"-fno-pie", kCompilerOptionBool, kOptionNoPic, false,
     "Do not generate position independent executable code", kOptionGroupCodegen},
    {"-ftls-model", kCompilerOptionString, kOptionTlsModel, false,
     "Use thread-local storage model <model>", kOptionGroupCodegen, "model"},
    {"-fprintf-specialize", kCompilerOptionBool, kOptionPrintfSpecialize, false,
     "Select smaller printf-family implementations for constant formats",
     kOptionGroupCodegen},
    {"-fno-printf-specialize", kCompilerOptionBool, kOptionNoPrintfSpecialize,
     false, "Disable constant printf-family format specialization",
     kOptionGroupCodegen},
    {"-flto", kCompilerOptionBool, kOptionLTO, false,
     "Link-time optimization: compile all sources together for cross-TU inlining",
     kOptionGroupCodegen},
    {"-fnative", kCompilerOptionBool, kOptionNative, false,
     "Use the hosted host profile: Mach-O + cc on macOS, Linux libc + ld "
     "on Linux",
     kOptionGroupCodegen},
    {"-fno-native", kCompilerOptionBool, kOptionNoNative, false,
     "Do not select the hosted host profile (bare -target stays the "
     "interpreter)",
     kOptionGroupCodegen},
    {"-ffunction-sections", kCompilerOptionBool, kOptionFunctionSections, false,
     "Place each function in its own ELF section for unused-section GC",
     kOptionGroupCodegen},
    {"-fno-function-sections", kCompilerOptionBool, kOptionNoFunctionSections,
     false, "Emit all functions in a shared .text section", kOptionGroupCodegen},

    {"-nostdlib", kCompilerOptionBool, kOptionNoStandardLibraries, false,
     "Do not link the target system library", kOptionGroupLinking},

    {"-fprebuilt-module-path", kCompilerOptionString, kOptionPrebuiltModulePath,
     false, "Search <dir> for prebuilt .dcm modules", kOptionGroupModules,
     "dir"},
    {"-fmodule-file", kCompilerOptionString, kOptionModuleFile, false,
     "Map a module name to a prebuilt .dcm module", kOptionGroupModules,
     "name=path"},
    {"-fmodule-header", kCompilerOptionBool, kOptionModuleHeader, false,
     "Compile input as a C++20 header unit", kOptionGroupModules},
    {"-fmodule-name", kCompilerOptionString, kOptionModuleName, false,
     "Set the logical module or header-unit name", kOptionGroupModules, "name"},
    {"-fmodule-output", kCompilerOptionString, kOptionModuleOutput, false,
     "Emit a .dcm module artifact alongside normal output", kOptionGroupModules,
     "file"},
    {"-fdeps-file", kCompilerOptionString, kOptionDepsFile, false,
     "Write P1689R5 module dependency information", kOptionGroupModules, "file"},
    {"-fdeps-format", kCompilerOptionString, kOptionDepsFormat, false,
     "Module dependency format (p1689r5)", kOptionGroupModules, "format"},
    {"-fdeps-scan-only", kCompilerOptionBool, kOptionDepsScanOnly, false,
     "Scan module dependencies without compiling", kOptionGroupModules},
    // Hidden C++20-module hooks: emit/load a post-semantic module (.dcm) file.
    {"-Xemit-module", kCompilerOptionString, kOptionEmitModule, false,
     "(hidden) Emit a module (.dcm) file", kOptionGroupModules},
    {"-Xload-module", kCompilerOptionString, kOptionLoadModule, false,
     "(hidden) Load and verify a module (.dcm) file", kOptionGroupModules},

    {"-flisting", kCompilerOptionBool, kOptionListing, false,
     "Write an interleaved source listing (.lst); includes assembly by default",
     kOptionGroupListing},
    {"-flisting-ast", kCompilerOptionBool, kOptionListingAST, false,
     "Include the function AST in the listing", kOptionGroupListing},
    {"-flisting-ir", kCompilerOptionBool, kOptionListingIR, false,
     "Include IR on each basic block in the listing", kOptionGroupListing},
    {"-flisting-lowered", kCompilerOptionBool, kOptionListingLowered, false,
     "Include lowered target IR on each basic block in the listing",
     kOptionGroupListing},
    {"-flisting-asm", kCompilerOptionBool, kOptionListingAsm, false,
     "Include assembly in the listing (implied by -flisting)",
     kOptionGroupListing},
    {"-flisting-file", kCompilerOptionString, kOptionListingFile, false,
     "Listing output path (default: replace source suffix with .lst; - is stdout)",
     kOptionGroupListing, "file"},

    {"-Xfe-print", kCompilerOptionBool, kOptionPrintFrontend, false,
     "Print front end dump", kOptionGroupDeveloper},
    {"-Xbe-print", kCompilerOptionBool, kOptionPrintBackend, false,
     "Print back end dump", kOptionGroupDeveloper},
    {"-Xpp-print", kCompilerOptionBool, kOptionPrintPreprocessor, false,
     "Print preprocessor dump", kOptionGroupDeveloper},
    {"-Xkeep-asm", kCompilerOptionBool, kOptionKeepAsmFile, false,
     "Keep assembly file", kOptionGroupDeveloper},
    {"-Xsave-ir", kCompilerOptionBool, kOptionSaveIR, false,
     "Save IR to .ir file", kOptionGroupDeveloper},
    {"-Xsave-ast", kCompilerOptionBool, kOptionSaveAST, false,
     "Save AST to .ast file", kOptionGroupDeveloper},
    {NULL, 0, 0, false, NULL},
};

bool OptLevel0(void) {
  return !compiler->optimize || compiler->opt_level == 0;
}

bool OptLevel1(void) {
  return compiler->optimize && compiler->opt_level >= 1;
}

bool OptLevel2(void) {
  return compiler->optimize && compiler->opt_level >= 2;
}

bool OptLevel3(void) {
  return compiler->optimize && compiler->opt_level >= 3;
}

bool CompilerTargetSupportsThreads(void) {
  return compiler != NULL && compiler->target_supports_threads;
}

bool CompilerTargetSupportsAtomics(void) {
  return compiler != NULL && compiler->target_supports_atomics;
}

bool CompilerTargetSupportsC11Atomics(void) {
  return compiler != NULL && compiler->target_supports_c11_atomics;
}

bool CompilerTargetSupportsAtomicSize(int size) {
  if (!CompilerTargetSupportsAtomics()) {
    return false;
  }
  return size == 1 || size == 2 || size == 4 ||
         (size == 8 && compiler->target_supports_8_byte_atomics);
}

bool CompilerExceptionsEnabled(void) {
  return compiler != NULL && compiler->exceptions_enabled;
}

// C++20 module import hook, registered by the driver (see SetModuleImportHandler
// in compiler.h for why this indirection exists).
static ModuleImportHandler g_module_import_handler = NULL;
static void* g_module_import_handler_ctx = NULL;
static char g_last_import_error[512];
static const char* g_last_import_error_ptr = NULL;
static void* g_translation_unit_import_state = NULL;
static TranslationUnitImportReleaseFn g_translation_unit_import_release = NULL;

void SetModuleImportHandler(ModuleImportHandler fn, void* ctx) {
  g_module_import_handler = fn;
  g_module_import_handler_ctx = ctx;
}

void CompilerSetImportState(void* state, TranslationUnitImportReleaseFn release) {
  g_translation_unit_import_state = state;
  g_translation_unit_import_release = release;
}

void CompilerSetLastImportError(const char* message) {
  if (message == NULL || message[0] == '\0') {
    g_last_import_error_ptr = NULL;
    g_last_import_error[0] = '\0';
    return;
  }
  snprintf(g_last_import_error, sizeof(g_last_import_error), "%s", message);
  g_last_import_error_ptr = g_last_import_error;
}

const char* CompilerImportLastError(void) {
  return g_last_import_error_ptr;
}

bool CompilerImportModule(const char* module_name) {
  CompilerSetLastImportError(NULL);
  if (g_module_import_handler == NULL) {
    return false;
  }
  bool ok = g_module_import_handler(g_module_import_handler_ctx, module_name);
  return ok;
}

bool CompilerHasModuleImportHandler(void) {
  return g_module_import_handler != NULL;
}

// Add new targets here.
#define kMaxTargetNames 6

enum {
  kTargetSupportsThreads = 1u << 0,
  kTargetSupportsAtomics = 1u << 1,
  // A complete C11 profile includes atomic_llong even when it is not lock-free.
  // AArch64 lacks the required bit-preserving floating-point transfer; pcode
  // and wasm do not yet implement the profile.  ARM32 64-bit integers use
  // LDREXD/STREXD and are covered by kTargetSupports8ByteAtomics.
  kTargetSupportsC11Atomics = 1u << 2,
  kTargetSupports8ByteAtomics = 1u << 3,
};

static struct CompilerTargetDefinition{
  const char* canonical_name;
  const char* names[kMaxTargetNames];
  CompilerTarget* (*factory)(void);
  bool static_linkage_only;
  int default_opt_level;
  unsigned capabilities;
} compiler_targets[] = {
  {"pcode", {"pcode", "p-code"}, NewPCodeTarget, false, 0,
   kTargetSupportsAtomics | kTargetSupports8ByteAtomics},
  {"riscv", {"riscv", "risc-v"}, NewRVTarget, false, 0,
   kTargetSupportsThreads | kTargetSupportsAtomics |
       kTargetSupportsC11Atomics | kTargetSupports8ByteAtomics},
  {"riscv32", {"riscv32", "risc-v32"}, NewRV32Target, false, 0,
   kTargetSupportsThreads | kTargetSupportsAtomics |
       kTargetSupports8ByteAtomics},
  {"esp32", {"esp32", "xtensa-esp32"}, NewXTENSATarget, true, 0,
   kTargetSupportsAtomics},
  {"aarch64", {"aarch64", "armv8"}, NewAARCH64Target, false, 0,
   kTargetSupportsThreads | kTargetSupportsAtomics |
       kTargetSupports8ByteAtomics},
  {"arm", {"arm", "armv7", "armv7-a", "arm32"}, NewARMTarget, false, 0,
   kTargetSupportsThreads | kTargetSupportsAtomics |
       kTargetSupportsC11Atomics | kTargetSupports8ByteAtomics},
  {"x86_64", {"x86_64", "x86-64"}, NewX86_64Target, false, 0,
   kTargetSupportsThreads | kTargetSupportsAtomics |
       kTargetSupportsC11Atomics | kTargetSupports8ByteAtomics},
  {"x86", {"x86", "i386", "i486", "i586", "i686", "x86-32"}, NewX86Target,
   false, 0,
   kTargetSupportsThreads | kTargetSupportsAtomics |
       kTargetSupports8ByteAtomics},
  {"6502", {"6502"}, New6502Target, true, 2, 0},
  {"65c02", {"65c02", "65C02"}, New65c02Target, true, 2, 0},
  {"wasm32", {"wasm32", "wasm"}, NewWasm32Target, true, 0,
   kTargetSupportsAtomics | kTargetSupports8ByteAtomics},
  {"bpf", {"bpf", "bpfel", "ebpf"}, NewBPFTarget, true, 0,
   kTargetSupportsAtomics | kTargetSupports8ByteAtomics},
};

#define kNumTargets (sizeof(compiler_targets) / sizeof(compiler_targets[0]))

static struct CompilerTargetDefinition* FindTarget(String* name) {
  for (size_t i = 0 ; i < kNumTargets; i++) {
    for (size_t j = 0; j < kMaxTargetNames; j++) {
      if (compiler_targets[i].names[j] == NULL) {
        continue;
      }
      if (StringEqual(name, compiler_targets[i].names[j])) {
        return &compiler_targets[i];
      }
    }
  }
  return NULL;
}

void CompilerTargetTripleInit(CompilerTargetTriple* triple) {
  StringInit(&triple->architecture, "");
  StringInit(&triple->vendor, "");
  StringInit(&triple->os_name, "");
  StringInit(&triple->environment, "");
  StringInit(&triple->canonical, "");
  triple->os = kTargetOSNone;
  triple->explicit_triple = false;
}

void CompilerTargetTripleDestruct(CompilerTargetTriple* triple) {
  StringDestruct(&triple->architecture);
  StringDestruct(&triple->vendor);
  StringDestruct(&triple->os_name);
  StringDestruct(&triple->environment);
  StringDestruct(&triple->canonical);
}

static bool SetTargetTripleError(char* error, size_t error_size,
                                 const char* format, const char* value) {
  if (error != NULL && error_size != 0) {
    snprintf(error, error_size, format, value);
  }
  return false;
}

bool CompilerTargetTripleParse(CompilerTargetTriple* triple, const char* value,
                               char* error, size_t error_size) {
  if (value == NULL || value[0] == '\0') {
    return SetTargetTripleError(error, error_size, "empty target '%s'",
                                value == NULL ? "" : value);
  }

  String whole;
  StringInit(&whole, value);
  struct CompilerTargetDefinition* definition = FindTarget(&whole);
  if (definition != NULL) {
    StringSet(&triple->architecture, definition->canonical_name);
    StringSet(&triple->vendor, "unknown");
    StringSet(&triple->os_name, "none");
    StringSet(&triple->environment, "davecc");
    triple->os = kTargetOSNone;
    triple->explicit_triple = false;
    StringClear(&triple->canonical);
    StringPrintf(&triple->canonical, "%s-unknown-none-davecc",
                 definition->canonical_name);
    StringDestruct(&whole);
    return true;
  }
  StringDestruct(&whole);

  const char* first = strchr(value, '-');
  const char* second = first == NULL ? NULL : strchr(first + 1, '-');
  const char* third = second == NULL ? NULL : strchr(second + 1, '-');
  if (first == NULL || second == NULL || third == NULL ||
      strchr(third + 1, '-') != NULL || first == value ||
      second == first + 1 || third == second + 1 || third[1] == '\0') {
    return SetTargetTripleError(
        error, error_size,
        "target '%s' must be an architecture or arch-vendor-os-environment",
        value);
  }

  String architecture;
  StringInitFromSegment(&architecture, value, (size_t)(first - value));
  definition = FindTarget(&architecture);
  StringDestruct(&architecture);
  if (definition == NULL) {
    return SetTargetTripleError(error, error_size,
                                "unknown target architecture in '%s'", value);
  }

  StringSet(&triple->architecture, definition->canonical_name);
  StringClear(&triple->vendor);
  StringAppendSegment(&triple->vendor, first + 1,
                      (size_t)(second - first - 1));
  StringClear(&triple->os_name);
  StringAppendSegment(&triple->os_name, second + 1,
                      (size_t)(third - second - 1));
  StringSet(&triple->environment, third + 1);
  triple->explicit_triple = true;
  if (StringEqual(&triple->os_name, "linux")) {
    triple->os = kTargetOSLinux;
  } else if (StringEqual(&triple->os_name, "darwin") ||
             StringEqual(&triple->os_name, "macos")) {
    triple->os = kTargetOSDarwin;
  } else if (StringEqual(&triple->os_name, "bbc")) {
    triple->os = kTargetOSBBC;
  } else if (StringEqual(&triple->os_name, "daveos")) {
    triple->os = kTargetOSDaveOS;
  } else if (StringEqual(&triple->os_name, "none")) {
    triple->os = kTargetOSNone;
  } else {
    return SetTargetTripleError(error, error_size,
                                "unsupported target OS in '%s'", value);
  }
  if (!StringEqual(&triple->environment, "davecc")) {
    return SetTargetTripleError(error, error_size,
                                "unsupported target environment in '%s'",
                                value);
  }
  if (triple->os == kTargetOSLinux &&
      (strcmp(definition->canonical_name, "pcode") == 0 ||
       strcmp(definition->canonical_name, "6502") == 0 ||
       strcmp(definition->canonical_name, "65c02") == 0)) {
    return SetTargetTripleError(error, error_size,
                                "Linux is not supported by target '%s'", value);
  }
  if (triple->os == kTargetOSDarwin &&
      strcmp(definition->canonical_name, "aarch64") != 0) {
    return SetTargetTripleError(error, error_size,
                                "Darwin is only supported by AArch64 in '%s'",
                                value);
  }
  if (triple->os == kTargetOSBBC &&
      strcmp(definition->canonical_name, "6502") != 0 &&
      strcmp(definition->canonical_name, "65c02") != 0) {
    return SetTargetTripleError(
        error, error_size,
        "BBC paged libc is only supported by 6502 and 65c02 in '%s'", value);
  }
  if (triple->os == kTargetOSDaveOS &&
      strcmp(definition->canonical_name, "aarch64") != 0) {
    return SetTargetTripleError(error, error_size,
                                "DaveOS is only supported by AArch64 in '%s'",
                                value);
  }
  StringClear(&triple->canonical);
  StringPrintf(&triple->canonical, "%s-%s-%s-%s",
               definition->canonical_name, triple->vendor.value,
               triple->os_name.value, triple->environment.value);
  return true;
}

bool CompilerTargetTripleIsLinux(const CompilerTargetTriple* triple) {
  return triple != NULL && triple->os == kTargetOSLinux;
}

bool CompilerTargetTripleIsDarwin(const CompilerTargetTriple* triple) {
  return triple != NULL && triple->os == kTargetOSDarwin;
}

bool CompilerTargetTripleIsBBC(const CompilerTargetTriple* triple) {
  return triple != NULL && triple->os == kTargetOSBBC;
}

bool CompilerTargetTripleIsDaveOS(const CompilerTargetTriple* triple) {
  return triple != NULL && triple->os == kTargetOSDaveOS;
}

static const char* MapHostMachineToArch(const char* machine) {
  if (machine == NULL || machine[0] == '\0') {
    return NULL;
  }
  if (strcmp(machine, "arm64") == 0 || strcmp(machine, "aarch64") == 0) {
    return "aarch64";
  }
  if (strcmp(machine, "x86_64") == 0 || strcmp(machine, "amd64") == 0) {
    return "x86_64";
  }
  if (strcmp(machine, "i386") == 0 || strcmp(machine, "i486") == 0 ||
      strcmp(machine, "i586") == 0 || strcmp(machine, "i686") == 0) {
    return "x86";
  }
  if (strcmp(machine, "riscv64") == 0) {
    return "riscv";
  }
  if (strcmp(machine, "riscv32") == 0) {
    return "riscv32";
  }
  if (strncmp(machine, "arm", 3) == 0) {
    return "arm";
  }
  return NULL;
}

#ifdef __APPLE__
// uname -m is x86_64 under Rosetta; prefer the real hardware arch so host
// tools still select AArch64 Darwin (needed for //:libc_aarch64_darwin).
static bool DarwinHostIsAppleSilicon(void) {
  int arm64 = 0;
  size_t size = sizeof(arm64);
  return sysctlbyname("hw.optional.arm64", &arm64, &size, NULL, 0) == 0 &&
         arm64 != 0;
}
#endif

static const char* HostDefaultFromNames(const char* sysname,
                                        const char* machine) {
  const char* arch = MapHostMachineToArch(machine);
  if (arch == NULL) {
    return NULL;
  }
  bool darwin = sysname != NULL && strcmp(sysname, "Darwin") == 0;
  bool linux = sysname != NULL && strcmp(sysname, "Linux") == 0;
  bool daveos = sysname != NULL && strcmp(sysname, "DaveOS") == 0;
  if (daveos) {
    if (strcmp(arch, "aarch64") == 0) {
      return "aarch64-unknown-daveos-davecc";
    }
    return NULL;
  }
  if (darwin) {
#ifdef __APPLE__
    if (DarwinHostIsAppleSilicon() || strcmp(arch, "aarch64") == 0) {
      return "aarch64-apple-darwin-davecc";
    }
#else
    if (strcmp(arch, "aarch64") == 0) {
      return "aarch64-apple-darwin-davecc";
    }
#endif
    // Intel Macs: bare arch until x86_64 Darwin Mach-O is supported.
    return arch;
  }
  if (linux && (strcmp(arch, "x86_64") == 0 || strcmp(arch, "aarch64") == 0 ||
                strcmp(arch, "arm") == 0 || strcmp(arch, "riscv") == 0 ||
                strcmp(arch, "riscv32") == 0)) {
    if (strcmp(arch, "x86_64") == 0) {
      return "x86_64-unknown-linux-davecc";
    }
    if (strcmp(arch, "aarch64") == 0) {
      return "aarch64-unknown-linux-davecc";
    }
    if (strcmp(arch, "arm") == 0) {
      return "arm-unknown-linux-davecc";
    }
    if (strcmp(arch, "riscv") == 0) {
      return "riscv-unknown-linux-davecc";
    }
    return "riscv32-unknown-linux-davecc";
  }
  return arch;
}

static const char* CompileTimeHostDefaultTarget(void) {
  /* DaveOS also defines __linux__/__aarch64__; prefer the DaveOS triple so a
   * self-hosted guest davecc does not look for aarch64_linux_start.o. */
#if defined(__DAVECC_DAVEOS__) && \
    (defined(__aarch64__) || defined(__arm64__))
  return "aarch64-unknown-daveos-davecc";
#elif defined(__APPLE__) && (defined(__aarch64__) || defined(__arm64__))
  return "aarch64-apple-darwin-davecc";
#elif defined(__linux__) && defined(__x86_64__)
  return "x86_64-unknown-linux-davecc";
#elif defined(__linux__) && defined(__aarch64__)
  return "aarch64-unknown-linux-davecc";
#elif defined(__linux__) && defined(__arm__)
  return "arm-unknown-linux-davecc";
#elif defined(__linux__) && defined(__riscv) && __riscv_xlen == 64
  return "riscv-unknown-linux-davecc";
#elif defined(__linux__) && defined(__riscv) && __riscv_xlen == 32
  return "riscv32-unknown-linux-davecc";
#elif defined(__x86_64__)
  return "x86_64";
#elif defined(__i386__)
  return "x86";
#elif defined(__aarch64__) || defined(__arm64__)
  return "aarch64";
#elif defined(__arm__)
  return "arm";
#elif defined(__riscv) && defined(__riscv_xlen) && __riscv_xlen == 64
  return "riscv";
#elif defined(__riscv) && defined(__riscv_xlen) && __riscv_xlen == 32
  return "riscv32";
#else
  return NULL;
#endif
}

const char* CompilerHostDefaultTarget(void) {
  static const char* cached = NULL;
  static bool resolved = false;
  if (resolved) {
    return cached;
  }
  resolved = true;
  struct utsname host;
  if (uname(&host) == 0) {
    cached = HostDefaultFromNames(host.sysname, host.machine);
  }
  if (cached == NULL) {
    cached = CompileTimeHostDefaultTarget();
  }
  return cached;
}

void DeleteCompilerTarget(CompilerTarget* t){
  StringDestruct(&t->name);
  free(t);
}

// Every name a target answers to, as "canonical (alias, alias)".
static void AppendTargetNames(String* out,
                              struct CompilerTargetDefinition* target) {
  StringAppend(out, target->canonical_name);
  bool first_alias = true;
  for (size_t i = 0; i < kMaxTargetNames; i++) {
    const char* alias = target->names[i];
    if (alias == NULL || strcmp(alias, target->canonical_name) == 0) {
      continue;
    }
    StringAppend(out, first_alias ? " (" : ", ");
    StringAppend(out, alias);
    first_alias = false;
  }
  if (!first_alias) {
    StringAppend(out, ")");
  }
}

void PrintCompilerHelp(CompilerOptionDefinition* driver_options) {
  CompilerOptionDefinition* tables[] = {compiler_options, driver_options};
  PrintOptionTables(tables, driver_options == NULL ? 1 : 2);

  String targets;
  StringInit(&targets, NULL);
  for (size_t i = 0; i < kNumTargets; i++) {
    if (i != 0) {
      StringAppend(&targets, ", ");
    }
    AppendTargetNames(&targets, &compiler_targets[i]);
  }
  printf("\nTargets for -target:\n");
  PrintHelpParagraph(targets.value, 2);
  StringDestruct(&targets);

  for (size_t i = 0; i < kNumTargets; i++) {
    CompilerTarget* t = compiler_targets[i].factory();
    if (t->options != NULL) {
      printf("\nOptions for target '%s':\n", t->name.value);
      PrintOptionList(t->options);
    }
    DeleteCompilerTarget(t);
  }
}

Vector* ParseOptions(int argc, char** argv, Vector* options) {
  // Temporary vector of parts of args.  Values are copied
  // out into other vectors.  Retains ownership of strings.
  Vector strings = {0};
  for (int i = 1; i < argc; i++) {
    // If arg starts with - check for = and split into two.
    char* equals = argv[i][0] != '-' ? NULL : strchr(argv[i], '=');
    if (equals != NULL) {
      CompilerOptionString* str = NewOptionStringWithValue(argv[i], equals - argv[i], equals+1);
      VectorAppend(&strings, str);
    } else {
      // Not an option or no equals.
      VectorAppend(&strings, NewOptionString(argv[i]));
    }
  }

  return ParseOptionSet(compiler_options, &strings, options);
}





// The initializer occupies the storage of the object being initialized, so its
// encoding follows the declared type rather than the type of the expression;
// after a diagnostic the two need not even be in the same family.
static void InitInteger(ASTNode* expr,
                        TypeRecord* type,
                        Initializer* init_out,
                        int offset,
                        Vector* initializers) {
  if (TypeIsInt128(type)) {
    int64_t lo = 0;
    int64_t hi = 0;
    if (!EvaluateInt128Constant(expr, &lo, &hi)) {
      SemanticError(
          expr, "Invalid static initialization; need a constant expression");
      free(init_out);
      return;
    }
    init_out->type = kInitTypeMemory;
    init_out->offset = offset;
    BufferInit(&init_out->value.memory);
    for (size_t i = 0; i < 16; i++) {
      uint64_t word = (uint64_t)(i < 8 ? lo : hi);
      char byte = (char)(word >> ((i % 8) * 8));
      BufferAppend(&init_out->value.memory, &byte, 1);
    }
    VectorAppend(initializers, init_out);
    return;
  }
  int64_t value = 0;
  if (EvaluateIntegerExpression(expr, &value)) {
    if (TypeIsBitInt(type)) {
      switch (type->size) {
        case 1:
          init_out->type = kInitTypeByte;
          init_out->value.byte = (uint8_t)value;
          break;
        case 2:
          init_out->type = kInitTypeHalf;
          init_out->value.half = (uint16_t)value;
          break;
        case 4:
          init_out->type = kInitTypeWord;
          init_out->value.word = (uint32_t)value;
          break;
        case 8:
          init_out->type = kInitTypeLong;
          init_out->value._long = (uint64_t)value;
          break;
        default:
          SemanticError(expr, "Unsupported _BitInt storage size");
          free(init_out);
          return;
      }
    } else if (TypeIsChar16(type)) {
      init_out->type = kInitTypeHalf;
      init_out->value.half = (uint16_t)value;
    } else if (TypeIsChar32(type)) {
      init_out->type = kInitTypeWord;
      init_out->value.word = (uint32_t)value;
    } else if (TypeIsCharFamily(type) || TypeIsBool(type)) {
      init_out->type = kInitTypeByte;
      init_out->value.byte = (uint8_t)value;
    } else if (TypeIsShort(type)) {
      init_out->type = kInitTypeHalf;
      init_out->value.half = (uint16_t)value;
    } else if (TypeIsInt(type)) {
      if (type->size == 2) {
        init_out->type = kInitTypeHalf;
        init_out->value.half = (uint16_t)value;
      } else {
        init_out->type = kInitTypeWord;
        init_out->value.word = (uint32_t)value;
      }
    } else if (TypeIsLong(type)) {
      if (type->size == 4) {
        init_out->type = kInitTypeWord;
        init_out->value.word = (uint32_t)value;
      } else {
        init_out->type = kInitTypeLong;
        init_out->value._long = (uint64_t)value;
      }
    } else if(TypeIsLongLong(type)) {
      init_out->type = kInitTypeLong;
      init_out->value._long = (uint64_t)value;
    } else {
      SemanticError(expr, "Unsupported type for static initialization");
      free(init_out);
      return;
    }
    init_out->offset = offset;
    VectorAppend(initializers, init_out);
  } else {
    SemanticError(
        expr, "Invalid static initialization; need a constant expression");
  }

}

static void InitFloatingPoint(ASTNode* expr,
                              TypeRecord* type,
                              Initializer* init_out,
                              int offset,
                              Vector* initializers) {
  if (TypeUsesLongDoubleRepresentation(type)) {
    FPBits bits;
    if (!EvaluateLongDoubleExpression(expr, &bits)) {
      SemanticError(
          expr, "Invalid static initialization; need a constant expression");
      free(init_out);
      return;
    }
    init_out->type = kInitTypeMemory;
    init_out->offset = offset;
    BufferInit(&init_out->value.memory);
    // Little-endian: the low word first.  Intel 80-bit uses the low ten bytes
    // and the rest of its slot is padding.
    for (size_t i = 0; i < (size_t)type->size; i++) {
      uint64_t word = i < 8 ? bits.lo : bits.hi;
      char byte = i < 16 ? (char)(word >> ((i % 8) * 8)) : 0;
      BufferAppend(&init_out->value.memory, &byte, 1);
    }
    VectorAppend(initializers, init_out);
    return;
  }
  double value = 0;
  if (EvaluateFloatingPointExpression(expr, &value)) {
    if (TypeUsesFloat32Representation(type)) {
      init_out->type = kInitTypeWord;
      float fvalue = (float)value;
      init_out->value.word = *((int32_t*)&fvalue);
    } else if (TypeUsesFloat64Representation(type)) {
      if (type->size == 4) {
        init_out->type = kInitTypeWord;
        float f = value;
        init_out->value.word = *((int32_t*)&f);
      } else {
        init_out->type = kInitTypeLong ;
        init_out->value._long = *((int64_t*)&value);
      }
    } else {
      SemanticError(expr, "Unsupported type for static initialization");
      free(init_out);
      return;
    }
    init_out->offset = offset;
    VectorAppend(initializers, init_out);
  } else {
    SemanticError(
        expr, "Invalid static initialization; need a constant expression");
  }
}

static void InitScalar(ASTNode* expr, ASTNode* subinit, int offset,
                       Vector* initializers);
static ASTNode* InitCompoundLiteral(ASTNode* node);
static bool InitializedStaticAlreadyRegistered(Symbol* symbol);

static int StringLiteralElementSize(ASTNode* expr) {
  if (expr != NULL && TypeIsArray(expr->type) && expr->type->next != NULL) {
    TypeRecordCalculateSize(expr->type->next);
    return expr->type->next->size;
  }
  return expr != NULL && expr->op == AST_OP(string_wide)
             ? compiler->wchar_size
             : 1;
}

// The address of a static object shifted by a byte offset, which is what an
// address constant is: C reaches one by selecting a member, subscripting or
// adding an integer to a pointer, and each of those only moves the offset.
typedef struct {
  Symbol* symbol;
  int64_t addend;
} AddressConstant;

// Size of the object a pointer or array expression addresses, for scaling the
// integer in pointer arithmetic.  Zero when it cannot be determined, which makes
// the caller give up rather than scale by a guess.
static int64_t InitAddressedSize(TypeRecord* type) {
  if (type == NULL || type->next == NULL) {
    return 0;
  }
  TypeRecordCalculateSize(type->next);
  return type->next->size;
}

// Does the symbol live at an address the linker can name?  An object with
// automatic storage does not: it has no address until its frame exists, so
// "&local" and everything reached from it is not an address constant even though
// it is spelled like one.
static bool SymbolHasLinkTimeAddress(Symbol* symbol) {
  if (symbol == NULL) {
    return false;
  }
  if (TypeIsFunction(symbol->type) ||
      StorageIs(symbol->storage, STO(static) | STO(extern)) ||
      CompilerSymbolIsMetaPromotedStatic(symbol)) {
    return true;
  }
  return !symbol->flags.is_block_scope && !symbol->flags.is_argument;
}

// Evaluate expr, whose value is an address, as an address constant.
static bool InitAddressConstant(ASTNode* expr, AddressConstant* out);

static ASTNode* InitStripDesignatorCasts(ASTNode* expr) {
  while (expr != NULL) {
    if (expr->op == AST_OP(cast)) {
      expr = ((CastASTNode*)expr)->expr;
    } else if (expr->op == AST_OP(expr_init)) {
      expr = ((ExpressionInitializerASTNode*)expr)->expr;
    } else {
      break;
    }
  }
  return expr;
}

static Symbol* InitCallCalleeSymbol(ASTNode* call) {
  if (call == NULL || call->op != AST_OP(call)) {
    return NULL;
  }
  ASTNode* callee = InitStripDesignatorCasts(((VectorASTNode*)call)->left);
  while (callee != NULL && callee->op == AST_OP(comma) &&
         ASTNodeGetShape(callee) == kASTShapeBinary) {
    callee = InitStripDesignatorCasts(((BinaryASTNode*)callee)->right);
  }
  if (callee == NULL) {
    return NULL;
  }
  if (callee->op == AST_OP(identifier)) {
    return ((IdentifierASTNode*)callee)->symbol;
  }
  if (callee->op == AST_OP(structmember)) {
    StructMember* member = ((StructMemberASTNode*)callee)->member;
    return member != NULL ? member->symbol : NULL;
  }
  if ((callee->op == AST_OP(dot) || callee->op == AST_OP(arrow)) &&
      ASTNodeGetShape(callee) == kASTShapeBinary) {
    ASTNode* right =
        InitStripDesignatorCasts(((BinaryASTNode*)callee)->right);
    if (right != NULL && right->op == AST_OP(structmember)) {
      StructMember* member = ((StructMemberASTNode*)right)->member;
      return member != NULL ? member->symbol : NULL;
    }
  }
  return NULL;
}

// A function whose body is a single `return <static lvalue>;` designates that
// object.  HotSpot's `&LogTagSetMapping<tags>::tagset()` is this shape:
// `tagset()` returns a reference to the mapping's static `_tagset`.
static bool InitFindUniqueReturnedExpression(ASTNode* node, ASTNode** found) {
  if (node == NULL) {
    return true;
  }
  if (node->op == AST_OP(return)) {
    ASTNode* value = ((CombinedStatementASTNode*)node)->cond;
    if (value == NULL || *found != NULL) {
      return false;
    }
    *found = value;
    return true;
  }
  if (node->op == AST_OP(compound)) {
    CompoundStatementASTNode* compound = (CompoundStatementASTNode*)node;
    if (compound->statements == NULL) {
      return true;
    }
    for (size_t i = 0; i < compound->statements->length; i++) {
      if (!InitFindUniqueReturnedExpression(compound->statements->value.p[i],
                                            found)) {
        return false;
      }
    }
    return true;
  }
  if (node->op == AST_OP(label)) {
    return InitFindUniqueReturnedExpression(((LabelASTNode*)node)->stmt, found);
  }
  return false;
}

static bool InitDesignatedObject(ASTNode* expr, AddressConstant* out);

static bool InitReferenceCallDesignatedObject(ASTNode* call,
                                              AddressConstant* out) {
  Symbol* callee = InitCallCalleeSymbol(call);
  if (callee == NULL || callee->type == NULL || !TypeIsFunction(callee->type) ||
      callee->type->next == NULL || !TypeIsReference(callee->type->next)) {
    return false;
  }
  TypeEnsureTemplateMemberFunctionDefinition(&compiler->syntax, callee);
  ASTNode* body = callee->type->info.function.body;
  ASTNode* returned = NULL;
  if (body == NULL || !InitFindUniqueReturnedExpression(body, &returned) ||
      returned == NULL) {
    return false;
  }
  return InitDesignatedObject(returned, out);
}

// Inlining turns `return obj;` of a reference-returning function into
// `ret = &obj`.  Resolve every assignment to the inline result temporary.
static bool InitCollectInlineReferenceReturn(ASTNode* node, Symbol* ret_sym,
                                             AddressConstant* out,
                                             bool* found) {
  if (node == NULL) {
    return true;
  }
  if (node->op == AST_OP(compound)) {
    CompoundStatementASTNode* compound = (CompoundStatementASTNode*)node;
    if (compound->statements == NULL) {
      return true;
    }
    for (size_t i = 0; i < compound->statements->length; i++) {
      if (!InitCollectInlineReferenceReturn(compound->statements->value.p[i],
                                            ret_sym, out, found)) {
        return false;
      }
    }
    return true;
  }
  if (node->op == AST_OP(label)) {
    return InitCollectInlineReferenceReturn(((LabelASTNode*)node)->stmt, ret_sym,
                                            out, found);
  }
  if (node->op == AST_OP(goto) || node->op == AST_OP(vardecl) ||
      node->op == AST_OP(decl_list)) {
    return true;
  }
  ASTNode* expr = node;
  if (node->op == AST_OP(expr)) {
    expr = ((ExpressionStatementASTNode*)node)->expr;
  }
  expr = InitStripDesignatorCasts(expr);
  if (expr != NULL && expr->op == AST_OP(assign) &&
      ASTNodeGetShape(expr) == kASTShapeBinary) {
    BinaryASTNode* assign = (BinaryASTNode*)expr;
    ASTNode* left = InitStripDesignatorCasts(assign->left);
    if (left != NULL && left->op == AST_OP(identifier) &&
        ((IdentifierASTNode*)left)->symbol == ret_sym) {
      AddressConstant address;
      ASTNode* right = InitStripDesignatorCasts(assign->right);
      bool ok = false;
      if (right != NULL && right->op == AST_OP(address) &&
          ASTNodeGetShape(right) == kASTShapeUnary) {
        ok = InitDesignatedObject(((UnaryASTNode*)right)->sub, &address);
      } else {
        ok = InitAddressConstant(right, &address);
      }
      if (!ok) {
        return false;
      }
      if (*found && (out->symbol != address.symbol ||
                     out->addend != address.addend)) {
        return false;
      }
      *out = address;
      *found = true;
      return true;
    }
  }
  // Argument copies and other inlined statements do not name the result.
  // Control flow means the designated object is not unique at compile time.
  return node->op == AST_OP(expr) || node->op == AST_OP(assign);
}

static bool InitInlineCallDesignatedObject(ASTNode* expr, AddressConstant* out) {
  InlineCallASTNode* call = (InlineCallASTNode*)expr;
  if (call->ret_value == NULL || call->ret_value->op != AST_OP(identifier) ||
      expr->value_category != kValueCategoryLvalue) {
    return false;
  }
  Symbol* ret_sym = ((IdentifierASTNode*)call->ret_value)->symbol;
  bool found = false;
  AddressConstant address = {0};
  if (ret_sym == NULL ||
      !InitCollectInlineReferenceReturn(call->inlined, ret_sym, &address,
                                        &found) ||
      !found) {
    return false;
  }
  *out = address;
  return true;
}

// Evaluate the object expr designates, for an expr that is an lvalue rather than
// a value: the operand of '&', or the base of a member selection.
static bool InitDesignatedObject(ASTNode* expr, AddressConstant* out) {
  if (expr == NULL) {
    return false;
  }
  expr = InitStripDesignatorCasts(expr);
  if (expr == NULL) {
    return false;
  }
  switch (expr->op) {
    case AST_OP(call):
      return InitReferenceCallDesignatedObject(expr, out);
    case AST_OP(inline_call):
      return InitInlineCallDesignatedObject(expr, out);
    case AST_OP(identifier): {
      Symbol* symbol = ((IdentifierASTNode*)expr)->symbol;
      if (!SymbolHasLinkTimeAddress(symbol)) {
        return false;
      }
      out->symbol = symbol;
      out->addend = 0;
      return true;
    }
    case AST_OP(structmember): {
      // A static data member or a member function stands for a symbol of its
      // own rather than a place inside an enclosing object.
      StructMember* member = ((StructMemberASTNode*)expr)->member;
      if (member == NULL || member->symbol == NULL ||
          !(member->is_static || member->is_member_function)) {
        return false;
      }
      out->symbol = member->symbol;
      out->addend = 0;
      return true;
    }
    case AST_OP(dot):
    case AST_OP(arrow): {
      if (ASTNodeGetShape(expr) != kASTShapeBinary) {
        return false;
      }
      BinaryASTNode* access = (BinaryASTNode*)expr;
      if (access->right == NULL ||
          access->right->op != AST_OP(structmember)) {
        return false;
      }
      StructMemberASTNode* member = (StructMemberASTNode*)access->right;
      if (member->member != NULL && member->member->is_bit_field) {
        // A bitfield has no address of its own.
        return false;
      }
      // The left of a '.' designates an object; the left of a '->' is a pointer
      // value, so it is an address constant in its own right.
      bool ok = expr->op == AST_OP(dot)
                    ? InitDesignatedObject(access->left, out)
                    : InitAddressConstant(access->left, out);
      if (!ok) {
        return false;
      }
      out->addend += member->byte_offset;
      return true;
    }
    case AST_OP(subscript): {
      if (ASTNodeGetShape(expr) != kASTShapeBinary) {
        return false;
      }
      BinaryASTNode* subscript = (BinaryASTNode*)expr;
      int64_t index;
      if (subscript->left == NULL ||
          !EvaluateIntegerExpression(subscript->right, &index)) {
        return false;
      }
      int64_t element_size = InitAddressedSize(subscript->left->type);
      if (element_size == 0 ||
          index < INT32_MIN / element_size || index > INT32_MAX / element_size) {
        // An offset that does not fit an address is either a bad subscript or an
        // overflow in the multiplication below.
        return false;
      }
      // Subscripting an array designates a place inside it; subscripting a
      // pointer starts from the address that pointer holds.
      bool ok = TypeIsArray(subscript->left->type)
                    ? InitDesignatedObject(subscript->left, out)
                    : InitAddressConstant(subscript->left, out);
      if (!ok) {
        return false;
      }
      out->addend += index * element_size;
      return true;
    }
    case AST_OP(contents):
      // *p designates whatever p addresses.
      if (ASTNodeGetShape(expr) != kASTShapeUnary) {
        return false;
      }
      return InitAddressConstant(((UnaryASTNode*)expr)->sub, out);
    default:
      return false;
  }
}

static bool InitAddressConstant(ASTNode* expr, AddressConstant* out) {
  if (expr == NULL) {
    return false;
  }
  switch (expr->op) {
    case AST_OP(cast):
      // A cast between pointer types keeps the address; one that converts to or
      // from something else is not an address constant we can encode.
      if (!TypeIsPointer(expr->type) && !TypeIsArray(expr->type)) {
        return false;
      }
      return InitAddressConstant(((CastASTNode*)expr)->expr, out);
    case AST_OP(address):
      if (ASTNodeGetShape(expr) != kASTShapeUnary) {
        return false;
      }
      return InitDesignatedObject(((UnaryASTNode*)expr)->sub, out);
    case AST_OP(label_address): {
      LabelAddressASTNode* la = (LabelAddressASTNode*)expr;
      if (la->label == NULL) {
        return false;
      }
      LabelASTNode* lbl = (LabelASTNode*)la->label;
      if (lbl->address_symbol == NULL) {
        return false;
      }
      out->symbol = lbl->address_symbol;
      out->addend = 0;
      return true;
    }
    case AST_OP(identifier):
      // An array or function name used as a value is the address of the object
      // itself.
      return InitDesignatedObject(expr, out);
    case AST_OP(structmember):
      return InitDesignatedObject(expr, out);
    case AST_OP(dot):
    case AST_OP(arrow):
    case AST_OP(subscript):
      // A member or sub-element of array type decays to its own address.
      if (TypeIsArray(expr->type)) {
        return InitDesignatedObject(expr, out);
      }
      return false;
    case AST_OP(plus):
    case AST_OP(minus): {
      if (ASTNodeGetShape(expr) != kASTShapeBinary) {
        return false;
      }
      BinaryASTNode* arithmetic = (BinaryASTNode*)expr;
      ASTNode* base = arithmetic->left;
      ASTNode* count = arithmetic->right;
      if (base == NULL || count == NULL) {
        return false;
      }
      if (!TypeIsPointer(base->type) && !TypeIsArray(base->type)) {
        // "n + p" is the same address as "p + n", but subtracting from an
        // integer is not an address at all.
        if (expr->op == AST_OP(minus)) {
          return false;
        }
        ASTNode* swap = base;
        base = count;
        count = swap;
      }
      // Semantic analysis has already multiplied the operand by the size of the
      // pointed-to type (see AnalyzePlusOperator), so it is a count of bytes and
      // is added as it stands.
      int64_t byte_offset;
      if (!EvaluateIntegerExpression(count, &byte_offset) ||
          byte_offset < INT32_MIN || byte_offset > INT32_MAX ||
          !InitAddressConstant(base, out)) {
        return false;
      }
      out->addend +=
          expr->op == AST_OP(minus) ? -byte_offset : byte_offset;
      return true;
    }
    default:
      return false;
  }
}

static void InitPointer(ASTNode* expr,
                        ASTNode* subinit,
                        Initializer* init_out,
                        int offset,
                        Vector* initializers) {
  if (expr->op == AST_OP(string) || expr->op == AST_OP(string_wide)) {
    // String literal.
    ConstantASTNode* string_node = (ConstantASTNode*)expr;
    int literal_id = CompilerAddStringLiteral(
        string_node->value.string, StringLiteralElementSize(expr));
    init_out->type = kInitTypeString;
    init_out->value.literal_id = literal_id;
    init_out->offset = offset;
    VectorAppend(initializers, init_out);
    return;
  }
  if (expr->op == AST_OP(number)) {
    // A null pointer constant is represented by an integer-valued AST node,
    // including the dedicated std::nullptr_t node.  Encode it using the
    // destination pointer width rather than the source expression's type.
    int64_t value = 0;
    TypeRecordCalculateSize(subinit->type);
    bool is_nullptr = TypeIsNullPointer(expr->type);
    bool is_zero_literal =
        ((ConstantASTNode*)expr)->value.ivalue == 0;
    // A null pointer constant is the usual case.  An integer constant such as
    // `reinterpret_cast<T*>(1)` is also a valid absolute address (a sentinel).
    if (!is_nullptr && !is_zero_literal &&
        !EvaluateIntegerExpression(expr, &value)) {
      SemanticError(expr,
                    "Invalid static pointer initialization; expected null");
      free(init_out);
      return;
    }
    if (is_nullptr || is_zero_literal) {
      value = 0;
    }
    if (subinit->type->size == 2) {
      init_out->type = kInitTypeHalf;
      init_out->value.half = (uint16_t)value;
    } else if (subinit->type->size == 4) {
      init_out->type = kInitTypeWord;
      init_out->value.word = (uint32_t)value;
    } else {
      init_out->type = kInitTypeLong;
      init_out->value._long = (uint64_t)value;
    }
    init_out->offset = offset;
    VectorAppend(initializers, init_out);
    return;
  }
  AddressConstant address;
  if (InitAddressConstant(expr, &address)) {
    init_out->type = kInitTypeSymbol;
    init_out->value.symbol = address.symbol;
    init_out->symbol_addend = address.addend;
    init_out->offset = offset;
    VectorAppend(initializers, init_out);
    return;
  }

  ASTNode* var_node;
  if (expr->op == AST_OP(address)) {
    UnaryASTNode* addr_node = (UnaryASTNode*)expr;
    var_node = addr_node->sub;
  } else {
    var_node = expr;
  }

  // A cast of something that is not an address, such as an integer used as a
  // pointer.
  if (var_node->op == AST_OP(cast)) {
    CastASTNode* c = (CastASTNode*)var_node;
    InitScalar(c->expr, subinit, offset, initializers);
    return;
  }
  if (var_node->op == AST_OP(compound_literal)) {
    // &(foo){..}
    // The CompoundLiteralASTNode contains a symbol.  We take its address.
    InitCompoundLiteral(var_node);

    CompoundLiteralASTNode* c = (CompoundLiteralASTNode*)var_node;
    IdentifierASTNode* id_node = (IdentifierASTNode*)c->sym;
    init_out->type = kInitTypeSymbol;
    init_out->value.symbol = id_node->symbol;
    init_out->offset = offset;
    VectorAppend(initializers, init_out);
    return;
  }
  SemanticError(var_node,
                "Illegal static initializer: need address of variable");
}

static void InitScalar(ASTNode* expr, ASTNode* subinit, int offset,
                       Vector* initializers) {
  TypeRecordCalculateSize(expr->type);
  Initializer* init_out = calloc(1, sizeof(Initializer));
  TypeRecord* type = subinit->type;
  TypeRecordCalculateSize(type);
  if (TypeIsReference(type)) {
    // A reference is stored as the address of the object it designates.
    AddressConstant address;
    if (!InitDesignatedObject(expr, &address)) {
      free(init_out);
      SemanticError(subinit, "Invalid static initialization");
      return;
    }
    init_out->type = kInitTypeSymbol;
    init_out->value.symbol = address.symbol;
    init_out->symbol_addend = address.addend;
    init_out->offset = offset;
    VectorAppend(initializers, init_out);
  } else if (TypeIsIntegral(type)) {
    InitInteger(expr, type, init_out, offset, initializers);
  } else if (TypeIsFloatingPoint(type)) {
    InitFloatingPoint(expr, type, init_out, offset, initializers);
#if 0
    
  } else if (TypeIsArray(type)) {
    if (expr->op == AST_OP(identifier)) {
      // Initialization with an exising identifier.
      IdentifierASTNode* id_node = (IdentifierASTNode*)expr;
      init_out->type = kInitTypeSymbol;
      init_out->value.symbol = id_node->symbol;
      init_out->offset = offset;
      VectorAppend(initializers, init_out);
    } else if (expr->op == AST_OP(string) || expr->op == AST_OP(string_wide)) {
      // String literal.
      ConstantASTNode* string_node = (ConstantASTNode*)expr;
      int literal_id = CompilerAddStringLiteral(
          string_node->value.string, StringLiteralElementSize(expr));
      init_out->type = kInitTypeString;
      init_out->value.literal_id = literal_id;
      init_out->offset = offset;
      VectorAppend(initializers, init_out);
    } else {
      SemanticError(subinit, "Invalid static initialization");
    }
#endif
  } else if (TypeIsStructOrUnion(subinit->type)) {
    SemanticError(subinit, "Cannot initialize a static struct/union here");
  } else if (TypeIsFunction(type)) {
    // Functions can be used to initialize a function pointer.
    if (TypeIsFunctionPointer(subinit->type)) {
      init_out->type = kInitTypeSymbol;
      init_out->value.symbol = expr->type->info.function.symbol;
      init_out->offset = offset;
      VectorAppend(initializers, init_out);
    } else {
      SemanticError(subinit, "Invalid use of function in initialization");
    }
  } else if (TypeIsPointer(type) || TypeIsNullPointer(type)) {
    // Pointers can be initialized to the address of an existing static
    // variable of the same type.  A `std::nullptr_t` object is a null pointer.
    InitPointer(expr, subinit, init_out, offset, initializers);
  } else if (TypeIsMemberPointer(subinit->type)) {
    MemberPointerValue pm_value;
    if (expr->op == AST_OP(member_ptr)) {
      UnaryASTNode* unary = (UnaryASTNode*)expr;
      if (unary->sub != NULL && unary->sub->op == AST_OP(structmember)) {
        StructMember* member = ((StructMemberASTNode*)unary->sub)->member;
        Struct* class_info = TypeMemberPointerClass(subinit->type);
        if (member != NULL && class_info != NULL &&
            MemberPointerEncodeFromMember(member, class_info, &pm_value)) {
          free(init_out);
          MemberPointerEmitStaticInitializers(subinit->type, &pm_value, offset,
                                              initializers);
          return;
        }
      }
    }
    if (MemberPointerTryEvaluateConstant(expr, subinit->type, &pm_value)) {
      free(init_out);
      MemberPointerEmitStaticInitializers(subinit->type, &pm_value, offset,
                                          initializers);
      return;
    }
    SemanticError(subinit, "Invalid static pointer-to-member initialization");
  } else {
    SemanticError(subinit, "Invalid static initialization");
  }
}

static void InitArray(ASTNode* expr, TypeRecord* dest_type, int offset,
                      Vector* initializers) {
  // The destination array size is authoritative.  A string literal's own type
  // includes the terminating NUL, and TypeRecordCalculateSize would restore
  // that length after semantic analysis narrowed the literal to an exact-fit
  // array (`char a[3] = "abc"`).  Emitting the NUL would extend the object
  // past its declared size and overwrite the next static member.
  if (dest_type == NULL) {
    dest_type = expr->type;
  }
  TypeRecordCalculateSize(dest_type);
  Initializer* init_out = calloc(1, sizeof(Initializer));
  ConstantASTNode* string_node = (ConstantASTNode*)expr;
  init_out->type = kInitTypeMemory;
  init_out->offset = offset;
  BufferInit(&init_out->value.memory);
  size_t memory_size = (size_t)dest_type->size;
  size_t length;
  if (TypeIsInt(expr->type)) {
    // Wide string literal, string length includes 0 at end.
    length = string_node->value.string->length;
  } else {
    // String literal, string length doesn't include \0.
    length = string_node->value.string->length + 1;
  }
  if (length > memory_size) {
    length = memory_size;
  }
  BufferAppend(&init_out->value.memory, string_node->value.string->value,
               length);
  memory_size -= length;
  if (memory_size > 0) {
    // Add padding.
    BufferAddSpace(&init_out->value.memory, memory_size);
  }

  VectorAppend(initializers, init_out);
}

static void ExpandBracedInitializer(BracedInitializerASTNode* init,
                                    int dest_offset, Vector* initializers);

// Bit-fields share a storage unit, so their values are merged into the one
// integer initializer at that unit's offset.
static void InitBitField(ASTNode* expr, StructMember* member, int offset,
                         Vector* initializers) {
  int64_t value = 0;
  if (!EvaluateIntegerExpression(expr, &value)) {
    SemanticError(
        expr, "Invalid static initialization; need a constant expression");
    return;
  }
  int size = member->symbol->type->size;
  InitializerType kind;
  switch (size) {
    case 1:
      kind = kInitTypeByte;
      break;
    case 2:
      kind = kInitTypeHalf;
      break;
    case 4:
      kind = kInitTypeWord;
      break;
    case 8:
      kind = kInitTypeLong;
      break;
    default:
      SemanticError(expr, "Unsupported bit-field storage size");
      return;
  }
  Initializer* unit = NULL;
  for (size_t i = initializers->length; i > 0; i--) {
    Initializer* candidate = initializers->value.p[i - 1];
    if (candidate->offset == offset && candidate->type == kind) {
      unit = candidate;
      break;
    }
  }
  if (unit == NULL) {
    unit = calloc(1, sizeof(Initializer));
    unit->type = kind;
    unit->offset = offset;
    VectorAppend(initializers, unit);
  }
  uint64_t word;
  switch (kind) {
    case kInitTypeByte:
      word = unit->value.byte;
      break;
    case kInitTypeHalf:
      word = unit->value.half;
      break;
    case kInitTypeWord:
      word = unit->value.word;
      break;
    default:
      word = unit->value._long;
      break;
  }
  uint64_t field_mask = member->bit_size >= 64
                            ? ~UINT64_C(0)
                            : (UINT64_C(1) << member->bit_size) - 1;
  uint64_t mask = field_mask << member->bit_offset;
  word = (word & ~mask) | (((uint64_t)value << member->bit_offset) & mask);
  switch (kind) {
    case kInitTypeByte:
      unit->value.byte = (uint8_t)word;
      break;
    case kInitTypeHalf:
      unit->value.half = (uint16_t)word;
      break;
    case kInitTypeWord:
      unit->value.word = (uint32_t)word;
      break;
    default:
      unit->value._long = word;
      break;
  }
}

// Returns the alignment to use for a variable, honoring an explicit
// __attribute__((aligned(N))) override that raises the natural alignment.
static int SymbolEffectiveAlignment(Symbol* sym) {
  if (sym == NULL || sym->type == NULL) {
    return 1;
  }
  int natural = TypeRecordAlignment(sym->type);
  return SymbolAlignment(sym) > natural ? SymbolAlignment(sym) : natural;
}

static ASTNode* InitCompoundLiteral(ASTNode* node) {
  CompoundLiteralASTNode* lit = (CompoundLiteralASTNode*)node;
  IdentifierASTNode* sym_node = (IdentifierASTNode*)lit->sym;
  if (sym_node != NULL && sym_node->symbol != NULL &&
      InitializedStaticAlreadyRegistered(sym_node->symbol)) {
    return lit->initializer;
  }
  if (lit->initializer == NULL || lit->initializer->op != AST_OP(braced_init)) {
    return lit->initializer;
  }

  InitializedStaticVariable* var = malloc(sizeof(InitializedStaticVariable));
  var->symbol = sym_node->symbol;
  var->is_global = !StorageIs(sym_node->symbol->storage, STO(static));
  var->is_weak = SymbolHasWeakBinding(sym_node->symbol);
  VectorInit(&var->initializers);
  var->size = sym_node->symbol->type->size;
  var->is_tls = StorageIs(sym_node->symbol->storage, STO(thread));
  var->is_local = sym_node->symbol->flags.is_local;
  var->alignment = SymbolEffectiveAlignment(sym_node->symbol);
  ExpandBracedInitializer((BracedInitializerASTNode*)lit->initializer, 0,
                          &var->initializers);
  VectorAppend(&compiler->initialized_static_variables, var);
  return lit->initializer;
}

// Expand a braced initializer into the vector given.
// The initializer has been simplified into a braced initializer
// containing only designated initializers.
static void ExpandBracedInitializer(BracedInitializerASTNode* init,
                                    int dest_offset, Vector* initializers) {
  for (size_t i = 0; i < init->initializers->length; i++) {
    ASTNode* subinit = (ASTNode*)init->initializers->value.p[i];
    assert(subinit->op == AST_OP(designated_init));

    DesignatedInitializerASTNode* designated_init =
        (DesignatedInitializerASTNode*)subinit;
    int offset = dest_offset;
    if (designated_init->designators != NULL) {
      // We have designators.  Need to build up an offset from the
      // designators.
      for (size_t i = 0; i < designated_init->designators->length; i++) {
        Designator* d = (Designator*)designated_init->designators->value.p[i];
        switch (d->designator_type) {
          case kDesignatorArray:
            // Array index.  Add index * size of lower dimensions to offset.
            offset += d->value.array_index * d->type->size;
            break;
          case kDesignatorStruct:
            offset += d->value.struct_member->byte_offset;
            break;
          case kDesignatorBase:
            offset += d->value.base != NULL
                          ? d->value.base->byte_offset
                          : d->base_byte_offset;
            break;
        }
      }
    }
    StructMember* bitfield = NULL;
    if (designated_init->designators != NULL &&
        designated_init->designators->length > 0) {
      Designator* last =
          designated_init->designators
              ->value.p[designated_init->designators->length - 1];
      if (last->designator_type == kDesignatorStruct &&
          last->value.struct_member != NULL &&
          last->value.struct_member->is_bit_field &&
          last->value.struct_member->bit_size > 0 &&
          last->value.struct_member->symbol != NULL &&
          last->value.struct_member->symbol->type != NULL) {
        bitfield = last->value.struct_member;
      }
    }
    if (bitfield != NULL) {
      InitBitField(designated_init->init, bitfield, offset, initializers);
    } else if (designated_init->init->op == AST_OP(compound_literal) &&
               !(TypeIsPointer(designated_init->base.type) &&
                 TypeIsArray(designated_init->init->type))) {
      // The literal fills this aggregate or scalar slot. A pointer initialized
      // from an array literal is the array's address, handled by InitScalar.
      ASTNode* initval = InitCompoundLiteral(designated_init->init);
      ExpandBracedInitializer((BracedInitializerASTNode*)initval, offset, initializers);
    } else if (TypeIsArray(designated_init->base.type)) {
      InitArray(designated_init->init, designated_init->base.type, offset,
                initializers);
    } else {
      // Whole struct is not possible at static level since they
      // are not compile-time constants.
      InitScalar(designated_init->init, subinit, offset, initializers);
    }
  }
}

static void AssignScalarValueToConst(Symbol* symbol, BracedInitializerASTNode* init) {
  TypeRecord* type = symbol->type;
  if (!TypeIsIntegral(type) && !TypeIsFloatingPoint(type) &&
      !TypeIsPointer(type) && !TypeIsEnum(type) &&
      !TypeIsMemberPointer(type)) {
    return;
  }
  if ((GetQualifiers(type) & kQualConst) == 0) {
    return;
  }
  // Semantic analysis may already have recorded a value that integer
  // evaluation cannot reproduce, such as a pointer's target symbol.
  if (symbol->flags.value_set) {
    return;
  }
  // Take first element of braced initializer and assign it to the value of
  // the symbol.
  if (init->initializers->length != 1) {
    return;
  }
  ASTNode* subinit = (ASTNode*)init->initializers->value.p[0];
  assert(subinit->op == AST_OP(designated_init));

  DesignatedInitializerASTNode* designated_init =
      (DesignatedInitializerASTNode*)subinit;
  if (TypeIsFloatingPoint(type)) {
    symbol->flags.value_set = EvaluateFloatingPointExpression(designated_init->init, &symbol->value.fvalue);
  } else {
    symbol->flags.value_set = EvaluateIntegerExpression(designated_init->init, &symbol->value.ivalue);
  }
}

// Gives an entity that is local to this translation unit (see
// SymbolIsTranslationUnitLocal) internal linkage before it is emitted, so its
// definition and every reference to it bind locally.
static void GiveTranslationUnitLocalLinkage(Symbol* symbol) {
  SymbolGiveTranslationUnitLocalLinkage(symbol);
}

static void AddStaticVariableImage(Symbol* symbol, ASTNode* init) {
  InitializedStaticVariable* var = malloc(sizeof(InitializedStaticVariable));
  var->symbol = symbol;
  var->is_global = !StorageIs(symbol->storage, STO(static));
  var->is_weak = SymbolHasWeakBinding(symbol);
  VectorInit(&var->initializers);
  var->size = symbol->type->size;
  var->is_tls = StorageIs(symbol->storage, STO(thread));
  var->is_local = symbol->flags.is_local;
  var->alignment = SymbolEffectiveAlignment(symbol);
  ExpandBracedInitializer((BracedInitializerASTNode*)init, 0,
                          &var->initializers);
  VectorAppend(&compiler->initialized_static_variables, var);
}

static void AddInitializedStaticVariable(VariableDeclarationASTNode* decl,
                                         ASTNode* init) {
  AddStaticVariableImage(decl->symbol, init);
  AssignScalarValueToConst(decl->symbol, (BracedInitializerASTNode*)init);
}

// Static storage that is not constant-initialized starts out zero-initialized,
// and any dynamic initialization runs over it.  Where that zero value is not
// all-zero bits, emit it as data instead of BSS.  Returns false if BSS will do.
static bool AddStaticZeroImage(Symbol* symbol) {
  ASTNode* image = CXXStaticZeroImage(symbol->type, symbol->location);
  if (image == NULL) {
    return false;
  }
  AddStaticVariableImage(symbol, image);
  return true;
}

static bool InitializedStaticAlreadyRegistered(Symbol* symbol) {
  if (symbol == NULL) {
    return false;
  }
  for (size_t i = 0; i < compiler->initialized_static_variables.length; i++) {
    InitializedStaticVariable* existing =
        compiler->initialized_static_variables.value.p[i];
    if (existing != NULL && existing->symbol == symbol) {
      return true;
    }
  }
  return false;
}

static ASTNode* CompilerRegisterConstexprStatic(Symbol* symbol,
                                                 ASTNode* initializer,
                                                 bool claim_symbol) {
  if (compiler == NULL || symbol == NULL || initializer == NULL) {
    return NULL;
  }
  if (InitializedStaticAlreadyRegistered(symbol)) {
    return initializer;
  }
  if (claim_symbol) {
    SyntaxAddSymbol(&compiler->syntax, symbol);
  }
  ASTNode* init = initializer;
  if (init->op == AST_OP(init)) {
    init = ((BinaryASTNode*)init)->right;
  }
  if (init != NULL && init->op == AST_OP(expr_init)) {
    init = ((ExpressionInitializerASTNode*)init)->expr;
  }
  bool cxx_core_constant =
      CompilerIsCXX() &&
      (symbol->flags.is_constexpr || symbol->flags.is_constinit);
  if (cxx_core_constant) {
    compiler->cxx_core_constant_depth++;
  }
  ASTNode* simplified = AnalyzeInitializer(symbol->type, init, true);
  if (cxx_core_constant) {
    compiler->cxx_core_constant_depth--;
  }
  if (simplified == NULL || simplified->op != AST_OP(braced_init)) {
    return NULL;
  }
  GiveTranslationUnitLocalLinkage(symbol);
  InitializedStaticVariable* var = malloc(sizeof(InitializedStaticVariable));
  var->symbol = symbol;
  var->is_global = !StorageIs(symbol->storage, STO(static));
  var->is_weak = SymbolHasWeakBinding(symbol);
  VectorInit(&var->initializers);
  var->size = symbol->type->size;
  var->is_tls = StorageIs(symbol->storage, STO(thread));
  var->is_local = symbol->flags.is_local;
  var->alignment = SymbolEffectiveAlignment(symbol);
  ExpandBracedInitializer((BracedInitializerASTNode*)simplified, 0,
                          &var->initializers);
  VectorAppend(&compiler->initialized_static_variables, var);
  AssignScalarValueToConst(symbol, (BracedInitializerASTNode*)simplified);
  CompilerMarkVariableReferenced(symbol);
  return simplified;
}

ASTNode* CompilerRegisterStaticObject(Symbol* symbol, ASTNode* initializer) {
  // The compound-literal symbol is already in the syntax symbol list.
  return CompilerRegisterConstexprStatic(symbol, initializer, false);
}

void CompilerRegisterMetaPromotedStatic(Symbol* symbol, ASTNode* initializer) {
  if (symbol != NULL && !SymbolHasAttribute(symbol, "meta_promoted_static")) {
    SymbolAddAttribute(symbol, NewAttribute("meta_promoted_static"));
  }
  CompilerRegisterConstexprStatic(symbol, initializer, true);
}

void CompilerRegisterTemplateParameterObject(Symbol* symbol,
                                             ASTNode* initializer) {
  CompilerRegisterConstexprStatic(symbol, initializer, true);
}

bool CompilerSymbolIsMetaPromotedStatic(Symbol* symbol) {
  return symbol != NULL && SymbolHasAttribute(symbol, "meta_promoted_static");
}

bool CompilerSymbolIsMetaPromotedString(Symbol* symbol) {
  if (!CompilerSymbolIsMetaPromotedStatic(symbol)) {
    return false;
  }
  for (size_t i = 0; i < compiler->meta_promoted_statics.length; i++) {
    MetaPromotedStaticEntry* entry = compiler->meta_promoted_statics.value.p[i];
    if (entry != NULL && entry->symbol == symbol && entry->key.value != NULL &&
        strncmp(entry->key.value, "str:", 4) == 0) {
      return true;
    }
  }
  return false;
}

Symbol* CompilerMetaPromotedPointerTarget(Symbol* pointer_symbol) {
  if (pointer_symbol == NULL || pointer_symbol->type == NULL ||
      !TypeIsPointer(pointer_symbol->type) || pointer_symbol->value.other == NULL ||
      (!pointer_symbol->flags.value_set &&
       !pointer_symbol->flags.is_constexpr &&
       !pointer_symbol->flags.is_constinit)) {
    return NULL;
  }
  Symbol* target = (Symbol*)pointer_symbol->value.other;
  return CompilerSymbolIsMetaPromotedStatic(target) ? target : NULL;
}

Symbol* CompilerConstantFunctionPointerTarget(Symbol* pointer_symbol) {
  if (pointer_symbol == NULL || pointer_symbol->type == NULL ||
      !TypeIsPointer(pointer_symbol->type) || pointer_symbol->value.other == NULL ||
      (!pointer_symbol->flags.value_set &&
       !pointer_symbol->flags.is_constexpr &&
       !pointer_symbol->flags.is_constinit)) {
    return NULL;
  }
  Symbol* target = (Symbol*)pointer_symbol->value.other;
  return target->type != NULL && TypeIsFunction(target->type) ? target : NULL;
}

bool ConstexprEnsureMetaPromotedStaticObject(Symbol* promoted) {
  if (!CompilerSymbolIsMetaPromotedStatic(promoted)) {
    return false;
  }
  if (promoted->flags.value_set && promoted->value.other != NULL &&
      !TypeIsPointer(promoted->type)) {
    return true;
  }
  if (SymbolExtraOf(promoted)->constexpr_initializer == NULL) {
    return false;
  }
  return ConstexprEvaluateObjectConstantForSymbol(
      promoted, SymbolExtraOf(promoted)->constexpr_initializer);
}

void InitializerDelete(Initializer* init) {
  if (init->type == kInitTypeMemory) {
    BufferDestruct(&init->value.memory);
  }
  free(init);
}

Initializer* NewSymbolInitializer(int32_t offset, Symbol* symbol,
                                  int64_t addend) {
  Initializer* init = calloc(1, sizeof(Initializer));
  init->type = kInitTypeSymbol;
  init->offset = offset;
  init->value.symbol = symbol;
  init->symbol_addend = addend;
  return init;
}

void InitializedStaticVariableDelete(InitializedStaticVariable* var) {
  for (size_t i = 0; i < var->initializers.length; i++) {
    InitializerDelete(var->initializers.value.p[i]);
  }
  VectorDestruct(&var->initializers);
  free(var);
}

void UninitializedStaticVariableDelete(UninitializedStaticVariable* var) {
  free(var);
}

static void LiteralInit(Literal* lit, LiteralType type) {
  lit->type = type;
  lit->id = compiler->next_literal_id++;
  lit->disabled = false;
}

int CompilerAddStringLiteral(String* value, int element_size) {
  StringLiteral* literal = malloc(sizeof(StringLiteral));
  LiteralInit(&literal->base,
              element_size > 1 ? kLiteralWideString : kLiteralString);
  StringInitFromSegment(&literal->value, value->value, value->length);
  literal->element_size = element_size;
  VectorAppend(&compiler->literals, literal);
  return literal->base.id;
}

Literal* CompilerFindLiteral(int literal_id) {
  for (size_t i = 0; i < compiler->literals.length; i++) {
    Literal* literal = compiler->literals.value.p[i];
    if (literal->id == literal_id) {
      return literal;
    }
  }
  return NULL;
}

StringLiteral* CompilerFindStringLiteral(int literal_id) {
  return (StringLiteral*)CompilerFindLiteral(literal_id);
}

void LiteralDelete(Literal* literal) {
  switch (literal->type) {
    case kLiteralString:
    case kLiteralWideString:
      StringDestruct(&((StringLiteral*)literal)->value);
      break;
    case kLiteralBuffer:
      BufferDestruct(&((BufferLiteral*)literal)->value);
      break;
  }
  free(literal);
}

int CompilerAddBufferLiteral(const void* data, size_t length) {
  BufferLiteral* literal = malloc(sizeof(BufferLiteral));
  LiteralInit(&literal->base, kLiteralBuffer);
  BufferInit(&literal->value);
  literal->base.disabled = true;          // Initially disabled.
  BufferAppend(&literal->value, (char*)data, length);
  VectorAppend(&compiler->literals, literal);
  return literal->base.id;
}

BufferLiteral* CompilerFindBufferLiteral(int literal_id) {
  return (BufferLiteral*)CompilerFindLiteral(literal_id);

}

static bool SymbolIsThreadLocal(Symbol* sym) {
  return sym != NULL && StorageIs(sym->storage, STO(thread));
}

static ASTNode* CXXThreadLocalInitializerExpression(ASTNode* initializer) {
  if (initializer == NULL) {
    return NULL;
  }
  if (initializer->op == AST_OP(init)) {
    initializer = ((BinaryASTNode*)initializer)->right;
  }
  if (initializer->op == AST_OP(expr_init)) {
    return ((ExpressionInitializerASTNode*)initializer)->expr;
  }
  return initializer;
}

static bool CXXThreadLocalInitializerIsDynamic(ASTNode* initializer) {
  ASTNode* expr = CXXThreadLocalInitializerExpression(initializer);
  // A braced list of constants (`static int a[] = {1, 2}`) is static data.
  // Initializer analysis marks it so, and code generation then emits no
  // dynamic store for it.
  if (expr != NULL && expr->op == AST_OP(braced_init)) {
    return !InitializerIsLinkTimeConstant(expr);
  }
  return expr != NULL && !IsConstantExpression(expr) &&
         !CXXNamesConstexprPointerConstant(expr);
}

static bool CXXSymbolHasConstantAddress(Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL || symbol->flags.is_argument ||
      symbol->flags.is_template_parameter || TypeIsReference(symbol->type) ||
      StorageIs(symbol->storage, STO(thread))) {
    return false;
  }
  if (TypeIsFunction(symbol->type) ||
      StorageIs(symbol->storage, STO(static) | STO(extern))) {
    return true;
  }
  return !symbol->flags.is_block_scope;
}

// An lvalue designating (part of) an object with a link-time address.
static bool CXXIsConstantAddressLvalue(ASTNode* expr) {
  if (expr == NULL) {
    return false;
  }
  switch (expr->op) {
    case AST_OP(identifier):
      return CXXSymbolHasConstantAddress(((IdentifierASTNode*)expr)->symbol);
    case AST_OP(dot):
      return CXXIsConstantAddressLvalue(((BinaryASTNode*)expr)->left);
    case AST_OP(subscript): {
      BinaryASTNode* subscript = (BinaryASTNode*)expr;
      return subscript->left != NULL && TypeIsArray(subscript->left->type) &&
             CXXIsConstantAddressLvalue(subscript->left) &&
             IsConstantExpression(subscript->right);
    }
    default:
      return false;
  }
}

// An address constant ([expr.const]): the address of a static-storage object
// or function, possibly converted and offset by a constant.
static bool CXXIsAddressConstant(ASTNode* expr) {
  if (expr == NULL) {
    return false;
  }
  switch (expr->op) {
    case AST_OP(address):
      return CXXIsConstantAddressLvalue(((UnaryASTNode*)expr)->sub);
    case AST_OP(identifier):
      return (TypeIsArray(expr->type) || TypeIsFunction(expr->type)) &&
             CXXIsConstantAddressLvalue(expr);
    case AST_OP(cast): {
      // Initializers are classified before analysis, so use the spelled
      // target type rather than the node's (unset) type.
      CastASTNode* cast = (CastASTNode*)expr;
      return (cast->kind == kCastCStyle || cast->kind == kCastStatic ||
              cast->kind == kCastReinterpret || cast->kind == kCastConst) &&
             TypeIsPointer(cast->cast_type) &&
             CXXIsAddressConstant(cast->expr);
    }
    case AST_OP(plus):
    case AST_OP(minus): {
      // One side must be an integer constant, so the result is a pointer.
      if (ASTNodeGetShape(expr) != kASTShapeBinary) {
        return false;
      }
      BinaryASTNode* arithmetic = (BinaryASTNode*)expr;
      if (CXXIsAddressConstant(arithmetic->left)) {
        return IsConstantExpression(arithmetic->right);
      }
      return expr->op == AST_OP(plus) &&
             CXXIsAddressConstant(arithmetic->right) &&
             IsConstantExpression(arithmetic->left);
    }
    default:
      return false;
  }
}

static ASTNode* KeepClonedNode(ASTNode* node, void* data);
static bool CXXInitializerIsNoOpDefaultConstructor(Symbol* symbol,
                                                   ASTNode* initializer);
static void RecordCXXNoOpInitializedVariable(Symbol* symbol);

// A class object whose initializer the constant evaluator reduces to an object
// image is constant-initialized ([basic.start.static]), const or not: it is
// emitted as data rather than constructed by the init function, so
// initializers in other translation units may read it.  Returns that image, or
// NULL.  A value evaluated only for this is not kept on the symbol: such an
// object is not usable in constant expressions, and its non-const or mutable
// members change at run time.
static ASTNode* CXXGlobalConstantObjectImage(Symbol* sym, ASTNode* initializer) {
  if (SymbolIsThreadLocal(sym) || initializer == NULL ||
      !TypeIsStructOrUnion(sym->type)) {
    return NULL;
  }
  // An aggregate's braced initializer is already emitted as data when constant.
  if (initializer->op != AST_OP(call) && sym->type->info.struct_info != NULL &&
      sym->type->info.struct_info->is_aggregate) {
    return NULL;
  }
  if (sym->flags.value_set) {
    return ConstexprObjectInitializerForSymbol(sym, initializer->location);
  }
  // A const object's initializer is analyzed only when the init function is
  // built.  Try a copy as a constant evaluation; on failure the original is
  // still dynamically initialized, so diagnostics are the init function's.
  ASTNode* expression = initializer->op == AST_OP(call)
                            ? initializer
                            : initializer->op == AST_OP(expr_init)
                                  ? ConstexprInitializerExpression(initializer)
                                  : NULL;
  if (expression == NULL) {
    return NULL;
  }
  ASTNode* attempt = NULL;
  ASTNode* conversion = NULL;
  if (expression != initializer && (expression->flags & kASTAnalyzed) == 0) {
    attempt = ASTNodeClone(expression, KeepClonedNode, NULL, NULL);
    conversion = ASTNodeClone(expression, KeepClonedNode, NULL, NULL);
    if (attempt == NULL || conversion == NULL) {
      ASTNodeDelete(attempt);
      ASTNodeDelete(conversion);
      return NULL;
    }
  }
  DiagnosticSuppressBegin();
  bool saved_trap = DiagnosticErrorTrapBegin();
  ASTNode* evaluated = initializer;
  if (attempt != NULL) {
    compiler->constant_evaluation_required_depth++;
    attempt = AnalyzeExpression(attempt);
    compiler->constant_evaluation_required_depth--;
    evaluated = attempt;
  }
  // `T x = expr` with expr of another type is converted to T as the init
  // function would convert it; an invalid conversion is diagnosed there.
  bool converts =
      initializer->op == AST_OP(call) ||
      (evaluated != NULL && evaluated->type != NULL &&
       TypeIsStructOrUnion(evaluated->type) &&
       evaluated->type->info.struct_info == sym->type->info.struct_info);
  if (!converts && conversion != NULL && !DiagnosticErrorTrapped()) {
    converts = AnalyzeInitializer(sym->type, conversion, true) != NULL &&
               !DiagnosticErrorTrapped();
  } else {
    ASTNodeDelete(conversion);
  }
  ASTNode* image = NULL;
  if (!DiagnosticErrorTrapped() && converts &&
      !ExpressionIsTemplateDependent(evaluated) &&
      ConstexprEvaluateObjectConstantForSymbol(sym, evaluated)) {
    image = ConstexprObjectInitializerForSymbol(sym, initializer->location);
    sym->flags.value_set = false;
    sym->value.other = NULL;
    if (CXXInitializerIsNoOpDefaultConstructor(sym, evaluated)) {
      RecordCXXNoOpInitializedVariable(sym);
    }
  }
  DiagnosticErrorTrapEnd(saved_trap);
  DiagnosticSuppressEnd();
  ASTNodeDelete(attempt);
  return image;
}

// `int g = Count{5};` calls Count's conversion function.  Initializers are
// classified before analysis, so a cast's spelled type stands in for its own.
static bool CXXScalarInitializedFromClassObject(Symbol* sym,
                                                ASTNode* initializer) {
  if (sym->type == NULL || !TypeIsScalar(sym->type) ||
      TypeIsReference(sym->type)) {
    return false;
  }
  ASTNode* expr = CXXThreadLocalInitializerExpression(initializer);
  if (expr == NULL) {
    return false;
  }
  TypeRecord* type = expr->op == AST_OP(cast)
                         ? ((CastASTNode*)expr)->cast_type
                         : expr->type;
  return type != NULL && TypeIsStructOrUnion(type);
}

static bool CXXNamespaceInitializerIsDynamic(ASTNode* initializer) {
  ASTNode* expr = CXXThreadLocalInitializerExpression(initializer);
  if (expr != NULL && expr->op != AST_OP(braced_init) &&
      CXXIsAddressConstant(expr)) {
    return false;
  }
  return CXXThreadLocalInitializerIsDynamic(initializer);
}

// A dynamic initializer is analyzed only when the init function is built, but
// the bound of `T a[] = {...}` is needed now for the storage and by later
// declarations (`sizeof(a)`).  Count the elements the braced list initializes,
// following brace elision into array elements.  Lists whose count depends on
// the analyzed element types (designators, elision into an aggregate class)
// are reported rather than given storage of the wrong size.
static void CompleteCXXDynamicArrayBound(Symbol* sym, ASTNode* initializer) {
  TypeRecord* type = sym->type;
  if (!TypeIsArray(type) || !type->info.array.is_flexible) {
    return;
  }
  ASTNode* expr = CXXThreadLocalInitializerExpression(initializer);
  if (expr == NULL || expr->op != AST_OP(braced_init)) {
    return;
  }
  unsigned long leaves = 1;
  unsigned long innermost = 1;
  TypeRecord* leaf = type->next;
  while (TypeIsFixedArray(leaf)) {
    innermost = (unsigned long)leaf->info.array.size.fixed;
    leaves *= innermost;
    leaf = leaf->next;
  }
  bool leaf_is_aggregate = TypeIsStructOrUnion(leaf) &&
                           leaf->info.struct_info != NULL &&
                           leaf->info.struct_info->is_aggregate;
  // A string literal initializes a whole array of characters.
  bool strings_fill_arrays =
      TypeIsFixedArray(type->next) && !TypeIsStructOrUnion(leaf) &&
      !TypeIsPointer(leaf) && !TypeIsMemberPointer(leaf);
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)expr;
  unsigned long position = 0;
  for (size_t i = 0;
       braced->initializers != NULL && leaves != 0 &&
       i < braced->initializers->length;
       i++) {
    ASTNode* item = braced->initializers->value.p[i];
    bool string = strings_fill_arrays && item->op == AST_OP(expr_init) &&
                  ((ExpressionInitializerASTNode*)item)->expr != NULL &&
                  ((ExpressionInitializerASTNode*)item)->expr->op ==
                      AST_OP(string);
    if (item->op == AST_OP(designated_init) ||
        (leaf_is_aggregate && item->op != AST_OP(braced_init))) {
      SemanticError(initializer,
                    "unsupported dynamic initializer for an array of unknown "
                    "bound");
      return;
    }
    if (string) {
      position += innermost - position % innermost;
      continue;
    }
    if (item->op != AST_OP(braced_init)) {
      position++;
      continue;
    }
    // A braced list initializes the largest subarray that starts here.
    unsigned long span = leaves;
    TypeRecord* level = type->next;
    while (position % span != 0 && TypeIsFixedArray(level)) {
      span /= (unsigned long)level->info.array.size.fixed;
      level = level->next;
    }
    position += span;
  }
  if (leaves == 0 || position == 0) {
    return;
  }
  type->info.array.size.fixed = (int)((position + leaves - 1) / leaves);
  type->info.array.is_flexible = false;
  TypeRecordCalculateSize(type);
}

static ASTNode* CXXThreadLocalDynamicInitStatement(Symbol* sym,
                                                   ASTNode* initializer) {
  SourceLocation location = initializer->location;
  if (initializer->op == AST_OP(init)) {
    return NewExpressionStatementASTNode(initializer, location);
  }
  ASTNode* decl_id = NewIdentifierASTNode(sym, location);
  decl_id->flags |= kASTNeedAddress | kASTIsDeclaration;
  ASTNode* init = NewBinaryASTNode(AST_OP(init), sym->type, location, decl_id,
                                   initializer);
  return NewExpressionStatementASTNode(init, location);
}

static void AddUninitializedLocalStatic(Symbol* symbol) {
  if (AddStaticZeroImage(symbol)) {
    return;
  }
  UninitializedStaticVariable* var =
      malloc(sizeof(UninitializedStaticVariable));
  var->symbol = symbol;
  var->is_global = !StorageIs(symbol->storage, STO(static));
  var->is_weak = SymbolHasWeakBinding(symbol);
  var->size = symbol->type->size;
  var->alignment = SymbolEffectiveAlignment(symbol);
  var->is_tls = StorageIs(symbol->storage, STO(thread));
  var->is_local = symbol->flags.is_local || SymbolHasWeakBinding(symbol);
  VectorAppend(&compiler->uninitialized_static_variables, var);
}

static bool CollectFunctionLocalStatic(ASTNode* node, void* data, int child_id,
                                       VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(vardecl)) {
    return true;
  }
  VariableDeclarationASTNode* declaration =
      (VariableDeclarationASTNode*)node;
  if (declaration->symbol != NULL &&
      StorageIs(declaration->symbol->storage, STO(static)) &&
      !StorageIs(declaration->symbol->storage, STO(thread))) {
    VectorAppend((Vector*)data, declaration);
  }
  return true;
}

static bool FindStaticInitializer(ASTNode* node, void* data, int child_id,
                                  VisitorMode mode) {
  (void)child_id;
  if (mode == kVisitPreChildren && node != NULL &&
      node->op == AST_OP(init) && (node->flags & kASTStaticInit) != 0 &&
      *(BinaryASTNode**)data == NULL) {
    *(BinaryASTNode**)data = (BinaryASTNode*)node;
  }
  return *(BinaryASTNode**)data == NULL;
}

// Add all static variable declarations in the current function to the
// initialized or uninitialized static output.  Walking the final body makes
// this work for deferred inline members and instantiated templates too.
static bool LocalStaticAlreadyRegistered(Symbol* symbol) {
  if (symbol == NULL) {
    return false;
  }
  for (size_t i = 0; i < compiler->initialized_static_variables.length; i++) {
    InitializedStaticVariable* existing =
        compiler->initialized_static_variables.value.p[i];
    if (existing != NULL && existing->symbol == symbol) {
      return true;
    }
  }
  for (size_t i = 0; i < compiler->uninitialized_static_variables.length; i++) {
    UninitializedStaticVariable* existing =
        compiler->uninitialized_static_variables.value.p[i];
    if (existing != NULL && existing->symbol == symbol) {
      return true;
    }
  }
  return false;
}

static void RemoveUninitializedStaticForSymbol(Symbol* symbol) {
  if (symbol == NULL) {
    return;
  }
  for (size_t i = 0; i < compiler->uninitialized_static_variables.length;) {
    UninitializedStaticVariable* existing =
        compiler->uninitialized_static_variables.value.p[i];
    if (existing != NULL && existing->symbol == symbol) {
      UninitializedStaticVariableDelete(existing);
      VectorDeleteElement(&compiler->uninitialized_static_variables, i);
      continue;
    }
    i++;
  }
}

// ASTNodeClone hands this the newly allocated copy.  Returning it keeps the
// deep copy instead of aliasing the original tree.
static ASTNode* KeepClonedNode(ASTNode* node, void* data) {
  (void)data;
  return node;
}

static void AddThreadLocalStatic(VariableDeclarationASTNode* decl) {
  if (decl->symbol == NULL ||
      !StorageIs(decl->symbol->storage, STO(thread)) ||
      LocalStaticAlreadyRegistered(decl->symbol)) {
    return;
  }
  if (decl->initializer == NULL || decl->initializer->op != AST_OP(init)) {
    AddUninitializedLocalStatic(decl->symbol);
    return;
  }
  ASTNode* raw = ((BinaryASTNode*)decl->initializer)->right;
  // Block-scope thread_locals are recorded at parse time and may still be
  // expression initializers (`static thread_local size_t id = kPoolSize`).
  // ExpandBracedInitializer only accepts a braced initializer.  Lower a
  // clone: AnalyzeInitializer moves the expression out of its parent, and
  // the function body still owns the original tree.
  if (raw != NULL && raw->op != AST_OP(braced_init) &&
      decl->symbol->type != NULL && InitializerIsLinkTimeConstant(raw)) {
    ASTNode* cloned = ASTNodeClone(raw, KeepClonedNode, NULL, NULL);
    if (cloned != NULL) {
      bool saved_trap = DiagnosticErrorTrapBegin();
      ASTNode* simplified =
          AnalyzeInitializer(decl->symbol->type, cloned, true);
      bool failed = DiagnosticErrorTrapped();
      DiagnosticErrorTrapEnd(saved_trap);
      if (!failed && simplified != NULL &&
          simplified->op == AST_OP(braced_init)) {
        raw = simplified;
      }
    }
  }
  if (raw != NULL && raw->op == AST_OP(braced_init)) {
    AddInitializedStaticVariable(decl, raw);
  } else {
    AddUninitializedLocalStatic(decl->symbol);
  }
}

static bool CollectFunctionThreadLocal(ASTNode* node, void* data, int child_id,
                                       VisitorMode mode) {
  (void)child_id;
  if (mode == kVisitPreChildren && node != NULL &&
      node->op == AST_OP(vardecl) &&
      ((VariableDeclarationASTNode*)node)->symbol != NULL &&
      StorageIs(((VariableDeclarationASTNode*)node)->symbol->storage,
                STO(thread)) &&
      !StorageIs(((VariableDeclarationASTNode*)node)->symbol->storage,
                 STO(extern))) {
    VectorAppend((Vector*)data, node);
  }
  return true;
}

/* The per-thread guard NewCXXThreadLocalGuardedInit invents for `guarded`
 * shares its source location. */
static bool RegisterThreadLocalGuard(ASTNode* node, void* data, int child_id,
                                     VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  Symbol* guarded = data;
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  if (symbol != NULL && symbol != guarded && symbol->flags.invented &&
      symbol->flags.is_defined && symbol->location == guarded->location &&
      StorageIs(symbol->storage, STO(thread)) &&
      !LocalStaticAlreadyRegistered(symbol)) {
    AddUninitializedLocalStatic(symbol);
  }
  return true;
}

static void AddLocalStatics(Syntax* syntax, TypeRecord* function) {
  // Guards cloned for a function-template instantiation are not declarations
  // in that function's body. Emit them with whichever function is compiled
  // next; they are per-instantiation symbols, not part of that function.
  for (size_t i = 0; i < compiler->pending_cloned_tls_guards.length; i++) {
    AddThreadLocalStatic(compiler->pending_cloned_tls_guards.value.p[i]);
  }
  VectorClear(&compiler->pending_cloned_tls_guards);

  Vector declarations;
  VectorInit(&declarations);
  ASTNodeVisit(function->info.function.body, CollectFunctionLocalStatic, 0,
               &declarations);
  for (size_t i = 0; i < declarations.length; i++) {
    VariableDeclarationASTNode* decl =
        (VariableDeclarationASTNode*)VectorGet(&declarations, i);
    if (decl->symbol != NULL && LocalStaticAlreadyRegistered(decl->symbol)) {
      continue;
    }
    BinaryASTNode* init_node = NULL;
    if (decl->local_static_init_kind == kLocalStaticInitConstant) {
      ASTNodeVisit(decl->initializer, FindStaticInitializer, 0, &init_node);
    }
    if (init_node != NULL) {
      AddInitializedStaticVariable(decl, init_node->right);
    } else {
      AddUninitializedLocalStatic(decl->symbol);
    }
    if (decl->local_static_guard != NULL) {
      AddUninitializedLocalStatic(decl->local_static_guard);
    }
  }
  VectorDestruct(&declarations);

  // Thread-local block variables and their per-thread guard declarations are
  // collected during parsing because invented TLS guards do not appear as
  // declarations in the final function body.  That list only lasts for the
  // current top-level declaration, so a deferred inline function finds its
  // thread_locals (and the guards their initializers test) in its body.
  for (size_t i = 0; i < syntax->local_statics.length; i++) {
    AddThreadLocalStatic(syntax->local_statics.value.p[i]);
  }
  VectorClear(&syntax->local_statics);
  Vector thread_locals;
  VectorInit(&thread_locals);
  ASTNodeVisit(function->info.function.body, CollectFunctionThreadLocal, 0,
               &thread_locals);
  for (size_t i = 0; i < thread_locals.length; i++) {
    VariableDeclarationASTNode* decl = thread_locals.value.p[i];
    if (LocalStaticAlreadyRegistered(decl->symbol)) {
      continue;
    }
    AddThreadLocalStatic(decl);
    ASTNodeVisit(decl->initializer, RegisterThreadLocalGuard, 0, decl->symbol);
  }
  VectorDestruct(&thread_locals);
}

static bool IsFunctionOrInlineDefinition(Symbol* sym) {
  return TypeIsFunctionDefinition(sym->type) || (TypeIsFunction(sym->type) &&
                                            sym->flags.is_inline_defn);
}

static bool CXXTypeHasNoOpDefaultConstructor(TypeRecord* type) {
  if (!CompilerIsCXX() || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  if (str->bases.length != 0 || str->virtual_bases.length != 0 ||
      str->vptr_member != NULL || str->tag_name == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->is_static || member->is_member_function ||
        member->is_using_declaration) {
      continue;
    }
    if (member->symbol != NULL &&
        StorageIs(member->symbol->storage, STO(typedef))) {
      continue;
    }
    return false;
  }
  StructMember* ctor = FindStructMember(str, str->tag_name);
  if (ctor == NULL || !ctor->is_member_function || ctor->symbol == NULL ||
      ctor->symbol->type == NULL || !TypeIsFunction(ctor->symbol->type) ||
      !ctor->symbol->type->info.function.is_constructor ||
      ctor->symbol->type->info.function.is_deleted) {
    return false;
  }
  TypeRecord* func = ctor->symbol->type;
  if (func->info.function.is_defaulted) {
    return true;
  }
  ASTNode* body = func->info.function.body;
  return body != NULL && body->op == AST_OP(compound) &&
         ((CompoundStatementASTNode*)body)->statements != NULL &&
         ((CompoundStatementASTNode*)body)->statements->length == 0;
}

static bool CXXInitializerIsNoOpDefaultConstructor(Symbol* symbol,
                                                   ASTNode* initializer) {
  if (initializer != NULL && initializer->op == AST_OP(expr_init)) {
    initializer = ConstexprInitializerExpression(initializer);
  }
  if (symbol == NULL || initializer == NULL ||
      !CXXTypeHasNoOpDefaultConstructor(symbol->type)) {
    return false;
  }
  if (initializer->op == AST_OP(braced_init)) {
    BracedInitializerASTNode* braced = (BracedInitializerASTNode*)initializer;
    return braced->initializers != NULL && braced->initializers->length == 0;
  }
  if (initializer->op != AST_OP(call)) {
    return false;
  }
  VectorASTNode* call_node = (VectorASTNode*)initializer;
  ASTNode* callee = call_node->left;
  if (callee != NULL && callee->op == AST_OP(dot) &&
      ASTNodeGetShape(callee) == kASTShapeBinary) {
    BinaryASTNode* dot = (BinaryASTNode*)callee;
    Struct* str = symbol->type->info.struct_info;
    return call_node->children != NULL && call_node->children->length == 0 &&
           dot->left != NULL && dot->left->op == AST_OP(identifier) &&
           ((IdentifierASTNode*)dot->left)->symbol == symbol &&
           dot->right != NULL && dot->right->op == AST_OP(string) &&
           ((ConstantASTNode*)dot->right)->value.string != NULL &&
           str != NULL && str->tag_name != NULL &&
           StringEqualString(((ConstantASTNode*)dot->right)->value.string,
                             str->tag_name);
  }
  while (callee != NULL && callee->op == AST_OP(address) &&
         ASTNodeGetShape(callee) == kASTShapeUnary) {
    callee = ((UnaryASTNode*)callee)->sub;
  }
  Symbol* callee_symbol = NULL;
  if (callee != NULL && callee->op == AST_OP(identifier)) {
    callee_symbol = ((IdentifierASTNode*)callee)->symbol;
  } else if (callee != NULL && callee->op == AST_OP(structmember)) {
    StructMember* member = ((StructMemberASTNode*)callee)->member;
    callee_symbol = member != NULL ? member->symbol : NULL;
  }
  TypeRecord* callee_type =
      callee_symbol != NULL ? callee_symbol->type : callee != NULL ? callee->type
                                                                  : NULL;
  if (callee_type != NULL && TypeIsPointer(callee_type)) {
    callee_type = callee_type->next;
  }
  // A copy or move constructor's argument is an initializer that still runs
  // (`Empty e(Registrar(flag))`).  The class has no virtual bases, so the
  // default constructor's only parameter is `this`.
  return callee_type != NULL && TypeIsFunction(callee_type) &&
         callee_type->info.function.is_constructor &&
         callee_type->info.function.prototype.length ==
             (callee_type->info.function.cxx_member_owner != NULL ? 1u : 0u);
}

static bool SymbolPointerInVector(Vector* symbols, Symbol* symbol) {
  for (size_t i = 0; i < symbols->length; i++) {
    if (symbols->value.p[i] == symbol) {
      return true;
    }
  }
  return false;
}

static void RecordCXXNoOpInitializedVariable(Symbol* symbol) {
  if (!SymbolPointerInVector(&compiler->cxx_no_op_initialized_variables,
                             symbol)) {
    VectorAppend(&compiler->cxx_no_op_initialized_variables, symbol);
  }
}

// The initializing expression of a queued `expr` or `expr(init(object, e))`.
static ASTNode* QueuedGlobalInitializerExpression(ASTNode* statement) {
  if (statement == NULL || statement->op != AST_OP(expr)) {
    return NULL;
  }
  ASTNode* expr = ((ExpressionStatementASTNode*)statement)->expr;
  if (expr != NULL && expr->op == AST_OP(init)) {
    expr = ((BinaryASTNode*)expr)->right;
  }
  return expr;
}

static void PruneCXXNoOpGlobalConstructorCalls(void) {
  for (size_t i = 0; i < compiler->cxx_global_constructor_objects.length;) {
    Symbol* object = compiler->cxx_global_constructor_objects.value.p[i];
    ASTNode* call = compiler->cxx_global_constructor_calls.value.p[i];
    // An entry without a call only orders the destructor registration.
    if (call == NULL) {
      i++;
      continue;
    }
    // Only the no-op constructor itself is dropped.  Any other initializer of
    // an empty class still runs (abseil's `FlagRegistrarEmpty FLAGS_nox =
    // FlagRegistrar<T, true>(...)` registers the flag as it converts).
    if (object != NULL &&
        CXXInitializerIsNoOpDefaultConstructor(
            object, QueuedGlobalInitializerExpression(call))) {
      RecordCXXNoOpInitializedVariable(object);
    }
    if (!SymbolPointerInVector(&compiler->cxx_no_op_initialized_variables,
                               object)) {
      i++;
      continue;
    }
    ASTNodeDelete(compiler->cxx_global_constructor_calls.value.p[i]);
    VectorDeleteElement(&compiler->cxx_global_constructor_calls, i);
    VectorDeleteElement(&compiler->cxx_global_constructor_objects, i);
  }
}

// The elements of a global array are constructed and destroyed by the special
// members of its base element type.
static TypeRecord* CXXGlobalObjectClassType(Symbol* sym) {
  TypeRecord* type = sym->type;
  while (TypeIsFixedArray(type)) {
    type = type->next;
  }
  return type;
}

// Whether aggregate initialization of |type| may construct a subobject with a
// constructor that is not constexpr (e.g. an omitted member of class type), so
// no static image holds the initialized object.
static bool CXXAggregateMayConstructAtRuntime(TypeRecord* type, int depth) {
  while (TypeIsFixedArray(type)) {
    type = type->next;
  }
  if (depth > 64 || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  if (!str->is_aggregate) {
    StructMember* ctor =
        str->tag_name != NULL ? FindStructMember(str, str->tag_name) : NULL;
    for (; ctor != NULL; ctor = ctor->overload_next) {
      if (!ctor->is_member_function || ctor->symbol == NULL ||
          ctor->symbol->type == NULL || !TypeIsFunction(ctor->symbol->type)) {
        continue;
      }
      FunctionInfo* info = &ctor->symbol->type->info.function;
      if (info->is_constructor && info->is_user_provided &&
          !info->is_constexpr && !info->is_deleted) {
        return true;
      }
    }
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL &&
        CXXAggregateMayConstructAtRuntime(base->type, depth + 1)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->is_static || member->is_member_function ||
        member->is_using_declaration || member->symbol == NULL ||
        StorageIs(member->symbol->storage, STO(typedef))) {
      continue;
    }
    if (CXXAggregateMayConstructAtRuntime(member->symbol->type, depth + 1)) {
      return true;
    }
  }
  return false;
}

static bool CXXGlobalAggregateMayConstructAtRuntime(Symbol* sym) {
  TypeRecord* type = CXXGlobalObjectClassType(sym);
  return TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
         type->info.struct_info->is_aggregate &&
         CXXAggregateMayConstructAtRuntime(type, 0);
}

// An aggregate with no constant image is dynamically initialized when its
// initializer is not a constant expression ([basic.start.static]).  A class
// member's constructor can be constexpr and still fail to fold (a `std::string`
// from a literal longer than its inline buffer allocates), so
// CXXAggregateMayConstructAtRuntime does not see it.  Trial-analyze a clone as
// a constant initializer under a diagnostic trap; a failure means the object is
// not a constant.  The clone's nodes live in the AST arena and are reclaimed
// with it; the original initializer is kept for the dynamic initializer.
static bool CXXStaticAggregateConstantInitFails(Symbol* sym,
                                                ASTNode* initializer) {
  if (sym == NULL || sym->type == NULL || initializer == NULL ||
      (initializer->op != AST_OP(braced_init) &&
       initializer->op != AST_OP(expr_init))) {
    return false;
  }
  ASTNode* clone = ASTNodeClone(initializer, KeepClonedNode, NULL, NULL);
  if (clone == NULL) {
    return false;
  }
  bool saved_trap = DiagnosticErrorTrapBegin();
  AnalyzeInitializer(sym->type, clone, true);
  bool failed = DiagnosticErrorTrapped();
  DiagnosticErrorTrapEnd(saved_trap);
  return failed;
}

static StructMember* FindCXXSpecialMemberForGlobal(Symbol* sym,
                                                   bool destructor) {
  if (!CompilerIsCXX() || sym == NULL || sym->type == NULL) {
    return NULL;
  }
  TypeRecord* type = CXXGlobalObjectClassType(sym);
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      type->info.struct_info->tag_name == NULL) {
    return NULL;
  }
  StructMember* member = NULL;
  if (destructor) {
    String name;
    StringInit(&name, "~");
    StringAppendString(&name, type->info.struct_info->tag_name);
    member = FindStructMember(type->info.struct_info, &name);
    StringDestruct(&name);
  } else {
    member = FindStructMember(type->info.struct_info,
                              type->info.struct_info->tag_name);
  }
  if (member == NULL || !member->is_member_function) {
    return NULL;
  }
  TypeRecord* func = member->symbol->type;
  if (!TypeIsFunction(func)) {
    return NULL;
  }
  if (destructor && !func->info.function.is_destructor) {
    return NULL;
  }
  if (!destructor && !func->info.function.is_constructor) {
    return NULL;
  }
  // A trivial, implicitly-declared special member performs no work, so a global
  // object never needs a constructor or destructor call for it.  (Such a member
  // is still synthesized as a findable class member once the class has any
  // user-declared special member, so this guard prevents emitting a spurious
  // call that would otherwise be injected into `main`.)
  if (func->info.function.is_implicitly_declared &&
      func->info.function.is_trivial_special_member) {
    return NULL;
  }
  if (!destructor && CXXTypeHasNoOpDefaultConstructor(type)) {
    RecordCXXNoOpInitializedVariable(sym);
    return NULL;
  }
  TypeEnsureTemplateMemberFunctionDefinition(&compiler->syntax,
                                             member->symbol);
  return member;
}

static ASTNode* NewCXXGlobalSpecialMemberCall(Symbol* sym, bool destructor) {
  SourceLocation location = sym->location;
  if (TypeIsFixedArray(sym->type)) {
    if (destructor) {
      return SyntaxNewCXXArrayDestructorCalls(sym);
    }
    ASTNode* construct =
        SyntaxNewCXXDefaultConstructorCallIfNeeded(&compiler->syntax, sym);
    return construct != NULL
               ? NewExpressionStatementASTNode(construct, location)
               : NULL;
  }
  ASTNode* receiver = NewIdentifierASTNode(sym, location);
  String member_name;
  if (destructor) {
    StringInit(&member_name, "~");
    StringAppendString(&member_name, sym->type->info.struct_info->tag_name);
  } else {
    StringInit(&member_name, sym->type->info.struct_info->tag_name->value);
  }
  ASTNode* member =
      NewStringConstantASTNode(NewString(member_name.value), NULL, location);
  StringDestruct(&member_name);
  ASTNode* member_access =
      NewBinaryASTNode(AST_OP(dot), NULL, location, receiver, member);
  Vector* actuals = NewVector();
  // A constructor/destructor of a class with virtual bases takes a hidden
  // `__complete_object` flag as its first explicit argument (the 2nd formal
  // after `this`).  A file-scope object is always the complete/most-derived
  // object, so pass 1.  Locals get this via NewCXXConstructorCall; the global
  // static-init path must supply it too or the callee prototype won't match and
  // the virtual-base pointers are left uninitialized.
  if (TypeIsStructOrUnion(sym->type) && sym->type->info.struct_info != NULL &&
      StructHasVirtualBases(sym->type->info.struct_info)) {
    VectorAppend(actuals,
                 NewIntConstantASTNode(
                     1, NewTypeRecordWithSize(kTypeInt, kQualPlain), location));
  }
  ASTNode* call =
      NewVectorASTNode(AST_OP(call), NULL, location, member_access, actuals);
  return NewExpressionStatementASTNode(call, location);
}

// The implicit constructor and destructor of a static data member run as part
// of that member's definition, which is in the scope of its class. Those calls
// are later moved into a process-wide init function, so analyze them here
// while the class is still the access context. A namespace-scope object that
// is not a member keeps a null class and is checked as an ordinary caller.
static void AnalyzeStaticDataMemberLifetimeCall(Symbol* object, ASTNode* stmt) {
  if (object == NULL || stmt == NULL ||
      SymbolExtraOf(object)->static_data_member_class == NULL) {
    return;
  }
  Struct* saved_access = compiler->current_class_access_context;
  compiler->current_class_access_context =
      SymbolExtraOf(object)->static_data_member_class;
  AnalyzeStatement(stmt);
  compiler->current_class_access_context = saved_access;
}

// An initialized object (an aggregate's members, an array's elements) was
// constructed by its initializer, so only an object without one is
// default-constructed here.
static bool CXXGlobalObjectNeedsDefaultConstruction(Symbol* sym,
                                                    bool initialized) {
  bool statically_constructed =
      sym != NULL && sym->flags.value_set && sym->value.other != NULL &&
      (TypeIsFixedArray(sym->type) || TypeIsStructOrUnion(sym->type));
  if (statically_constructed || initialized) {
    return false;
  }
  return FindCXXSpecialMemberForGlobal(sym, false) != NULL;
}

// The default constructor call for a class object defined without an
// initializer, as a candidate constant initializer, or NULL when default
// initialization runs no constructor.
static ASTNode* CXXGlobalDefaultConstructorCall(Symbol* sym) {
  if (!CompilerIsCXX() || SymbolIsThreadLocal(sym) ||
      !TypeIsStructOrUnion(sym->type) ||
      !CXXGlobalObjectNeedsDefaultConstruction(sym, false)) {
    return NULL;
  }
  return SyntaxNewCXXDefaultConstructorCallIfNeeded(&compiler->syntax, sym);
}

typedef struct CXXThreadObject {
  Symbol* symbol;
  ASTNode* init;
  ASTNode* destroy;
} CXXThreadObject;

static void RegisterCXXThreadLocalObject(Symbol* sym, ASTNode* init) {
  ASTNode* destroy = NULL;
  if (FindCXXSpecialMemberForGlobal(sym, true) != NULL) {
    destroy = NewCXXGlobalSpecialMemberCall(sym, true);
  }
  if (init == NULL && destroy == NULL) {
    return;
  }
  AnalyzeStaticDataMemberLifetimeCall(sym, destroy);
  CXXThreadObject* object = malloc(sizeof(*object));
  *object = (CXXThreadObject){sym, init, destroy};
  VectorAppend(&compiler->cxx_thread_objects, object);
}

static void RegisterCXXGlobalInitialization(Symbol* sym, ASTNode* call) {
  if (SymbolIsThreadLocal(sym)) {
    RegisterCXXThreadLocalObject(sym, call);
    return;
  }
  bool has_destructor = FindCXXSpecialMemberForGlobal(sym, true) != NULL;
  // Objects are constructed, and their destructors registered, in declaration
  // order together with the dynamically initialized ones.
  if (call != NULL || has_destructor) {
    VectorAppend(&compiler->cxx_global_constructor_calls, call);
    VectorAppend(&compiler->cxx_global_constructor_objects, sym);
  }
  if (has_destructor) {
    VectorAppend(&compiler->cxx_global_destructors, sym);
  }
}

static void RegisterCXXGlobalObject(Symbol* sym, bool initialized) {
  ASTNode* call = NULL;
  if (CXXGlobalObjectNeedsDefaultConstruction(sym, initialized)) {
    call = NewCXXGlobalSpecialMemberCall(sym, false);
  }
  RegisterCXXGlobalInitialization(sym, call);
}

static ASTNode* NewCXXTlsRuntimeCall(const char* name, Symbol* callback) {
  SourceLocation location = {0};
  String runtime_name;
  StringInit(&runtime_name, name);
  Symbol* func_sym = FindGlobalSymbol(&runtime_name);
  StringDestruct(&runtime_name);
  Vector* args = NewVector();
  if (callback != NULL) {
    callback->flags.address_taken = true;
    ASTNode* address = NewIdentifierASTNode(callback, location);
    address->flags |= kASTNeedAddress;
    VectorAppend(args, address);
  }
  ASTNode* call = NewVectorASTNode(
      AST_OP(call), NULL, location, NewIdentifierASTNode(func_sym, location),
      args);
  return NewExpressionStatementASTNode(call, location);
}

void CXXInitFiniArrayEntryDelete(CXXInitFiniArrayEntry* entry) {
  (void)entry;
}

static void RegisterInitFiniArrayEntry(Vector* functions, Symbol* function) {
  VectorAppend(functions, function);
}

Vector* CXXInitArrayFunctionsVector(void) { return &cxx_init_array_functions; }

Vector* CXXFiniArrayFunctionsVector(void) { return &cxx_fini_array_functions; }

static bool CXXGlobalObjectAlreadyRegistered(Set* registered, Symbol* sym) {
  if (sym == NULL) {
    return false;
  }
  if (SetContains(registered, sym)) {
    return true;
  }
  SetInsert(registered, sym);
  return false;
}

// A template static or inline variable has one weak definition, but every
// TU contributes an init-array entry. Coalesce its guard just like its data.
// Startup calls are serialized per storage instance: a thread_local object
// needs a coalesced thread_local guard, never a process-wide one.
static ASTNode* GuardCXXGlobalInitialization(Symbol* object, Vector* body) {
  SourceLocation loc = object->location;
  const char* name = SymbolAsmNameOrName(object);
  String label;
  StringInit(&label, compiler->prepend_underscore ? "__ZGV" : "_ZGV");
  if (compiler->prepend_underscore && *name == '_') name++;
  if (strncmp(name, "_Z", 2) == 0) {
    StringAppend(&label, name + 2);
  } else {
    StringPrintf(&label, "%zu%s", strlen(name), name);
  }
  Symbol* guard = NewSymbol(label.value,
      NewTypeRecordWithSize(kTypeLongLong | kTypeUnsigned, kQualPlain),
      SymbolIsThreadLocal(object) ? STO(thread) : STO(implicit));
  SymbolSetAsmName(guard, &label);
  StringDestruct(&label);
  guard->flags.invented = true;
  guard->flags.is_defined = true;
  guard->flags.is_weak = true;
  guard->location = loc;
  SymbolSetAlignment(guard, 8);
  Attribute* visibility = AttributeListFind(SymbolAttributes(object), "visibility");
  if (visibility != NULL) {
    SymbolAddAttribute(guard, AttributeClone(visibility));
  }
  VectorAppend(&compiler->syntax.all_local_symbols, guard);
  AddUninitializedLocalStatic(guard);

  ASTNode* destination = NewIdentifierASTNode(guard, loc);
  destination->flags |= kASTNeedAddress;
  ASTNode* done = NewBinaryASTNode(
      AST_OP(assign), TypeRecordCopy(guard->type), loc, destination,
      NewIntConstantASTNode(1, NewTypeRecordWithSize(kTypeInt, kQualPlain), loc));
  VectorAppend(body, NewExpressionStatementASTNode(done, loc));
  ASTNode* condition = NewBinaryASTNode(
      AST_OP(equal), NULL, loc, NewIdentifierASTNode(guard, loc),
      NewIntConstantASTNode(0, NewTypeRecordWithSize(kTypeInt, kQualPlain), loc));
  return NewIfStatementASTNode(condition, NewCompoundStatementASTNode(body, loc),
                               NULL, false, loc);
}

static void AppendCXXObjectInitialization(Vector* statements, Symbol* sym,
                                           ASTNode* call, ASTNode* registration) {
  if (call == NULL && registration == NULL) {
    return;
  }
  bool shared =
      SymbolHasWeakBinding(sym) && !StorageIs(sym->storage, STO(static));
  Vector* body = shared ? NewVector() : statements;
  if (call != NULL) {
    AnalyzeStaticDataMemberLifetimeCall(sym, call);
    VectorAppend(body, call);
  }
  if (registration != NULL) {
    VectorAppend(body, registration);
  }
  if (shared) {
    VectorAppend(statements, GuardCXXGlobalInitialization(sym, body));
  }
}

static void AppendCXXGlobalInitialization(Vector* statements, Symbol* sym,
                                           ASTNode* call, Set* registered) {
  if (CXXGlobalObjectAlreadyRegistered(registered, sym)) {
    ASTNodeDelete(call);
    return;
  }
  AppendCXXObjectInitialization(
      statements, sym, call, SyntaxNewCXXGlobalAtexitStatement(sym, sym->location));
}

static Symbol* CompileCXXThreadLifetimeFunction(Syntax* syntax, const char* name,
                                                Vector* statements);

// GCC init_priority on a namespace-scope variable.  Absent or rejected
// values use the default priority, which is emitted in plain .init_array.
static int CXXObjectInitPriority(Symbol* sym) {
  if (sym == NULL) {
    return kCXXInitFiniPriorityDefault;
  }
  Attribute* attr = AttributeListFind(SymbolAttributes(sym), "init_priority");
  if (attr == NULL) {
    return kCXXInitFiniPriorityDefault;
  }
  long value = 0;
  if (!AttributeArgInt(attr, 0, &value) || value < 101 || value > 65535) {
    return kCXXInitFiniPriorityDefault;
  }
  return (int)value;
}

typedef struct CXXInitPriorityGroup {
  int priority;
  Vector* statements;
} CXXInitPriorityGroup;

static CXXInitPriorityGroup* CXXInitPriorityGroupFind(Vector* groups,
                                                      int priority) {
  for (size_t i = 0; i < groups->length; i++) {
    CXXInitPriorityGroup* group = groups->value.p[i];
    if (group->priority == priority) {
      return group;
    }
  }
  CXXInitPriorityGroup* group = calloc(1, sizeof(*group));
  group->priority = priority;
  group->statements = NewVector();
  VectorAppend(groups, group);
  return group;
}

// One init function per init_priority.  A single function would run every
// dynamic initializer at priority 65535, so a priority-101 constructor could
// observe a later variable still zero (protobuf FileOptions.optimize_for).
static void CompileCXXProcessInitFunction(Syntax* syntax, Symbol* tls_init) {
  if (!CompilerIsCXX() ||
      (tls_init == NULL && compiler->cxx_global_constructor_calls.length == 0 &&
       compiler->cxx_global_destructors.length == 0)) {
    return;
  }

  Vector groups = {0};
  VectorInit(&groups);
  if (tls_init != NULL) {
    // Publish every TU before any user code, including the TLS constructors
    // themselves, can start and join a worker. Priorities 0-100 are reserved.
    VectorAppend(CXXInitPriorityGroupFind(&groups, 0)->statements,
                 NewCXXTlsRuntimeCall("__davecc_tls_register", tls_init));
    VectorAppend(CXXInitPriorityGroupFind(&groups, 1)->statements,
                 NewCXXTlsRuntimeCall("__davecc_tls_thread_init", NULL));
  }

  Set registered = {0};
  SetInitForPointers(&registered);
  for (size_t i = 0; i < compiler->cxx_global_constructor_calls.length; i++) {
    ASTNode* call = compiler->cxx_global_constructor_calls.value.p[i];
    Symbol* object = compiler->cxx_global_constructor_objects.value.p[i];
    CXXInitPriorityGroup* group = CXXInitPriorityGroupFind(
        &groups, CXXObjectInitPriority(object));
    AppendCXXGlobalInitialization(group->statements, object, call, &registered);
  }
  for (size_t i = 0; i < compiler->cxx_global_destructors.length; i++) {
    Symbol* object = compiler->cxx_global_destructors.value.p[i];
    CXXInitPriorityGroup* group = CXXInitPriorityGroupFind(
        &groups, CXXObjectInitPriority(object));
    AppendCXXGlobalInitialization(group->statements, object, NULL, &registered);
  }
  SetDestruct(&registered);

  for (size_t i = 0; i < groups.length; i++) {
    CXXInitPriorityGroup* group = groups.value.p[i];
    if (group->statements->length == 0) {
      VectorDelete(group->statements);
      free(group);
      continue;
    }
    char name[64];
    if (group->priority == kCXXInitFiniPriorityDefault) {
      snprintf(name, sizeof(name), "__davecc_cxx_global_init");
    } else {
      snprintf(name, sizeof(name), "__davecc_cxx_global_init_%d",
               group->priority);
    }
    Symbol* sym = CompileCXXThreadLifetimeFunction(syntax, name,
                                                   group->statements);
    if (sym != NULL) {
      if (group->priority != kCXXInitFiniPriorityDefault) {
        Attribute* attr = NewAttribute("constructor");
        char priority[16];
        snprintf(priority, sizeof(priority), "%d", group->priority);
        AttributeAddArg(attr, priority, strlen(priority));
        SymbolAddAttribute(sym, attr);
      }
      RegisterInitFiniArrayEntry(CXXInitArrayFunctionsVector(), sym);
    }
    free(group);
  }
  VectorDestruct(&groups);
}

static void CheckMainSignature(Syntax* syntax, Symbol* sym) {
  if (!StringEqual(&sym->name, "main")) {
    return;
  }
  TypeRecord* main = sym->type;
  if (!TypeIsInt(main->next)) {
    SyntaxWarning(syntax, "main", "main must return an int");
  }
  Vector* prototype = &main->info.function.prototype;
  // Check main args.
  // First arg must be int.
  // Second arg must be pointer to pointer to char.
  // Third arg (if present) must be a pointer to pointer to char.
  if (prototype->length == 0) {
    return;
  }
  if (prototype->length > 3) {
    SyntaxError(syntax, "main can have a max of 3 args");
  }
  if (prototype->length >= 1) {
    TypeRecord* t = ((Symbol*)prototype->value.p[0])->type;
    if (!TypeIsInt(t)) {
      SyntaxError(syntax, "First arg in main must be int");
    }
  }
  if (prototype->length == 1) {
    SyntaxWarning(syntax, "main", "main should have 2 or 3 args");
  }
  if (prototype->length >= 2) {
    TypeRecord* t = ((Symbol*)prototype->value.p[1])->type;
    bool ok = false;
    if (TypeIsPointer(t)) {
      t = t->next;
      if (TypeIsPointer(t)) {
        t = t->next;
        if (TypeIsChar(t)) {
          ok = true;
        }
      }
    }
    if (!ok) {
      SyntaxError(syntax, "Second arg in main must be char**");
    }
  }
  if (prototype->length >= 3) {
    TypeRecord* t = ((Symbol*)prototype->value.p[2])->type;
    bool ok = false;
    if (TypeIsPointer(t)) {
      t = t->next;
      if (TypeIsPointer(t)) {
        t = t->next;
        if (TypeIsChar(t)) {
          ok = true;
        }
      }
    }
    if (!ok) {
      SyntaxError(syntax, "Third arg in main must be char**");
    }
  }
}


typedef struct {
  bool found;
} UnexpandedPackSearch;

static bool FindUnexpandedPackInFunctionBody(ASTNode* node, void* data,
                                             int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return !((UnexpandedPackSearch*)data)->found;
  }
  UnexpandedPackSearch* search = data;
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    if (id->symbol != NULL && id->symbol->flags.is_parameter_pack) {
      search->found = true;
    }
    return !((UnexpandedPackSearch*)data)->found;
  }
  if (node->op == AST_OP(structmember)) {
    StructMemberASTNode* member = (StructMemberASTNode*)node;
    if (member->member != NULL && member->member->symbol != NULL &&
        member->member->symbol->flags.is_parameter_pack) {
      search->found = true;
    }
  }
  return !((UnexpandedPackSearch*)data)->found;
}

static bool FunctionBodyContainsUnexpandedPack(ASTNode* body) {
  UnexpandedPackSearch search = {0};
  ASTNodeVisit(body, FindUnexpandedPackInFunctionBody, 0, &search);
  return search.found;
}

static const char* FunctionEmitName(Symbol* symbol) {
  if (symbol == NULL) {
    return "";
  }
  if (SymbolHasAsmName(symbol)) {
    return SymbolAsmName(symbol);
  }
  return symbol->name.value;
}

// The name a symbol is referenced and emitted by, and its length.
static const char* SymbolReferenceNameAndLength(Symbol* symbol,
                                                size_t* length) {
  if (SymbolHasAsmName(symbol)) {
    const char* asm_name = SymbolAsmName(symbol);
    *length = strlen(asm_name);
    return asm_name;
  }
  *length = symbol->name.length;
  return symbol->name.value;
}

static bool SymbolNameIsIn(struct CompilerStringIndex* index, Symbol* symbol) {
  size_t length;
  const char* name = SymbolReferenceNameAndLength(symbol, &length);
  return CompilerStringIndexContainsSegment(index, name, length);
}

static bool FunctionAsmNameAlreadyEmitted(const char* asm_name) {
  return CompilerStringIndexContains(
      compiler->emitted_function_name_index, asm_name);
}

static void CompileReferencedInlineFunctions(Syntax* syntax);

void CompilerMarkFunctionReferenced(Symbol* symbol) {
  if (compiler == NULL || symbol == NULL || symbol->type == NULL ||
      !TypeIsFunction(symbol->type)) {
    return;
  }
  TypeEnsureTemplateMemberFunctionDefinition(&compiler->syntax, symbol);
  // Do not assign an asm name here.  Compiler-invented runtime declarations
  // deliberately have an empty asm_name so they retain their ABI spelling
  // (for example __davecc_throw rather than a C++-mangled name).
  size_t asm_name_length;
  const char* asm_name = SymbolReferenceNameAndLength(symbol, &asm_name_length);
  bool first_reference = !CompilerStringIndexContainsSegment(
      compiler->referenced_function_name_index, asm_name, asm_name_length);
  if (first_reference && symbol->is_imported_module_symbol &&
      StorageIs(symbol->storage, STO(static)) &&
      symbol->type->info.function.template_origin != NULL &&
      symbol->type->info.function.body != NULL) {
    // An internal-linkage template specialization imported with a module is
    // local to the importing translation unit.  Its serialized body cannot be
    // satisfied by the module object's private definition, so emit a local
    // copy when this importer first references it.
    CompilerQueuePendingFunctionDefinition(symbol);
  }
  if (first_reference &&
      CompilerStringIndexInsert(compiler->referenced_function_name_index,
                                asm_name, symbol)) {
    VectorAppend(&compiler->referenced_function_asm_names,
                 NewString(asm_name));
  }
}

void CompilerMarkVariableReferenced(Symbol* symbol) {
  if (compiler == NULL || symbol == NULL || symbol->type == NULL ||
      TypeIsFunction(symbol->type) || symbol->flags.is_local ||
      symbol->flags.is_temp || symbol->flags.is_argument) {
    return;
  }
  TypeEnsureStaticDataMemberDefinition(&compiler->syntax, symbol);
  const char* asm_name = SymbolAsmNameOrName(symbol);
  if (CompilerStringIndexInsert(compiler->referenced_variable_name_index,
                                asm_name, symbol)) {
    VectorAppend(&compiler->referenced_variable_asm_names,
                 NewString(asm_name));
  }
}

void CompilerRegisterLazyCXXStatic(InitializedStaticVariable* var) {
  if (compiler == NULL || var == NULL) {
    return;
  }
  for (size_t i = 0; i < compiler->cxx_lazy_static_variables.length; i++) {
    if (compiler->cxx_lazy_static_variables.value.p[i] == var) {
      return;
    }
  }
  VectorAppend(&compiler->cxx_lazy_static_variables, var);
}

static const char* SymbolReferenceName(Symbol* symbol) {
  if (symbol == NULL) {
    return NULL;
  }
  return SymbolAsmNameOrName(symbol);
}

static bool FunctionSymbolIsReferenced(Symbol* symbol) {
  return symbol != NULL &&
         SymbolNameIsIn(compiler->referenced_function_name_index, symbol);
}

static bool VariableSymbolIsReferenced(Symbol* symbol) {
  return symbol != NULL &&
         SymbolNameIsIn(compiler->referenced_variable_name_index, symbol);
}

static bool IsLazyCXXStatic(InitializedStaticVariable* var) {
  for (size_t i = 0; i < compiler->cxx_lazy_static_variables.length; i++) {
    if (compiler->cxx_lazy_static_variables.value.p[i] == var) {
      return true;
    }
  }
  return false;
}

// Compiler-generated vtables and RTTI records form a graph through their
// symbol initializers. Follow that graph only from metadata referenced by real
// code. A retained vtable also makes each virtual function in its slots
// reachable; an adjustor thunk in a slot makes its target reachable.
static void MarkReferencedCXXMetadataDependencies(void) {
  for (size_t i = 0; i < compiler->initialized_static_variables.length; i++) {
    InitializedStaticVariable* var =
        compiler->initialized_static_variables.value.p[i];
    if (var == NULL ||
        (IsLazyCXXStatic(var) &&
         !VariableSymbolIsReferenced(var->symbol))) {
      continue;
    }
    for (size_t j = 0; j < var->initializers.length; j++) {
      Initializer* init = var->initializers.value.p[j];
      if (init == NULL || init->type != kInitTypeSymbol ||
          init->value.symbol == NULL) {
        continue;
      }
      if (TypeIsFunction(init->value.symbol->type)) {
        CompilerMarkFunctionReferenced(init->value.symbol);
      } else {
        CompilerMarkVariableReferenced(init->value.symbol);
      }
    }
  }

  for (size_t i = 0; i < compiler->cxx_this_adjustor_thunks.length; i++) {
    CXXThisAdjustorThunk* thunk =
        compiler->cxx_this_adjustor_thunks.value.p[i];
    if (thunk != NULL && FunctionSymbolIsReferenced(thunk->thunk)) {
      CompilerMarkFunctionReferenced(thunk->target);
    }
  }
}

static bool FunctionDefinitionIsODRDiscardable(TypeRecord* type) {
  return CompilerIsCXX() && type != NULL && TypeIsFunction(type) &&
         (type->info.function.is_inline ||
          type->info.function.template_origin != NULL);
}

static bool TypeContainsUninstantiatedClassTemplate(TypeRecord* type);

// A function template, or a member or hidden friend of a class template
// pattern.  Only its instantiations have code.
static bool FunctionDefinitionIsTemplatePattern(Symbol* symbol,
                                                TypeRecord* type) {
  return TypeContainsTemplateParameter(type) ||
         TypeContainsUninstantiatedClassTemplate(type) ||
         FunctionBodyContainsUnexpandedPack(type->info.function.body) ||
         (symbol->flags.is_template &&
          type->info.function.template_origin == NULL);
}

static bool StaticFunctionIsDiscardable(Symbol* symbol, TypeRecord* type) {
  if (!OptLevel1() || symbol == NULL || type == NULL || !TypeIsFunction(type) ||
      type->info.function.body == NULL ||
      !StorageIs(symbol->storage, STO(static)) || symbol->flags.invented ||
      symbol->flags.is_template ||
      type->info.function.cxx_member_owner != NULL ||
      FunctionDefinitionIsTemplatePattern(symbol, type) ||
      compiler->lto_ir_only) {
    return false;
  }
  if (SymbolHasAttribute(symbol, "used") ||
      SymbolHasAttribute(symbol, "retain") ||
      SymbolHasAttribute(symbol, "constructor") ||
      SymbolHasAttribute(symbol, "destructor") ||
      SymbolHasAttribute(symbol, "section") ||
      SymbolHasAttribute(symbol, "alias") ||
      SymbolHasAttribute(symbol, "ifunc")) {
    return false;
  }
  return true;
}

static bool FunctionDefinitionIsDiscardable(Symbol* symbol, TypeRecord* type) {
  return FunctionDefinitionIsODRDiscardable(type) ||
         StaticFunctionIsDiscardable(symbol, type);
}

// File-scope assembly can refer to a static function that nothing else uses.
// The assembly may follow the function, so this is settled only at the end of
// the translation unit, when the deferred definitions are considered.
static bool ToplevelAsmNamesFunction(Symbol* symbol) {
  if (!StorageIs(symbol->storage, STO(static))) {
    return false;
  }
  const char* name = FunctionEmitName(symbol);
  for (size_t i = 0; name != NULL && i < compiler->toplevel_asm.length; i++) {
    String* text = compiler->toplevel_asm.value.p[i];
    if (strstr(text->value, name) != NULL) {
      return true;
    }
  }
  return false;
}

static bool FunctionDefinitionNeedsNativeCode(Symbol* symbol,
                                              TypeRecord* type) {
  if (symbol == NULL || type == NULL || !TypeIsFunction(type)) {
    return false;
  }
  // An explicit specialization is an ordinary externally visible definition,
  // not a discardable implicit instantiation.
  if (symbol->flags.is_explicit_specialization &&
      !StorageIs(symbol->storage, STO(static))) {
    return true;
  }
  // Preserve non-static C inline linkage rules; ODR-discardable C++ inline
  // definitions and optimizing-mode internal-linkage static functions are
  // emitted only when reachable from the translation unit's roots.
  if (!FunctionDefinitionIsDiscardable(symbol, type)) {
    return true;
  }
  // A module/header-unit object must provide exported inline definitions for
  // importers.  Their bodies may reference internal-linkage helpers that are
  // intentionally not imported as names.  Template patterns are exported as
  // syntax for importers to instantiate.
  if (symbol->flags.is_exported || compiler->module_header) {
    return !FunctionDefinitionIsTemplatePattern(symbol, type);
  }
  return SymbolNameIsIn(compiler->referenced_function_name_index, symbol) ||
         ToplevelAsmNamesFunction(symbol);
}

static bool VariableDefinitionIsODRDiscardable(Symbol* symbol) {
  if (!CompilerIsCXX() || symbol == NULL || symbol->flags.is_local ||
      symbol->flags.is_exported || compiler->module_header ||
      TypeHasNonTrivialDestructor(symbol->type)) {
    return false;
  }
  if (symbol->flags.is_constexpr && SymbolHasWeakBinding(symbol)) {
    return true;
  }
  bool internal =
      StorageIs(symbol->storage, STO(static)) ||
      ((TypeIsConst(symbol->type) || symbol->flags.is_constexpr) &&
       !StorageIs(symbol->storage, STO(extern)));
  return SymbolPointerInVector(&compiler->cxx_no_op_initialized_variables,
                               symbol) &&
         (internal || SymbolHasWeakBinding(symbol));
}

static bool VariableDefinitionNeedsStorage(Symbol* symbol) {
  if (!VariableDefinitionIsODRDiscardable(symbol)) {
    return true;
  }
  return SymbolNameIsIn(compiler->referenced_variable_name_index, symbol);
}

static bool MarkReferencedSymbolInAST(ASTNode* node, void* data,
                                      int child_id, VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (node == NULL || mode != kVisitPreChildren) {
    return true;
  }
  Symbol* symbol = NULL;
  if (node->op == AST_OP(identifier)) {
    symbol = ((IdentifierASTNode*)node)->symbol;
  } else if (node->op == AST_OP(structmember)) {
    StructMember* member = ((StructMemberASTNode*)node)->member;
    symbol = member != NULL ? member->symbol : NULL;
  }
  if (symbol != NULL && symbol->type != NULL &&
      TypeIsFunction(symbol->type)) {
    // A body not yet analyzed can still name the template from parse-time
    // lookup.  Analysis selects the specialization, which is marked then; the
    // pattern itself never gets code.
    if (!symbol->flags.is_template) {
      CompilerMarkFunctionReferenced(symbol);
    }
  } else if (symbol != NULL) {
    CompilerMarkVariableReferenced(symbol);
  }
  return true;
}

static void MarkReferencesInAST(ASTNode* node) {
  if (node != NULL) {
    ASTNodeVisit(node, MarkReferencedSymbolInAST, 0, NULL);
  }
}

static void MarkFunctionsReferencedByBody(TypeRecord* function) {
  if (function != NULL && TypeIsFunction(function) &&
      function->info.function.body != NULL &&
      !function->info.function.references_marked) {
    // The global reference sets only grow.  Once this body's outgoing edges
    // have been added, rescanning it in later fixed-point iterations cannot
    // discover anything new.
    function->info.function.references_marked = true;
    MarkReferencesInAST(function->info.function.body);
  }
}

static bool TemplateArgumentContainsUninstantiatedClassTemplate(
    TemplateArgument* argument) {
  if (argument == NULL) {
    return false;
  }
  if (TypeContainsUninstantiatedClassTemplate(argument->type)) {
    return true;
  }
  for (size_t i = 0; argument->pack_arguments != NULL &&
                     i < argument->pack_arguments->length; i++) {
    if (TemplateArgumentContainsUninstantiatedClassTemplate(
            argument->pack_arguments->value.p[i])) {
      return true;
    }
  }
  return false;
}

static bool StructIsUninstantiatedClassTemplate(Struct* str) {
  return str->is_template &&
         (str->tag_symbol == NULL || str->tag_symbol->type == NULL ||
          str->tag_symbol->type->template_arguments == NULL);
}

static bool TypeContainsUninstantiatedClassTemplate(TypeRecord* type) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (TypeIsStructOrUnion(current) && current->info.struct_info != NULL) {
      Struct* str = current->info.struct_info;
      if (current->template_arguments == NULL &&
          StructIsUninstantiatedClassTemplate(str)) {
        return true;
      }
      // A class nested in a class template pattern (`iota_view<W>::__iterator`)
      // is as dependent as its enclosing template.
      for (Struct* parent = str->lexical_parent; parent != NULL;
           parent = parent->lexical_parent) {
        if (StructIsUninstantiatedClassTemplate(parent)) {
          return true;
        }
      }
    }
    for (size_t i = 0; current->template_arguments != NULL &&
                       i < current->template_arguments->length; i++) {
      if (TemplateArgumentContainsUninstantiatedClassTemplate(
              current->template_arguments->value.p[i])) {
        return true;
      }
    }
    if (TypeIsFunction(current)) {
      for (size_t i = 0; i < current->info.function.prototype.length; i++) {
        Symbol* formal = current->info.function.prototype.value.p[i];
        if (formal != NULL &&
            TypeContainsUninstantiatedClassTemplate(formal->type)) {
          return true;
        }
      }
    }
  }
  return false;
}

static void AddFunctionCode(void* code) {
  if (code != NULL && compiler->target->stream_function != NULL &&
      compiler->target->stream_function(compiler, code)) {
    return;
  }
  VectorAppend(&compiler->functions, code);
}

static bool GenerateFunctionDefinition(Syntax* syntax,
                                       VariableDeclarationASTNode* decl) {
  if (compiler->syntax_only || NumErrors() != 0) {
    return false;
  }
  if (FunctionAsmNameAlreadyEmitted(FunctionEmitName(decl->symbol))) {
    return false;
  }
  bool unnamed_cxx_function =
      CompilerIsCXX() && !SymbolHasAsmName(decl->symbol) &&
      !decl->symbol->flags.invented && !decl->symbol->flags.is_c_linkage &&
      strcmp(decl->symbol->name.value, "main") != 0 &&
      strncmp(decl->symbol->name.value, "__", 2) != 0;
  if (FunctionDefinitionIsTemplatePattern(decl->symbol, decl->base.type) ||
      unnamed_cxx_function ||
      (decl->base.type->info.function.is_inline &&
       !decl->symbol->flags.is_inline_defn) ||
      !FunctionDefinitionNeedsNativeCode(decl->symbol, decl->base.type)) {
    return false;
  }

  TypeRecord* saved_current_function = compiler->current_function;
  Struct* saved_class_access_context =
      compiler->current_class_access_context;
  compiler->current_function = decl->base.type;
  compiler->current_class_access_context =
      decl->base.type->info.function.cxx_member_owner;

  if (compiler->debug_output) {
    SymbolSetDIE(decl->symbol,
                 BuildDebugInfo(&compiler->debug_builder, decl->symbol,
                                DW_TAG(subprogram)));
  }
  GiveTranslationUnitLocalLinkage(decl->symbol);
  SyntaxPrepareCXXLocalStatics(syntax, decl->base.type);
  Generator codegen;
  GeneratorInit(&codegen, syntax, compiler->current_function);
  if (compiler->lto_ir_only) {
    GenerateFunctionIR(&codegen);
    if (compiler->lto_module == NULL) {
      compiler->lto_module = LTOModuleCreate();
    }
    LTOModuleAddFunction(compiler->lto_module, &codegen);
    const char* emit_name = FunctionEmitName(decl->symbol);
    VectorAppend(&compiler->emitted_function_asm_names, NewString(emit_name));
    CompilerStringIndexInsert(compiler->emitted_function_name_index, emit_name,
                              decl->symbol);
    VectorAppend(&compiler->emitted_function_symbols, decl->symbol);
    decl->base.type->info.function.native_code_emitted = true;
    AddLocalStatics(syntax, decl->base.type);
    GeneratorDestruct(&codegen);
  } else {
    void* code = GenerateFunction(&codegen);
    if (code != NULL) {
      AddFunctionCode(code);
      const char* emit_name = FunctionEmitName(decl->symbol);
      VectorAppend(&compiler->emitted_function_asm_names, NewString(emit_name));
      CompilerStringIndexInsert(compiler->emitted_function_name_index, emit_name,
                                decl->symbol);
      VectorAppend(&compiler->emitted_function_symbols, decl->symbol);
      decl->base.type->info.function.native_code_emitted = true;

      if (compiler->debug_output) {
        BuildDebugInfoAfterCodegen(&compiler->debug_builder, decl->symbol);
      }
    }
    AddLocalStatics(syntax, decl->base.type);
    GeneratorDestruct(&codegen);
  }
  SyntaxRegisterFunctionInitFiniAttributes(syntax, decl->symbol);
  compiler->current_function = saved_current_function;
  compiler->current_class_access_context = saved_class_access_context;
  return true;
}

/* DAVECC_PROFILE=1 times the per-declaration pipeline and logs resident
 * memory each time it grows by 256MB.  Off unless that variable is set, so
 * ordinary compiles do not pay for the clocks. */
static bool profile_enabled = false;
static uint64_t profile_parse_ns = 0;
static uint64_t profile_decl_ns = 0;
static uint64_t profile_pending_ns = 0;
static uint64_t profile_after_ns = 0;
static uint64_t profile_semantic_ns = 0;
static uint64_t profile_codegen_ns = 0;
static uint64_t profile_n_parse = 0;
static uint64_t profile_n_decl = 0;
static uint64_t profile_n_pending = 0;
static uint64_t profile_n_semantic = 0;
static uint64_t profile_n_codegen = 0;
static uint64_t profile_next_rss_mark = 0;

typedef struct {
  uint64_t ns;
  SourceLocation location;
  const char* phase;
  const char* name;
} ProfileHit;

static ProfileHit profile_hits[16];

static uint64_t ProfileNow(void) {
  if (!profile_enabled) {
    return 0;
  }
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint64_t ProfileSince(uint64_t start) {
  if (!profile_enabled || start == 0) {
    return 0;
  }
  uint64_t now = ProfileNow();
  return now > start ? now - start : 0;
}

static void ProfileRemember(uint64_t ns, SourceLocation location,
                            const char* phase, const char* name) {
  if (!profile_enabled || ns < 2000000ull) {
    return;
  }
  size_t slot = 0;
  if (profile_hits[15].ns != 0) {
    slot = 15;
    for (size_t i = 0; i < 16; i++) {
      if (profile_hits[i].ns < profile_hits[slot].ns) {
        slot = i;
      }
    }
    if (ns <= profile_hits[slot].ns) {
      return;
    }
  } else {
    while (slot < 16 && profile_hits[slot].ns != 0) {
      slot++;
    }
    if (slot == 16) {
      return;
    }
  }
  profile_hits[slot].ns = ns;
  profile_hits[slot].location = location;
  profile_hits[slot].phase = phase;
  profile_hits[slot].name = name;
}

static uint64_t ProfileResidentBytes(void) {
#ifdef __APPLE__
  struct mach_task_basic_info info;
  mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
  if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info,
                &count) != KERN_SUCCESS) {
    return 0;
  }
  return info.resident_size;
#else
  return 0;
#endif
}

static uint64_t ProfileAllocatedBytes(void) {
#ifdef __APPLE__
  malloc_statistics_t stats;
  malloc_zone_statistics(NULL, &stats);
  return stats.size_in_use;
#else
  return 0;
#endif
}

static void ProfileNoteMemory(SourceLocation location) {
  if (!profile_enabled) {
    return;
  }
  uint64_t rss = ProfileResidentBytes();
  if (profile_next_rss_mark == 0) {
    profile_next_rss_mark = 256ull << 20;
  }
  if (rss < profile_next_rss_mark) {
    return;
  }
  const char* filename = NULL;
  int lineno = 0;
  int start = 0;
  int end = 0;
  DecodeSourceLocation(location, &filename, &lineno, &start, &end);
  fprintf(stderr,
          "DAVECC_PROFILE rss=%lluMB alloc=%lluMB ast=%lluMB types=%lluMB "
          "at %s:%d\n",
          (unsigned long long)(rss >> 20),
          (unsigned long long)(ProfileAllocatedBytes() >> 20),
          (unsigned long long)(ASTArenaBytes() >> 20),
          (unsigned long long)(TypeArenaBytes() >> 20),
          filename != NULL ? filename : "?", lineno);
  while (profile_next_rss_mark <= rss) {
    profile_next_rss_mark += 256ull << 20;
  }
}

static void ProfileReport(void) {
  if (!profile_enabled) {
    return;
  }
  fprintf(stderr,
          "DAVECC_PROFILE parse=%.2fs n=%llu decl=%.2fs n=%llu "
          "pending=%.2fs n=%llu after=%.2fs\n",
          profile_parse_ns / 1e9, (unsigned long long)profile_n_parse,
          profile_decl_ns / 1e9, (unsigned long long)profile_n_decl,
          profile_pending_ns / 1e9, (unsigned long long)profile_n_pending,
          profile_after_ns / 1e9);
  fprintf(stderr,
          "DAVECC_PROFILE semantic=%.2fs n=%llu codegen=%.2fs n=%llu "
          "rss=%lluMB alloc=%lluMB ast=%lluMB nodes=%llu types=%lluMB\n",
          profile_semantic_ns / 1e9, (unsigned long long)profile_n_semantic,
          profile_codegen_ns / 1e9, (unsigned long long)profile_n_codegen,
          (unsigned long long)(ProfileResidentBytes() >> 20),
          (unsigned long long)(ProfileAllocatedBytes() >> 20),
          (unsigned long long)(ASTArenaBytes() >> 20),
          (unsigned long long)ASTArenaNodeCount(),
          (unsigned long long)(TypeArenaBytes() >> 20));
  fprintf(stderr,
          "DAVECC_PROFILE types full=%llu short=%llu copies=%llu shares=%llu "
          "intern_hits=%llu intern_misses=%llu\n",
          (unsigned long long)TypeArenaFullAllocCount(),
          (unsigned long long)TypeArenaShortAllocCount(),
          (unsigned long long)TypeRecordCopyCount(),
          (unsigned long long)TypeRecordShareCount(),
          (unsigned long long)TypeRecordInternHitCount(),
          (unsigned long long)TypeRecordInternMissCount());
#ifdef __APPLE__
  fprintf(stderr, "DAVECC_PROFILE image-base %p\n",
          (void*)_dyld_get_image_header(0));
#endif
  TypeRecordProfileCensus(stderr);
  TypeRecordProfileReport(stderr, 40);
  for (size_t i = 0; i < 16; i++) {
    for (size_t j = i + 1; j < 16; j++) {
      if (profile_hits[j].ns > profile_hits[i].ns) {
        ProfileHit tmp = profile_hits[i];
        profile_hits[i] = profile_hits[j];
        profile_hits[j] = tmp;
      }
    }
  }
  for (size_t i = 0; i < 16; i++) {
    if (profile_hits[i].ns == 0) {
      break;
    }
    const char* filename = NULL;
    int lineno = 0;
    int start = 0;
    int end = 0;
    DecodeSourceLocation(profile_hits[i].location, &filename, &lineno, &start,
                         &end);
    fprintf(stderr, "DAVECC_PROFILE slow %s %.2fs %s %s:%d\n",
            profile_hits[i].phase, profile_hits[i].ns / 1e9,
            profile_hits[i].name != NULL ? profile_hits[i].name : "?",
            filename != NULL ? filename : "?", lineno);
  }
}

static void CompileFunctionDefinitionNode(
    Syntax* syntax, VariableDeclarationASTNode* decl) {
  if (FunctionAsmNameAlreadyEmitted(FunctionEmitName(decl->symbol))) {
    if (decl->base.type != NULL && TypeIsFunction(decl->base.type)) {
      decl->base.type->info.function.native_code_emitted = true;
    }
    return;
  }
  CheckMainSignature(syntax, decl->symbol);

  TypeRecord* saved_current_function = compiler->current_function;
  Struct* saved_class_access_context =
      compiler->current_class_access_context;

  // A lambda whose captures were still placeholders at parse time is queued
  // again once FinishAutoLambdaCaptureFields has concrete field types.
  // Compiling it earlier emits the body against recovery types.  If this is
  // the last pending definition, compile anyway so a never-deduced capture
  // cannot spin the drain loop.
  if (decl->base.type != NULL && TypeIsFunction(decl->base.type) &&
      decl->symbol != NULL && decl->symbol->name.value != NULL &&
      strcmp(decl->symbol->name.value, "operator()") == 0) {
    Struct* owner = decl->base.type->info.function.cxx_member_owner;
    if (owner != NULL && owner->tag_symbol != NULL &&
        owner->tag_symbol->flags.invented &&
        owner->lambda_body_needs_reanalysis &&
        compiler->pending_template_instantiation_head <
            compiler->pending_template_instantiations.length) {
      CompilerQueuePendingFunctionDefinition(decl->symbol);
      return;
    }
  }
  compiler->current_function = decl->base.type;
  if (decl->base.type != NULL && TypeIsFunction(decl->base.type)) {
    compiler->current_class_access_context =
        decl->base.type->info.function.cxx_member_owner;
  }

  // An inline definition is analyzed when it is parsed and generated later,
  // once the reference closure shows it is needed.
  bool analyze = decl->base.type == NULL || !TypeIsFunction(decl->base.type) ||
                 !decl->base.type->info.function.body_analyzed;
  if (analyze) {
    uint64_t profile_t0 = ProfileNow();
    SemanticAnalyzeFunction(syntax, (ASTNode*)decl);
    uint64_t profile_dt = ProfileSince(profile_t0);
    profile_semantic_ns += profile_dt;
    profile_n_semantic++;
    ProfileRemember(
        profile_dt,
        decl->symbol != NULL ? decl->symbol->location : decl->base.location,
        "semantic", decl->symbol != NULL ? decl->symbol->name.value : NULL);
    if (decl->base.type != NULL && TypeIsFunction(decl->base.type)) {
      decl->base.type->info.function.body_analyzed = true;
    }
    if (compiler->print_front_end) {
      SymbolPrintDetails(decl->symbol, true, compiler->ast_output_file);
    }
  }
  compiler->current_function = saved_current_function;
  compiler->current_class_access_context = saved_class_access_context;
  if (decl->base.type == NULL || !TypeIsFunction(decl->base.type)) {
    return;
  }
  // Reference closure controls which discardable definitions reach code
  // generation. A syntax-only compilation returns before that phase.
  if (!compiler->syntax_only &&
      !FunctionDefinitionIsDiscardable(decl->symbol, decl->base.type)) {
    MarkFunctionsReferencedByBody(decl->base.type);
  }
  if (!(decl->base.type->info.function.is_consteval ||
        (decl->base.type->info.function.is_constexpr &&
         TypeIsConstevalOnly(decl->base.type)))) {
    uint64_t profile_t0 = ProfileNow();
    GenerateFunctionDefinition(syntax, decl);
    uint64_t profile_dt = ProfileSince(profile_t0);
    profile_codegen_ns += profile_dt;
    profile_n_codegen++;
    ProfileRemember(
        profile_dt,
        decl->symbol != NULL ? decl->symbol->location : decl->base.location,
        "codegen", decl->symbol != NULL ? decl->symbol->name.value : NULL);
  }
}

static void CompileDeclarationNode(Syntax* syntax, ASTNode* node) {
  if (node != NULL) {
    // Retain the root so the whole AST can be torn down at CompilerDestruct.
    VectorAppend(&compiler->declaration_asts, node);
    if (node->op == AST_OP(consteval_block)) {
      SemanticAnalyzeConstevalBlock((ConstevalBlockASTNode*)node);
      return;
    }
    if (node->op == AST_OP(asm)) {
      AsmASTNode* asm_node = (AsmASTNode*)node;
      if (asm_node->text != NULL && asm_node->text->value != NULL) {
        VectorAppend(&compiler->toplevel_asm, NewString(asm_node->text->value));
      }
      return;
    }
    // 'node' will be a declaration list containing declarations.
    if (node->op == AST_OP(decl_list)) {
      DeclarationListASTNode* decls = (DeclarationListASTNode*)node;
      size_t num_decls = decls->declarations->length;
      for (size_t i = 0; i < num_decls; i++) {
        ASTNode* decl_node = decls->declarations->value.p[i];
        if (decl_node != NULL && decl_node->op == AST_OP(consteval_block)) {
          SemanticAnalyzeConstevalBlock((ConstevalBlockASTNode*)decl_node);
          continue;
        }
        if (decl_node == NULL || decl_node->op != AST_OP(vardecl)) {
          continue;
        }
        VariableDeclarationASTNode* decl =
            (VariableDeclarationASTNode*)decl_node;
        if (decl->symbol == NULL) {
          continue;
        }

        if (decl->symbol->flags.is_template) {
          continue;
        }
        if (IsFunctionOrInlineDefinition(decl->symbol)) {
          CompileFunctionDefinitionNode(syntax, decl);
        } else {
          // Declaration is a variable or extern function.
          if (TypeIsFunction(decl->base.type)) {
            // Function declaration, not a definition.
          } else if (SymbolHasAttribute(decl->symbol, "alias")) {
            // GNU alias: the remainder emitter publishes the alias.
          } else {
            if (StorageIs(decl->symbol->storage, STO(typedef))) {
              if (compiler->debug_output) {
                SymbolSetDIE(decl->symbol,
                             BuildDebugInfo(&compiler->debug_builder,
                                            decl->symbol, DW_TAG(typedef)));
                BuildDebugInfoAfterCodegen(&compiler->debug_builder,
                                             decl->symbol);
              }
              continue;
            }
            // Declaration is a variable.
            if (decl->symbol->type != NULL) {
              decl->symbol->type = SemanticResolveDependentSpliceType(
                  decl->symbol->type, (ASTNode*)decl);
            }
            if (TypeIsVoid(decl->symbol->type)) {
              SemanticError((ASTNode*)decl,
                            "Cannot declare a variable with void type");
            }
            if (decl->symbol->flags.is_defined || decl->symbol->flags.is_tentative_decl) {
              // Extern or static variable definition.
              GiveTranslationUnitLocalLinkage(decl->symbol);
              // An out-of-class static data member definition is in the scope
              // of its class, so its initializer may call a private
              // constructor (`const HeapRegionType HeapRegionType::Eden =
              // HeapRegionType(EdenTag);`).
              Struct* saved_static_member_access =
                  compiler->current_class_access_context;
              if (CompilerIsCXX() &&
                  SymbolExtraOf(decl->symbol)->static_data_member_class !=
                      NULL) {
                compiler->current_class_access_context =
                    SymbolExtraOf(decl->symbol)->static_data_member_class;
              }
              ASTNode* default_image = NULL;
              if (decl->initializer == NULL) {
                ASTNode* construct =
                    CXXGlobalDefaultConstructorCall(decl->symbol);
                default_image =
                    CXXGlobalConstantObjectImage(decl->symbol, construct);
                if (default_image != NULL) {
                  decl->initializer = construct;
                } else {
                  ASTNodeDelete(construct);
                }
              }
              if (decl->initializer == NULL) {
                // No initializer.  Add as unitialized static variable.
                // Tentative `int x;` in a later LTO TU reuses the same
                // Symbol*, so skip a second BSS entry.
                if (!LocalStaticAlreadyRegistered(decl->symbol)) {
                  if (!AddStaticZeroImage(decl->symbol)) {
                    UninitializedStaticVariable* var =
                        malloc(sizeof(UninitializedStaticVariable));
                    var->symbol = decl->symbol;
                    var->is_global =
                        !StorageIs(decl->symbol->storage, STO(static));
                    var->is_weak = SymbolHasWeakBinding(decl->symbol);
                    var->size = decl->symbol->type != NULL
                                    ? decl->symbol->type->size
                                    : 0;
                    var->alignment = SymbolEffectiveAlignment(decl->symbol);
                    var->is_tls = StorageIs(decl->symbol->storage, STO(thread));
                    var->is_local = decl->symbol->flags.is_local;
                    VectorAppend(&compiler->uninitialized_static_variables,
                                 var);
                  }
                  RegisterCXXGlobalObject(decl->symbol, false);
                }
              } else {
                decl->symbol->flags.is_tentative_decl = false;
                if (TypeContainsAuto(decl->symbol->type)) {
                  decl->initializer = SemanticAnalyzeDeducedInitializer(
                      decl->symbol, decl->initializer);
                  if (!SemanticDeduceAutoType(decl->symbol, decl->initializer,
                                              (ASTNode*)decl)) {
                    compiler->current_class_access_context =
                        saved_static_member_access;
                    continue;
                  }
                  ASTNodeSetType((ASTNode*)decl, decl->symbol->type);
                }
                if (TypeIsConstevalOnly(decl->symbol->type)) {
                  if (!decl->symbol->flags.is_constexpr) {
                    SemanticError(
                        (ASTNode*)decl,
                        "A variable of consteval-only reflection type must be "
                        "declared constexpr");
                  }
                  ASTNode* reflection_expr =
                      ConstexprInitializerExpression(decl->initializer);
                  reflection_expr = AnalyzeExpression(reflection_expr);
                  ReflectionValue* reflection =
                      TypeIsReflection(decl->symbol->type)
                          ? SemanticEvaluateReflection(reflection_expr)
                          : SemanticReflectionValueFromExpression(
                                reflection_expr);
                  if (TypeIsReflection(decl->symbol->type) &&
                      reflection != NULL) {
                    decl->symbol->value.other = reflection;
                    decl->symbol->flags.value_set = true;
                  } else if (!TypeIsReflection(decl->symbol->type) &&
                             ConstexprEvaluateObjectConstantForSymbol(
                                 decl->symbol, decl->initializer)) {
                    decl->symbol->flags.value_set = true;
                  } else if (!ExpressionIsTemplateDependent(reflection_expr)) {
                    SemanticError(
                        (ASTNode*)decl,
                        "consteval-only reflection initializer is not a "
                        "constant expression");
                  }
                  // Reflection values have no runtime representation.
                  compiler->current_class_access_context =
                      saved_static_member_access;
                  continue;
                }
                ASTNode* constant_image =
                    default_image != NULL ? default_image
                    : CompilerIsCXX()     ? CXXGlobalConstantObjectImage(
                                            decl->symbol, decl->initializer)
                                          : NULL;
                bool constant_object_image = constant_image != NULL;
                if (CompilerIsCXX() && TypeIsStructOrUnion(decl->symbol->type) &&
                    CXXInitializerIsNoOpDefaultConstructor(
                        decl->symbol, decl->initializer)) {
                  RecordCXXNoOpInitializedVariable(decl->symbol);
                }
                if (CompilerIsCXX() && TypeIsStructOrUnion(decl->symbol->type) &&
                    decl->initializer != NULL &&
                    decl->initializer->op == AST_OP(call) &&
                    !constant_object_image) {
                  if (!AddStaticZeroImage(decl->symbol)) {
                    UninitializedStaticVariable* var =
                        malloc(sizeof(UninitializedStaticVariable));
                    var->symbol = decl->symbol;
                    var->is_global =
                        !StorageIs(decl->symbol->storage, STO(static));
                    var->is_weak = SymbolHasWeakBinding(decl->symbol);
                    var->size = decl->symbol->type->size;
                    var->alignment = SymbolEffectiveAlignment(decl->symbol);
                    var->is_tls = StorageIs(decl->symbol->storage, STO(thread));
                    var->is_local = decl->symbol->flags.is_local;
                    VectorAppend(&compiler->uninitialized_static_variables,
                                 var);
                  }

                  if (CXXInitializerIsNoOpDefaultConstructor(
                          decl->symbol, decl->initializer)) {
                    RecordCXXNoOpInitializedVariable(decl->symbol);
                    decl->initializer = NULL;
                    compiler->current_class_access_context =
                        saved_static_member_access;
                    continue;
                  }
                  ASTNode* constructor = decl->initializer;
                  decl->initializer = NULL;
                  ASTNode* call = NewExpressionStatementASTNode(
                      constructor, constructor->location);
                  RegisterCXXGlobalInitialization(decl->symbol, call);
                  compiler->current_class_access_context =
                      saved_static_member_access;
                  continue;
                }
                if (SymbolIsThreadLocal(decl->symbol) &&
                    (CXXThreadLocalInitializerIsDynamic(decl->initializer) ||
                     CXXGlobalAggregateMayConstructAtRuntime(decl->symbol))) {
                  CompleteCXXDynamicArrayBound(decl->symbol, decl->initializer);
                  if (!AddStaticZeroImage(decl->symbol)) {
                    UninitializedStaticVariable* var =
                        malloc(sizeof(UninitializedStaticVariable));
                    var->symbol = decl->symbol;
                    var->is_global =
                        !StorageIs(decl->symbol->storage, STO(static));
                    var->is_weak = SymbolHasWeakBinding(decl->symbol);
                    var->size = decl->symbol->type->size;
                    var->alignment = SymbolEffectiveAlignment(decl->symbol);
                    var->is_tls = StorageIs(decl->symbol->storage, STO(thread));
                    var->is_local = decl->symbol->flags.is_local;
                    VectorAppend(&compiler->uninitialized_static_variables,
                                 var);
                  }

                  ASTNode* dynamic_init =
                      CXXThreadLocalDynamicInitStatement(decl->symbol,
                                                         decl->initializer);
                  decl->initializer = NULL;
                  RegisterCXXThreadLocalObject(decl->symbol, dynamic_init);
                  compiler->current_class_access_context =
                      saved_static_member_access;
                  continue;
                }
                // C++ namespace-scope objects may be dynamically initialized.
                // A non-constant initializer (gtest's TEST registration call,
                // for example) runs from the process init function instead of
                // being forced into a relocation.
                // A class object whose constructor was not folded
                // (`std::string flag = ""`) is still dynamic initialization
                // even when the source expression is a constant.  Constant
                // initialization stays in place when a constexpr object image
                // was produced.  The same holds for an array of such objects.
                bool class_needs_dynamic_init = false;
                TypeRecord* object_class =
                    CXXGlobalObjectClassType(decl->symbol);
                if (CompilerIsCXX() && !decl->symbol->flags.is_constexpr &&
                    !decl->symbol->flags.is_constinit &&
                    TypeIsStructOrUnion(object_class) &&
                    object_class->info.struct_info != NULL &&
                    (object_class->info.struct_info->is_aggregate
                         ? CXXGlobalAggregateMayConstructAtRuntime(
                               decl->symbol) ||
                               (!constant_object_image &&
                                CXXStaticAggregateConstantInitFails(
                                    decl->symbol, decl->initializer))
                         : ConstexprObjectInitializerForSymbol(
                               decl->symbol, decl->initializer->location) ==
                               NULL)) {
                  class_needs_dynamic_init = true;
                }
                if (CompilerIsCXX() && !decl->symbol->flags.is_constexpr &&
                    !decl->symbol->flags.is_constinit && !constant_object_image &&
                    (CXXNamespaceInitializerIsDynamic(decl->initializer) ||
                     CXXScalarInitializedFromClassObject(decl->symbol,
                                                         decl->initializer) ||
                     class_needs_dynamic_init)) {
                  if (!VariableDefinitionIsODRDiscardable(decl->symbol)) {
                    MarkReferencesInAST(decl->initializer);
                  }
                  CompleteCXXDynamicArrayBound(decl->symbol, decl->initializer);
                  if (!AddStaticZeroImage(decl->symbol)) {
                    UninitializedStaticVariable* var =
                        malloc(sizeof(UninitializedStaticVariable));
                    var->symbol = decl->symbol;
                    var->is_global =
                        !StorageIs(decl->symbol->storage, STO(static));
                    var->is_weak = SymbolHasWeakBinding(decl->symbol);
                    var->size = decl->symbol->type->size;
                    var->alignment = SymbolEffectiveAlignment(decl->symbol);
                    var->is_tls = SymbolIsThreadLocal(decl->symbol);
                    var->is_local = decl->symbol->flags.is_local;
                    VectorAppend(&compiler->uninitialized_static_variables,
                                 var);
                  }

                  ASTNode* dynamic_init =
                      CXXThreadLocalDynamicInitStatement(decl->symbol,
                                                         decl->initializer);
                  decl->initializer = NULL;
                  RegisterCXXGlobalInitialization(decl->symbol, dynamic_init);
                  compiler->current_class_access_context =
                      saved_static_member_access;
                  continue;
                }
                if (!VariableDefinitionIsODRDiscardable(decl->symbol)) {
                  MarkReferencesInAST(decl->initializer);
                }
                ASTNode* initializer =
                    constant_image != NULL
                        ? constant_image
                        : ConstexprObjectInitializerForSymbol(
                              decl->symbol, decl->initializer->location);
                if (initializer == NULL) {
                  initializer = decl->initializer;
                }
                bool cxx_core_constant =
                    CompilerIsCXX() &&
                    (decl->symbol->flags.is_constexpr ||
                     decl->symbol->flags.is_constinit);
                if (cxx_core_constant) {
                  compiler->cxx_core_constant_depth++;
                }
                ASTNode* simplified_init = AnalyzeInitializer(
                    decl->symbol->type, initializer, true);
                if (cxx_core_constant) {
                  compiler->cxx_core_constant_depth--;
                }
                // This is an initialized static variable.  The initializer has
                // been simplified to a braced initializer containing only
                // designated initializers.
                if (compiler->print_front_end) {
                  fprintf(compiler->ast_output_file, "Initializer\n");
                  ASTNodePrint(simplified_init, 0, compiler->ast_output_file);
                }
                RemoveUninitializedStaticForSymbol(decl->symbol);
                if (!InitializedStaticAlreadyRegistered(decl->symbol)) {
                  AddInitializedStaticVariable(decl, simplified_init);
                }
                RegisterCXXGlobalObject(decl->symbol, true);
              }
              compiler->current_class_access_context =
                  saved_static_member_access;
            }
            if (compiler->debug_output) {
              // Built when the translation unit is emitted, once it is known
              // whether and under what name the variable has storage here.
              SymbolSetDIE(decl->symbol,
                           BuildDebugInfo(&compiler->debug_builder,
                                          decl->symbol, DW_TAG(variable)));
            }

          }
        }
      }
    }
  }
}

void CompilerCompileQueuedDeclaration(Syntax* syntax, ASTNode* node) {
  if (node == NULL) {
    return;
  }
  CompileDeclarationNode(syntax, node);
  (void)syntax;
}

static void ForgetUnindexedPendingTemplateInstantiation(ASTNode* node) {
  Vector* unindexed =
      &compiler->unindexed_pending_template_instantiations;
  for (size_t i = 0; i < unindexed->length; i++) {
    if (unindexed->value.p[i] == node) {
      VectorDeleteElement(unindexed, i);
      return;
    }
  }
}

// A function template specialization, or a member of a class template
// specialization (directly, through a nested class, or through a local class
// of such a function).
static bool FunctionDefinitionIsImplicitInstantiation(TypeRecord* type) {
  for (int depth = 0; depth < 32 && type != NULL && TypeIsFunction(type);
       depth++) {
    if (type->info.function.template_origin != NULL) {
      return true;
    }
    Struct* owner = type->info.function.cxx_member_owner;
    Symbol* enclosing = NULL;
    for (Struct* s = owner; s != NULL; s = s->lexical_parent) {
      if (s->tag_symbol != NULL && s->tag_symbol->type != NULL &&
          s->tag_symbol->type->template_origin != NULL) {
        return true;
      }
      if (s->access_enclosing_function != NULL) {
        enclosing = s->access_enclosing_function;
      }
    }
    if (enclosing == NULL || enclosing->type == type) {
      return false;
    }
    type = enclosing->type;
  }
  return false;
}

static bool PendingFunctionDefinitionNeedsSemanticAnalysis(
    VariableDeclarationASTNode* decl) {
  if (decl == NULL || decl->symbol == NULL || decl->base.type == NULL) {
    return true;
  }
  // Implicit instantiations are queued during parsing long before the
  // reference closure runs, and are only instantiated when they are needed
  // ([temp.inst]).  Defer them until CompileReferencedInlineFunctions proves
  // the definition is needed.  An ordinary inline function is still checked
  // whether or not it is used.
  if (FunctionDefinitionIsODRDiscardable(decl->base.type) &&
      !FunctionDefinitionNeedsNativeCode(decl->symbol, decl->base.type) &&
      FunctionDefinitionIsImplicitInstantiation(decl->base.type)) {
    return false;
  }
  return true;
}

static void CompilePendingTemplateInstantiations(Syntax* syntax) {
  Vector* pending = &compiler->pending_template_instantiations;
  compiler->pending_template_instantiation_drain_depth++;
  while (compiler->pending_template_instantiation_head < pending->length) {
    ASTNode* node =
        pending->value.p[compiler->pending_template_instantiation_head++];
    ForgetUnindexedPendingTemplateInstantiation(node);
    SyntaxResetForNewDeclaration(syntax);
    profile_n_pending++;
    if (node != NULL && node->op == AST_OP(vardecl)) {
      // Function instantiations are queued directly, avoiding a one-element
      // declaration vector and the generic declaration classifier.
      VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)node;
      VectorAppend(&compiler->declaration_asts, node);
      if (PendingFunctionDefinitionNeedsSemanticAnalysis(decl)) {
        CompileFunctionDefinitionNode(syntax, decl);
      }
    } else {
      CompileDeclarationNode(syntax, node);
    }
  }
  compiler->pending_template_instantiation_drain_depth--;
  if (compiler->pending_template_instantiation_drain_depth == 0) {
    VectorClear(pending);
    compiler->pending_template_instantiation_head = 0;
  }
}

static size_t DeclarationRootLength(ASTNode* root) {
  if (root == NULL) {
    return 0;
  }
  if (root->op == AST_OP(vardecl)) {
    return 1;
  }
  if (root->op != AST_OP(decl_list)) {
    return 0;
  }
  DeclarationListASTNode* declarations = (DeclarationListASTNode*)root;
  return declarations->declarations != NULL
             ? declarations->declarations->length
             : 0;
}

static VariableDeclarationASTNode* DeclarationRootAt(ASTNode* root,
                                                      size_t index) {
  if (root->op == AST_OP(vardecl)) {
    return index == 0 ? (VariableDeclarationASTNode*)root : NULL;
  }
  DeclarationListASTNode* declarations = (DeclarationListASTNode*)root;
  ASTNode* declaration = declarations->declarations->value.p[index];
  return declaration != NULL && declaration->op == AST_OP(vardecl)
             ? (VariableDeclarationASTNode*)declaration
             : NULL;
}

// Code generation itself records every function address it materializes.  Walk
// the retained inline definitions until that reference set reaches a fixed
// point: emitting one inline body can make further inline callees reachable.
static bool CompileDeferredCXXStaticMembers(Syntax* syntax);

typedef enum {
  kDefinitionNotDiscardable,
  kDefinitionReferencesMarked,
  kFunctionDefinitionUnreferenced,
  kVariableDefinitionUnreferenced,
} DefinitionReferenceState;

// Marks what a discardable definition references once it is itself needed.
static DefinitionReferenceState MarkReferencesOfNeededDefinition(
    VariableDeclarationASTNode* decl) {
  if (decl == NULL || decl->symbol == NULL) {
    return kDefinitionNotDiscardable;
  }
  if (IsFunctionOrInlineDefinition(decl->symbol) && decl->base.type != NULL &&
      FunctionDefinitionIsDiscardable(decl->symbol, decl->base.type)) {
    // Whether or not it is still needed, a body whose references are marked
    // has nothing more to add.
    if (decl->base.type->info.function.references_marked) {
      return kDefinitionReferencesMarked;
    }
    if (!FunctionDefinitionNeedsNativeCode(decl->symbol, decl->base.type)) {
      return kFunctionDefinitionUnreferenced;
    }
    MarkFunctionsReferencedByBody(decl->base.type);
    return kDefinitionReferencesMarked;
  }
  if (VariableDefinitionIsODRDiscardable(decl->symbol)) {
    if (!VariableDefinitionNeedsStorage(decl->symbol)) {
      return kVariableDefinitionUnreferenced;
    }
    if (!SymbolPointerInVector(&compiler->cxx_no_op_initialized_variables,
                               decl->symbol)) {
      MarkReferencesInAST(decl->initializer);
    }
    return kDefinitionReferencesMarked;
  }
  return kDefinitionNotDiscardable;
}

// A discardable definition that was not needed when the closure reached it.
typedef struct {
  VariableDeclarationASTNode* decl;
  size_t next;  // Index + 1 of the next one waiting on the same name, or 0.
} WaitingDefinition;

// Incremental state for closing the reference graph: each definition is
// visited when first seen, and again only when its name is first referenced,
// instead of rescanning every definition until nothing changes.
typedef struct {
  // Asm name -> index + 1 of the first definition waiting on it.
  struct CompilerStringIndex* waiting_functions;
  struct CompilerStringIndex* waiting_variables;
  WaitingDefinition* waiting;
  size_t waiting_length;
  size_t waiting_capacity;
  size_t next_root;
  size_t next_function_reference;
  size_t next_variable_reference;
} ReferenceClosure;

static void ReferenceClosureWait(ReferenceClosure* closure,
                                 struct CompilerStringIndex* waiting_names,
                                 VariableDeclarationASTNode* decl) {
  void** head = CompilerStringIndexValueSlot(waiting_names,
                                             SymbolReferenceName(decl->symbol));
  if (head == NULL) {
    return;
  }
  if (closure->waiting_length == closure->waiting_capacity) {
    size_t capacity =
        closure->waiting_capacity == 0 ? 256 : closure->waiting_capacity * 2;
    WaitingDefinition* waiting =
        realloc(closure->waiting, capacity * sizeof(*waiting));
    if (waiting == NULL) {
      // ReferenceClosureVerify still reaches the definition.
      return;
    }
    closure->waiting = waiting;
    closure->waiting_capacity = capacity;
  }
  closure->waiting[closure->waiting_length].decl = decl;
  closure->waiting[closure->waiting_length].next = (size_t)(uintptr_t)*head;
  closure->waiting_length++;
  *head = (void*)(uintptr_t)closure->waiting_length;
}

static void ReferenceClosureVisit(ReferenceClosure* closure,
                                  VariableDeclarationASTNode* decl) {
  switch (MarkReferencesOfNeededDefinition(decl)) {
    case kFunctionDefinitionUnreferenced:
      ReferenceClosureWait(closure, closure->waiting_functions, decl);
      break;
    case kVariableDefinitionUnreferenced:
      ReferenceClosureWait(closure, closure->waiting_variables, decl);
      break;
    case kDefinitionNotDiscardable:
    case kDefinitionReferencesMarked:
      break;
  }
}

// Revisits the definitions waiting on names referenced since the last call.
static bool ReferenceClosureRevisit(ReferenceClosure* closure,
                                    struct CompilerStringIndex* waiting_names,
                                    Vector* referenced_names, size_t* next) {
  bool progressed = false;
  while (*next < referenced_names->length) {
    String* name = referenced_names->value.p[(*next)++];
    progressed = true;
    for (size_t i = (size_t)(uintptr_t)CompilerStringIndexFind(waiting_names,
                                                               name->value);
         i != 0; i = closure->waiting[i - 1].next) {
      MarkReferencesOfNeededDefinition(closure->waiting[i - 1].decl);
    }
  }
  return progressed;
}

static void ReferenceClosureAdvance(ReferenceClosure* closure) {
  bool progressed;
  do {
    MarkReferencedCXXMetadataDependencies();
    progressed = false;
    while (closure->next_root < compiler->declaration_asts.length) {
      ASTNode* root = compiler->declaration_asts.value.p[closure->next_root++];
      size_t num_declarations = DeclarationRootLength(root);
      for (size_t j = 0; j < num_declarations; j++) {
        ReferenceClosureVisit(closure, DeclarationRootAt(root, j));
      }
      progressed = true;
    }
    if (ReferenceClosureRevisit(closure, closure->waiting_functions,
                                &compiler->referenced_function_asm_names,
                                &closure->next_function_reference)) {
      progressed = true;
    }
    if (ReferenceClosureRevisit(closure, closure->waiting_variables,
                                &compiler->referenced_variable_asm_names,
                                &closure->next_variable_reference)) {
      progressed = true;
    }
  } while (progressed);
}

// Applies the closure rules to every definition once, so the result is a fixed
// point even where a definition's name or discardability changed after it
// started waiting.  Returns whether anything new was referenced.
static bool ReferenceClosureVerify(void) {
  size_t function_references = compiler->referenced_function_asm_names.length;
  size_t variable_references = compiler->referenced_variable_asm_names.length;
  MarkReferencedCXXMetadataDependencies();
  size_t num_roots = compiler->declaration_asts.length;
  for (size_t i = 0; i < num_roots; i++) {
    ASTNode* root = compiler->declaration_asts.value.p[i];
    size_t num_declarations = DeclarationRootLength(root);
    for (size_t j = 0; j < num_declarations; j++) {
      MarkReferencesOfNeededDefinition(DeclarationRootAt(root, j));
    }
  }
  return compiler->referenced_function_asm_names.length !=
             function_references ||
         compiler->referenced_variable_asm_names.length != variable_references;
}

static void CompileReferencedInlineFunctionsWithClosure(
    Syntax* syntax, ReferenceClosure* closure);

static void CompileReferencedInlineFunctions(Syntax* syntax) {
  ReferenceClosure closure = {0};
  closure.waiting_functions = NewCompilerStringIndex();
  closure.waiting_variables = NewCompilerStringIndex();
  CompileReferencedInlineFunctionsWithClosure(syntax, &closure);
  CompilerStringIndexDelete(closure.waiting_functions);
  CompilerStringIndexDelete(closure.waiting_variables);
  free(closure.waiting);
}

static void CompileReferencedInlineFunctionsWithClosure(
    Syntax* syntax, ReferenceClosure* closure) {
  bool emitted;
  do {
    // First close the reference graph without generating code.  This lets the
    // subsequent pass emit reachable definitions in their original declaration
    // order, matching eager compilation while omitting unreachable bodies.
    do {
      ReferenceClosureAdvance(closure);
    } while (ReferenceClosureVerify());

    CompilePendingTemplateInstantiations(syntax);
    if (NumErrors() != 0) {
      return;
    }
    emitted = CompileDeferredCXXStaticMembers(syntax);
    if (NumErrors() != 0) {
      return;
    }


    size_t num_roots = compiler->declaration_asts.length;
    for (size_t i = 0; i < num_roots; i++) {
      ASTNode* root = compiler->declaration_asts.value.p[i];
      size_t num_declarations = DeclarationRootLength(root);
      for (size_t j = 0; j < num_declarations; j++) {
        VariableDeclarationASTNode* decl = DeclarationRootAt(root, j);
        if (decl == NULL || decl->symbol == NULL ||
            !IsFunctionOrInlineDefinition(decl->symbol) ||
            decl->base.type == NULL ||
            !FunctionDefinitionIsDiscardable(decl->symbol, decl->base.type) ||
            decl->base.type->info.function.native_code_emitted ||
            !FunctionDefinitionNeedsNativeCode(decl->symbol, decl->base.type)) {
          continue;
        }
        size_t emitted_before = compiler->emitted_function_asm_names.length;
        CompileFunctionDefinitionNode(syntax, decl);
        if (compiler->emitted_function_asm_names.length > emitted_before) {
          emitted = true;
        }
      }
    }
  } while (emitted);
}

// A specialization's member referenced before the template's out-of-class
// definition of it was parsed could not be defined at that reference.
static void DefineLateTemplateMembers(Syntax* syntax) {
  Vector defined;
  VectorInit(&defined);
  // A call or explicit instantiation can precede the definition of its
  // function template. Only retry cached signatures needed by this TU;
  // a speculative overload candidate need not have a valid body.
  Vector* pending = &compiler->cxx_undefined_function_instances;
  for (size_t i = 0; i < pending->length; ++i) {
    Symbol* instance = pending->value.p[i];
    if (instance->type->info.function.body == NULL &&
        FunctionSymbolIsReferenced(instance)) {
      TypeEnsureTemplateMemberFunctionDefinition(syntax, instance);
    }
  }
  TypeInstantiateLateMemberBodies(syntax, &defined);
  TypeReleaseLateMemberBodies();
  for (size_t i = 0; i < defined.length; i++) {
    Symbol* symbol = defined.value.p[i];
    if (FunctionSymbolIsReferenced(symbol)) {
      TypeEnsureTemplateMemberFunctionDefinition(syntax, symbol);
    }
  }
  VectorDestruct(&defined);
}

static void PruneUnreferencedCXXMetadata(void) {
  for (size_t i = 0; i < compiler->initialized_static_variables.length;) {
    InitializedStaticVariable* var =
        compiler->initialized_static_variables.value.p[i];
    if (var == NULL || !IsLazyCXXStatic(var) ||
        VariableSymbolIsReferenced(var->symbol)) {
      i++;
      continue;
    }
    InitializedStaticVariableDelete(var);
    VectorDeleteElement(&compiler->initialized_static_variables, i);
  }

  for (size_t i = 0; i < compiler->cxx_this_adjustor_thunks.length;) {
    CXXThisAdjustorThunk* thunk =
        compiler->cxx_this_adjustor_thunks.value.p[i];
    if (thunk != NULL && FunctionSymbolIsReferenced(thunk->thunk)) {
      i++;
      continue;
    }
    free(thunk);
    VectorDeleteElement(&compiler->cxx_this_adjustor_thunks, i);
  }
}

static void PruneUnreferencedInlineVariables(void) {
  for (size_t i = 0; i < compiler->initialized_static_variables.length;) {
    InitializedStaticVariable* var =
        compiler->initialized_static_variables.value.p[i];
    if (var == NULL || VariableDefinitionNeedsStorage(var->symbol)) {
      i++;
      continue;
    }
    InitializedStaticVariableDelete(var);
    VectorDeleteElement(&compiler->initialized_static_variables, i);
  }
  for (size_t i = 0; i < compiler->uninitialized_static_variables.length;) {
    UninitializedStaticVariable* var =
        compiler->uninitialized_static_variables.value.p[i];
    if (var == NULL || VariableDefinitionNeedsStorage(var->symbol)) {
      i++;
      continue;
    }
    UninitializedStaticVariableDelete(var);
    VectorDeleteElement(&compiler->uninitialized_static_variables, i);
  }
}

// Evaluates and code generates in-class `static constexpr`/`constinit` data
// members whose own type is the enclosing class and whose evaluation the parser
// therefore deferred (the class was incomplete at the point of definition).
// Run after the class's inline member-function bodies (including its
// constructors) have been semantically analyzed by
// CompilePendingTemplateInstantiations, so constant-evaluating the member's
// constructor succeeds.  The initializer is in the scope of the member's class,
// so access control treats it as if written inside that class (the value
// constructor may be private).  Definitions of odr-used static data members of
// class template specializations are queued here too.  Returns true if any
// definition was compiled.
static bool CompileDeferredCXXStaticMembers(Syntax* syntax) {
  Vector* deferred = &compiler->cxx_deferred_static_member_definitions;
  bool compiled = false;
  while (deferred->length != 0) {
    VariableDeclarationASTNode* decl = deferred->value.p[0];
    VectorDeleteElement(deferred, 0);
    if (decl == NULL || decl->symbol == NULL) {
      continue;
    }
    compiled = true;
    struct Struct* owner =
        SymbolExtraOf(decl->symbol)->static_data_member_class != NULL
            ? SymbolExtraOf(decl->symbol)->static_data_member_class
        : TypeIsStructOrUnion(decl->symbol->type)
            ? decl->symbol->type->info.struct_info
            : NULL;
    struct Struct* saved_access = compiler->current_class_access_context;
    compiler->current_class_access_context = owner;
    SemanticAnalyzeVariableDefinition(syntax, decl);

    Vector* declarations = NewVector();
    VectorAppend(declarations, decl);
    SyntaxResetForNewDeclaration(syntax);
    CompileDeclarationNode(
        syntax, NewDeclarationListASTNode(declarations, decl->base.location));
    compiler->current_class_access_context = saved_access;
  }
  return compiled;
}

static Symbol* CompileCXXThreadLifetimeFunction(Syntax* syntax, const char* name,
                                                Vector* statements) {
  if (statements->length == 0) {
    return NULL;
  }

  SourceLocation location = {0};
  TypeRecord* void_type = NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  TypeRecord* func_type = NewFunctionTypeRecord();
  Symbol* sym = NewSymbol(name, func_type, STO(static));
  sym->flags.is_defined = true;
  sym->flags.is_local = true;
  TypeRecordChain(func_type, void_type);
  func_type->info.function.symbol = sym;
  func_type->info.function.body =
      NewCompoundStatementASTNode(statements, location);

  ASTNode* decl = NewVariableDeclarationASTNode(sym, NULL, location);
  SemanticAnalyzeFunction(syntax, decl);

  if (NumErrors() != 0) {
    return NULL;
  }
  // The queued initializers were found dynamic before analysis.  One that
  // analysis folds to a link-time constant is still not emitted as data (the
  // object is in BSS), so it must store at run time like any other.
  ASTNode* body = func_type->info.function.body;
  if (body != NULL && body->op == AST_OP(compound)) {
    Vector* body_statements = ((CompoundStatementASTNode*)body)->statements;
    for (size_t i = 0; body_statements != NULL && i < body_statements->length;
         i++) {
      ASTNode* statement = body_statements->value.p[i];
      // A shared global's dynamic initializer is the first statement
      // inside its one-time guard.
      if (statement != NULL && statement->op == AST_OP(if)) {
        ASTNode* branch = ((IfStatementASTNode*)statement)->if_part;
        if (branch != NULL && branch->op == AST_OP(compound)) {
          Vector* guarded = ((CompoundStatementASTNode*)branch)->statements;
          if (guarded != NULL && guarded->length != 0) {
            statement = guarded->value.p[0];
          }
        }
      }
      if (statement != NULL && statement->op == AST_OP(expr) &&
          ((ExpressionStatementASTNode*)statement)->expr != NULL &&
          ((ExpressionStatementASTNode*)statement)->expr->op == AST_OP(init)) {
        ((ExpressionStatementASTNode*)statement)->expr->flags &=
            ~kASTStaticInit;
      }
    }
  }

  compiler->current_function = func_type;
  Generator codegen;
  GeneratorInit(&codegen, syntax, func_type);
  void* code = GenerateFunction(&codegen);
  AddFunctionCode(code);
  VectorAppend(&compiler->emitted_function_asm_names, NewString(name));
  CompilerStringIndexInsert(
      compiler->emitted_function_name_index, name, sym);
  VectorAppend(&compiler->emitted_function_symbols, sym);
  GeneratorDestruct(&codegen);
  compiler->current_function = NULL;
  return sym;
}

// Analyzes and generates a function the front end synthesized with a body.
static void CompileCXXSyntheticFunction(Syntax* syntax, Symbol* function) {
  if (function == NULL || function->type == NULL ||
      !TypeIsFunction(function->type)) {
    return;
  }

  TypeRecord* func_type = function->type;
  ASTNode* decl =
      NewVariableDeclarationASTNode(function, NULL, function->location);
  SemanticAnalyzeFunction(syntax, decl);
  if (NumErrors() != 0) {
    return;
  }

  compiler->current_function = func_type;
  Generator codegen;
  GeneratorInit(&codegen, syntax, func_type);
  void* code = GenerateFunction(&codegen);
  AddFunctionCode(code);
  GeneratorDestruct(&codegen);
  compiler->current_function = NULL;
}

static bool CompileCXXTlsBlockDtorThunks(Syntax* syntax) {
  if (!CompilerIsCXX()) {
    return false;
  }
  bool compiled = false;
  for (size_t i = 0; i < compiler->pending_cloned_tls_guards.length; i++) {
    AddThreadLocalStatic(compiler->pending_cloned_tls_guards.value.p[i]);
  }
  VectorClear(&compiler->pending_cloned_tls_guards);
  for (size_t i = 0; i < compiler->cxx_tls_block_dtor_thunks.length; i++) {
    CXXTlsBlockDtorThunk* entry = compiler->cxx_tls_block_dtor_thunks.value.p[i];
    // The pattern's thunk is registered when the template is parsed. Each
    // instantiation gets its own; compiling the unreferenced pattern thunk
    // would name a thread_local that has no definition.
    if (entry == NULL || entry->thunk == NULL ||
        !FunctionSymbolIsReferenced(entry->thunk)) {
      continue;
    }
    if (entry->object != NULL && entry->object->flags.is_local &&
        !LocalStaticAlreadyRegistered(entry->object)) {
      AddUninitializedLocalStatic(entry->object);
    }
    CompileCXXSyntheticFunction(syntax, entry->thunk);
    // Consume this entry, keeping its index reserved for unique thunk names.
    entry->thunk = NULL;
    compiled = true;
  }
  return compiled;
}

// Compiles the complete-object destructor entries of the vtables that
// reachable code uses.  Returns true if any entry was newly compiled.
static bool CompileCXXCompleteDestructorEntries(Syntax* syntax) {
  bool compiled = false;
  for (size_t i = 0; i < compiler->cxx_complete_destructor_entries.length;
       i++) {
    CXXCompleteDestructorEntry* entry =
        compiler->cxx_complete_destructor_entries.value.p[i];
    if (!entry->compiled && FunctionSymbolIsReferenced(entry->entry)) {
      entry->compiled = true;
      CompileCXXSyntheticFunction(syntax, entry->entry);
      compiled = true;
    }
  }
  return compiled;
}

// Register each destructor at the object's completion point. A later
// constructor can itself initialize a block-scope thread_local, whose
// destructor must then run between the two namespace-scope destructors.
static Symbol* CompileCXXThreadLifetimeFunctions(Syntax* syntax) {
  if (!CompilerIsCXX() || compiler->cxx_thread_objects.length == 0) {
    return NULL;
  }
  Vector* init_statements = NewVector();
  Set registered = {0};
  SetInitForPointers(&registered);
  for (size_t i = 0; i < compiler->cxx_thread_objects.length; i++) {
    CXXThreadObject* object = compiler->cxx_thread_objects.value.p[i];
    Symbol* sym = object->symbol;
    if (CXXGlobalObjectAlreadyRegistered(&registered, sym)) {
      ASTNodeDelete(object->init);
      ASTNodeDelete(object->destroy);
      continue;
    }
    ASTNode* registration = NULL;
    if (object->destroy != NULL) {
      char name[64];
      snprintf(name, sizeof(name), "__davecc_tls_fini_%zu", i);
      Vector* statements = NewVector();
      VectorAppend(statements, object->destroy);
      Symbol* fini = CompileCXXThreadLifetimeFunction(syntax, name, statements);
      if (fini == NULL) {
        break;
      }
      registration = NewCXXTlsRuntimeCall("__davecc_tls_register_fini", fini);
    }
    AppendCXXObjectInitialization(init_statements, sym, object->init, registration);
  }
  SetDestruct(&registered);
  if (NumErrors() != 0) {
    VectorDelete(init_statements);
    return NULL;
  }
  return CompileCXXThreadLifetimeFunction(syntax, "__davecc_tls_tu_init",
                                          init_statements);
}

static void CompileDeclaration(Syntax* syntax) {
  // Capture the diagnostic state active at the start of this declaration.
  // Parsing reads a lookahead token that can process a following
  // "#pragma diagnostic pop", so we reinstall this snapshot around semantic
  // analysis and codegen (which emit deferred warnings) and then restore the
  // post-parse state for the next declaration.
  void* diag_state = DiagnosticSnapshotState();
  int errors_before = NumErrors();
  Token token_before = syntax->lex->current_token;
  SourceLocation location_before = syntax->lex->current_token_location;
  uint64_t profile_t0 = ProfileNow();
  ASTNode* node = SyntaxParseExternalDeclaration(syntax);
  profile_parse_ns += ProfileSince(profile_t0);
  profile_n_parse++;
  DiagnosticSwapState(diag_state);
  SyntaxEnsureProgress(syntax, token_before, location_before, errors_before,
                       0);
  profile_t0 = ProfileNow();
  CompileDeclarationNode(syntax, node);
  profile_decl_ns += ProfileSince(profile_t0);
  profile_n_decl++;
  profile_t0 = ProfileNow();
  CompilePendingTemplateInstantiations(syntax);
  profile_pending_ns += ProfileSince(profile_t0);
  ProfileNoteMemory(syntax->lex->current_token_location);
  CompilerDrainPendingInjectedDeclarations(syntax);
  CompileDeferredCXXStaticMembers(syntax);
  // Restore the post-parse diagnostic state so the next declaration starts from
  // where the lexer left off.
  DiagnosticSwapState(diag_state);
  DiagnosticFreeState(diag_state);
}

static void DeclarePredefinedTypesAndMacros(Preprocessor* preprocessor) {
  const char* va_list_typedef =
      "typedef void* __builtin_va_list;\n";
  if (compiler->target != NULL &&
      StringEqual(&compiler->target->name, "x86-64")) {
    va_list_typedef =
        "typedef struct __va_list_tag {"
        " unsigned int __gp_offset;"
        " unsigned int __fp_offset;"
        " void* __overflow_arg_area;"
        " void* __reg_save_area;"
        " } __builtin_va_list;\n";
  }
  if (compiler->target != NULL &&
      StringEqual(&compiler->target->name, "aarch64")) {
    // The AArch64 PCS (AAPCS64) va_list.  __stack points at the next
    // stack-passed argument, __gr_top/__vr_top point one past the general /
    // SIMD register save areas, and __gr_offs/__vr_offs are negative byte
    // offsets from those tops to the next unconsumed register argument.
    va_list_typedef =
        "typedef struct __va_list_tag {"
        " void* __stack;"
        " void* __gr_top;"
        " void* __vr_top;"
        " int __gr_offs;"
        " int __vr_offs;"
        " } __builtin_va_list;\n";
    if (compiler->native_object) {
      // Apple arm64 passes every unnamed argument on the stack, so its
      // va_list is just a pointer to the next one.
      va_list_typedef = "typedef char* __builtin_va_list;\n";
    }
  }
  String* code = NewString(va_list_typedef);
  StringAppend(code,
      "typedef __int128 __int128_t;\n"
      "typedef unsigned __int128 __uint128_t;\n");
  StringAppend(code,
      "#define __asm asm\n"
      "#define __asm__ asm\n"
      "#define __volatile__ volatile\n"
      "#define __attribute __attribute__\n"
      "#define __signed signed\n");
  // Darwin's <sys/cdefs.h> defines __inline / __restrict itself.  Emitting our
  // own copies first triggers -Wmacro-redefined when compiling -fnative code
  // that includes the SDK.  The lexer already recognizes those tokens as
  // keywords, so the macros are only needed for freestanding / non-native
  // targets.
  if (!compiler->native_object) {
    StringAppend(code,
        "#define __inline inline\n"
        "#define __restrict restrict\n"
        "#define __restrict__ restrict\n");
  }
  StringAppend(code, "\n");
  // GCC memory builtins used by code that keys off __GNUC__.  Calls are
  // rewritten to the libc names so the linked memcpy/memmove/memset run.
  if (CompilerIsCXX()) {
    StringAppend(code, "extern \"C\" {\n");
  }
  StringAppend(code,
               "void* __builtin_memcpy(void*, const void*, __SIZE_TYPE__);\n"
               "void* __builtin_memmove(void*, const void*, __SIZE_TYPE__);\n"
               "void* __builtin_memset(void*, int, __SIZE_TYPE__);\n"
               "void __builtin___clear_cache(void*, void*);\n"
               "void __clear_cache(void*, void*);\n"
               "int __builtin_ffs(int);\n");
  if (CompilerIsCXX()) {
    StringAppend(code, "}\n");
  }
  if (CompilerIsCXX()) {
    StringAppend(code,
                 "extern \"C\" int __cxa_guard_acquire(unsigned long long*);\n"
                 "extern \"C\" void __cxa_guard_release(unsigned long long*);\n"
                 "extern \"C\" void __cxa_guard_abort(unsigned long long*);\n"
                 "extern \"C\" int __davecc_cxa_atexit(void*, void*, unsigned long, "
                 "unsigned long, int);\n"
                 "extern \"C\" void __davecc_tls_register(void (*)(void));\n"
                 "extern \"C\" void __davecc_tls_register_fini(void (*)(void));\n"
                 "extern \"C\" void __davecc_tls_thread_init(void);\n"
                 "extern \"C\" void __davecc_tls_thread_fini(void);\n");
  }

  Lex* old_lex = preprocessor->lex;
  Lex lex;
  LexInitFromString(&lex, "builtin", code, preprocessor);
  LexNextToken(&lex);
  Syntax syntax;
  SyntaxInit(&syntax, &lex);

  while (!LexEof(&lex)) {
    CompileDeclaration(&syntax);
  }

  LexDestruct(&lex);
  preprocessor->lex = old_lex;
  SyntaxDestruct(&syntax);
}

static int CompareWarning(const void* a, const void* b) {
  const char** s1 = (const char**)a;
  const char** s2 = (const char**)b;
  return strcmp(*s1, *s2);
}

// Parse a tls model name to a tls model.
TlsModel ParseTlsModelName(String* tls_model) {
  if (StringEqual(tls_model, "global-dynamic")) {
    return TLS(global_dynamic);
  } else if (StringEqual(tls_model, "local-dynamic")) {
    return TLS(local_dynamic);
  } else if (StringEqual(tls_model, "initial-exec")) {
    return TLS(initial_exec);
  } else if (StringEqual(tls_model, "local-exec")) {
    return TLS(local_exec);
  }
  return TLS(bad);
}

typedef struct CompilerStringIndexEntry {
  char* key;
  size_t key_length;
  void* value;
  uint64_t hash;
  struct CompilerStringIndexEntry* next;
} CompilerStringIndexEntry;

struct CompilerStringIndex {
  size_t bucket_count;
  size_t entry_count;
  CompilerStringIndexEntry** buckets;
};

#define COMPILER_STRING_INDEX_INITIAL_BUCKETS 16

// Keys are mostly long mangled names, so they are hashed eight bytes at a time.
static uint64_t HashCompilerStringIndexKey(const char* key, size_t length) {
  uint64_t hash = UINT64_C(0x9e3779b97f4a7c15) ^ length;
  const char* current = key;
  for (; length >= 8; length -= 8, current += 8) {
    uint64_t word;
    memcpy(&word, current, 8);
    hash = (hash ^ word) * UINT64_C(0xff51afd7ed558ccd);
    hash ^= hash >> 32;
  }
  uint64_t tail = 0;
  memcpy(&tail, current, length);
  hash = (hash ^ tail) * UINT64_C(0xc4ceb9fe1a85ec53);
  return hash ^ (hash >> 29);
}

static struct CompilerStringIndex* NewCompilerStringIndex(void) {
  struct CompilerStringIndex* index =
      malloc(sizeof(*index));
  index->bucket_count = COMPILER_STRING_INDEX_INITIAL_BUCKETS;
  index->entry_count = 0;
  index->buckets = calloc(index->bucket_count, sizeof(*index->buckets));
  return index;
}

static void CompilerStringIndexDelete(struct CompilerStringIndex* index) {
  if (index == NULL) {
    return;
  }
  for (size_t i = 0; i < index->bucket_count; i++) {
    CompilerStringIndexEntry* entry = index->buckets[i];
    while (entry != NULL) {
      CompilerStringIndexEntry* next = entry->next;
      free(entry->key);
      free(entry);
      entry = next;
    }
  }
  free(index->buckets);
  free(index);
}

static CompilerStringIndexEntry* CompilerStringIndexFindEntry(
    struct CompilerStringIndex* index, const char* key, size_t length,
    uint64_t hash) {
  size_t bucket = hash % index->bucket_count;
  for (CompilerStringIndexEntry* entry = index->buckets[bucket];
       entry != NULL; entry = entry->next) {
    if (entry->hash == hash && entry->key_length == length &&
        memcmp(entry->key, key, length) == 0) {
      return entry;
    }
  }
  return NULL;
}

static void* CompilerStringIndexFind(struct CompilerStringIndex* index,
                                     const char* key) {
  if (index == NULL || key == NULL || *key == '\0') {
    return NULL;
  }
  size_t length = strlen(key);
  CompilerStringIndexEntry* entry = CompilerStringIndexFindEntry(
      index, key, length, HashCompilerStringIndexKey(key, length));
  return entry != NULL ? entry->value : NULL;
}

static bool CompilerStringIndexContainsSegment(
    struct CompilerStringIndex* index, const char* key, size_t length) {
  if (index == NULL || key == NULL || length == 0) {
    return false;
  }
  return CompilerStringIndexFindEntry(
             index, key, length, HashCompilerStringIndexKey(key, length)) !=
         NULL;
}

static bool CompilerStringIndexContains(struct CompilerStringIndex* index,
                                        const char* key) {
  return key != NULL &&
         CompilerStringIndexContainsSegment(index, key, strlen(key));
}

static void ResizeCompilerStringIndex(struct CompilerStringIndex* index) {
  size_t new_bucket_count = index->bucket_count * 2;
  CompilerStringIndexEntry** buckets =
      calloc(new_bucket_count, sizeof(*buckets));
  for (size_t i = 0; i < index->bucket_count; i++) {
    CompilerStringIndexEntry* entry = index->buckets[i];
    while (entry != NULL) {
      CompilerStringIndexEntry* next = entry->next;
      size_t bucket = entry->hash % new_bucket_count;
      entry->next = buckets[bucket];
      buckets[bucket] = entry;
      entry = next;
    }
  }
  free(index->buckets);
  index->bucket_count = new_bucket_count;
  index->buckets = buckets;
}

static bool CompilerStringIndexInsert(struct CompilerStringIndex* index,
                                      const char* key, void* value) {
  if (index == NULL || key == NULL || *key == '\0') {
    return false;
  }
  size_t length = strlen(key);
  uint64_t hash = HashCompilerStringIndexKey(key, length);
  if (CompilerStringIndexFindEntry(index, key, length, hash) != NULL) {
    return false;
  }
  if ((index->entry_count + 1) * 4 > index->bucket_count * 3) {
    ResizeCompilerStringIndex(index);
  }
  size_t bucket = hash % index->bucket_count;
  CompilerStringIndexEntry* entry = malloc(sizeof(*entry));
  entry->key = strdup(key);
  entry->key_length = length;
  entry->value = value;
  entry->hash = hash;
  entry->next = index->buckets[bucket];
  index->buckets[bucket] = entry;
  index->entry_count++;
  return true;
}

// The value stored for `key`, which is inserted with a NULL value if absent.
static void** CompilerStringIndexValueSlot(struct CompilerStringIndex* index,
                                           const char* key) {
  if (index == NULL || key == NULL || *key == '\0') {
    return NULL;
  }
  size_t length = strlen(key);
  uint64_t hash = HashCompilerStringIndexKey(key, length);
  CompilerStringIndexEntry* entry =
      CompilerStringIndexFindEntry(index, key, length, hash);
  if (entry == NULL) {
    CompilerStringIndexInsert(index, key, NULL);
    entry = CompilerStringIndexFindEntry(index, key, length, hash);
  }
  return entry != NULL ? &entry->value : NULL;
}

static bool PendingSymbolIsDefinition(Symbol* symbol, const char* asm_name) {
  if (symbol == NULL || symbol->type == NULL || asm_name == NULL ||
      strcmp(SymbolAsmName(symbol), asm_name) != 0) {
    return false;
  }
  return !TypeIsFunction(symbol->type) ||
         (!symbol->flags.is_template &&
          symbol->type->info.function.body != NULL);
}

static bool IndexPendingTemplateInstantiationSymbol(Symbol* symbol) {
  const char* asm_name = symbol != NULL ? SymbolAsmName(symbol) : NULL;
  if (asm_name == NULL || *asm_name == '\0' ||
      !PendingSymbolIsDefinition(symbol, asm_name)) {
    return false;
  }
  CompilerStringIndexInsert(
      compiler->pending_template_instantiation_names, asm_name, symbol);
  return true;
}

static bool IndexPendingTemplateInstantiation(ASTNode* declaration) {
  size_t num_declarations = DeclarationRootLength(declaration);
  if (num_declarations == 0) {
    return true;
  }
  bool fully_indexed = true;
  for (size_t i = 0; i < num_declarations; i++) {
    VariableDeclarationASTNode* decl =
        DeclarationRootAt(declaration, i);
    Symbol* symbol = decl != NULL ? decl->symbol : NULL;
    if (symbol != NULL &&
        !IndexPendingTemplateInstantiationSymbol(symbol)) {
      fully_indexed = false;
    }
  }
  return fully_indexed;
}

void CompilerQueuePendingTemplateInstantiation(ASTNode* declaration) {
  if (compiler == NULL || declaration == NULL) {
    return;
  }
  VectorAppend(&compiler->pending_template_instantiations, declaration);
  if (!IndexPendingTemplateInstantiation(declaration)) {
    VectorAppend(&compiler->unindexed_pending_template_instantiations,
                 declaration);
  }
}

void CompilerQueuePendingFunctionDefinition(Symbol* symbol) {
  if (compiler == NULL || symbol == NULL || symbol->flags.is_template ||
      !IsFunctionOrInlineDefinition(symbol)) {
    return;
  }
  CompilerQueuePendingTemplateInstantiation(
      NewVariableDeclarationASTNode(symbol, NULL, symbol->location));
}

Symbol* CompilerPendingTemplateInstantiationDefinition(const char* asm_name) {
  if (compiler == NULL || asm_name == NULL || *asm_name == '\0') {
    return NULL;
  }
  Symbol* indexed =
      CompilerStringIndexFind(
          compiler->pending_template_instantiation_names, asm_name);
  if (PendingSymbolIsDefinition(indexed, asm_name)) {
    return indexed;
  }
  // A symbol can receive its final mangled name or definition body after it is
  // queued. Preserve that behavior by revisiting only declarations that could
  // not be fully indexed at queue time.
  Vector* unindexed =
      &compiler->unindexed_pending_template_instantiations;
  for (size_t i = 0; i < unindexed->length;) {
    ASTNode* declaration = unindexed->value.p[i];
    if (!IndexPendingTemplateInstantiation(declaration)) {
      i++;
    } else {
      VectorDeleteElement(unindexed, i);
    }
    indexed = CompilerStringIndexFind(
        compiler->pending_template_instantiation_names, asm_name);
    if (PendingSymbolIsDefinition(indexed, asm_name)) {
      return indexed;
    }
  }
  return NULL;
}

bool CompilerPendingTemplateInstantiationHasAsmName(const char* asm_name) {
  return CompilerPendingTemplateInstantiationDefinition(asm_name) != NULL;
}

static void InitBasic(Compiler* compiler, const char* filename) {
  memset(compiler, 0, sizeof(*compiler));
  // The input filename "-" means standard input; use a plain base name for
  // derived output files (e.g. "stdin.s"/"stdin.o") so they are not mistaken
  // for command-line options (a leading '-') by later tools like the linker.
  StringInit(&compiler->infile, strcmp(filename, "-") == 0 ? "stdin" : filename);
  CompilerTargetTripleInit(&compiler->target_triple);
  ModuleUnitInfoInit(&compiler->module_unit);
  VectorInit(&compiler->functions);
  VectorInit(&compiler->emitted_function_asm_names);
  compiler->emitted_function_name_index = NewCompilerStringIndex();
  VectorInit(&compiler->emitted_function_symbols);
  VectorInit(&compiler->referenced_function_asm_names);
  compiler->referenced_function_name_index = NewCompilerStringIndex();
  VectorInit(&compiler->referenced_variable_asm_names);
  compiler->referenced_variable_name_index = NewCompilerStringIndex();
  VectorInit(&compiler->initialized_static_variables);
  VectorInit(&compiler->uninitialized_static_variables);
  VectorInit(&compiler->toplevel_asm);
  VectorInit(&compiler->cxx_deferred_static_member_definitions);
  VectorInit(&compiler->cxx_undefined_template_static_members);
  VectorInit(&compiler->cxx_undefined_function_instances);
  VectorInit(&compiler->cxx_global_destructors);
  VectorInit(&compiler->cxx_no_op_initialized_variables);
  VectorInit(&compiler->cxx_global_constructor_calls);
  VectorInit(&compiler->cxx_global_constructor_objects);
  VectorInit(&compiler->cxx_thread_objects);
  VectorInit(&compiler->cxx_tls_block_dtor_thunks);
  VectorInit(&compiler->pending_cloned_tls_guards);
  VectorInit(&compiler->cxx_this_adjustor_thunks);
  VectorInit(&compiler->cxx_complete_destructor_entries);
  VectorInit(&compiler->cxx_lazy_static_variables);
  MapInitForStringKeys(&compiler->rtti_typeinfo_map);
  VectorInit(&compiler->reflection_values);
  VectorInit(&compiler->meta_promoted_statics);
  VectorInit(&compiler->literals);
  VectorInit(&compiler->declaration_asts);
  VectorInit(&compiler->cxx_defined_classes);
  VectorInit(&compiler->functions_being_analyzed);
  VectorInit(&cxx_init_array_functions);
  VectorInit(&cxx_fini_array_functions);
  VectorInit(&compiler->pending_template_instantiations);
  compiler->pending_template_instantiation_head = 0;
  compiler->pending_template_instantiation_drain_depth = 0;
  compiler->pending_template_instantiation_names =
      NewCompilerStringIndex();
  VectorInit(&compiler->unindexed_pending_template_instantiations);
  VectorInit(&compiler->injection_frames);
  VectorInit(&compiler->pending_injected_declarations);
  VectorInit(&compiler->orphan_function_symbols);
  SetInit(&compiler->disabled_warnings, CompareWarning);
  SetInit(&compiler->error_warnings, CompareWarning);
  SetInit(&compiler->no_error_warnings, CompareWarning);
  VectorInit(&compiler->diagnostic_stack);
  compiler->diagnostic_suppression_depth = 0;
  compiler->diagnostic_error_trap_depth = 0;
  compiler->diagnostic_error_trapped = false;
  compiler->contract_assertion_depth = 0;
  compiler->loop_analysis_depth = 0;
  compiler->contract_assertion_location = 0;
  compiler->pack_alignment = 0;
  VectorInit(&compiler->pack_stack);
  compiler->num_errors = 0;
  compiler->escaped_error_reports = 0;
  compiler->escaped_warning_reports = 0;
  compiler->diagnostic_watch_trap_depth = INT_MAX;
  compiler->diagnostic_watch_suppression_depth = INT_MAX;
  compiler->syntax_only = false;
  compiler->lto = false;
  compiler->lto_ir_only = false;
  compiler->lto_module = NULL;
  compiler->constexpr_codegen_recover = false;
  compiler->immediate_function_context_depth = 0;
  compiler->constant_evaluation_required_depth = 0;
  compiler->cxx_core_constant_depth = 0;
  compiler->speculative_constant_fold_depth = 0;
  compiler->save_ir = false;
  compiler->save_ast = false;
  compiler->listing_enabled = false;
  compiler->listing_ast = false;
  compiler->listing_ir = false;
  compiler->listing_lowered = false;
  compiler->listing_asm = false;
  StringInit(&compiler->listing_path, NULL);
  compiler->listing_file = NULL;
  compiler->next_literal_id = 1;
  compiler->next_symbol_id = 1;
  compiler->current_include_path_index = 0;
  compiler->current_function = NULL;
  compiler->current_class_access_context = NULL;
  compiler->global_namespace = NULL;
  compiler->module_header = false;
  compiler->target_supports_threads = false;
  compiler->target_supports_atomics = false;
  compiler->target_supports_c11_atomics = false;
  compiler->target_supports_8_byte_atomics = false;
  
  char dirname[4096];
  char* wd = getcwd(dirname, sizeof(dirname));
  if (wd == NULL) {
    wd = "unknown";
  }
  DebugBuilderInit(&compiler->debug_builder, filename, "davecc", wd);
}

static void ReplaceSourceExtension(String* filename, const char* extension) {
  const char* suffixes[] = {".cpp", ".cxx", ".cc", ".c"};
  for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
    const char* suffix = suffixes[i];
    size_t suffix_len = strlen(suffix);
    if (filename->length >= suffix_len &&
        strcmp(filename->value + filename->length - suffix_len, suffix) == 0) {
      filename->value[filename->length - suffix_len] = '\0';
      filename->length -= suffix_len;
      StringAppend(filename, extension);
      return;
    }
  }
  StringAppend(filename, extension);
}

static void OpenSaveFiles(Compiler* compiler) {
  // Open IR and AST files if required.
  compiler->ir_output_file = stdout;
  if (compiler->save_ir) {
    String ir_filename;
    StringInit(&ir_filename, compiler->infile.value);

    ReplaceSourceExtension(&ir_filename, ".ir");
    compiler->ir_output_file = fopen(ir_filename.value, "w");
    if (compiler->ir_output_file == NULL) {
      compiler->ir_output_file = stdout;
    }
  }
  compiler->ast_output_file = stdout;
  if (compiler->save_ast) {
    String ast_filename;
    StringInit(&ast_filename, compiler->infile.value);

    ReplaceSourceExtension(&ast_filename, ".ast");
    compiler->ast_output_file = fopen(ast_filename.value, "w");
    if (compiler->ast_output_file == NULL) {
      compiler->ast_output_file = stdout;
    }
  }
  ListingOpen(compiler);
}

static void ParseOptimizationOption(Compiler* compiler, Vector* options,
                                    int default_opt_level) {
  compiler->optimize = default_opt_level > 0;
  compiler->optimize_for_size = false;
  compiler->opt_level = default_opt_level;
  String* value = OptionStringValue(kOptionOptimize, options);
  if (value == NULL) {
    return;
  }
  compiler->optimize = false;
  compiler->opt_level = 0;
  if (value->length == 0) {
    compiler->optimize = true;
    compiler->opt_level = 2;
  } else {
    if (value->length != 1) {
      fprintf(stderr, "Invalid optimization level -O%s\n", value->value);
      exit(1);
    }
    char level = value->value[0];
    switch (level) {
      case '0':
        break;
      case '1':
      case '2':
      case '3':
        compiler->optimize = true;
        compiler->opt_level = level - '0';
        break;
      case 's':
        compiler->optimize = true;
        compiler->optimize_for_size = true;
        compiler->opt_level = 2;
        break;
      default:
        fprintf(stderr, "Invalid optimization level -O%c\n", level);
        exit(1);
        break;
    }
  }
  
}

static void ParseStandardOption(Compiler* compiler, Vector* options) {
  compiler->language_standard =
      StringEndsWith(&compiler->infile, ".cc") ||
              StringEndsWith(&compiler->infile, ".cpp") ||
              StringEndsWith(&compiler->infile, ".cxx") ||
              StringEndsWith(&compiler->infile, ".cppm") ||
              StringEndsWith(&compiler->infile, ".ixx")
          ? kLanguageStandardCXX20
          : kLanguageStandardC99;
  // GCC defaults to a GNU dialect when -std is omitted.
  compiler->gnu_dialect = true;
  String* value = OptionStringValue(kOptionStandard, options);
  if (value == NULL) {
    return;
  }
  compiler->gnu_dialect = StringStartsWith(value, "gnu");

  if (StringEqual(value, "c89") || StringEqual(value, "c90") ||
      StringEqual(value, "iso9899:1990") || StringEqual(value, "gnu89") ||
      StringEqual(value, "gnu90")) {
    compiler->language_standard = kLanguageStandardC89;
  } else if (StringEqual(value, "c99") || StringEqual(value, "iso9899:1999") ||
             StringEqual(value, "gnu99")) {
    compiler->language_standard = kLanguageStandardC99;
  } else if (StringEqual(value, "c11") || StringEqual(value, "c1x") ||
             StringEqual(value, "iso9899:2011") || StringEqual(value, "gnu11")) {
    compiler->language_standard = kLanguageStandardC11;
  } else if (StringEqual(value, "c17") || StringEqual(value, "c18") ||
             StringEqual(value, "iso9899:2017") || StringEqual(value, "gnu17") ||
             StringEqual(value, "gnu18")) {
    compiler->language_standard = kLanguageStandardC17;
  } else if (StringEqual(value, "c23") || StringEqual(value, "c2x") ||
             StringEqual(value, "iso9899:2024") || StringEqual(value, "gnu23") ||
             StringEqual(value, "gnu2x")) {
    compiler->language_standard = kLanguageStandardC23;
  } else if (StringEqual(value, "c++98") || StringEqual(value, "c++03") ||
             StringEqual(value, "gnu++98") || StringEqual(value, "gnu++03")) {
    compiler->language_standard = StringEqual(value, "c++03") ||
                                          StringEqual(value, "gnu++03")
                                      ? kLanguageStandardCXX03
                                      : kLanguageStandardCXX98;
  } else if (StringEqual(value, "c++11") || StringEqual(value, "c++0x") ||
             StringEqual(value, "gnu++11") || StringEqual(value, "gnu++0x")) {
    compiler->language_standard = kLanguageStandardCXX11;
  } else if (StringEqual(value, "c++14") || StringEqual(value, "c++1y") ||
             StringEqual(value, "gnu++14") || StringEqual(value, "gnu++1y")) {
    compiler->language_standard = kLanguageStandardCXX14;
  } else if (StringEqual(value, "c++17") || StringEqual(value, "c++1z") ||
             StringEqual(value, "gnu++17") || StringEqual(value, "gnu++1z")) {
    compiler->language_standard = kLanguageStandardCXX17;
  } else if (StringEqual(value, "c++20") || StringEqual(value, "c++2a") ||
             StringEqual(value, "gnu++20") || StringEqual(value, "gnu++2a")) {
    compiler->language_standard = kLanguageStandardCXX20;
  } else if (StringEqual(value, "c++23") || StringEqual(value, "c++2b") ||
             StringEqual(value, "gnu++23") || StringEqual(value, "gnu++2b")) {
    compiler->language_standard = kLanguageStandardCXX23;
  } else if (StringEqual(value, "c++26") || StringEqual(value, "c++2c") ||
             StringEqual(value, "gnu++26") || StringEqual(value, "gnu++2c")) {
    compiler->language_standard = kLanguageStandardCXX26;
  } else if (StringEqual(value, "c++29") || StringEqual(value, "c++2d") ||
             StringEqual(value, "gnu++29") || StringEqual(value, "gnu++2d")) {
    compiler->language_standard = kLanguageStandardCXX29;
  } else {
    fprintf(stderr, "Invalid language standard -std=%s\n", value->value);
    exit(1);
  }
}

static void AddDarwinSDKSystemIncludes(Compiler* compiler);

static void InitBasicOptionsOrDie(Compiler* compiler,
                                  Vector* options, Vector* target_opts) {
  int max_errors = OptionIntValue(kOptionErrorLimit, options, 20);
  // 0 means unlimited, matching Clang's -ferror-limit=0.
  compiler->max_errors = max_errors <= 0 ? INT_MAX : max_errors;
  compiler->max_template_instantiation_depth =
      OptionIntValue(kOptionTemplateDepth, options, 0);
  compiler->syntax_only = OptionBoolValue(kOptionSyntaxOnly, options, false);
  compiler->preprocess_only =
      OptionBoolValue(kOptionPreprocessOnly, options, false);
  compiler->lto = OptionBoolValue(kOptionLTO, options, false);
  compiler->enable_all_warnings = false;
  compiler->convert_warnings_to_errors = false;
  if (options != NULL) {
    for (size_t i = 0; i < options->length; i++) {
      CompilerOptionValue* o = options->value.p[i];
      if (o->opt != kOptionWarning) {
        continue;
      }
      const char* v = o->value.svalue.value;
      if (strcmp(v, "error") == 0) {
        compiler->convert_warnings_to_errors = true;
      } else if (strcmp(v, "no-error") == 0) {
        compiler->convert_warnings_to_errors = false;
      }
    }
  }
  DisableDefaultWarnings();
  compiler->target_name = OptionStringValue(kOptionTarget, options);
  const char* target_text =
      compiler->target_name != NULL ? compiler->target_name->value : NULL;
  if (target_text == NULL) {
    target_text = CompilerHostDefaultTarget();
  }
  if (target_text == NULL) {
    fprintf(stderr, "No target specified; please specify -target option\n");
    exit(1);
  }
  char target_error[256];
  if (!CompilerTargetTripleParse(&compiler->target_triple, target_text,
                                 target_error, sizeof(target_error))) {
    fprintf(stderr, "Invalid -target: %s\n", target_error);
    exit(1);
  }
  compiler->target_name = &compiler->target_triple.architecture;
  struct CompilerTargetDefinition* target = FindTarget(compiler->target_name);
  if (target == NULL) {
    fprintf(stderr, "Unknown -target architecture %s\n", compiler->target_name->value);
    exit(1);
  }
  compiler->target = target->factory();
  StringSet(compiler->target_name, target->canonical_name);
  compiler->target_supports_threads =
      (target->capabilities & kTargetSupportsThreads) != 0;
  compiler->target_supports_atomics =
      (target->capabilities & kTargetSupportsAtomics) != 0;
  compiler->target_supports_c11_atomics =
      (target->capabilities & kTargetSupportsC11Atomics) != 0;
  compiler->target_supports_8_byte_atomics =
      (target->capabilities & kTargetSupports8ByteAtomics) != 0;

  compiler->debug_output = OptionBoolValue(kOptionDebug, options, false);
  ParseStandardOption(compiler, options);
  compiler->constexpr_eval_mode = kConstexprEvalAuto;
  String* constexpr_eval = OptionStringValue(kOptionConstexprEval, options);
  if (constexpr_eval != NULL) {
    if (StringEqual(constexpr_eval, "auto")) {
      compiler->constexpr_eval_mode = kConstexprEvalAuto;
    } else if (StringEqual(constexpr_eval, "pcode")) {
      compiler->constexpr_eval_mode = kConstexprEvalPCode;
    } else if (StringEqual(constexpr_eval, "ast")) {
      compiler->constexpr_eval_mode = kConstexprEvalAST;
    } else if (StringEqual(constexpr_eval, "audit")) {
      compiler->constexpr_eval_mode = kConstexprEvalAudit;
    } else {
      fprintf(stderr, "Invalid constexpr evaluator: %s\n",
              constexpr_eval->value);
      exit(1);
    }
  }
  compiler->contract_semantic = kContractSemanticEnforce;
  String* contracts = OptionStringValue(kOptionContracts, options);
  if (contracts != NULL) {
    if (StringEqual(contracts, "ignore")) {
      compiler->contract_semantic = kContractSemanticIgnore;
    } else if (StringEqual(contracts, "observe")) {
      compiler->contract_semantic = kContractSemanticObserve;
    } else if (StringEqual(contracts, "enforce")) {
      compiler->contract_semantic = kContractSemanticEnforce;
    } else if (StringEqual(contracts, "quick-enforce")) {
      compiler->contract_semantic = kContractSemanticQuickEnforce;
    } else {
      fprintf(stderr, "Invalid contract semantic: %s\n", contracts->value);
      exit(1);
    }
  }
  ParseOptimizationOption(compiler, options, target->default_opt_level);
  bool darwin = compiler->target_triple.os == kTargetOSDarwin;
  bool linux = compiler->target_triple.os == kTargetOSLinux;
  bool native_requested = OptionBoolValue(kOptionNative, options, false);
  compiler->native_object = native_requested || darwin;
  for (size_t i = 0; i < options->length; i++) {
    CompilerOptionValue* opt = options->value.p[i];
    if (opt->opt == kOptionNative) {
      native_requested = true;
      // Linux hosted objects stay ELF; Mach-O is Darwin-only.
      compiler->native_object = !linux;
    } else if (opt->opt == kOptionNoNative) {
      native_requested = false;
      compiler->native_object = false;
    }
  }
  if (darwin) {
    compiler->native_object = true;
    native_requested = true;
  }
  if (native_requested && compiler->lto) {
    fprintf(stderr,
            "-fnative cannot be used with -flto; DCCLTO03 is not a native "
            "object format or LLVM bitcode\n");
    exit(1);
  }
  if (compiler->native_object) {
    if (strcmp(target->canonical_name, "aarch64") != 0 || linux) {
      fprintf(stderr,
              "Mach-O output currently supports AArch64 Darwin only "
              "(use -target aarch64-apple-darwin-davecc or -fnative)\n");
      exit(1);
    }
  }
  compiler->pic = OptionBoolValue(kOptionPic, options, false) ||
                  compiler->native_object;
  if (options != NULL) {
    for (size_t i = 0; i < options->length; i++) {
      CompilerOptionValue* opt = options->value.p[i];
      if (opt->opt == kOptionPic) {
        compiler->pic = true;
      } else if (opt->opt == kOptionNoPic) {
        compiler->pic = false;
      }
    }
  }
  if (compiler->native_object) {
    compiler->pic = true;
  }
  compiler->strict_aliasing = true;
  compiler->default_visibility = 0;
  compiler->visibility_inlines_hidden = false;
  if (options != NULL) {
    for (size_t i = 0; i < options->length; i++) {
      CompilerOptionValue* opt = options->value.p[i];
      if (opt->opt == kOptionStrictAliasing) {
        compiler->strict_aliasing = true;
      } else if (opt->opt == kOptionNoStrictAliasing) {
        compiler->strict_aliasing = false;
      } else if (opt->opt == kOptionVisibility) {
        const char* vis = opt->value.svalue.value;
        if (strcmp(vis, "default") == 0) {
          compiler->default_visibility = 0;
        } else if (strcmp(vis, "internal") == 0) {
          compiler->default_visibility = 1;
        } else if (strcmp(vis, "hidden") == 0) {
          compiler->default_visibility = 2;
        } else if (strcmp(vis, "protected") == 0) {
          compiler->default_visibility = 3;
        } else {
          fprintf(stderr, "Invalid -fvisibility=%s\n", vis);
          exit(1);
        }
      } else if (opt->opt == kOptionVisibilityInlinesHidden) {
        compiler->visibility_inlines_hidden = true;
      } else if (opt->opt == kOptionNoVisibilityInlinesHidden) {
        compiler->visibility_inlines_hidden = false;
      }
    }
  }
  if (target->static_linkage_only && compiler->pic) {
    fprintf(stderr, "-fPIC is not supported on this target");
    exit(1);
  }

  // Exception metadata and unwind support are too large for the 6502 address
  // space, and wasm32 has no landing pads until the exception-handling
  // proposal is wired up, so those targets default to -fno-exceptions.  An
  // explicit option still overrides the target default with last-one-wins
  // semantics.
  compiler->exceptions_enabled =
      strcmp(target->canonical_name, "6502") != 0 &&
      strcmp(target->canonical_name, "65c02") != 0 &&
      strcmp(target->canonical_name, "bpf") != 0 &&
      strcmp(target->canonical_name, "wasm32") != 0;
  for (size_t i = 0; i < options->length; i++) {
    CompilerOptionValue* opt = options->value.p[i];
    if (opt->opt == kOptionExceptions) {
      compiler->exceptions_enabled = true;
    } else if (opt->opt == kOptionNoExceptions) {
      compiler->exceptions_enabled = false;
    }
  }
  compiler->printf_specialize =
      strcmp(target->canonical_name, "6502") == 0 ||
      strcmp(target->canonical_name, "65c02") == 0;
  for (size_t i = 0; i < options->length; i++) {
    CompilerOptionValue* opt = options->value.p[i];
    if (opt->opt == kOptionPrintfSpecialize) {
      compiler->printf_specialize = true;
    } else if (opt->opt == kOptionNoPrintfSpecialize) {
      compiler->printf_specialize = false;
    }
  }
  // 6502 programs are statically linked into 64 KiB, so unused functions
  // should be separable for --gc-sections.  Other targets keep a shared
  // .text unless the user asks for per-function sections.
  compiler->function_sections =
      strcmp(target->canonical_name, "6502") == 0 ||
      strcmp(target->canonical_name, "65c02") == 0;
  for (size_t i = 0; i < options->length; i++) {
    CompilerOptionValue* opt = options->value.p[i];
    if (opt->opt == kOptionFunctionSections) {
      compiler->function_sections = true;
    } else if (opt->opt == kOptionNoFunctionSections) {
      compiler->function_sections = false;
    }
  }
  compiler->module_header =
      OptionBoolValue(kOptionModuleHeader, options, false);
  compiler->tls_model = compiler->pic ? TLS(global_dynamic) : TLS(local_exec);

  compiler->pointer_size = compiler->target->pointer_size;
  compiler->short_size = compiler->target->short_size;
  compiler->bool_size = compiler->target->bool_size;
  compiler->int_size = compiler->target->int_size;
  compiler->long_size = compiler->target->long_size;
  compiler->long_long_size = compiler->target->long_long_size;
  compiler->float_size = compiler->target->float_size;
  compiler->double_size = compiler->target->double_size;
  compiler->long_double_size = compiler->target->long_double_size;
  compiler->long_double_format = compiler->target->long_double_format;
  if (compiler->long_double_size == 0) {
    compiler->long_double_size = compiler->double_size;
  }
  compiler->wchar_size = compiler->target->wchar_size;
  compiler->code_preference = compiler->target->code_preference;
  compiler->call_return_fixed_reg = compiler->target->call_return_fixed_reg;
  compiler->keep_ssa = compiler->target->keep_ssa;
  compiler->ir_optimizations = compiler->target->ir_optimizations;
  if (compiler->optimize_for_size) {
    compiler->code_preference = kCodeForSize;
    compiler->ir_optimizations.code_motion = false;
    compiler->ir_optimizations.dce = true;
    compiler->ir_optimizations.copy_prop = true;
  }
  compiler->prepend_underscore = compiler->target->prepend_underscore;
  compiler->plain_char_is_signed = compiler->target->plain_char_is_signed;
  compiler->target_flags = compiler->target->flags;
  
  compiler->alignment = compiler->target->alignment;

  compiler->print_front_end =
      OptionBoolValue(kOptionPrintFrontend, options, false);
  compiler->print_back_end =
      OptionBoolValue(kOptionPrintBackend, options, false);
  compiler->save_ir =
      OptionBoolValue(kOptionSaveIR, options, false);
  compiler->save_ast =
      OptionBoolValue(kOptionSaveAST, options, false);
  ListingApplyOptions(compiler, options);
  compiler->print_preprocessor =
      OptionBoolValue(kOptionPrintPreprocessor, options, false);
  compiler->keep_asm_file = OptionBoolValue(kOptionKeepAsmFile, options, false);
  compiler->assembly_output =
      OptionBoolValue(kOptionAssemblyOutput, options, false);
  if (compiler->save_ast) {
    compiler->print_front_end = true;
  }
  if (compiler->save_ir) {
    compiler->print_back_end = true;
  }
  // Parse target-specific options.
  
  // TLS model.
  String* tls_model = OptionStringValue(kOptionTlsModel, options);
  if (tls_model != NULL) {
    compiler->tls_model = ParseTlsModelName(tls_model);
    if (compiler->tls_model == TLS(bad)) {
      fprintf(stderr, "Invalid TLS model value: %s\n", tls_model->value);
      exit(1);
    }
  }
  
  Vector target_options = {0};
  if (target_opts != NULL && compiler->target->options != NULL) {
    // NOTE: this will destruct the target_opts vector and return a new one
    // containing unknown options.
    target_opts = ParseOptionSet(compiler->target->options, target_opts, &target_options);
  }

  if (target_opts != NULL) {
    // Print out unknown options,
    if (target_opts->length != 0) {
      for (size_t i = 0; i < target_opts->length; i++) {
        String* s = target_opts->value.p[i];
        fprintf(stderr, "Unknown option %s\n", s->value);
      }
      exit(1);
    }
    
    VectorDestructWithContents(target_opts, (VectorElementDestructor)StringDestruct, /*free_element=*/true);
  }

  compiler->target->handle_options(&target_options);
  VectorDestructWithContents(&target_options, (VectorElementDestructor)StringDestruct, /*free_element=*/true);
  
  PreprocessorInit(&compiler->preprocessor);
  if (OptionBoolValue(kOptionNoStandardIncludes, options, false)) {
    PreprocessorClearSystemIncludePaths(&compiler->preprocessor);
  } else {
    AddDarwinSDKSystemIncludes(compiler);
  }
  SyntaxInit(&compiler->syntax, &compiler->lex);
}

static void ApplyPreprocessorCommandLineOptions(Compiler* compiler,
                                                Vector* options) {
  if (options == NULL) {
    return;
  }
  for (size_t i = 0; i < options->length; i++) {
    CompilerOptionValue* option_value = options->value.p[i];
    switch (option_value->opt) {
      case kOptionIncludePath:
        PreprocessorAddUserIncludePath(&compiler->preprocessor,
                                       option_value->value.svalue.value);
        break;
      case kOptionSystemIncludePath:
        PreprocessorInsertSystemIncludePath(&compiler->preprocessor, 0,
                                            option_value->value.svalue.value);
        break;
      case kOptionDefineMacro: {
        ssize_t equals = StringIndexOf(&option_value->value.svalue, "=");
        String macro_name = {0};
        String macro_value = {0};

        if (equals < 0) {
          StringSet(&macro_name, option_value->value.svalue.value);
          StringSet(&macro_value, "");
        } else {
          StringSubstring(&option_value->value.svalue, 0, equals, &macro_name);
          StringSubstring(&option_value->value.svalue, equals + 1,
                          option_value->value.svalue.length - equals - 1,
                          &macro_value);
        }
        PreprocessorDefineMacro(&compiler->preprocessor, macro_name.value,
                                macro_value.value);
        StringDestruct(&macro_name);
        StringDestruct(&macro_value);
        break;
      }
      case kOptionUndefineMacro:
        PreprocessorUndefineMacro(&compiler->preprocessor,
                                  &option_value->value.svalue);
        break;
      default:
        break;
    }
  }
}

// Darwin-native programs include Apple SDK headers (Availability.h,
// TargetConditionals.h, and the rest of libSystem's C API).  Search the SDK
// after DaveCC's own libc so our headers still win.
static void AddDarwinSDKSystemIncludes(Compiler* compiler) {
  if (!compiler->native_object ||
      compiler->target_triple.os != kTargetOSDarwin) {
    return;
  }
  const char* sdkroot = getenv("SDKROOT");
  char sdkroot_include[4096];
  const char* candidates[4];
  int n = 0;
  if (sdkroot != NULL && sdkroot[0] != '\0') {
    snprintf(sdkroot_include, sizeof(sdkroot_include), "%s/usr/include",
             sdkroot);
    candidates[n++] = sdkroot_include;
  }
  candidates[n++] =
      "/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/"
      "Developer/SDKs/MacOSX.sdk/usr/include";
  candidates[n++] =
      "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include";
  for (int i = 0; i < n; i++) {
    char header[4096];
    snprintf(header, sizeof(header), "%s/Availability.h", candidates[i]);
    if (access(header, R_OK) == 0) {
      PreprocessorAddSystemIncludePath(&compiler->preprocessor, candidates[i]);
      return;
    }
  }
}

// Process macro definition and include path options and process warning
// options
static void InitComplexOptions(Compiler* compiler, Vector* options) {
  ApplyPreprocessorCommandLineOptions(compiler, options);
  // The driver passes -nostdinc so the compiled-in header fallback is not
  // searched, then adds DaveCC's libc with -isystem.  That flag also used to
  // skip the SDK, so Darwin headers such as <sched.h> were invisible.  Append
  // the SDK after every -isystem path; AddDarwinSDKSystemIncludes is a no-op
  // when the path is already present, so libc and explicit -isystem paths stay
  // ahead of it.
  AddDarwinSDKSystemIncludes(compiler);
  for (size_t i = 0; i < options->length; i++) {
    CompilerOptionValue* option_value = options->value.p[i];
    switch (option_value->opt) {
      case kOptionWarning: {
        const char* v = option_value->value.svalue.value;
        // Global -Werror/-Wno-error are resolved in InitBasicOptionsOrDie.
        if (strcmp(v, "error") == 0 || strcmp(v, "no-error") == 0) {
          // Already handled.
        } else if (WarningGroupExists(v)) {
          EnableWarningGroup(v);
        } else if (strncmp(v, "error=", 6) == 0) {
          const char* warning = v + 6;
          if (WarningExists(warning)) {
            MakeWarningError(warning);
            EnableWarning(warning);
          } else {
            ReportWarning(compiler->infile.value, 0, "unknown-warning-option",
                          "unknown warning option '-W%s'", v);
          }
        } else if (strncmp(v, "no-error=", 9) == 0) {
          const char* warning = v + 9;
          if (WarningExists(warning)) {
            ExemptWarningFromError(warning);
          } else {
            ReportWarning(compiler->infile.value, 0, "unknown-warning-option",
                          "unknown warning option '-W%s'", v);
          }
        } else if (strncmp(v, "no-", 3) == 0) {
          const char* warning = v + 3;
          if (WarningGroupExists(warning)) {
            DisableWarningGroup(warning);
          } else if (WarningExists(warning)) {
            DisableWarning(warning);
          }
        } else {
          if (WarningExists(v)) {
            EnableWarning(v);
          } else {
            ReportWarning(compiler->infile.value, 0, "unknown-warning-option",
                          "unknown warning option '-W%s'", v);
          }
        }
        break;
      }
      default:
        break;
    }
  }
  OpenSaveFiles(compiler);
}

static bool CompilerInitCommon(Compiler* compiler, const char* filename,
                               Vector* options, Vector* target_opts) {
  InitBasic(compiler, filename);

  // Basic option initialization.
  InitBasicOptionsOrDie(compiler, options, target_opts);

  // Chdir if asked.
  String* dir = OptionStringValue(kOptionChdir, options);
  if (dir != NULL) {
    int e = chdir(dir->value);
    if (e == -1) {
      fprintf(stderr, "Failed to change directory to %s: %s\n", dir->value,
              strerror(errno));
      exit(1);
    }
  }

  // Define the preprocessor architecture-specific macros.
  PreprocessorDefineArchitectureMacros(&compiler->preprocessor);

  InitComplexOptions(compiler, options);
  return true;
}

static void FreeRttiTypeInfoKey(MapKeyValue* kv) {
  StringDelete((String*)kv->key.p);
}

void CompilerDestruct(Compiler* compiler) {
  TypeCheckSharedRecords();
  ConstexprPCodeClearImageCache();

  // Tear down the AST forest first, while the symbol table and type records it
  // references are still alive.  Destructing releases each node's non-arena
  // resources (type references, owned strings/vectors); it is idempotent and
  // graph-safe (see ASTNodeDelete).  The node structs themselves live in the
  // AST arena and are reclaimed wholesale afterwards.
  for (size_t i = 0; i < compiler->declaration_asts.length; i++) {
    ASTNodeDelete((ASTNode*)compiler->declaration_asts.value.p[i]);
  }
  VectorDestruct(&compiler->declaration_asts);
  VectorDestruct(&compiler->cxx_defined_classes);
  VectorDestruct(&compiler->functions_being_analyzed);
  for (size_t i = compiler->pending_template_instantiation_head;
       i < compiler->pending_template_instantiations.length; i++) {
    ASTNodeDelete((ASTNode*)compiler->pending_template_instantiations.value.p[i]);
  }
  VectorDestruct(&compiler->pending_template_instantiations);
  CompilerStringIndexDelete(
      compiler->pending_template_instantiation_names);
  compiler->pending_template_instantiation_names = NULL;
  VectorDestruct(
      &compiler->unindexed_pending_template_instantiations);
  CompilerInjectionFramesTeardown();

  // Free function-definition symbols that were superseded by an earlier
  // declaration and so never entered the global symbol table.  Deleting each
  // releases its owned function type (breaking the symbol<->type cycle).
  for (size_t i = 0; i < compiler->orphan_function_symbols.length; i++) {
    SymbolDelete((Symbol*)compiler->orphan_function_symbols.value.p[i]);
  }
  VectorDestruct(&compiler->orphan_function_symbols);

  if (compiler->ir_output_file != stdout) {
    fclose(compiler->ir_output_file);
  }
  if (compiler->ast_output_file != stdout) {
    fclose(compiler->ast_output_file);
  }
  ListingClose(compiler);
  StringDestruct(&compiler->listing_path);
  DebugBuilderDestruct(&compiler->debug_builder);

  if (compiler->function_stream != NULL) {
    compiler->function_stream_delete(compiler->function_stream);
    compiler->function_stream = NULL;
  }
  // Back ends may release a function's code early and leave a NULL slot.
  for (size_t i = 0; i < compiler->functions.length; i++) {
    if (compiler->functions.value.p[i] != NULL) {
      compiler->target->cleanup(compiler->functions.value.p[i]);
    }
  }
  VectorDestruct(&compiler->functions);
  if (compiler->lto_module != NULL) {
    LTOModuleDelete(compiler->lto_module);
    compiler->lto_module = NULL;
  }
  VectorDestructWithContents(
      &compiler->emitted_function_asm_names,
      (VectorElementDestructor)StringDelete, /*free_element=*/false);
  CompilerStringIndexDelete(compiler->emitted_function_name_index);
  compiler->emitted_function_name_index = NULL;
  VectorDestruct(&compiler->emitted_function_symbols);
  VectorDestructWithContents(
      &compiler->referenced_function_asm_names,
      (VectorElementDestructor)StringDelete, /*free_element=*/false);
  CompilerStringIndexDelete(compiler->referenced_function_name_index);
  compiler->referenced_function_name_index = NULL;
  VectorDestructWithContents(
      &compiler->referenced_variable_asm_names,
      (VectorElementDestructor)StringDelete, /*free_element=*/false);
  CompilerStringIndexDelete(compiler->referenced_variable_name_index);
  compiler->referenced_variable_name_index = NULL;

  VectorDestructWithContents(
      &compiler->reflection_values,
      (VectorElementDestructor)ReflectionValueDelete,
      /*free_element=*/false);
  for (size_t i = 0; i < compiler->meta_promoted_statics.length; i++) {
    MetaPromotedStaticEntry* entry = compiler->meta_promoted_statics.value.p[i];
    if (entry != NULL) {
      StringDestruct(&entry->key);
      free(entry);
    }
  }
  VectorDestruct(&compiler->meta_promoted_statics);

  // Imported module graphs use heap Symbol/Namespace nodes that must be
  // detached and released after AST/IR teardown has finished using them, but
  // before the AST arena and TU symbol tables disappear.
  if (g_translation_unit_import_release != NULL &&
      g_translation_unit_import_state != NULL) {
    g_translation_unit_import_release(g_translation_unit_import_state);
    g_translation_unit_import_state = NULL;
    g_translation_unit_import_release = NULL;
  }

  // Drop template caches before the AST/type arenas die — they hold pointers
  // into the current TU and must not survive into the next Compile().
  TypeReleaseLateMemberBodies();
  TypeReleaseTemplateMemos();
  TypeReleaseConstructorCaches();
  SyntaxReleasePendingVPtrInitializers();
  TypeReleaseDependentDecltypeStack();
  ConstexprReleaseDurableBindings();
  ConceptsReleasePristineParameterPatterns();

  ASTArenaRelease();

  DeleteGlobalNamespace();
  ClearSymbolTable(&compiler->global_symbol_table, true);
  ClearSymbolTable(&compiler->global_tag_table, true);
  // ClearSymbolTable only empties the tables; release their bucket arrays too.
  HashTableDestruct(&compiler->global_symbol_table);
  HashTableDestruct(&compiler->global_tag_table);

  StringDestruct(&compiler->infile);
  CompilerTargetTripleDestruct(&compiler->target_triple);
  ModuleUnitInfoDestruct(&compiler->module_unit);

  if (compiler->target != NULL) {
    DeleteCompilerTarget(compiler->target);
    compiler->target = NULL;
  }

  for (size_t i = 0; i < compiler->initialized_static_variables.length; i++) {
    InitializedStaticVariableDelete(
        compiler->initialized_static_variables.value.p[i]);
  }
  VectorDestruct(&compiler->initialized_static_variables);

  for (size_t i = 0; i < compiler->uninitialized_static_variables.length; i++) {
    UninitializedStaticVariableDelete(
        compiler->uninitialized_static_variables.value.p[i]);
  }
  VectorDestruct(&compiler->uninitialized_static_variables);
  VectorDestructWithContents(&compiler->toplevel_asm,
                             (VectorElementDestructor)StringDelete,
                             /*free_element=*/false);

  VectorDestruct(&compiler->cxx_deferred_static_member_definitions);
  VectorDestruct(&compiler->cxx_undefined_template_static_members);
  VectorDestruct(&compiler->cxx_undefined_function_instances);
  VectorDestruct(&compiler->cxx_global_destructors);
  VectorDestruct(&compiler->cxx_no_op_initialized_variables);
  VectorDestruct(&compiler->cxx_global_constructor_calls);
  VectorDestruct(&compiler->cxx_global_constructor_objects);
  VectorDestruct(&cxx_init_array_functions);
  VectorDestruct(&cxx_fini_array_functions);
  VectorDestructWithContents(&compiler->cxx_thread_objects, NULL,
                             /*free_element=*/true);
  VectorDestructWithContents(&compiler->cxx_tls_block_dtor_thunks, NULL,
                             /*free_element=*/true);
  VectorDestruct(&compiler->pending_cloned_tls_guards);
  VectorDestructWithContents(&compiler->cxx_this_adjustor_thunks, NULL,
                             /*free_element=*/true);
  VectorDestructWithContents(&compiler->cxx_complete_destructor_entries, NULL,
                             /*free_element=*/true);
  VectorDestruct(&compiler->cxx_lazy_static_variables);
  MapDestructWithContents(&compiler->rtti_typeinfo_map, FreeRttiTypeInfoKey);

  for (size_t i = 0; i < compiler->literals.length; i++) {
    LiteralDelete(compiler->literals.value.p[i]);
  }
  VectorDestruct(&compiler->literals);

  // Free any unbalanced #pragma diagnostic push snapshots.
  for (size_t i = 0; i < compiler->diagnostic_stack.length; i++) {
    free(compiler->diagnostic_stack.value.p[i]);
  }
  VectorDestruct(&compiler->diagnostic_stack);
  VectorDestruct(&compiler->pack_stack);

  PreprocessorDestruct(&compiler->preprocessor);
  SyntaxDestruct(&compiler->syntax);
  LexDestruct(&compiler->lex);

  // The AST, symbol tables and tags are gone, so struct infos (which can form
  // reference cycles and thus are not freed by refcount) can be freed in one
  // pass.  This deletes member symbols, which decref TypeRecords, so it must
  // run before the type arena is released.
  StructRegistryRelease();

  // Template arguments can own TypeRecord references, so release their recycled
  // shells only after all argument payloads have been destructed and before the
  // type arena itself is reclaimed.
  TemplateArgumentArenaRelease();

  // Everything that references TypeRecords has now been torn down, so the
  // type arena's struct memory can be reclaimed in one shot.
  TypeRecordArenaRelease();
}

void CompilerDelete(Compiler* compiler) {
  CompilerDestruct(compiler);
  free(compiler);
}

bool CompilerInitFromFile(Compiler* compiler, const char* filename,
                          Vector* options, Vector* target_opts) {
  bool ok = CompilerInitCommon(compiler, filename, options, target_opts);
  if (!ok) {
    return false;
  }
  ok = LexInitFromFile(&compiler->lex, filename, &compiler->preprocessor);
  if (!ok) {
    return false;
  }
  return true;
}

bool CompilerInitFromString(Compiler* compiler, const char* filename,
                            const char* code, Vector* options) {
  bool ok = CompilerInitCommon(compiler, filename, options, NULL);
  if (!ok) {
    return false;
  }
  String* code_string = NewString(code);
  SourceRegisterFileContents(filename, code);
  LexInitFromString(&compiler->lex, filename, code_string,
                    &compiler->preprocessor);

  return true;
}

bool CompilerInitForLTOLink(Compiler* compiler, const char* filename,
                            Vector* options, Vector* target_opts) {
  if (!CompilerInitCommon(compiler, filename, options, target_opts)) {
    return false;
  }
  String* code_string = NewString("/* lto */\n");
  LexInitFromString(&compiler->lex, filename, code_string,
                    &compiler->preprocessor);
  return true;
}

bool CompilerInitForAssembler(const char* filename, Vector* options) {
  compiler = malloc(sizeof(Compiler));
  bool ok = CompilerInitCommon(compiler, filename, options, NULL);
  if (!ok) {
    return false;
  }
  ok = LexInitFromFile(&compiler->lex, filename, &compiler->preprocessor);
  if (!ok) {
    return false;
  }
  return true;
}

// Emit the assembly language into the filename given, returning true
// if it worked.
static bool EmitCompilerAssemblyFile(Compiler* compiler, String* asm_filename,
                                     String* generated_output) {
  char* generated_buffer = NULL;
  size_t generated_size = 0;
  FILE* asm_file;
  if (generated_output != NULL) {
    asm_file = open_memstream(&generated_buffer, &generated_size);
    if (asm_file != NULL) {
      compiler->target->emit_assembly_preamble(&compiler->infile, asm_file);
    }
  } else {
    asm_file =
        compiler->target->create_asm_file(&compiler->infile, asm_filename);
  }

  if (asm_file == NULL) {
    fprintf(stderr, "Unable to open assembler file %s\n",
            asm_filename->value);
    return false;
  }

  if (!EmitTranslationUnitContents(compiler, asm_file)) {
    if (asm_file != stdout) {
      fclose(asm_file);
    }
    return false;
  }

  if (asm_file != stdout) {
    fclose(asm_file);
  }
  if (generated_output != NULL) {
    StringAppendSegment(generated_output, generated_buffer, generated_size);
    free(generated_buffer);
  }
  return true;
}

// Assemble the asm_filename into an object file and return the name
// of the file generated, in a String allocated from the heap.
static String* Assemble(Compiler* compiler, String* asm_filename, Vector* options) {
  String* object_filename;
  String* output_filename = OptionStringValue(kOptionOutputFile, options);
  // The object file name is either specified as an option or is the
  // name of the source file with .c replaced by .o.
  if (output_filename != NULL) {
    object_filename = NewString(output_filename->value);
  } else {
    object_filename = NewString(compiler->infile.value);
    ReplaceSourceExtension(object_filename, ".o");
  }

  // Assemble using target-specific assembler.
  bool ok = compiler->target->assemble(asm_filename, object_filename);
  if (!ok) {
    StringDelete(object_filename);
    return NULL;
  }
  return object_filename;
}

static String* AssembleGeneratedString(Compiler* compiler, String* input,
                                       Vector* options) {
  String* output_filename = OptionStringValue(kOptionOutputFile, options);
  String* object_filename;
  if (output_filename != NULL) {
    object_filename = NewString(output_filename->value);
  } else {
    object_filename = NewString(compiler->infile.value);
    ReplaceSourceExtension(object_filename, ".o");
  }

  if (!compiler->target->assemble_string(compiler->infile.value, input,
                                         object_filename)) {
    StringDelete(object_filename);
    return NULL;
  }
  return object_filename;
}

static bool FunctionSymbolWasUsed(Symbol* sym) {
  if (sym->flags.used || sym->flags.address_taken) {
    return true;
  }
  Symbol* table_sym = FindGlobalSymbol(&sym->name);
  return table_sym != NULL &&
         (table_sym->flags.used || table_sym->flags.address_taken);
}

// Emits -Wunused-private-field for each non-static private data member of a
// class defined in this translation unit that is never referenced.  A private
// data member can only be named by the class itself or its friends, so global
// usage tracking (Symbol::flags.used, set wherever a member is named in an
// expression) is sufficient: any reference anywhere clears the warning, while a
// constructor member-initializer does not (matching clang, which reports fields
// that are "initialized but never used").
static void CheckUnusedPrivateFields(void) {
  for (size_t i = 0; i < compiler->cxx_defined_classes.length; i++) {
    Struct* str = compiler->cxx_defined_classes.value.p[i];
    if (str == NULL || str->tag_name == NULL) {
      continue;
    }
    for (size_t j = 0; j < str->members.length; j++) {
      StructMember* member = str->members.value.p[j];
      if (member == NULL || member->symbol == NULL) {
        continue;
      }
      // Only ordinary, named, non-static private data members are candidates.
      if (member->is_member_function || member->is_static || member->is_anon ||
          member->is_using_declaration || member->access != kAccessPrivate) {
        continue;
      }
      Symbol* sym = member->symbol;
      // Skip type members (nested using/typedef) and unnamed bitfields.
      if (sym->name.length == 0 || StorageIs(sym->storage, STO(typedef))) {
        continue;
      }
      if (sym->flags.used || sym->flags.is_name_independent ||
          SymbolHasAttribute(sym, "unused")) {
        continue;
      }
      // Match clang: do not diagnose members whose type must be destroyed
      // (RAII members are commonly held for their constructor/destructor side
      // effects rather than being referenced).
      if (TypeHasNonTrivialDestructor(sym->type)) {
        continue;
      }
      SemanticSymbolWarning(sym, "unused-private-field",
                            "private field '%s' is not used in class '%s'",
                            sym->name.value, str->tag_name->value);
    }
  }
}

static void CheckUnusedStaticFunctions(void) {
  for (size_t i = 0; i < compiler->declaration_asts.length; i++) {
    ASTNode* node = compiler->declaration_asts.value.p[i];
    if (node == NULL || node->op != AST_OP(decl_list)) {
      continue;
    }
    DeclarationListASTNode* decls = (DeclarationListASTNode*)node;
    for (size_t j = 0; j < decls->declarations->length; j++) {
      ASTNode* decl_node = decls->declarations->value.p[j];
      // A namespace list also holds using-declarations, asm statements, and
      // other non-variable nodes.  Only variable declarations have a symbol.
      if (decl_node == NULL || decl_node->op != AST_OP(vardecl)) {
        continue;
      }
      VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)decl_node;
      Symbol* sym = decl->symbol;
      if (sym != NULL && sym->type != NULL && TypeIsFunction(sym->type) &&
          sym->flags.is_defined && StorageIs(sym->storage, STO(static)) &&
          !sym->flags.is_inline_defn && !FunctionSymbolWasUsed(sym)) {
        SemanticSymbolWarning(sym, "unused-function",
                              "static function '%s' is not used",
                              sym->name.value);
      }
    }
  }
}

// Emits -Wunused-variable / -Wunused-const-variable for file-scope data objects
// with internal linkage that are never referenced.  Only internal-linkage
// objects are diagnosed: an external-linkage object may be used from another
// translation unit, so it must be left alone.  Internal linkage is recognized
// as either an explicit 'static' or (C++ only) a namespace-scope const/constexpr
// object that is not declared 'extern'.
static void CheckUnusedGlobalVariables(void) {
  for (size_t i = 0; i < compiler->declaration_asts.length; i++) {
    ASTNode* node = compiler->declaration_asts.value.p[i];
    if (node == NULL || node->op != AST_OP(decl_list)) {
      continue;
    }
    DeclarationListASTNode* decls = (DeclarationListASTNode*)node;
    for (size_t j = 0; j < decls->declarations->length; j++) {
      ASTNode* decl_node = decls->declarations->value.p[j];
      if (decl_node == NULL || decl_node->op != AST_OP(vardecl)) {
        continue;
      }
      VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)decl_node;
      Symbol* sym = decl->symbol;
      if (sym == NULL || sym->type == NULL || sym->name.length == 0) {
        continue;
      }
      // Only ordinary data objects: not functions, typedefs, tags, or template
      // parameters.
      if (TypeIsFunction(sym->type) || StorageIs(sym->storage, STO(typedef))) {
        continue;
      }
      if (sym->flags.used || sym->flags.address_taken ||
          SymbolHasAttribute(sym, "unused")) {
        continue;
      }
      bool is_static = StorageIs(sym->storage, STO(static));
      bool is_extern = StorageIs(sym->storage, STO(extern));
      bool is_const = TypeIsConst(sym->type) || sym->flags.is_constexpr;
      // C++ namespace-scope const/constexpr objects have internal linkage unless
      // explicitly declared extern; C gives them external linkage.
      bool cxx_internal_const =
          CompilerIsCXX() && is_const && !is_static && !is_extern;
      if (!is_static && !cxx_internal_const) {
        continue;
      }
      if (is_const) {
        SemanticSymbolWarning(sym, "unused-const-variable",
                              "variable '%s' is not used", sym->name.value);
      } else {
        SemanticSymbolWarning(sym, "unused-variable",
                              "variable '%s' is not used", sym->name.value);
      }
      // Guard against re-warning the same object across multiple declarators.
      sym->flags.used = true;
    }
  }
}

// A C tentative definition may name a structure completed later in the
// translation unit, but it must be complete by the end (C11 6.9.2p3).
static void CheckIncompleteTentativeDefinitions(void) {
  if (CompilerIsCXX()) {
    return;
  }
  Vector reported;
  VectorInit(&reported);
  for (size_t i = 0; i < compiler->declaration_asts.length; i++) {
    ASTNode* node = compiler->declaration_asts.value.p[i];
    if (node == NULL || node->op != AST_OP(decl_list)) {
      continue;
    }
    DeclarationListASTNode* decls = (DeclarationListASTNode*)node;
    for (size_t j = 0; j < decls->declarations->length; j++) {
      ASTNode* decl_node = decls->declarations->value.p[j];
      if (decl_node == NULL || decl_node->op != AST_OP(vardecl)) {
        continue;
      }
      VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)decl_node;
      Symbol* sym = decl->symbol;
      if (sym == NULL || !sym->flags.is_tentative_decl ||
          decl->initializer != NULL || StorageIs(sym->storage, STO(typedef))) {
        continue;
      }
      TypeRecord* incomplete = TypeIncompleteObjectClass(sym->type, false);
      bool already_reported = false;
      for (size_t k = 0; k < reported.length; k++) {
        already_reported |= reported.value.p[k] == sym;
      }
      if (incomplete == NULL || already_reported) {
        continue;
      }
      VectorAppend(&reported, sym);
      String name = {0};
      TypeRecordToString(incomplete, &name);
      SemanticError((ASTNode*)decl,
                    "Tentative definition has type '%s' that is never "
                    "completed",
                    name.value);
      StringDestruct(&name);
    }
  }
  VectorDestruct(&reported);
}

static void ParseCurrentTranslationUnit(Compiler* compiler) {
  TypeBeginIncompleteClassWait();
  LexNextToken(&compiler->lex);
  while (!LexEof(&compiler->lex)) {
    SyntaxResetForNewDeclaration(&compiler->syntax);
    CompileDeclaration(&compiler->syntax);
  }
  // Class template member bodies referenced while an argument class was only
  // forward-declared are instantiated now, after every definition in the TU.
  // Compiling them can reference more such bodies.
  while (TypeRetryMemberBodiesAfterIncompleteClasses(&compiler->syntax)) {
    CompilePendingTemplateInstantiations(&compiler->syntax);
    CompilerDrainPendingInjectedDeclarations(&compiler->syntax);
    CompileDeferredCXXStaticMembers(&compiler->syntax);
  }
}

bool CompileFrontEndOnly(Compiler* compiler) {
  // Runs preprocessing, parsing and semantic analysis for the current
  // translation unit without code generation.  Used by -Xemit-module.
  CreateGlobalSymbolTables();
  DeclarePredefinedTypesAndMacros(&compiler->preprocessor);

  ParseCurrentTranslationUnit(compiler);
  CheckUnusedStaticFunctions();
  CheckUnusedGlobalVariables();
  CheckUnusedPrivateFields();
  CheckIncompleteTentativeDefinitions();
  return NumErrors() == 0;
}

static String* CompileAfterParse(Compiler* compiler, Vector* options) {
  CheckUnusedStaticFunctions();
  CheckUnusedGlobalVariables();
  CheckUnusedPrivateFields();
  CheckIncompleteTentativeDefinitions();

  if (compiler->print_front_end) {
    HashTablePrintStats(&compiler->global_symbol_table, compiler->ast_output_file);
    HashTablePrintStats(&compiler->global_tag_table, compiler->ast_output_file);
    PreprocessorPrintStats(&compiler->preprocessor, compiler->ast_output_file);
  }

  if (compiler->syntax_only) {
    return NumErrors() == 0 ? NewString("") : NULL;
  }

  // Abort if there are any errors.
  if (NumErrors() != 0) {
    return NULL;
  }

  DefineLateTemplateMembers(&compiler->syntax);
  // Emitting the referenced inline functions can odr-use a static data member
  // of a class template specialization, whose instantiated definition may
  // need dynamic initialization.  Do so before the init functions are built.
  CompilePendingTemplateInstantiations(&compiler->syntax);
  CompileReferencedInlineFunctions(&compiler->syntax);
  if (NumErrors() != 0) {
    return NULL;
  }

  Symbol* tls_init = CompileCXXThreadLifetimeFunctions(&compiler->syntax);
  if (NumErrors() != 0) {
    return NULL;
  }
  PruneCXXNoOpGlobalConstructorCalls();
  CompileCXXProcessInitFunction(&compiler->syntax, tls_init);
  if (NumErrors() != 0) {
    return NULL;
  }
  // Synthetic initialization functions may instantiate or reference further
  // inline functions after the ordinary source declarations have been drained.
  // They can also be the only users of a vtable (`ostream cout(...)`) or
  // inline function with block TLS. Emit the newly reachable destructor
  // thunks here; their bodies may in turn reference more inline functions.
  do {
    CompilePendingTemplateInstantiations(&compiler->syntax);
    CompileReferencedInlineFunctions(&compiler->syntax);
    if (NumErrors() != 0) {
      return NULL;
    }
  } while ((CompileCXXTlsBlockDtorThunks(&compiler->syntax) ||
            CompileCXXCompleteDestructorEntries(&compiler->syntax)) &&
           NumErrors() == 0);
  if (NumErrors() != 0) {
    return NULL;
  }
  PruneUnreferencedCXXMetadata();
  PruneUnreferencedInlineVariables();
  if (compiler->lto_ir_only) {
    if (compiler->lto_module == NULL) {
      compiler->lto_module = LTOModuleCreate();
    }
    LTOModuleCaptureCompilerState(compiler->lto_module, compiler);
    char tu_id[17];
    LTOMakeTUId(compiler->infile.value, tu_id);
    LTOModuleRenameInternalSymbols(compiler->lto_module, tu_id);
    return NumErrors() == 0 ? NewString("") : NULL;
  }
  return CompilerEmitTranslationUnit(compiler, options);
}

String* CompilerEmitTranslationUnit(Compiler* compiler, Vector* options) {
  bool output_asm_only = OptionBoolValue(kOptionAssemblyOutput, options, false);
  if (compiler->target->emit_program_file != NULL) {
    return compiler->target->emit_program_file(compiler, options,
                                                output_asm_only);
  }
  if (!output_asm_only && !compiler->keep_asm_file &&
      compiler->target->emit_object_file != NULL) {
    return compiler->target->emit_object_file(compiler, options);
  }

  String asm_filename = {0};
  String* output_filename = OptionStringValue(kOptionOutputFile, options);
  if (output_asm_only && output_filename != NULL) {
    StringInit(&asm_filename, output_filename->value);
  } else if (output_filename != NULL && !compiler->keep_asm_file) {
    // The intermediate assembly follows the object, so concurrent builds of
    // one source into different objects do not share a .s file.
    StringInit(&asm_filename, output_filename->value);
    StringAppend(&asm_filename, ".s");
  } else {
    StringInit(&asm_filename, compiler->infile.value);
    ReplaceSourceExtension(&asm_filename, ".s");
  }
  bool use_in_memory_assembly =
      !output_asm_only && !compiler->keep_asm_file &&
      compiler->target->emit_assembly_preamble != NULL &&
      compiler->target->assemble_string != NULL;
  String generated_assembly = {0};
  bool ok = EmitCompilerAssemblyFile(
      compiler, &asm_filename,
      use_in_memory_assembly ? &generated_assembly : NULL);
  if (!ok) {
    StringDestruct(&asm_filename);
    return NULL;
  }
  
  // If the user specified -S then we don't assemble the output
  // and we keep the output assembly language file.
  if (output_asm_only) {
    String* result = output_filename;
    if (result == NULL) {
      result = NewString(asm_filename.value);
    }
    StringDestruct(&asm_filename);
    return result;
  }

  // Run the assembler to assemble into the object file.  Return the
  // name of rhe object file or NULL if something went wrong.
  String* object_filename =
      use_in_memory_assembly
          ? AssembleGeneratedString(compiler, &generated_assembly, options)
          : Assemble(compiler, &asm_filename, options);
  StringDestruct(&generated_assembly);
  
  // Remove .s file unless told not to.
  if (!compiler->keep_asm_file) {
    remove(asm_filename.value);
  }
  
  StringDestruct(&asm_filename);
  return object_filename;
}

static bool PreprocessIdentChar(char ch) {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
         (ch >= '0' && ch <= '9') || ch == '_';
}

// -E must not insert a space that was not in the token stream when the two
// spellings cannot merge.  Version scripts and other -E consumers depend on
// `snd_*` and `ALSA_0.9` staying single tokens to their own parsers.
static bool PreprocessNeedsSpace(const String* previous, const String* next) {
  if (previous->length == 0 || next->length == 0) {
    return false;
  }
  char left = previous->value[previous->length - 1];
  char right = next->value[0];
  if (PreprocessIdentChar(left) && PreprocessIdentChar(right)) {
    return true;
  }
  // `extern "C" long` must not become the user-defined literal `"C"long`,
  // nor `L "x"` a wide string.
  if ((left == '"' || left == '\'') && PreprocessIdentChar(right)) {
    return true;
  }
  if ((right == '"' || right == '\'') && PreprocessIdentChar(left)) {
    static const char* const kLiteralPrefixes[] = {
        "L", "u", "U", "u8", "R", "LR", "uR", "UR", "u8R"};
    for (size_t i = 0;
         i < sizeof(kLiteralPrefixes) / sizeof(kLiteralPrefixes[0]); i++) {
      if (strcmp(previous->value, kLiteralPrefixes[i]) == 0) {
        return true;
      }
    }
  }
  // A pp-number absorbs a following `.`, and a sign after an exponent letter:
  // `0xe +1` is not the single token `0xe+1`.
  if ((previous->value[0] >= '0' && previous->value[0] <= '9') &&
      (right == '.' ||
       ((right == '+' || right == '-') &&
        (left == 'e' || left == 'E' || left == 'p' || left == 'P')))) {
    return true;
  }
  if ((left == '=' && right == '>') || (left == '>' && right == '*')) {
    return true;
  }
  if (left == '/' && (right == '/' || right == '*')) {
    return true;
  }
  if ((left == '+' || left == '-' || left == '&' || left == '|' ||
       left == '<' || left == '>' || left == '=' || left == '!' ||
       left == '*' || left == '%' || left == '^' || left == '#' ||
       left == ':' || left == '.') &&
      right == '=') {
    return true;
  }
  if ((left == '+' && right == '+') || (left == '-' && right == '-') ||
      (left == '-' && right == '>') || (left == '&' && right == '&') ||
      (left == '|' && right == '|') || (left == '<' && right == '<') ||
      (left == '>' && right == '>') || (left == '<' && right == ':') ||
      (left == ':' && right == ':') || (left == '#' && right == '#') ||
      (left == '.' && right == '.')) {
    return true;
  }
  return false;
}

static String* EmitPreprocessedTranslationUnit(Compiler* compiler,
                                               Vector* options) {
  FILE* out = stdout;
  bool close_out = false;
  String* output_filename = OptionStringValue(kOptionOutputFile, options);
  if (output_filename != NULL && output_filename->length > 0 &&
      strcmp(output_filename->value, "-") != 0) {
    out = fopen(output_filename->value, "w");
    if (out == NULL) {
      fprintf(stderr, "Unable to open preprocessor output %s\n",
              output_filename->value);
      return NULL;
    }
    close_out = true;
  }

  CreateGlobalSymbolTables();
  DeclarePredefinedTypesAndMacros(&compiler->preprocessor);
  LexNextToken(&compiler->lex);
  int last_line = -1;
  bool first = true;
  String previous_spelling = {0};
  StringInit(&previous_spelling, NULL);
  while (!LexEof(&compiler->lex)) {
    int fileno = 0;
    int line = 0;
    int colno = 0;
    SourceLocationNumbers(compiler->lex.current_token_location, &fileno, &line,
                          &colno);
    String spelling = {0};
    LexCurrentTokenSpelling(&compiler->lex, &spelling);
    if (!first) {
      if (line != last_line) {
        fputc('\n', out);
      } else if (PreprocessNeedsSpace(&previous_spelling, &spelling)) {
        fputc(' ', out);
      }
    }
    StringDestruct(&previous_spelling);
    StringInit(&previous_spelling, NULL);
    StringSetString(&previous_spelling, &spelling);
    if (spelling.length > 0) {
      fputs(spelling.value, out);
    } else {
      fputs(TokenName(compiler->lex.current_token), out);
    }
    StringDestruct(&spelling);
    last_line = line;
    first = false;
    LexNextToken(&compiler->lex);
  }
  if (!first) {
    fputc('\n', out);
  }
  StringDestruct(&previous_spelling);
  if (close_out) {
    fclose(out);
  }
  return NumErrors() == 0 ? NewString("") : NULL;
}

static String* Compile(Compiler* compiler, Vector* options) {
  profile_enabled = getenv("DAVECC_PROFILE") != NULL;
  if (profile_enabled) {
    TypeRecordProfileCallers();
  }
  if (compiler->preprocess_only) {
    return EmitPreprocessedTranslationUnit(compiler, options);
  }
  CreateGlobalSymbolTables();
  DeclarePredefinedTypesAndMacros(&compiler->preprocessor);
  ParseCurrentTranslationUnit(compiler);
  uint64_t profile_t0 = ProfileNow();
  String* result = CompileAfterParse(compiler, options);
  profile_after_ns += ProfileSince(profile_t0);
  ProfileReport();
  return result;
}

String* CompileTranslationUnit(const char* filename, Vector* options, Vector* target_opts) {
  ClearAllFiles();

  compiler = malloc(sizeof(Compiler));
  if (!CompilerInitFromFile(compiler, filename, options, target_opts)) {
    fprintf(stderr, "Cannot open file %s\n", filename);
    return NULL;
  }

  String* object_file = Compile(compiler, options);
  CompilerDelete(compiler);
  compiler = NULL;
  // Release the global source-file table (file names, line tables and the file
  // map).  Source locations are no longer needed once the object file is built.
  ClearAllFiles();
  return object_file;
}

String* CompileTranslationUnitFromString(const char* filename, const char* code,
                                         Vector* options) {
  ClearAllFiles();
  compiler = malloc(sizeof(Compiler));
  CompilerInitFromString(compiler, filename, code, options);
  String* object_file = Compile(compiler, options);
  CompilerDelete(compiler);
  compiler = NULL;
  ClearAllFiles();
  return object_file;
}

bool CompileTranslationUnitToLTOIR(const char* filename, Vector* options,
                                   Vector* target_opts) {
  ClearAllFiles();
  compiler = malloc(sizeof(Compiler));
  if (!CompilerInitFromFile(compiler, filename, options, target_opts)) {
    fprintf(stderr, "Cannot open file %s\n", filename);
    free(compiler);
    compiler = NULL;
    ClearAllFiles();
    return false;
  }
  compiler->lto = true;
  compiler->lto_ir_only = true;
  String* result = Compile(compiler, options);
  bool ok = result != NULL && NumErrors() == 0;
  if (result != NULL) {
    StringDelete(result);
  }
  if (!ok) {
    CompilerDelete(compiler);
    compiler = NULL;
    ClearAllFiles();
    return false;
  }
  return true;
}

void CompilerPrepareForIRLoad(void) {
  CreateGlobalSymbolTables();
  DeclarePredefinedTypesAndMacros(&compiler->preprocessor);
}

int CharSize() {
  return 1;
}

int IntSize(void) {
  return compiler->int_size;
}
int ShortSize(void) {
  return compiler->short_size;

}

int PointerSize(void) {
  return compiler->pointer_size;

}

int BoolSize(void) {
  return compiler->bool_size;

}

int LongSize(void) {
  return compiler->long_size;

}

int LongLongSize(void) {
  return compiler->long_long_size;
}

int FloatSize(void) {
  return compiler->float_size;
}

int DoubleSize(void) {
  return compiler->double_size;
}

