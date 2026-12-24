//
//  preprocessor.c
//  c_compiler
//
//  Created by David Allison on 11/13/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "preprocessor.h"
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>

#if defined(__APPLE__)
#include <dirent.h>
#endif

#include "compiler.h"
#include "errors.h"
#include "expr_evaluator.h"
#include "expr_parser.h"
#include "expr_semantics.h"
#include "lex.h"
#include "macro_expansion.h"
#include "type_compare.h"

// Forward declarations.
static void Tokenize(Preprocessor* p, String* input, String* output, size_t start,
                     bool init_output, bool assembler_mode,
                     bool header_names_ok);


static void ReplaceMacrosInTokenizedLine(Preprocessor* p, String* line,
                                         Vector* expansions, bool whole_input);
static MacroExpansion* ExpansionWithAncestor(MacroExpansion* child,
                                             MacroExpansion* ancestor);


Macro* NewMacro(const char* name, bool is_function_like, bool varargs,
                Vector* args, String* replacement_text,
                SourceLocation location) {
  Macro* macro = malloc(sizeof(Macro));
  BinaryTreeNodeInit(&macro->header);
  StringInit(&macro->name, name);
  VectorInit(&macro->args);
  VectorCopy(&macro->args, args);
  StringInit(&macro->replacement_text, replacement_text->value);
  macro->is_function_like = is_function_like;
  macro->undefined = false;
  macro->varargs = varargs;
  StringInit(&macro->va_args_name, "");
  macro->enabled = true;
  macro->location = location;
  macro->replacement_location = location;
  return macro;
}


static bool MacroNamesVaArgs(const Macro* macro, const String* spelling) {
  if (macro == NULL || !macro->varargs || spelling == NULL) {
    return false;
  }
  if (macro->va_args_name.length > 0) {
    return StringEqual(spelling, macro->va_args_name.value);
  }
  return StringEqual(spelling, "__VA_ARGS__");
}

void MacroDestruct(Macro* macro) {
  StringDestruct(&macro->name);
  StringDestruct(&macro->replacement_text);
  StringDestruct(&macro->va_args_name);
  // The args vector owns the heap-allocated formal-argument name strings (see
  // NewMacro/CopyMacro), so free them along with the vector backing.
  VectorDestructWithContents(&macro->args,
                             (VectorElementDestructor)StringDestruct,
                             /*free_element=*/true);
}

void MacroDisable(Macro* macro) {
  macro->enabled = false;
}

void MacroEnable(Macro* macro) {
  macro->enabled = true;
}

#define MACROS_TABLE_SIZE 1009

static int MacroInsertCompare(BinaryTreeNode* node1, BinaryTreeNode* node2) {
  Macro* macro1 = (Macro*)node1;
  Macro* macro2 = (Macro*)node2;
  return StringCompareString(&macro1->name, &macro2->name);
}

static int MacroSearchCompare(BinaryTreeNode* node, void* name) {
  Macro* macro = (Macro*)node;
  return StringCompare(&macro->name, name);
}

static void MacroDestructor(BinaryTreeNode* node, void* data) {
  MacroDestruct((Macro*)node);
}


static void DeleteMacroTree(void* tree, void* data) {
  BinaryTreeDestruct(tree, data);
  free(tree);
}

static size_t HashMacro(void* value, HashTable* table, HashMode mode) {
  const char* name;
  switch (mode) {
    case kHashInsert:
      // For insertion we have a pointer to macro.
      name = ((Macro*)value)->name.value;
      break;
    case kHashSearch:
      // For search we have pointer to the name.
      // to find.
      name = (const char*)value;
      break;
  }
  uint32_t hash = 5381;
  while (*name != '\0') {
    hash = (hash << 5) + hash + *name++;
  }
  return hash;
}

static bool InsertMacroInHashTable(void* entry, void* value, void** parent) {
  BinaryTree* tree = entry;
  if (entry == NULL) {
    tree = NewBinaryTree(MacroInsertCompare,
                         MacroSearchCompare,
                         MacroDestructor);
    *parent = tree;
  }
  return BinaryTreeInsert(tree, value);
}

static void* FindMacroInHashTable(void* entry, void* value) {
  BinaryTree* tree = entry;
  return BinaryTreeSearch(tree, value);
}

static bool LanguageSupportsDigitSeparators(void) {
  return CompilerCAtLeast(kLanguageStandardC23) ||
         CompilerCXXAtLeast(kLanguageStandardCXX14);
}

static bool LanguageSupportsElifdef(void) {
  return CompilerCAtLeast(kLanguageStandardC23) ||
         CompilerCXXAtLeast(kLanguageStandardCXX23);
}

static bool LanguageSupportsEmbed(void) {
  return CompilerCAtLeast(kLanguageStandardC23) ||
         CompilerCXXAtLeast(kLanguageStandardCXX26);
}

static bool LanguageSupportsVaOpt(void) {
  return CompilerCAtLeast(kLanguageStandardC23) ||
         CompilerCXXAtLeast(kLanguageStandardCXX20);
}

static void DefineMaxMacro(Preprocessor* p, const char* name, int size_bytes,
                           bool is_unsigned, const char* suffix) {
  String value = {0};
  int bits = size_bytes * 8;
  if (bits < 8) {
    bits = 8;
  }
  if (is_unsigned) {
    if (bits >= 64) {
      StringPrintf(&value, "18446744073709551615%s", suffix);
    } else {
      StringPrintf(&value, "%llu%s", (1ULL << bits) - 1ULL, suffix);
    }
  } else if (bits >= 64) {
    StringPrintf(&value, "9223372036854775807%s", suffix);
  } else {
    StringPrintf(&value, "%llu%s", (1ULL << (bits - 1)) - 1ULL, suffix);
  }
  PreprocessorDefineMacro(p, name, value.value);
  StringDestruct(&value);
}

static void DefineSizeofMacro(Preprocessor* p, const char* name, int size) {
  String value = {0};
  StringPrintf(&value, "%d", size);
  PreprocessorDefineMacro(p, name, value.value);
  StringDestruct(&value);
}

static int TargetSizeOr(int size, int fallback) {
  return size > 0 ? size : fallback;
}

static const char* TargetIntegerTypeForSize(int size, bool is_unsigned) {
  if (size == TargetSizeOr(compiler->long_size, 8)) {
    return is_unsigned ? "unsigned long" : "long";
  }
  if (size == TargetSizeOr(compiler->int_size, 4)) {
    return is_unsigned ? "unsigned int" : "int";
  }
  if (size == TargetSizeOr(compiler->long_long_size, 8)) {
    return is_unsigned ? "unsigned long long" : "long long";
  }
  if (size == TargetSizeOr(compiler->short_size, 2)) {
    return is_unsigned ? "unsigned short" : "short";
  }
  return is_unsigned ? "unsigned long long" : "long long";
}

// GCC/Clang predefined type-limit and sizeof macros.  Used by tests and
// headers that query widths without including <limits.h> / <stdint.h>.
static void PredefineGCCTypeLimitMacros(Preprocessor* p) {
  int int_size = TargetSizeOr(compiler->int_size, 4);
  int short_size = TargetSizeOr(compiler->short_size, 2);
  int long_size = TargetSizeOr(compiler->long_size, 8);
  int long_long_size = TargetSizeOr(compiler->long_long_size, 8);
  int pointer_size = TargetSizeOr(compiler->pointer_size, 8);
  int wchar_size = TargetSizeOr(compiler->wchar_size, 4);
  int float_size = TargetSizeOr(compiler->float_size, 4);
  int double_size = TargetSizeOr(compiler->double_size, 8);
  int long_double_size = TargetSizeOr(compiler->long_double_size, double_size);
  int long_double_format = compiler->long_double_format;

  PreprocessorDefineMacro(p, "__CHAR_BIT__", "8");
  DefineMaxMacro(p, "__SCHAR_MAX__", 1, false, "");
  DefineMaxMacro(p, "__SHRT_MAX__", short_size, false, "");
  DefineMaxMacro(p, "__INT_MAX__", int_size, false, "");
  DefineMaxMacro(p, "__LONG_MAX__", long_size, false, "L");
  DefineMaxMacro(p, "__LONG_LONG_MAX__", long_long_size, false, "LL");
  DefineMaxMacro(p, "__WCHAR_MAX__", wchar_size, false, "");

  const char* size_suffix =
      pointer_size == long_size ? "UL" : (pointer_size == int_size ? "U" : "ULL");
  const char* ptrdiff_suffix =
      pointer_size == int_size ? ""
                               : (pointer_size == long_size ? "L" : "LL");
  DefineMaxMacro(p, "__SIZE_MAX__", pointer_size, true, size_suffix);
  DefineMaxMacro(p, "__PTRDIFF_MAX__", pointer_size, false, ptrdiff_suffix);

  DefineMaxMacro(p, "__INT8_MAX__", 1, false, "");
  DefineMaxMacro(p, "__INT16_MAX__", 2, false, "");
  DefineMaxMacro(p, "__INT32_MAX__", 4, false, "");
  DefineMaxMacro(p, "__INT64_MAX__", 8, false, "LL");
  DefineMaxMacro(p, "__UINT8_MAX__", 1, true, "");
  DefineMaxMacro(p, "__UINT16_MAX__", 2, true, "");
  DefineMaxMacro(p, "__UINT32_MAX__", 4, true, "U");
  DefineMaxMacro(p, "__UINT64_MAX__", 8, true, "ULL");

  DefineSizeofMacro(p, "__SIZEOF_SHORT__", short_size);
  DefineSizeofMacro(p, "__SIZEOF_INT__", int_size);
  DefineSizeofMacro(p, "__SIZEOF_LONG__", long_size);
  DefineSizeofMacro(p, "__SIZEOF_LONG_LONG__", long_long_size);
  if (pointer_size >= 8) {
    DefineSizeofMacro(p, "__SIZEOF_INT128__", 16);
  }
  DefineSizeofMacro(p, "__SIZEOF_POINTER__", pointer_size);
  DefineSizeofMacro(p, "__SIZEOF_FLOAT__", float_size);
  DefineSizeofMacro(p, "__SIZEOF_DOUBLE__", double_size);
  DefineSizeofMacro(p, "__SIZEOF_LONG_DOUBLE__", long_double_size);
  DefineSizeofMacro(p, "__SIZEOF_SIZE_T__", pointer_size);
  DefineSizeofMacro(p, "__SIZEOF_PTRDIFF_T__", pointer_size);
  DefineSizeofMacro(p, "__SIZEOF_WCHAR_T__", wchar_size);

  {
    String fmt = {0};
    StringPrintf(&fmt, "%d", long_double_format);
    PreprocessorDefineMacro(p, "__DAVECC_LDBL_FORMAT__", fmt.value);
    StringDestruct(&fmt);
  }
  PreprocessorDefineMacro(p, "__FLT_MIN__", "1.17549435082228750797e-38F");
  PreprocessorDefineMacro(p, "__DBL_MIN__", "2.22507385850720138309e-308");
  if (long_double_format == kLongDoubleFormatIEEEf128) {
    PreprocessorDefineMacro(p, "__LDBL_MANT_DIG__", "113");
    PreprocessorDefineMacro(p, "__LDBL_DIG__", "33");
    PreprocessorDefineMacro(p, "__LDBL_MIN_EXP__", "(-16381)");
    PreprocessorDefineMacro(p, "__LDBL_MIN_10_EXP__", "(-4931)");
    PreprocessorDefineMacro(p, "__LDBL_MAX_EXP__", "16384");
    PreprocessorDefineMacro(p, "__LDBL_MAX_10_EXP__", "4932");
    PreprocessorDefineMacro(p, "__LDBL_DECIMAL_DIG__", "36");
    PreprocessorDefineMacro(p, "__LDBL_MIN__", "3.36210314311209350626e-4932L");
  } else if (long_double_format == kLongDoubleFormatIntel80) {
    PreprocessorDefineMacro(p, "__LDBL_MANT_DIG__", "64");
    PreprocessorDefineMacro(p, "__LDBL_DIG__", "18");
    PreprocessorDefineMacro(p, "__LDBL_MIN_EXP__", "(-16381)");
    PreprocessorDefineMacro(p, "__LDBL_MIN_10_EXP__", "(-4931)");
    PreprocessorDefineMacro(p, "__LDBL_MAX_EXP__", "16384");
    PreprocessorDefineMacro(p, "__LDBL_MAX_10_EXP__", "4932");
    PreprocessorDefineMacro(p, "__LDBL_DECIMAL_DIG__", "21");
    PreprocessorDefineMacro(p, "__LDBL_MIN__", "3.36210314311209350626e-4932L");
  } else if (long_double_format == kLongDoubleFormatFloat32) {
    PreprocessorDefineMacro(p, "__LDBL_MANT_DIG__", "24");
    PreprocessorDefineMacro(p, "__LDBL_DIG__", "6");
    PreprocessorDefineMacro(p, "__LDBL_MIN_EXP__", "(-125)");
    PreprocessorDefineMacro(p, "__LDBL_MIN_10_EXP__", "(-37)");
    PreprocessorDefineMacro(p, "__LDBL_MAX_EXP__", "128");
    PreprocessorDefineMacro(p, "__LDBL_MAX_10_EXP__", "38");
    PreprocessorDefineMacro(p, "__LDBL_DECIMAL_DIG__", "9");
    PreprocessorDefineMacro(p, "__LDBL_MIN__", "1.17549435082228750797e-38L");
  } else {
    PreprocessorDefineMacro(p, "__LDBL_MANT_DIG__", "53");
    PreprocessorDefineMacro(p, "__LDBL_DIG__", "15");
    PreprocessorDefineMacro(p, "__LDBL_MIN_EXP__", "(-1021)");
    PreprocessorDefineMacro(p, "__LDBL_MIN_10_EXP__", "(-307)");
    PreprocessorDefineMacro(p, "__LDBL_MAX_EXP__", "1024");
    PreprocessorDefineMacro(p, "__LDBL_MAX_10_EXP__", "308");
    PreprocessorDefineMacro(p, "__LDBL_DECIMAL_DIG__", "17");
    PreprocessorDefineMacro(p, "__LDBL_MIN__", "2.22507385850720138309e-308L");
  }

  PreprocessorDefineMacro(p, "__ORDER_LITTLE_ENDIAN__", "1234");
  PreprocessorDefineMacro(p, "__ORDER_BIG_ENDIAN__", "4321");
  PreprocessorDefineMacro(p, "__ORDER_PDP_ENDIAN__", "3412");
  PreprocessorDefineMacro(p, "__BYTE_ORDER__", "__ORDER_LITTLE_ENDIAN__");
  PreprocessorDefineMacro(p, "__FLOAT_WORD_ORDER__", "__ORDER_LITTLE_ENDIAN__");
  // Darwin SDK headers (libkern/OSByteOrder.h) gate on __LITTLE_ENDIAN__ /
  // __BIG_ENDIAN__, not only __BYTE_ORDER__.
  PreprocessorDefineMacro(p, "__LITTLE_ENDIAN__", "1");
}

static void PredefineMacros(Preprocessor* p) {
  // Define the macros defined by the standard.
  PreprocessorDefineMacro(p, "__STDC__", "1");
  PreprocessorDefineMacro(p, "__STDC_HOSTED__", "1");
  // GCC/Clang define this for ISO -std=c* / -std=c++* modes.  CPython and
  // other GNU-aware headers use it to decide whether `typeof` is available.
  if (!CompilerGNUDialect()) {
    PreprocessorDefineMacro(p, "__STRICT_ANSI__", "1");
  }
  if (!CompilerIsCXX()) {
    const char* stdc_version = NULL;
    switch (compiler->language_standard) {
      case kLanguageStandardC99:
        stdc_version = "199901L";
        break;
      case kLanguageStandardC11:
        stdc_version = "201112L";
        break;
      case kLanguageStandardC17:
        stdc_version = "201710L";
        break;
      case kLanguageStandardC23:
        stdc_version = "202311L";
        break;
      default:
        break;
    }
    if (stdc_version != NULL) {
      PreprocessorDefineMacro(p, "__STDC_VERSION__", stdc_version);
    }
    if (CompilerCAtLeast(kLanguageStandardC11)) {
      if (!CompilerTargetSupportsC11Atomics()) {
        PreprocessorDefineMacro(p, "__STDC_NO_ATOMICS__", "1");
      }
      if (!CompilerTargetSupportsThreads()) {
        PreprocessorDefineMacro(p, "__STDC_NO_THREADS__", "1");
      }
    }
    if (CompilerCAtLeast(kLanguageStandardC23)) {
      PreprocessorDefineMacro(p, "__STDC_UTF_8__", "1");
    }
  }
  PreprocessorDefineMacro(p, "__STDC_MB_MIGHT_NEQ_WC__", "1");

  PreprocessorDefineMacro(p, "__DAVECC__", "1");

  // C++ mode advertises its standard via __cplusplus so headers can guard
  // C++-specific constructs (and protect C-only ones such as the `wchar_t`
  // typedef) the same way they do under GCC/Clang.
  if (CompilerIsCXX()) {
    const char* cplusplus = "199711L";  // C++98/03.
    switch (compiler->language_standard) {
      case kLanguageStandardCXX11:
        cplusplus = "201103L";
        break;
      case kLanguageStandardCXX14:
        cplusplus = "201402L";
        break;
      case kLanguageStandardCXX17:
        cplusplus = "201703L";
        break;
      case kLanguageStandardCXX20:
        cplusplus = "202002L";
        break;
      case kLanguageStandardCXX23:
        cplusplus = "202302L";
        break;
      case kLanguageStandardCXX26:
        cplusplus = "202603L";
        break;
      case kLanguageStandardCXX29:
        cplusplus = "202700L";
        break;
      default:
        break;
    }
    PreprocessorDefineMacro(p, "__cplusplus", cplusplus);
    // Alignment guaranteed by the replaceable `operator new(size_t)`.
    // `malloc` is 16-byte aligned except on 6502, where it is 2.
    if (StringEqual(compiler->target_name, "6502") ||
        StringEqual(compiler->target_name, "65c02")) {
      PreprocessorDefineMacro(p, "__STDCPP_DEFAULT_NEW_ALIGNMENT__", "2");
    } else {
      PreprocessorDefineMacro(p, "__STDCPP_DEFAULT_NEW_ALIGNMENT__", "16");
    }

    if (CompilerExceptionsEnabled()) {
      PreprocessorDefineMacro(p, "__cpp_exceptions", "199711L");
      PreprocessorDefineMacro(p, "__EXCEPTIONS", "1");
    }
    if (CompilerCXXAtLeast(kLanguageStandardCXX23)) {
      PreprocessorDefineMacro(p, "__cpp_range_based_for", "202211L");
    } else if (CompilerCXXAtLeast(kLanguageStandardCXX17)) {
      PreprocessorDefineMacro(p, "__cpp_range_based_for", "201603L");
    } else if (CompilerCXXAtLeast(kLanguageStandardCXX11)) {
      PreprocessorDefineMacro(p, "__cpp_range_based_for", "200907L");
    }
    if (CompilerCXXAtLeast(kLanguageStandardCXX17)) {
      PreprocessorDefineMacro(
          p, "__cpp_deduction_guides",
          CompilerCXXAtLeast(kLanguageStandardCXX23) ? "202207L" : "201703L");
      PreprocessorDefineMacro(
          p, "__cpp_structured_bindings",
          CompilerCXXAtLeast(kLanguageStandardCXX26) ? "202411L" : "201606L");
    }
    if (CompilerCXXAtLeast(kLanguageStandardCXX11)) {
      PreprocessorDefineMacro(
          p, "__cpp_static_assert",
          CompilerCXXAtLeast(kLanguageStandardCXX26)
              ? "202306L"
              : (CompilerCXXAtLeast(kLanguageStandardCXX17) ? "201411L"
                                                            : "200410L"));
    }

    // C++20 feature-test macros for language features implemented by DaveCC.
    if (CompilerCXXAtLeast(kLanguageStandardCXX20)) {
      PreprocessorDefineMacro(
          p, "__cpp_concepts",
          CompilerCXXAtLeast(kLanguageStandardCXX29) ? "202606L" : "202002L");
      PreprocessorDefineMacro(
          p, "__cpp_consteval",
          CompilerCXXAtLeast(kLanguageStandardCXX23) ? "202211L" : "201811L");
      PreprocessorDefineMacro(p, "__cpp_constinit", "201907L");
      PreprocessorDefineMacro(p, "__cpp_impl_coroutine", "201902L");
      PreprocessorDefineMacro(p, "__cpp_modules", "201907L");
      PreprocessorDefineMacro(p, "__cpp_char8_t", "201811L");
      PreprocessorDefineMacro(p, "__cpp_impl_three_way_comparison", "201907L");
      PreprocessorDefineMacro(p, "__cpp_using_enum", "201907L");
      PreprocessorDefineMacro(p, "__cpp_conditional_explicit", "201806L");
      PreprocessorDefineMacro(
          p, "__cpp_designated_initializers",
          CompilerCXXAtLeast(kLanguageStandardCXX29) ? "202606L" : "201707L");
      PreprocessorDefineMacro(
          p, "__cpp_constexpr",
          CompilerCXXAtLeast(kLanguageStandardCXX26)
              ? "202406L"
              : (CompilerCXXAtLeast(kLanguageStandardCXX23)
                     ? "202211L" : "202002L"));
      PreprocessorDefineMacro(p, "__cpp_constexpr_dynamic_alloc", "201907L");
    }
    if (CompilerCXXAtLeast(kLanguageStandardCXX23)) {
      PreprocessorDefineMacro(p, "__cpp_auto_cast", "202110L");
      PreprocessorDefineMacro(p, "__cpp_explicit_this_parameter", "202110L");
      PreprocessorDefineMacro(p, "__cpp_if_consteval", "202106L");
      PreprocessorDefineMacro(p, "__cpp_static_call_operator", "202207L");
      PreprocessorDefineMacro(p, "__cpp_multidimensional_subscript",
                              "202211L");
      PreprocessorDefineMacro(p, "__cpp_size_t_suffix", "202011L");
      PreprocessorDefineMacro(p, "__cpp_implicit_move", "202207L");
      PreprocessorDefineMacro(p, "__cpp_named_character_escapes", "202207L");
      PreprocessorDefineMacro(p, "__STDCPP_FLOAT32_T__", "1");
      if (!StringEqual(compiler->target_name, "6502") &&
          !StringEqual(compiler->target_name, "65c02")) {
        PreprocessorDefineMacro(p, "__STDCPP_FLOAT64_T__", "1");
      }
    }
    if (CompilerCXXAtLeast(kLanguageStandardCXX26)) {
      PreprocessorDefineMacro(p, "__cpp_constexpr_exceptions", "202411L");
      PreprocessorDefineMacro(p, "__cpp_contracts", "202606L");
      PreprocessorDefineMacro(p, "__cpp_deleted_function", "202403L");
      PreprocessorDefineMacro(
          p, "__cpp_pp_embed",
          CompilerCXXAtLeast(kLanguageStandardCXX29) ? "202606L" : "202502L");
      PreprocessorDefineMacro(
          p, "__cpp_pack_indexing",
          CompilerCXXAtLeast(kLanguageStandardCXX29) ? "202606L" : "202311L");
      PreprocessorDefineMacro(p, "__cpp_placeholder_variables", "202306L");
      PreprocessorDefineMacro(p, "__cpp_expansion_statements", "202506L");
      PreprocessorDefineMacro(p, "__cpp_impl_reflection", "202603L");
      PreprocessorDefineMacro(p, "__cpp_trivial_union", "202603L");
      PreprocessorDefineMacro(p, "__cpp_variadic_friend", "202403L");
    }
  }
  if (LanguageSupportsEmbed()) {
    PreprocessorDefineMacro(p, "__STDC_EMBED_NOT_FOUND__", "0");
    PreprocessorDefineMacro(p, "__STDC_EMBED_FOUND__", "1");
    PreprocessorDefineMacro(p, "__STDC_EMBED_EMPTY__", "2");
  }

  // Date and time are defined as coming from the 'asctime' function.
  // We are using 'ctime' because it's a wrapper for asctime.  We extract
  // the strings produced by it into the __DATE__ and __TIME__ macros.
  time_t now = time(NULL);
  char* now_string = ctime(&now);
  // now_string is of the form: Thu Nov 24 18:22:48 1986\n\0
  //                            ^   ^   ^  ^        ^
  //                            0   4   8  11       20

  // __DATE__ is a string literal of the form: "Mmm dd yyyy"
  String date_value;
  StringInit(&date_value, "\"");
  StringAppendSegment(&date_value, &now_string[4], 4);  // Including space.
  StringAppendSegment(&date_value, &now_string[8], 3);    // Including space.
  StringAppendSegment(&date_value, &now_string[20], 4);
  StringAppendChar(&date_value, '"');
  PreprocessorDefineMacro(p, "__DATE__", date_value.value);
  StringDestruct(&date_value);

  // __TIME__ is a string literal of the form: "hh:mm:ss"
  // It is the time when the translation unit was translated, not the
  // time when the macro is replaced.  In other words, this does not
  // change during the compilation.
  String time_value;
  StringInit(&time_value, "\"");
  StringAppendSegment(&time_value, &now_string[11], 8);
  StringAppendChar(&time_value, '"');
  PreprocessorDefineMacro(p, "__TIME__", time_value.value);
  StringDestruct(&time_value);

  // Define additional practical macros provided by some compilers and
  // need for include files in the OS.
  // Libraries such as Abseil reject GCC < 7.  DaveCC implements the C++17
  // surface those checks are gating on, so advertise a modern GCC compat level.
  PreprocessorDefineMacro(p, "__GNUC__", "12");
  PreprocessorDefineMacro(p, "__GNUC_MINOR__", "0");
  PreprocessorDefineMacro(p, "__GNUC_PATCHLEVEL__", "0");
  // GCC concatenates this into compiler identification strings, e.g.
  // HotSpot's `"gcc " __VERSION__`.
  PreprocessorDefineMacro(p, "__VERSION__", "\"12.0.0\"");

  // Pretend to be llvm to get compatibility with code in standard header files.
  // Do not define __clang__: that enables protobuf `constinit`, pb_defaults
  // section start/stop symbols, and Prefetch NTTP paths DaveCC does not fully
  // support.  Protobuf's GCC path dynamically initializes descriptor defaults
  // at init_priority 101, before registration at 102.
  PreprocessorDefineMacro(p, "__llvm__", "1");

  // GCC's atomic memory-order constants.  The frontend accepts these values
  // directly for __atomic_* operations on targets that provide atomics.
  PreprocessorDefineMacro(p, "__ATOMIC_RELAXED", "0");
  PreprocessorDefineMacro(p, "__ATOMIC_CONSUME", "1");
  PreprocessorDefineMacro(p, "__ATOMIC_ACQUIRE", "2");
  PreprocessorDefineMacro(p, "__ATOMIC_RELEASE", "3");
  PreprocessorDefineMacro(p, "__ATOMIC_ACQ_REL", "4");
  PreprocessorDefineMacro(p, "__ATOMIC_SEQ_CST", "5");

  // These are defined by GCC and clang and are used in header files.  We need
  // to define them too.
  if (!StringEqual(compiler->target_name, "6502") &&
      !StringEqual(compiler->target_name, "65c02")) {
    PreprocessorDefineMacro(p, "__SIZE_TYPE__", "unsigned long");
    PreprocessorDefineMacro(p, "__PTRDIFF_TYPE__", "unsigned long");
    PreprocessorDefineMacro(p, "__CHAR16_TYPE__", "unsigned short");
    PreprocessorDefineMacro(p, "__CHAR32_TYPE__", "unsigned int");
    PreprocessorDefineMacro(p, "__WCHAR_TYPE__", "int");
    PreprocessorDefineMacro(p, "__WINT_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INTMAX_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINTMAX_TYPE__", "int");
    PreprocessorDefineMacro(p, "__SIG_ATOMIC_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT8_TYPE__", "char");
    PreprocessorDefineMacro(p, "__INT16_TYPE__", "short");
    PreprocessorDefineMacro(p, "__INT32_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT64_TYPE__", "long long");
    PreprocessorDefineMacro(p, "__UINT8_TYPE__", "unsigned char");
    PreprocessorDefineMacro(p, "__UINT16_TYPE__", "unsigned short");
    PreprocessorDefineMacro(p, "__UINT32_TYPE__", "unsigned int");
    PreprocessorDefineMacro(p, "__UINT64_TYPE__", "unsigned long long");
    PreprocessorDefineMacro(p, "__INT_LEAST8_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_LEAST16_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_LEAST32_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_LEAST64_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST8_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST16_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST32_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST64_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_FAST8_TYPE__", "char");
    PreprocessorDefineMacro(p, "__INT_FAST16_TYPE__", "short");
    PreprocessorDefineMacro(p, "__INT_FAST32_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_FAST64_TYPE__", "long");
    PreprocessorDefineMacro(p, "__UINT_FAST8_TYPE__", "char");
    PreprocessorDefineMacro(p, "__UINT_FAST16_TYPE__", "short");
    PreprocessorDefineMacro(p, "__UINT_FAST32_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_FAST64_TYPE__", "long");
  } else {
    PreprocessorDefineMacro(p, "__SIZE_TYPE__", "unsigned int");
    PreprocessorDefineMacro(p, "__PTRDIFF_TYPE__", "unsigned int");
    PreprocessorDefineMacro(p, "__CHAR16_TYPE__", "unsigned int");
    PreprocessorDefineMacro(p, "__CHAR32_TYPE__", "unsigned long");
    PreprocessorDefineMacro(p, "__WCHAR_TYPE__", "int");
    PreprocessorDefineMacro(p, "__WINT_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INTMAX_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINTMAX_TYPE__", "int");
    PreprocessorDefineMacro(p, "__SIG_ATOMIC_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT8_TYPE__", "char");
    PreprocessorDefineMacro(p, "__INT16_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT32_TYPE__", "long");
    PreprocessorDefineMacro(p, "__INT64_TYPE__", "long long");
    PreprocessorDefineMacro(p, "__UINT8_TYPE__", "unsigned char");
    PreprocessorDefineMacro(p, "__UINT16_TYPE__", "unsigned int");
    PreprocessorDefineMacro(p, "__UINT32_TYPE__", "unsigned long");
    PreprocessorDefineMacro(p, "__UINT64_TYPE__", "unsigned long long");
    PreprocessorDefineMacro(p, "__INT_LEAST8_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_LEAST16_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_LEAST32_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_LEAST64_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST8_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST16_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST32_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_LEAST64_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_FAST8_TYPE__", "char");
    PreprocessorDefineMacro(p, "__INT_FAST16_TYPE__", "int");
    PreprocessorDefineMacro(p, "__INT_FAST32_TYPE__", "long");
    PreprocessorDefineMacro(p, "__INT_FAST64_TYPE__", "long long");
    PreprocessorDefineMacro(p, "__UINT_FAST8_TYPE__", "char");
    PreprocessorDefineMacro(p, "__UINT_FAST16_TYPE__", "int");
    PreprocessorDefineMacro(p, "__UINT_FAST32_TYPE__", "long");
    PreprocessorDefineMacro(p, "__UINT_FAST64_TYPE__", "long long");
  }
  int pointer_size = TargetSizeOr(compiler->pointer_size, 8);
  PreprocessorDefineMacro(
      p, "__INTPTR_TYPE__",
      TargetIntegerTypeForSize(pointer_size, /*is_unsigned=*/false));
  PreprocessorDefineMacro(
      p, "__UINTPTR_TYPE__",
      TargetIntegerTypeForSize(pointer_size, /*is_unsigned=*/true));

  PredefineGCCTypeLimitMacros(p);

  // GNU no-op used to mark extension constructs; expand to nothing.
  PreprocessorDefineMacro(p, "__extension__", "");
  // ELF user labels have no prefix.  Assembly ports such as libffi
  // concatenate this onto symbol names.
  PreprocessorDefineMacro(p, "__USER_LABEL_PREFIX__", "");
  if (CompilerIsCXX()) {
    PreprocessorDefineMacro(p, "__null", "0");
  }
}

static bool InterpreterTargetUsesLinuxUserspace(String* name) {
  return StringEqual(name, "x86_64") || StringEqual(name, "x86") ||
         StringEqual(name, "aarch64") || StringEqual(name, "arm") ||
         StringEqual(name, "riscv") || StringEqual(name, "riscv32") ||
         StringEqual(name, "esp32") || StringEqual(name, "pcode") ||
         StringEqual(name, "bpf");
}

static void DefineLinuxUserspaceMacros(Preprocessor* p) {
  PreprocessorDefineMacro(p, "__linux__", "1");
  PreprocessorDefineMacro(p, "__linux", "1");
  PreprocessorDefineMacro(p, "__unix__", "1");
  PreprocessorDefineMacro(p, "__unix", "1");
  PreprocessorDefineMacro(p, "__ELF__", "1");
}

void PreprocessorDefineArchitectureMacros(Preprocessor* p) {
  // Architecture macros.
  if (StringEqual(compiler->target_name, "x86_64")) {
    PreprocessorDefineMacro(p, "__x86_64__", "1");
    PreprocessorDefineMacro(p, "__SSE__", "1");
    PreprocessorDefineMacro(p, "__SSE2__", "1");
    PreprocessorDefineMacro(p, "__SSE_MATH__", "1");
    PreprocessorDefineMacro(p, "__SSE2_MATH__", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "64");
    PreprocessorDefineMacro(p, "__LP64__", "1");
    PreprocessorDefineMacro(p, "_LP64", "1");
  } else if (StringEqual(compiler->target_name, "x86") ||
             StringEqual(compiler->target_name, "i386") ||
             StringEqual(compiler->target_name, "i486") ||
             StringEqual(compiler->target_name, "i586") ||
             StringEqual(compiler->target_name, "i686") ||
             StringEqual(compiler->target_name, "x86-32")) {
    PreprocessorDefineMacro(p, "__i386__", "1");
    PreprocessorDefineMacro(p, "i386", "1");
    PreprocessorDefineMacro(p, "__SSE__", "1");
    PreprocessorDefineMacro(p, "__SSE2__", "1");
    PreprocessorDefineMacro(p, "__SSE_MATH__", "1");
    PreprocessorDefineMacro(p, "__SSE2_MATH__", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "32");
    PreprocessorDefineMacro(p, "__ILP32__", "1");
    PreprocessorDefineMacro(p, "_ILP32", "1");
  } else if (StringEqual(compiler->target_name, "aarch64")) {
    PreprocessorDefineMacro(p, "__aarch64__", "1");
    PreprocessorDefineMacro(p, "__arm64__", "1");
    PreprocessorDefineMacro(p, "__ARM_ARCH", "8");
    PreprocessorDefineMacro(p, "__ARM_64BIT_STATE", "1");
    PreprocessorDefineMacro(p, "__ARM_NEON", "1");
    PreprocessorDefineMacro(p, "__ARM_NEON__", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "64");
    PreprocessorDefineMacro(p, "__LP64__", "1");
    PreprocessorDefineMacro(p, "_LP64", "1");
  } else if (StringEqual(compiler->target_name, "arm") ||
             StringEqual(compiler->target_name, "armv7") ||
             StringEqual(compiler->target_name, "armv7-a") ||
             StringEqual(compiler->target_name, "arm32")) {
    PreprocessorDefineMacro(p, "__arm__", "1");
    PreprocessorDefineMacro(p, "__ARM_ARCH_7A__", "1");
    PreprocessorDefineMacro(p, "__ARM_32BIT_STATE", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "32");
    PreprocessorDefineMacro(p, "__ILP32__", "1");
    PreprocessorDefineMacro(p, "_ILP32", "1");
  } else if (StringEqual(compiler->target_name, "p-code") ||
             StringEqual(compiler->target_name, "pcode")) {
    PreprocessorDefineMacro(p, "__p_code__", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "64");
    PreprocessorDefineMacro(p, "__LP64__", "1");
    PreprocessorDefineMacro(p, "_LP64", "1");
    PreprocessorDefineMacro(p, "__DAVECC_LEGACY_RTTI__", "1");
  } else if (StringEqual(compiler->target_name, "risc-v") ||
             StringEqual(compiler->target_name, "riscv")) {
    PreprocessorDefineMacro(p, "__risc_v__", "1");
    PreprocessorDefineMacro(p, "__riscv", "1");
    PreprocessorDefineMacro(p, "__riscv_xlen", "64");
    PreprocessorDefineMacro(p, "__WORDSIZE", "64");
    PreprocessorDefineMacro(p, "__LP64__", "1");
    PreprocessorDefineMacro(p, "_LP64", "1");
  } else if (StringEqual(compiler->target_name, "risc-v32") ||
             StringEqual(compiler->target_name, "riscv32")) {
    PreprocessorDefineMacro(p, "__risc_v__", "1");
    PreprocessorDefineMacro(p, "__riscv", "1");
    PreprocessorDefineMacro(p, "__riscv_xlen", "32");
    PreprocessorDefineMacro(p, "__WORDSIZE", "32");
    PreprocessorDefineMacro(p, "__ILP32__", "1");
    PreprocessorDefineMacro(p, "_ILP32", "1");
  } else if (StringEqual(compiler->target_name, "esp32") ||
             StringEqual(compiler->target_name, "xtensa-esp32")) {
    PreprocessorDefineMacro(p, "__XTENSA__", "1");
    PreprocessorDefineMacro(p, "__xtensa__", "1");
    PreprocessorDefineMacro(p, "ESP32", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "32");
    PreprocessorDefineMacro(p, "__ILP32__", "1");
    PreprocessorDefineMacro(p, "_ILP32", "1");
  } else if (StringEqual(compiler->target_name, "wasm32") ||
             StringEqual(compiler->target_name, "wasm")) {
    PreprocessorDefineMacro(p, "__wasm__", "1");
    PreprocessorDefineMacro(p, "__wasm32__", "1");
    PreprocessorDefineMacro(p, "__wasm_simd128__", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "32");
    PreprocessorDefineMacro(p, "__ILP32__", "1");
    PreprocessorDefineMacro(p, "_ILP32", "1");
  } else if (StringEqual(compiler->target_name, "6502")) {
    PreprocessorDefineMacro(p, "__6502__", "1");
    PreprocessorDefineMacro(p, "__DAVECC_LEGACY_RTTI__", "1");
  } else if (StringEqual(compiler->target_name, "65c02")) {
    PreprocessorDefineMacro(p, "__W65C02__", "1");
    PreprocessorDefineMacro(p, "__65c02__", "1");
    PreprocessorDefineMacro(p, "__6502__", "1");
    PreprocessorDefineMacro(p, "__DAVECC_LEGACY_RTTI__", "1");
  } else if (StringEqual(compiler->target_name, "bpf") ||
             StringEqual(compiler->target_name, "bpfel") ||
             StringEqual(compiler->target_name, "ebpf")) {
    PreprocessorDefineMacro(p, "__bpf__", "1");
    PreprocessorDefineMacro(p, "__BPF__", "1");
    PreprocessorDefineMacro(p, "__WORDSIZE", "64");
    PreprocessorDefineMacro(p, "__LP64__", "1");
    PreprocessorDefineMacro(p, "_LP64", "1");
  }

  if (CompilerTargetTripleIsLinux(&compiler->target_triple)) {
    DefineLinuxUserspaceMacros(p);
    PreprocessorDefineMacro(p, "__DAVECC_NATIVE_LINUX__", "1");
  } else if (CompilerTargetTripleIsDarwin(&compiler->target_triple) ||
             compiler->native_object) {
    PreprocessorDefineMacro(p, "__APPLE__", "1");
    PreprocessorDefineMacro(p, "__APPLE_CC__", "6000");
    PreprocessorDefineMacro(p, "__APPLE_CPP__", "1");
    PreprocessorDefineMacro(p, "__MACH__", "1");
    PreprocessorDefineMacro(p, "__unix__", "1");
    PreprocessorDefineMacro(p, "__unix", "1");
    PreprocessorDefineMacro(p, "__DAVECC_NATIVE_DARWIN__", "1");
  } else if (CompilerTargetTripleIsBBC(&compiler->target_triple)) {
    PreprocessorDefineMacro(p, "__DAVECC_BBC__", "1");
    PreprocessorDefineMacro(p, "__DAVECC_PAGED_LIBC__", "1");
  } else if (CompilerTargetTripleIsDaveOS(&compiler->target_triple)) {
    // Real aarch64 kernel ABI: Dave guest syscall numbers over svc #0.
    DefineLinuxUserspaceMacros(p);
    PreprocessorDefineMacro(p, "__DAVECC_DAVEOS__", "1");
  } else {
    PreprocessorDefineMacro(p, "__DAVECC_INTERPRETER_ABI__", "1");
    // ELF interpreter guests are a Linux userspace on the DaveCC syscall ABI.
    // Native Linux syscall numbers stay behind __DAVECC_NATIVE_LINUX__.
    if (InterpreterTargetUsesLinuxUserspace(compiler->target_name)) {
      DefineLinuxUserspaceMacros(p);
    }
  }
}

// Compare two owned path strings stored in the pragma-once set.  The set passes
// the address of each element, so both arguments are char**.
static int ComparePragmaOncePath(const void* a, const void* b) {
  return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static size_t HashIncludePath(const char* path) {
  uint64_t hash = 14695981039346656037ull;
  for (const unsigned char* c = (const unsigned char*)path; *c != '\0'; c++) {
    hash = (hash ^ *c) * 1099511628211ull;
  }
  return (size_t)(hash ^ (hash >> 32));
}

// Either no file exists at `path`, or all of the file there is guarded by
// `guard`.
typedef struct IncludePathFact {
  char* path;
  char* guard;  // NULL when there is no file.
} IncludePathFact;

static IncludePathFact* FindIncludePathFact(Preprocessor* p, const char* path) {
  if (p->include_path_fact_count == 0) {
    return NULL;
  }
  size_t mask = p->include_path_fact_capacity - 1;
  for (size_t i = HashIncludePath(path) & mask;
       p->include_path_facts[i].path != NULL; i = (i + 1) & mask) {
    if (strcmp(p->include_path_facts[i].path, path) == 0) {
      return &p->include_path_facts[i];
    }
  }
  return NULL;
}

// Records a fact about a path with none yet.  Takes ownership of `guard`.
static void AddIncludePathFact(Preprocessor* p, const char* path, char* guard) {
  // Stay at most half full so probe sequences remain short.
  if ((p->include_path_fact_count + 1) * 2 > p->include_path_fact_capacity) {
    size_t capacity = p->include_path_fact_capacity == 0
                          ? 256
                          : p->include_path_fact_capacity * 2;
    IncludePathFact* facts = calloc(capacity, sizeof(*facts));
    if (facts == NULL) {
      free(guard);
      return;
    }
    for (size_t i = 0; i < p->include_path_fact_capacity; i++) {
      IncludePathFact* existing = &p->include_path_facts[i];
      if (existing->path == NULL) {
        continue;
      }
      size_t j = HashIncludePath(existing->path) & (capacity - 1);
      while (facts[j].path != NULL) {
        j = (j + 1) & (capacity - 1);
      }
      facts[j] = *existing;
    }
    free(p->include_path_facts);
    p->include_path_facts = facts;
    p->include_path_fact_capacity = capacity;
  }
  char* copy = strdup(path);
  if (copy == NULL) {
    free(guard);
    return;
  }
  size_t mask = p->include_path_fact_capacity - 1;
  size_t i = HashIncludePath(path) & mask;
  while (p->include_path_facts[i].path != NULL) {
    i = (i + 1) & mask;
  }
  p->include_path_facts[i].path = copy;
  p->include_path_facts[i].guard = guard;
  p->include_path_fact_count++;
}

static void ClearIncludePathFacts(Preprocessor* p) {
  for (size_t i = 0; i < p->include_path_fact_capacity; i++) {
    free(p->include_path_facts[i].path);
    free(p->include_path_facts[i].guard);
  }
  free(p->include_path_facts);
  p->include_path_facts = NULL;
  p->include_path_fact_capacity = 0;
  p->include_path_fact_count = 0;
}

void PreprocessorInit(Preprocessor* p) {
  HashTableInit(&p->macros, "macros", MACROS_TABLE_SIZE, HashMacro,
                InsertMacroInHashTable, FindMacroInHashTable);
  VectorInit(&p->if_stack);
  p->include_path_facts = NULL;
  p->include_path_fact_capacity = 0;
  p->include_path_fact_count = 0;
  p->lex = NULL;
  VectorInit(&p->user_include_paths);
  VectorInit(&p->system_include_paths);
  VectorInit(&p->macro_stack);
  SetInit(&p->pragma_once_files, ComparePragmaOncePath);
  p->is_compiled_in = true;
  p->directive_produced_output = false;
  p->module_leading_group_has_other_content = false;
  p->module_file_started = false;
  p->counter = 0;

#ifndef DAVECC_SYSROOT_HDRS
#error "Please define DAVECC_SYSROOT_HDRS to tell the compiler where the headers are"
#else
#define xstr(s) str(s)
#define str(s) #s
  PreprocessorAddSystemIncludePath(p, xstr(DAVECC_SYSROOT_HDRS));
#undef str
#undef xstr
#endif
  PredefineMacros(p);
}

void PreprocessorPrintStats(Preprocessor* p, FILE* fp) {
  HashTablePrintStats(&p->macros, fp);
}

void PreprocessorFinishInit(Preprocessor* p, struct Lex* lex) { p->lex = lex; }

void PreprocessorDestruct(Preprocessor* p) {
  VectorDestruct(&p->if_stack);

  // Delete all user paths.
  for (size_t i = 0; i < p->user_include_paths.length; i++) {
    StringDelete((String*)p->user_include_paths.value.p[i]);
  }
  VectorDestruct(&p->user_include_paths);

  // Delete all system paths.
  for (size_t i = 0; i < p->system_include_paths.length; i++) {
    StringDelete((String*)p->system_include_paths.value.p[i]);
  }
  VectorDestruct(&p->system_include_paths);

  // Delete every macro and then the macro table itself.  Unlike
  // PreprocessorReset this must not re-predefine the standard macros (that would
  // repopulate the table we are tearing down).
  HashTableTraverse(&p->macros, DeleteMacroTree, NULL);
  HashTableDestruct(&p->macros);

  for (size_t i = 0; i < p->macro_stack.length; i++) {
    Macro* saved = p->macro_stack.value.p[i];
    MacroDestruct(saved);
    free(saved);
  }
  VectorDestruct(&p->macro_stack);

  SetDestructWithContents(&p->pragma_once_files, free, false);
  ClearIncludePathFacts(p);
}

static void PreprocessorResetMacros(Preprocessor* p, bool clear_pragma_once) {
  HashTableTraverse(&p->macros, DeleteMacroTree, NULL);
  HashTableClear(&p->macros);
  for (size_t i = 0; i < p->macro_stack.length; i++) {
    Macro* saved = p->macro_stack.value.p[i];
    MacroDestruct(saved);
    free(saved);
  }
  VectorClear(&p->macro_stack);
  if (clear_pragma_once) {
    SetClearWithContents(&p->pragma_once_files, free, false);
  }
  p->directive_produced_output = false;
  p->module_leading_group_has_other_content = false;
  p->module_file_started = false;
  PredefineMacros(p);
}

void PreprocessorReset(Preprocessor* p) {
  PreprocessorResetMacros(p, true);
  VectorClear(&p->if_stack);
  ClearIncludePathFacts(p);
  p->is_compiled_in = true;
  p->counter = 0;
}

// True when `paths` already names the directory `path`, however spelled.  A
// second spelling (`libc/include` and the driver's absolute default) would make
// #include_next find the same header again instead of the next directory.
static bool IncludePathListContains(Vector* paths, const char* path) {
  char wanted[PATH_MAX];
  bool have_wanted = realpath(path, wanted) != NULL;
  for (size_t i = 0; i < paths->length; i++) {
    String* existing = paths->value.p[i];
    if (StringEqual(existing, path)) {
      return true;
    }
    char resolved[PATH_MAX];
    if (have_wanted && realpath(existing->value, resolved) != NULL &&
        strcmp(resolved, wanted) == 0) {
      return true;
    }
  }
  return false;
}

// Header dependencies of the translation unit being compiled (see
// PreprocessorRecordIncludeDependency).  Each entry is a malloc'd
// IncludeDependency.
typedef struct {
  char* path;
  bool system;
} IncludeDependency;

static Vector g_include_dependencies = {0};

void PreprocessorResetIncludeDependencies(void) {
  for (size_t i = 0; i < g_include_dependencies.length; i++) {
    IncludeDependency* dep = g_include_dependencies.value.p[i];
    free(dep->path);
    free(dep);
  }
  VectorDestruct(&g_include_dependencies);
  VectorInit(&g_include_dependencies);
}

void PreprocessorRecordIncludeDependency(const char* path, bool system) {
  for (size_t i = 0; i < g_include_dependencies.length; i++) {
    IncludeDependency* dep = g_include_dependencies.value.p[i];
    if (strcmp(dep->path, path) == 0) {
      return;
    }
  }
  IncludeDependency* dep = malloc(sizeof(IncludeDependency));
  if (dep == NULL) {
    return;
  }
  size_t n = strlen(path);
  dep->path = malloc(n + 1);
  if (dep->path == NULL) {
    free(dep);
    return;
  }
  memcpy(dep->path, path, n + 1);
  dep->system = system;
  VectorAppend(&g_include_dependencies, dep);
}

const Vector* PreprocessorIncludeDependencies(void) {
  return &g_include_dependencies;
}

const char* PreprocessorIncludeDependencyPath(size_t index) {
  if (index >= g_include_dependencies.length) {
    return NULL;
  }
  IncludeDependency* dep = g_include_dependencies.value.p[index];
  return dep->path;
}

bool PreprocessorIncludeDependencyIsSystem(size_t index) {
  if (index >= g_include_dependencies.length) {
    return false;
  }
  IncludeDependency* dep = g_include_dependencies.value.p[index];
  return dep->system;
}

void PreprocessorAddUserIncludePath(Preprocessor* p, const char* path) {
  if (IncludePathListContains(&p->user_include_paths, path)) {
    return;
  }
  VectorAppend(&p->user_include_paths, NewString(path));
}

void PreprocessorAddSystemIncludePath(Preprocessor* p, const char* path) {
  if (IncludePathListContains(&p->system_include_paths, path)) {
    return;
  }
  VectorAppend(&p->system_include_paths, NewString(path));
}

void PreprocessorInsertSystemIncludePath(Preprocessor* p, int index,
                                         const char* path) {
  if (IncludePathListContains(&p->system_include_paths, path)) {
    return;
  }
  if (index >= (int)p->system_include_paths.length) {
    VectorAppend(&p->system_include_paths, NewString(path));
  } else {
    VectorInsertBefore(&p->system_include_paths, index, NewString(path));
  }
}

void PreprocessorClearSystemIncludePaths(Preprocessor* p) {
  VectorDestructWithContents(&p->system_include_paths,
                             (VectorElementDestructor)StringDelete,
                             /*free_element=*/false);
  VectorInit(&p->system_include_paths);
}

static void CopyMacro(BinaryTreeNode* node, int depth, void* data) {
  HashTable* to_table = data;
  Macro* macro = (Macro*)node;
  Vector args;
  VectorInit(&args);
  for (size_t i = 0; i < macro->args.length; i++) {
    String* a = macro->args.value.p[i];
    VectorAppend(&args, NewString(a->value));
  }
  // NewMacro copies the args (the element pointers) and the replacement text
  // into the new macro, so the temporary vector and string are freed here.
  // The arg element strings are now owned by the new macro's args vector.
  String* replacement = NewString(macro->replacement_text.value);
  Macro* existing = HashTableSearch(to_table, macro->name.value);
  if (existing != NULL) {
    if (!macro->is_function_like && !existing->is_function_like) {
      StringSetString(&existing->replacement_text, replacement);
      existing->undefined = macro->undefined;
      existing->enabled = macro->enabled;
    }
    VectorDestructWithContents(&args, (VectorElementDestructor)StringDestruct,
                               true);
    StringDelete(replacement);
    return;
  }
  Macro* copy = NewMacro(macro->name.value,
                  macro->is_function_like, macro->varargs, &args,
                  replacement,
                  macro->location);
  copy->replacement_location = macro->replacement_location;
  StringSetString(&copy->va_args_name, (String*)&macro->va_args_name);
  HashTableInsert(to_table, copy);
  VectorDestruct(&args);
  StringDelete(replacement);
}

static void CopyMacroTree(void* m, void* data) {
  BinaryTreeTraverse(m, CopyMacro, data);
}

void PreprocessorCopyMacros(Preprocessor* to, Preprocessor* from) {
  HashTableTraverse(&from->macros, CopyMacroTree, &to->macros);
}

void PreprocessorCopyOptions(Preprocessor* to, Preprocessor* from) {
  for (size_t i = 0; i < from->system_include_paths.length; i++) {
    String* path = from->system_include_paths.value.p[i];
    VectorAppend(&to->system_include_paths, NewString(path->value));
  }
  for (size_t i = 0; i < from->user_include_paths.length; i++) {
    String* path = from->user_include_paths.value.p[i];
    VectorAppend(&to->user_include_paths, NewString(path->value));
  }
  PreprocessorCopyMacros(to, from);
}

void PreprocessorDefineMacro(Preprocessor* p, const char* macro_name,
                             const char* value) {
  String raw_value;
  StringInitImmutable(&raw_value, value);
  String tokens;
  Tokenize(p, &raw_value, &tokens, 0, true,
           p->lex == NULL ? false : p->lex->assembler_mode, false);

  Macro* macro = HashTableSearch(&p->macros, (char*)macro_name);
  if (macro != NULL) {
    // Macro exists, replace the value with that given.
    StringSetString(&macro->replacement_text, &tokens);
    macro->undefined = false;
    return;
  }
  // NewMacro copies the args into its own vector, so a temporary empty one is
  // enough here (this macro is not function-like).
  Vector args;
  VectorInit(&args);
  macro = NewMacro(macro_name, false, false, &args, &tokens,
                   SOURCE_LOCATION_COMMAND_LINE);
  VectorDestruct(&args);
  HashTableInsert(&p->macros, macro);
  StringDestruct(&tokens);
}

void PreprocessorUndefineMacro(Preprocessor* p, String* macro_name) {
  Macro* macro = HashTableSearch(&p->macros, macro_name->value);
   if (macro != NULL) {
     macro->undefined = true;
   }
}

static bool MacroDefinitionsEqual(const Macro* left, const Macro* right) {
  if (left->is_function_like != right->is_function_like ||
      left->varargs != right->varargs ||
      !StringEqualString((String*)&left->va_args_name,
                         (String*)&right->va_args_name) ||
      left->args.length != right->args.length ||
      !StringEqualString((String*)&left->replacement_text,
                         (String*)&right->replacement_text)) {
    return false;
  }
  for (size_t i = 0; i < left->args.length; i++) {
    String* left_arg = (String*)VectorGet((Vector*)&left->args, i);
    String* right_arg = (String*)VectorGet((Vector*)&right->args, i);
    if (!StringEqualString(left_arg, right_arg)) {
      return false;
    }
  }
  return true;
}

typedef struct {
  Vector* macros;
} HeaderUnitMacroCollector;

static void CollectHeaderUnitMacroNode(BinaryTreeNode* node, int depth,
                                       void* data) {
  (void)depth;
  Macro* macro = (Macro*)node;
  HeaderUnitMacroCollector* collector = (HeaderUnitMacroCollector*)data;
  if (!macro->undefined &&
      macro->location != SOURCE_LOCATION_COMMAND_LINE &&
      macro->location != SOURCE_LOCATION_MISSING) {
    VectorAppend(collector->macros, macro);
  }
}

static void CollectHeaderUnitMacroBucket(void* entry, void* data) {
  BinaryTreeTraverse((BinaryTree*)entry, CollectHeaderUnitMacroNode, data);
}

void PreprocessorCollectHeaderUnitMacros(Preprocessor* p, Vector* out) {
  HeaderUnitMacroCollector collector = {.macros = out};
  HashTableTraverse(&p->macros, CollectHeaderUnitMacroBucket, &collector);
}

bool PreprocessorCanImportMacro(Preprocessor* p, const Macro* macro) {
  Macro* existing = HashTableSearch(&p->macros, macro->name.value);
  return existing == NULL || existing->undefined ||
         MacroDefinitionsEqual(existing, macro);
}

bool PreprocessorImportMacro(Preprocessor* p, const Macro* macro,
                             bool* inserted) {
  if (inserted != NULL) {
    *inserted = false;
  }
  Macro* existing = HashTableSearch(&p->macros, macro->name.value);
  if (existing != NULL && !existing->undefined) {
    return MacroDefinitionsEqual(existing, macro);
  }
  if (existing != NULL) {
    existing->undefined = false;
    existing->is_function_like = macro->is_function_like;
    existing->varargs = macro->varargs;
    StringSetString(&existing->va_args_name, (String*)&macro->va_args_name);
    StringSetString(&existing->replacement_text,
                    (String*)&macro->replacement_text);
    VectorDestructWithContents(&existing->args,
                               (VectorElementDestructor)StringDelete,
                               /*free_element=*/false);
    VectorInit(&existing->args);
    for (size_t i = 0; i < macro->args.length; i++) {
      String* arg = (String*)VectorGet((Vector*)&macro->args, i);
      VectorAppend(&existing->args, NewString(arg->value));
    }
  } else {
    Vector args;
    VectorInit(&args);
    for (size_t i = 0; i < macro->args.length; i++) {
      String* arg = (String*)VectorGet((Vector*)&macro->args, i);
      VectorAppend(&args, NewString(arg->value));
    }
    Macro* copy =
        NewMacro(macro->name.value, macro->is_function_like, macro->varargs,
                 &args, (String*)&macro->replacement_text, macro->location);
    StringSetString(&copy->va_args_name, (String*)&macro->va_args_name);
    // `copy` owns the argument strings; only the temporary vector backing
    // remains here.
    VectorDestruct(&args);
    HashTableInsert(&p->macros, copy);
  }
  if (inserted != NULL) {
    *inserted = true;
  }
  return true;
}

static SourceLocation PreprocessorDiagnosticLocation(
    Preprocessor* preprocessor) {
  Lex* lex = preprocessor->lex;
  size_t end = lex->pos;
  if (end > lex->line.length) {
    end = lex->line.length;
  }
  size_t start = end > 0 ? end - 1 : 0;
  return NewSourceLocation(lex->source, lex->source->lineno, start, end);
}

void PreprocessorError(Preprocessor* preprocessor, const char* error, ...) {
  va_list ap;
  va_start(ap, error);
  VReportErrorAtLocation(PreprocessorDiagnosticLocation(preprocessor), error,
                         ap);
  va_end(ap);
}

void VPreprocessorError(Preprocessor* preprocessor, const char* error,
                        va_list ap) {
  VReportErrorAtLocation(PreprocessorDiagnosticLocation(preprocessor), error,
                         ap);
}

void PreprocessorWarning(Preprocessor* preprocessor, const char* warn,
                         const char* error, ...) {
  va_list ap;
  va_start(ap, error);
  VReportWarningAtLocation(PreprocessorDiagnosticLocation(preprocessor), warn,
                           error, ap);
  va_end(ap);
}

void VPreprocessorWarning(Preprocessor* preprocessor, const char* warn,
                          const char* error, va_list ap) {
  VReportWarningAtLocation(PreprocessorDiagnosticLocation(preprocessor), warn,
                           error, ap);
}


//
// Tokenizer and detokenizer.
//


// Preprocessing tokens.  Those marked with (*) have encoded
// length and value.
#define PPTOK(x) kPreprocessingToken_##x

typedef enum {
  PPTOK(identifier) = 1,      // Any identifier (*)
  PPTOK(other_char),          // Single character.
  PPTOK(other_string),        // Multiple characters (*)
  PPTOK(number),              // Number (int or fp) (*)
  PPTOK(defined),             // "defined(macro)" (*)
  PPTOK(literal),             // String literal. (*)
  PPTOK(wide_literal),        // Wide string literal (*)
  PPTOK(char_literal),        // Char literal (*)
  PPTOK(wide_char_literal),   // Wide char literal (*)
  PPTOK(hash),                // Single #.
  PPTOK(hashhash),            // ## (token concatenation).
  PPTOK(placemarker),         // Special
  PPTOK(openparen),           // (
  PPTOK(closeparen),          // )
  PPTOK(comma),               // ,
  PPTOK(comment),             // comment (*)
  PPTOK(space),               // single space char
  PPTOK(system_header),       // system header name
  PPTOK(end),                 // Not present in token stream.
} PreprocessingToken;

// This provides the ability to iterate over the preprocessing tokens
// in a token sequence.
//
typedef struct {
  Preprocessor* p;    // Preprocessor.
  String* input;      // String this iterates through.
  size_t prev;        // Index of start of previous token.
  size_t curr;        // Index of start of current token.
  size_t next;        // Index of start of next token.
} TokenIterator;

static void SkipSpaceTokens(TokenIterator* t);

// Encode the integer length into the string in LEB128.
// Since we are putting the output in a string, a value of zero is
// problematic since it will interfere with the string copy operations.
static void EncodeLength(String* output, size_t v) {
  v += 1;         // Don't encode 0 as zero (interferes with string end).
  for (;;) {
    if ((v & ~0x7fLL) == 0) {
      StringAppendChar(output, (char)(v & 0x7f));
      return;
    }
    StringAppendChar(output, (char)(v & 0x7f) | 0x80);
    v >>= 7;
  }
}

// Decode length of a token and return position after last byte.
static size_t DecodeLength(String* input, size_t pos, size_t* length) {
  int bits = 0;
  size_t result = 0;
  for (;;) {
    char b = input->value[pos++];
    result |= (b & 0x7f) << bits;
    if ((b & 0x80) == 0) {
      *length = result - 1;
      return pos;
    }
    bits += 7;
  }
}

// Given a TokenIterator, use the current token to find the next
// token and return its index.  Skips space tokens.
static size_t FindNextTokenIndex(TokenIterator* t) {
  size_t length = 0;
  size_t curr = t->curr;
  if (curr >= t->input->length) {
    return curr;
  }
  PreprocessingToken tok = (PreprocessingToken)t->input->value[curr];
  switch (tok) {
    case PPTOK(identifier):
    case PPTOK(other_string):
    case PPTOK(number):
    case PPTOK(defined):
    case PPTOK(literal):
    case PPTOK(wide_literal):
    case PPTOK(char_literal):
    case PPTOK(wide_char_literal):
    case PPTOK(system_header): {
    case PPTOK(comment):
      curr = DecodeLength(t->input, curr+1, &length);
      break;
    }
    case PPTOK(other_char):
      length = 2;
      break;
    case PPTOK(hash):
    case PPTOK(hashhash):
    case PPTOK(placemarker):
    case PPTOK(openparen):
    case PPTOK(closeparen):
    case PPTOK(comma):
    case PPTOK(space):
      length = 1;
      break;
    case PPTOK(end):
      break;
  }
  return curr + length;
}

static void TokenIteratorInit(TokenIterator* t, Preprocessor* p, String* input) {
  t->p = p;
  t->input = input;
  t->prev = 0;
  t->curr = 0;
  t->next = FindNextTokenIndex(t);
}

static PreprocessingToken CurrentToken(TokenIterator* t) {
  if (t->curr >= t->input->length) {
    return PPTOK(end);
  }
  return (PreprocessingToken)t->input->value[t->curr];
}

static PreprocessingToken PrevToken(TokenIterator* t) {
  if (t->prev >= t->input->length) {
    return PPTOK(end);
  }
  return (PreprocessingToken)t->input->value[t->prev];
}

static PreprocessingToken NextToken(TokenIterator* t) {
  if (t->next >= t->input->length) {
    return PPTOK(end);
  }
  return (PreprocessingToken)t->input->value[t->next];
}

static void AppendCurrentToken(TokenIterator* t, String* output) {
  size_t tok_len = t->next - t->curr;
  StringAppendSegment(output, &t->input->value[t->curr], tok_len);
}

static void AppendTokenSpelling(String* tokens,
                                size_t index,
                                String* output) {
  switch ((PreprocessingToken)tokens->value[index]) {
    case PPTOK(identifier):
    case PPTOK(other_string):
    case PPTOK(number):
    case PPTOK(defined):
    case PPTOK(comment):
    case PPTOK(literal):
    case PPTOK(wide_literal):
    case PPTOK(char_literal):
    case PPTOK(system_header):
    case PPTOK(wide_char_literal): {
      size_t length = 0;
      index = DecodeLength(tokens, index+1, &length);
      StringAppendSegment(output, &tokens->value[index], length);
      break;
    }
      
    case PPTOK(other_char):
      StringAppendChar(output, tokens->value[index+1]);
      break;
      
    case PPTOK(hash):
      StringAppendChar(output, '#');
      break;
    case PPTOK(hashhash):
      StringAppend(output, "##");
      break;
    case PPTOK(placemarker):
      break;
    case PPTOK(openparen):
      StringAppendChar(output, '(');
      break;
    case PPTOK(closeparen):
      StringAppendChar(output, ')');
      break;
    case PPTOK(comma):
      StringAppendChar(output, ',');
      break;
    case PPTOK(space):
      StringAppendChar(output, ' ');
      break;
    case PPTOK(end):
      break;
  }
}

// Append the spelling of the current token to the output string.
static void AppendCurrentTokenSpelling(TokenIterator* t, String* output) {
  AppendTokenSpelling(t->input, t->curr, output);
}

// Read the spelling of the current token into the string.
// Initializes the string.
static void GetCurrentTokenSpelling(TokenIterator* t, String* spelling) {
  StringInit(spelling, NULL);
  AppendCurrentTokenSpelling(t, spelling);
}

static void StripLiteralSpelling(String* spelling, String* content) {
  StringInit(content, NULL);
  size_t quote = 0;
  while (quote < spelling->length && spelling->value[quote] != '"' &&
         spelling->value[quote] != '\'') {
    quote++;
  }
  if (quote >= spelling->length) {
    StringSetString(content, spelling);
    return;
  }
  char quote_char = spelling->value[quote];
  size_t end = spelling->length;
  while (end > quote + 1 && spelling->value[end - 1] != quote_char) {
    end--;
  }
  if (end <= quote + 1) {
    return;
  }
  StringAppendSegment(content, &spelling->value[quote + 1], end - quote - 2);
}

static void GetCurrentLiteralContent(TokenIterator* t, String* content) {
  String spelling = {0};
  GetCurrentTokenSpelling(t, &spelling);
  StripLiteralSpelling(&spelling, content);
  StringDestruct(&spelling);
}

static bool IsSpaceToken(TokenIterator* t) {
  char tok = CurrentToken(t);
  return tok == PPTOK(space) || tok == PPTOK(comment);
}

static void MoveToNextToken(TokenIterator* t) {
  // Set prev to curr as long as curr isn't a space.
  if (!IsSpaceToken(t)) {
    t->prev = t->curr;
  }
  t->curr = t->next;
  t->next = FindNextTokenIndex(t);
}

// Parallel MacroExpansion* entries, one per preprocessing token in the
// stream currently being rewritten.  Nested replacement scans swap this
// pointer so splices update the matching map.
static Vector* active_token_expansions = NULL;

static Vector* SwapActiveTokenExpansions(Vector* map) {
  Vector* previous = active_token_expansions;
  active_token_expansions = map;
  return previous;
}

static size_t CountPreprocessingTokens(String* tokens) {
  TokenIterator ti;
  TokenIteratorInit(&ti, NULL, tokens);
  size_t count = 0;
  while (CurrentToken(&ti) != PPTOK(end)) {
    count++;
    MoveToNextToken(&ti);
  }
  return count;
}

static size_t TokenOrdinalAt(String* tokens, size_t byte_index) {
  TokenIterator ti;
  TokenIteratorInit(&ti, NULL, tokens);
  size_t ordinal = 0;
  while (CurrentToken(&ti) != PPTOK(end) && ti.curr < byte_index) {
    ordinal++;
    MoveToNextToken(&ti);
  }
  return ordinal;
}

static void InitTokenExpansions(Vector* map, String* tokens,
                                MacroExpansion* fill) {
  VectorInit(map);
  size_t count = CountPreprocessingTokens(tokens);
  for (size_t i = 0; i < count; i++) {
    VectorAppend(map, fill);
  }
}

static void AppendTokenExpansionSlots(String* tokens, size_t old_token_count) {
  if (active_token_expansions == NULL || tokens == NULL) {
    return;
  }
  size_t new_token_count = CountPreprocessingTokens(tokens);
  for (size_t i = old_token_count; i < new_token_count; i++) {
    VectorAppend(active_token_expansions, NULL);
  }
}

static void SpliceTokenExpansions(String* tokens, size_t byte_start,
                                  size_t byte_end, String* new_tokens,
                                  Vector* new_map, MacroExpansion* fill) {
  if (active_token_expansions == NULL) {
    return;
  }
  size_t first = TokenOrdinalAt(tokens, byte_start);
  size_t last = TokenOrdinalAt(tokens, byte_end);
  if (last < first) {
    last = first;
  }
  if (first > active_token_expansions->length) {
    first = active_token_expansions->length;
  }
  size_t old_count = last - first;
  if (old_count > active_token_expansions->length - first) {
    old_count = active_token_expansions->length - first;
  }
  size_t new_count =
      new_map != NULL ? new_map->length : CountPreprocessingTokens(new_tokens);
  for (size_t i = 0; i < old_count; i++) {
    VectorDeleteElement(active_token_expansions, first);
  }
  for (size_t i = 0; i < new_count; i++) {
    void* expansion = fill;
    if (new_map != NULL && i < new_map->length) {
      expansion = VectorGet(new_map, i);
    }
    if (first + i >= active_token_expansions->length) {
      VectorAppend(active_token_expansions, expansion);
    } else {
      VectorInsertBefore(active_token_expansions, first + i, expansion);
    }
  }
}


static size_t SkipUserDefinedLiteralSuffix(String* line, size_t pos) {
  if (!CompilerCXXAtLeast(kLanguageStandardCXX11)) {
    return pos;
  }
  size_t bytes =
      LexIdentifierSourceCharByteCount(line->value, pos, line->length, true);
  if (bytes == 0) {
    return pos;
  }
  while (pos < line->length) {
    bytes =
        LexIdentifierSourceCharByteCount(line->value, pos, line->length, false);
    if (bytes == 0) {
      break;
    }
    pos += bytes;
  }
  return pos;
}

// Skip a number preprocessing token.
static size_t SkipNumber(String* line, size_t pos) {
  bool exponent_marker = false;
  while (pos < line->length) {
    char ch = line->value[pos];
    if (isdigit((unsigned char)ch) || ch == '.') {
      exponent_marker = false;
      pos++;
      continue;
    }
    size_t identifier_bytes = LexIdentifierSourceCharByteCount(
        line->value, pos, line->length, false);
    if (identifier_bytes != 0) {
      exponent_marker = ch == 'e' || ch == 'E' || ch == 'p' || ch == 'P';
      do {
        pos += identifier_bytes;
        identifier_bytes = LexIdentifierSourceCharByteCount(
            line->value, pos, line->length, false);
      } while (identifier_bytes != 0);
      continue;
    }
    if ((ch == '+' || ch == '-') && exponent_marker) {
      exponent_marker = false;
      pos++;
      continue;
    }
    size_t separator_bytes =
        pos + 1 < line->length
            ? LexIdentifierSourceCharByteCount(line->value, pos + 1,
                                               line->length, false)
            : 0;
    if (LanguageSupportsDigitSeparators() && ch == '\'' &&
        pos + 1 < line->length &&
        (isdigit((unsigned char)line->value[pos + 1]) ||
         separator_bytes != 0)) {
      exponent_marker = false;
      pos += 1 + (separator_bytes != 0 ? separator_bytes : 1);
      continue;
    }
    break;
  }
  return pos;
}

static size_t AppendNumber(String* input, String* output, size_t pos) {
  size_t start = pos;
  pos = SkipNumber(input, pos);
  size_t length = pos - start;
  EncodeLength(output, length);
  StringAppendSegment(output, &input->value[start], length);
  return pos;
}

static void AppendLengthDelimitedSegment(String* output, String* input,
                                         size_t start, size_t end) {
  size_t length = end - start;
  EncodeLength(output, length);
  StringAppendSegment(output, &input->value[start], length);
}

static size_t AppendStringLiteral(String* input, String* output, size_t start,
                                  size_t pos) {
  // Count through the closing quote.
  while (pos < input->length) {
    char ch = input->value[pos];
    if (ch == '"') {
      pos++;
      break;
    }
    if (ch == '\\') {
      pos++;
    }
    pos++;
  }
  pos = SkipUserDefinedLiteralSuffix(input, pos);
  AppendLengthDelimitedSegment(output, input, start, pos);
  return pos;
}

static size_t AppendCharLiteral(String* input, String* output, size_t start,
                                size_t pos) {
  // Count through the closing quote.
  while (pos < input->length) {
    char ch = input->value[pos];
    if (ch == '\'') {
      pos++;
      break;
    }
    if (ch == '\\') {
      pos++;
    }
    pos++;
  }
  pos = SkipUserDefinedLiteralSuffix(input, pos);
  AppendLengthDelimitedSegment(output, input, start, pos);
  return pos;
}

static size_t AppendRawStringLiteral(String* input, String* output, size_t start,
                                     size_t pos) {
  // pos points at R in R"...".
  pos += 2;
  String delimiter = {0};
  StringInit(&delimiter, NULL);
  while (pos < input->length && input->value[pos] != '(') {
    StringAppendChar(&delimiter, input->value[pos++]);
  }
  if (pos < input->length && input->value[pos] == '(') {
    pos++;
  }

  while (pos < input->length) {
    if (input->value[pos] == ')' &&
        pos + delimiter.length + 1 < input->length &&
        strncmp(&input->value[pos + 1], delimiter.value, delimiter.length) == 0 &&
        input->value[pos + delimiter.length + 1] == '"') {
      break;
    }
    pos++;
  }
  if (pos < input->length) {
    pos += delimiter.length + 2;
  }
  StringDestruct(&delimiter);
  pos = SkipUserDefinedLiteralSuffix(input, pos);
  AppendLengthDelimitedSegment(output, input, start, pos);
  return pos;
}

static bool CanStartToken(String* input, size_t pos) {
  char ch = input->value[pos];
  if (isspace((unsigned char)ch) ||
      LexIdentifierSourceCharByteCount(input->value, pos, input->length,
                                       true) != 0 ||
      ch == '"' || ch == '\'' || ch == '#' || ch == '(' || ch == ')') {
    return true;
  }
  // A digit starts a pp-number.  Without this, `AppendOtherToken` swallows
  // the `1` of `-1` into one token, and `CONST64(-1)` (`-1 ## LL`) pastes
  // `-1LL` instead of leaving `-` beside `1LL`.
  if (isdigit((unsigned char)ch)) {
    return true;
  }
  if (ch == '.') {
    if (isdigit((unsigned char)input->value[pos+1])) {
      return true;
    }
  }
  return false;
}

static size_t AppendOtherToken(String* input, String* output, size_t pos) {
  size_t start = pos;
  while (pos < input->length) {
    if (input->value[pos] == ',') {
      break;
    }
    // `/*` and `//` start a comment even when glued to the previous
    // punctuator (`not_port;/* NAME */`).  Swallowing the slash into this
    // token lets a macro inside the comment expand.
    if (input->value[pos] == '/' && pos + 1 < input->length &&
        (input->value[pos + 1] == '*' || input->value[pos + 1] == '/')) {
      break;
    }
    if (CanStartToken(input, pos)) {
      break;
    }
    pos++;
  }
  size_t length = pos - start;
  if (length == 1) {
    StringAppendChar(output, PPTOK(other_char));
    StringAppendChar(output, input->value[start]);
    return pos;
  }
  StringAppendChar(output, PPTOK(other_string));
  EncodeLength(output, length);
  StringAppendSegment(output, &input->value[start], length);
  return pos;
}

static size_t SkipSpacesAndCommentsInLine(String* line, size_t pos) {
  while (pos < line->length) {
    char ch = line->value[pos];
    
    // Check for a comment.
    if (ch == '/') {
      // '//' comment?
      if (pos < line->length &&
          line->value[pos + 1] == '/') {
        break;
      } else if (pos < line->length - 1 &&
                 line->value[pos + 1] == '*') {
        // Multi-line comment.  Read until we find the */ at the end
        pos += 2;  // Skip /*.
        do {
          do {
            ch = line->value[++pos];
          } while (pos < line->length && ch != '*');
          ch = line->value[++pos];
        } while (pos < line->length && ch != '/');
        
        // Continue to get another token.
        continue;
      }
    }
    
    if (!isspace((unsigned char)ch)) {
      break;
    }
    pos++;
  }
  return pos;
}

// Get next char in a multi-line comment, reading new lines and appending
// them to the current line as necessary.  Returns '\0' when the input ends
// before the comment does.
static char GetNextCommentChar(Preprocessor* p, String* line, size_t* pos) {
  while (!LexEof(p->lex) && *pos >= line->length - 1) {
    if (SourceEof(p->lex->source)) {
      // Nothing is left to read.  LexEof stays false until the lexer consumes
      // the line being tokenized here, so it cannot end this wait.
      return '\0';
    }
    SourceReadLine(p->lex->source, line);
  }
  if (LexEof(p->lex)) {
    return '\0';
  }
  (*pos)++;
  return line->value[*pos];
}

static size_t HandleSpacesAndComments(Preprocessor* p, String* line, String* output,
                                      size_t pos) {
  while (pos < line->length) {
    char ch = line->value[pos];
    
    // Check for a comment.
    if (ch == '/') {
      // '//' comment?
      if (pos < line->length &&
          line->value[pos + 1] == '/') {
        // Single line comment.  Remove rest of line.
        return line->length;
      } else if (pos < line->length - 1 &&
                 line->value[pos + 1] == '*') {
        size_t start = pos;
        // Multi-line comment.  Read until we find the */ at the end,
        // reading further lines as we go.  The comment can close with the two
        // characters right after "/*", as an empty comment does, so leave the
        // position on the '*' of the opener: each read advances before it
        // returns a character, and skipping the first one here would read past
        // the closing '*' and consume the rest of the input.
        pos += 1;
        bool nested_comment_warned = false;
        char prev = '\0';
        for (;;) {
          ch = GetNextCommentChar(p, line, &pos);
          if (ch == '\0') {
            // The input ended inside the comment.
            break;
          }
          if (!nested_comment_warned && prev == '/' && ch == '*') {
            PreprocessorWarning(p, "comment", "'/*' within block comment");
            nested_comment_warned = true;
          }
          if (prev == '*' && ch == '/') {
            break;
          }
          prev = ch;
        }
        // Include the closing '/' in the comment spelling and advance past it.
        // Leaving pos on that slash used to emit a leftover '/' token after a
        // comment whose spelling was `/* ... *`, so `F(x, /* c */ y)` collected
        // `/ y` as the second argument (Abseil `/* NOLINT */` between args).
        bool closed = prev == '*' && ch == '/';
        size_t length = pos - start;
        if (closed && pos < line->length) {
          length++;
          pos++;
        }

        // Append comment token with comment as spelling.
        StringAppendChar(output, PPTOK(comment));
        EncodeLength(output, length);
        StringAppendSegment(output, &line->value[start], length);

        // Continue to get another token.
        continue;
      }
    }
    
    // Sequence of spaces.  Appended as single space as long as it isn't
    // at the start or end of the line.
    if (isspace((unsigned char)ch)) {
      bool start_or_end = pos == 0;
      while (pos < line->length) {
        ch = line->value[pos];
        if (!isspace((unsigned char)ch)) {
          break;
        }
        pos++;
      }
      start_or_end |= pos == line->length;
      if (!start_or_end) {
         // Append space token
         StringAppendChar(output, PPTOK(space));
      }
      continue;
    }
    break;
   }
  return pos;
}


// Handle:
// defined name
// defined (name) - spaces optional
static size_t AppendDefined(String* input, String* output, size_t pos) {
  pos = SkipSpacesAndCommentsInLine(input, pos);
  String spelling;
  StringInit(&spelling, NULL);
  if (input->value[pos] == '(') {
    pos++;
    pos = SkipSpacesAndCommentsInLine(input, pos);
    bool start = true;
    while (pos < input->length) {
      size_t bytes = LexAppendIdentifierSourceChar(
          &spelling, input->value, pos, input->length, start);
      if (bytes == 0) {
        break;
      }
      pos += bytes;
      start = false;
    }
    // Spaces are allowed between the macro name and the closing ')':
    // `defined( FOO )`.  FreeType's fterrors.h include guard uses that form.
    pos = SkipSpacesAndCommentsInLine(input, pos);
    if (pos < input->length && input->value[pos] == ')') {
      pos++;
    }
  } else {
    bool start = true;
    while (pos < input->length) {
      size_t bytes = LexAppendIdentifierSourceChar(
          &spelling, input->value, pos, input->length, start);
      if (bytes == 0) {
        break;
      }
      pos += bytes;
      start = false;
    }
  }
  EncodeLength(output, spelling.length);
  StringAppendString(output, &spelling);
  StringDestruct(&spelling);
  return pos;
}

static void Tokenize(Preprocessor* p, String* input, String* output, size_t start,
                     bool init_output, bool assembler_mode, bool header_names_ok) {
  if (init_output) {
    StringInit(output, NULL);
  }
  for (size_t i = start; i < input->length;) {
    i = HandleSpacesAndComments(p, input, output, i);
    if (i >= input->length) {
      break;
    }
    char ch = input->value[i];
    if (CompilerIsCXX() && ch == '\\' && i + 1 < input->length &&
        (input->value[i + 1] == 'u' || input->value[i + 1] == 'U' ||
         input->value[i + 1] == 'N') &&
        LexIdentifierSourceCharByteCount(input->value, i, input->length,
                                         true) == 0) {
      PreprocessorError(
          p,
          "universal character name cannot name a basic character or an "
          "invalid identifier character");
    }
    if (LexIdentifierSourceCharByteCount(input->value, i, input->length,
                                         true) != 0 ||
        (assembler_mode && (ch == '.' || ch == '@'))) {
      if (CompilerIsCXX() && ch == 'R' && i + 1 < input->length &&
          input->value[i + 1] == '"') {
        StringAppendChar(output, PPTOK(literal));
        i = AppendRawStringLiteral(input, output, i, i);
      } else if (CompilerIsCXX() && ch == 'L' && i + 2 < input->length &&
                 input->value[i + 1] == 'R' && input->value[i + 2] == '"') {
        StringAppendChar(output, PPTOK(wide_literal));
        i = AppendRawStringLiteral(input, output, i, i + 1);
      } else if (CompilerIsCXX() && ch == 'u' && i + 2 < input->length &&
                 input->value[i + 1] == '8' && input->value[i + 2] == '"') {
        StringAppendChar(output, PPTOK(literal));
        i = AppendStringLiteral(input, output, i, i + 3);
      } else if (CompilerIsCXX() && ch == 'u' && i + 2 < input->length &&
                 input->value[i + 1] == '8' && input->value[i + 2] == '\'') {
        StringAppendChar(output, PPTOK(char_literal));
        i = AppendCharLiteral(input, output, i, i + 3);
      } else if (CompilerIsCXX() && ch == 'u' && i + 3 < input->length &&
                 input->value[i + 1] == '8' && input->value[i + 2] == 'R' &&
                 input->value[i + 3] == '"') {
        StringAppendChar(output, PPTOK(literal));
        i = AppendRawStringLiteral(input, output, i, i + 2);
      } else if (CompilerIsCXX() && (ch == 'u' || ch == 'U') &&
                 i + 1 < input->length && input->value[i + 1] == '"') {
        StringAppendChar(output, PPTOK(literal));
        i = AppendStringLiteral(input, output, i, i + 2);
      } else if (CompilerIsCXX() && (ch == 'u' || ch == 'U') &&
                 i + 1 < input->length && input->value[i + 1] == '\'') {
        StringAppendChar(output, PPTOK(char_literal));
        i = AppendCharLiteral(input, output, i, i + 2);
      } else if (CompilerIsCXX() && (ch == 'u' || ch == 'U') &&
                 i + 2 < input->length && input->value[i + 1] == 'R' &&
                 input->value[i + 2] == '"') {
        StringAppendChar(output, PPTOK(literal));
        i = AppendRawStringLiteral(input, output, i, i + 1);
      } else if ((ch == 'L' || ch == 'l') && input->value[i+1] == '"') {
        StringAppendChar(output, PPTOK(wide_literal));
        i = AppendStringLiteral(input, output, i, i + 2);
      } else if ((ch == 'L' || ch == 'l') && input->value[i+1] == '\'') {
        StringAppendChar(output, PPTOK(wide_char_literal));
        i = AppendCharLiteral(input, output, i, i + 2);
      } else {
        String spelling = {0};
        StringInit(&spelling, NULL);
        bool identifier_start = true;
        while (i < input->length) {
          size_t bytes = LexAppendIdentifierSourceChar(
              &spelling, input->value, i, input->length, identifier_start);
          if (bytes == 0 && assembler_mode &&
              (input->value[i] == '.' || input->value[i] == '@')) {
            bytes = 1;
            StringAppendChar(&spelling, input->value[i]);
          }
          if (bytes == 0) {
            break;
          }
          i += bytes;
          identifier_start = false;
        }
        if (StringEqual(&spelling, "defined")) {
          StringAppendChar(output, PPTOK(defined));
          i = AppendDefined(input, output, i);
        } else {
          StringAppendChar(output, PPTOK(identifier));
          EncodeLength(output, spelling.length);
          StringAppendString(output, &spelling);
        }
        StringDestruct(&spelling);
      }
      continue;
    }
    if (ch == '<' && header_names_ok) {
      StringAppendChar(output, PPTOK(system_header));
      i++;
      size_t start = i;
      String spelling = {0};
      while (i < input->length && input->value[i] != '>') {
        StringAppendChar(&spelling, input->value[i]);
        i++;
      }
      size_t length = i - start;
      EncodeLength(output, length);
      StringAppendString(output, &spelling);
      if (i < input->length && input->value[i] == '>') {
        i++;
      }
      continue;
    }
    if (ch == '"') {
      StringAppendChar(output, PPTOK(literal));
      i = AppendStringLiteral(input, output, i, i + 1);
      continue;
    }
    if (ch == '\'') {
      StringAppendChar(output, PPTOK(char_literal));
      i = AppendCharLiteral(input, output, i, i + 1);
      continue;
    }
    if (isdigit((unsigned char)ch) ||
        (ch == '.' && isdigit((unsigned char)input->value[i+1]))) {
      StringAppendChar(output, PPTOK(number));
      i = AppendNumber(input, output, i);
      continue;
    }
    if (ch == '#') {
      if (input->value[i+1] == '#') {
        StringAppendChar(output, PPTOK(hashhash));
        i++;
      } else {
        StringAppendChar(output, PPTOK(hash));
      }
      i++;
      continue;
    }
    // Digraphs `%:` and `%:%:` are the preprocessing tokens `#` and `##`.
    if (ch == '%' && i + 1 < input->length && input->value[i + 1] == ':') {
      if (i + 3 < input->length && input->value[i + 2] == '%' &&
          input->value[i + 3] == ':') {
        StringAppendChar(output, PPTOK(hashhash));
        i += 4;
      } else {
        StringAppendChar(output, PPTOK(hash));
        i += 2;
      }
      continue;
    }
    
    if (ch == '(') {
      StringAppendChar(output, PPTOK(openparen));
      i++;
      continue;
    }
    if (ch == ')') {
      StringAppendChar(output, PPTOK(closeparen));
      i++;
      continue;
    }
    if (ch == ',') {
      StringAppendChar(output, PPTOK(comma));
      i++;
      continue;
    }
    
    // Other token.  This is a sequence of arbitrary characters terminated
    // by something that can start a different token.
    i = AppendOtherToken(input, output, i);
  }
}

static bool ModuleTokenSpellingEquals(TokenIterator* ti,
                                      const char* spelling) {
  String current = {0};
  GetCurrentTokenSpelling(ti, &current);
  bool equal = StringEqual(&current, spelling);
  StringDestruct(&current);
  return equal;
}

static bool ModuleTokenIsIdentifier(TokenIterator* ti, const char* spelling) {
  return CurrentToken(ti) == PPTOK(identifier) &&
         ModuleTokenSpellingEquals(ti, spelling);
}

static bool ModuleTokenIsPunctuator(TokenIterator* ti, const char* spelling) {
  PreprocessingToken token = CurrentToken(ti);
  return (token == PPTOK(other_char) || token == PPTOK(other_string) ||
          token == PPTOK(comma) || token == PPTOK(hash) ||
          token == PPTOK(hashhash) || token == PPTOK(openparen) ||
          token == PPTOK(closeparen)) &&
         ModuleTokenSpellingEquals(ti, spelling);
}

static bool ActiveObjectLikeMacro(Preprocessor* p, String* name) {
  Macro* macro = PreprocessorFindMacro(p, name);
  return macro != NULL && !macro->undefined && !macro->is_function_like;
}

static void DiagnoseModuleMacro(Preprocessor* p, TokenIterator* ti) {
  String name = {0};
  GetCurrentTokenSpelling(ti, &name);
  if (ActiveObjectLikeMacro(p, &name)) {
    PreprocessorError(
        p,
        "object-like macro '%s' cannot be used in a module declaration",
        name.value);
  }
  StringDestruct(&name);
}

static bool ClassifyModuleTokens(Preprocessor* p, String* tokens,
                                 bool* has_tokens) {
  *has_tokens = false;
  if (!CompilerCXXAtLeast(kLanguageStandardCXX20)) {
    return false;
  }

  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  SkipSpaceTokens(&ti);
  if (CurrentToken(&ti) == PPTOK(end)) {
    return false;
  }
  *has_tokens = true;

  bool exported = ModuleTokenIsIdentifier(&ti, "export");
  if (exported) {
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
  }
  if (!ModuleTokenIsIdentifier(&ti, "module")) {
    return false;
  }
  MoveToNextToken(&ti);
  SkipSpaceTokens(&ti);

  bool module_line = false;
  if (ModuleTokenIsPunctuator(&ti, ";")) {
    module_line = !exported;
  } else if (ModuleTokenIsPunctuator(&ti, ":")) {
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
    if (CurrentToken(&ti) == PPTOK(identifier)) {
      MoveToNextToken(&ti);
      SkipSpaceTokens(&ti);
      module_line = true;
    }
  } else if (CurrentToken(&ti) == PPTOK(identifier)) {
    for (;;) {
      MoveToNextToken(&ti);
      SkipSpaceTokens(&ti);
      if (!ModuleTokenIsPunctuator(&ti, ".")) {
        break;
      }
      MoveToNextToken(&ti);
      SkipSpaceTokens(&ti);
      if (CurrentToken(&ti) != PPTOK(identifier)) {
        module_line = true;
        break;
      }
    }
    if (ModuleTokenIsPunctuator(&ti, ":")) {
      do {
        MoveToNextToken(&ti);
        SkipSpaceTokens(&ti);
        if (CurrentToken(&ti) != PPTOK(identifier)) {
          break;
        }
        MoveToNextToken(&ti);
        SkipSpaceTokens(&ti);
      } while (ModuleTokenIsPunctuator(&ti, "."));
    }
    module_line = true;
  }

  if (module_line) {
    while (CurrentToken(&ti) != PPTOK(end) &&
           !ModuleTokenIsPunctuator(&ti, ";")) {
      MoveToNextToken(&ti);
      SkipSpaceTokens(&ti);
    }
    module_line = ModuleTokenIsPunctuator(&ti, ";");
  }
  return module_line;
}

static void DiagnoseModuleMacros(Preprocessor* p, String* tokens) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  SkipSpaceTokens(&ti);
  if (ModuleTokenIsIdentifier(&ti, "export")) {
    DiagnoseModuleMacro(p, &ti);
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
  }
  if (!ModuleTokenIsIdentifier(&ti, "module")) {
    return;
  }
  DiagnoseModuleMacro(p, &ti);
  MoveToNextToken(&ti);
  SkipSpaceTokens(&ti);

  if (ModuleTokenIsPunctuator(&ti, ";")) {
    return;
  }
  if (ModuleTokenIsPunctuator(&ti, ":")) {
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
    if (CurrentToken(&ti) == PPTOK(identifier)) {
      DiagnoseModuleMacro(p, &ti);
    }
    return;
  }
  while (CurrentToken(&ti) == PPTOK(identifier)) {
    DiagnoseModuleMacro(p, &ti);
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
    if (ModuleTokenIsPunctuator(&ti, ":")) {
      MoveToNextToken(&ti);
      SkipSpaceTokens(&ti);
      continue;
    }
    if (!ModuleTokenIsPunctuator(&ti, ".")) {
      break;
    }
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
  }
}

static bool PrepareModuleTokens(Preprocessor* p, String* tokens) {
  if (p->lex != NULL && p->lex->source != NULL &&
      StringEqual(&p->lex->source->filename, "builtin")) {
    return false;
  }
  bool has_tokens = false;
  bool module_line = ClassifyModuleTokens(p, tokens, &has_tokens);
  if (module_line) {
    DiagnoseModuleMacros(p, tokens);
    if (!p->module_file_started &&
        p->module_leading_group_has_other_content) {
      PreprocessorError(
          p, "only #line directives may precede the first module directive");
    }
    p->module_file_started = true;
  } else if (has_tokens && !p->module_file_started) {
    p->module_leading_group_has_other_content = true;
  }
  return module_line;
}

static void ValidateExpandedModuleTokens(Preprocessor* p, String* tokens,
                                         bool source_was_module_line) {
  if (!CompilerCXXAtLeast(kLanguageStandardCXX20) ||
      source_was_module_line ||
      (p->lex != NULL && p->lex->source != NULL &&
       StringEqual(&p->lex->source->filename, "builtin"))) {
    return;
  }
  bool has_tokens = false;
  if (ClassifyModuleTokens(p, tokens, &has_tokens)) {
    PreprocessorError(
        p, "module declarations cannot be produced by macro expansion");
  }
}

static size_t PrintLengthDelimitedToken(String* line, size_t pos) {
  size_t length;
  pos = DecodeLength(line, pos, &length);
  while (length-- > 0) {
    putchar(line->value[pos++]);
  }
  putchar('\n');
  return pos;
}

static COMPILER_UNUSED void PrintTokenizedLine(String* line) {
  size_t i = 0;
  while (i < line->length) {
    switch ((PreprocessingToken)line->value[i++]) {
      case PPTOK(identifier):
        printf("identifier: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(other_string):
        printf("other_string: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(number):
        printf("number: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(defined):
        printf("defined: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
     case PPTOK(literal):
        printf("literal: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(wide_literal):
        printf("wide_literal: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(char_literal):
        printf("char_literal: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(system_header):
        printf("system_header: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(wide_char_literal):
        printf("wide_char_literal: ");
        i = PrintLengthDelimitedToken(line, i);
        break;
      case PPTOK(other_char):
        printf("other_char: %c\n", line->value[i]);
        i++;
        break;
      case PPTOK(hash):
        printf("hash\n");
        break;
      case PPTOK(hashhash):
        printf("hashhash\n");
        break;
      case PPTOK(placemarker):
        printf("placemarker\n");
        break;
      case PPTOK(openparen):
        printf("openparen\n");
        break;
      case PPTOK(closeparen):
        printf("closeparen\n");
        break;
      case PPTOK(comma):
         printf("comma\n");
         break;
      case PPTOK(space):
          printf("space\n");
          break;
      case PPTOK(comment):
         printf("comment\n");
         i = PrintLengthDelimitedToken(line, i);
         break;
      case PPTOK(end):
        printf("end\n");
        break;
    }
  }
}


// Replace the current token with the set of tokens specified.  Modifies
// the current string being iterated over.
static void ReplaceCurrentToken(TokenIterator* t, String* tokens) {
  MacroExpansion* fill = NULL;
  if (active_token_expansions != NULL) {
    size_t ordinal = TokenOrdinalAt(t->input, t->curr);
    if (ordinal < active_token_expansions->length) {
      fill = VectorGet(active_token_expansions, ordinal);
    }
  }
  SpliceTokenExpansions(t->input, t->curr, t->next, tokens, NULL, fill);
  StringReplaceString(t->input, t->curr, t->next - t->curr, tokens);
  t->next = t->curr + tokens->length;
}

static void ReplaceCurrentTokenWithExpansions(TokenIterator* t, String* tokens,
                                              Vector* expansions) {
  SpliceTokenExpansions(t->input, t->curr, t->next, tokens, expansions, NULL);
  StringReplaceString(t->input, t->curr, t->next - t->curr, tokens);
  t->next = t->curr + tokens->length;
}

static void EraseCurrentToken(TokenIterator* t) {
  String empty = {0};
  SpliceTokenExpansions(t->input, t->curr, t->next, &empty, NULL, NULL);
  StringErase(t->input, t->curr, t->next - t->curr);
  t->next = FindNextTokenIndex(t);
}

static void SkipSpaceTokens(TokenIterator* t) {
  while (IsSpaceToken(t)) {
    MoveToNextToken(t);
  }
}

static void TokenizeAndReplaceCurrentToken(TokenIterator* t,
                                           String* text, bool assembler_mode) {
  String tokens;
  Tokenize(t->p, text, &tokens, 0, true, assembler_mode, false);
  ReplaceCurrentToken(t, &tokens);
  StringDestruct(&tokens);
}

static void DetokenizeToken(String* tokens,
                            size_t index,
                            String* text) {
  String spelling = {0};
  switch ((PreprocessingToken)tokens->value[index]) {
    case PPTOK(identifier):
    case PPTOK(other_string):
    case PPTOK(number):
    case PPTOK(comment):
      AppendTokenSpelling(tokens, index, text);
      break;
    case PPTOK(defined):
      AppendTokenSpelling(tokens, index, &spelling);
      if (spelling.length == 0) {
        StringPrintf(text, "defined");
      } else {
        StringPrintf(text, "defined(%s)", spelling.value);
      }
      break;
    case PPTOK(literal):
    case PPTOK(wide_literal):
    case PPTOK(char_literal):
    case PPTOK(wide_char_literal):
      AppendTokenSpelling(tokens, index, text);
      break;
    case PPTOK(system_header):
      AppendTokenSpelling(tokens, index, &spelling);
      StringPrintf(text, "<%s>", spelling.value);
      break;
    case PPTOK(other_char):
      StringAppendChar(text, tokens->value[index+1]);
      break;
    case PPTOK(hash):
      StringPrintf(text, "#");
      break;
    case PPTOK(hashhash):
      StringPrintf(text, "##");
      break;
    case PPTOK(placemarker):
      break;
    case PPTOK(openparen):
      StringPrintf(text, "(");
      break;
    case PPTOK(closeparen):
      StringPrintf(text, ")");
      break;
    case PPTOK(comma):
      StringPrintf(text, ",");
      break;
    case PPTOK(space):
      StringPrintf(text, " ");
      break;
    case PPTOK(end):
      break;
  }
  StringDestruct(&spelling);
}

// Operator characters that can combine into a longer punctuator token (e.g.
// '+' '+' -> "++", '<' '<' -> "<<").
static bool CombiningOperatorChar(char c) {
  return strchr("<>=!&|+-*/%^~.#", c) != NULL;
}

// Would joining a token ending in 'a' to one starting with 'b' accidentally
// form a different single token when the text is re-lexed?
//
// We only guard against operator characters merging.  Two adjacent operator
// tokens only ever arise from ## pasting (the tokenizer groups runs of
// operator characters such as "<<" into a single token), so separating them is
// always safe.  We deliberately do NOT separate adjacent word characters: the
// preprocessor's number tokenizer over-splits forms like "0x09" and
// "4294967295UL" into a digit token plus an identifier token, and those must be
// allowed to re-merge when re-lexed.
static bool NeedsSeparator(char a, char b) {
  return CombiningOperatorChar(a) && CombiningOperatorChar(b);
}

// Detokenize a tokenized line back to text.  When avoid_paste is set a single
// space is inserted between adjacent tokens whose spellings would otherwise
// merge into a different token on re-lexing (e.g. two '+' tokens produced via
// ## pasting of an empty argument must not become "++").  Legitimate
// multi-character operators are stored as a single token, so this never splits
// them.
static void DetokenizeEx(Preprocessor* p, String* tokens, String* text,
                         bool avoid_paste) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  bool prev_was_separable = false;  // Previous emitted token can paste.
  size_t token_ordinal = 0;
  while (CurrentToken(&ti) != PPTOK(end)) {
    PreprocessingToken tok = CurrentToken(&ti);
    // Comments carry their own "/* */" delimiters and spaces and must never
    // have a separator spliced against them, or the delimiters break.
    bool separable = tok != PPTOK(space) && tok != PPTOK(comment);
    size_t span_start = text->length;
    if (avoid_paste && text->length > 0 && prev_was_separable && separable) {
      String piece = {0};
      DetokenizeToken(ti.input, ti.curr, &piece);
      if (piece.length > 0 &&
          NeedsSeparator(text->value[text->length - 1], piece.value[0])) {
        StringAppendChar(text, ' ');
        span_start = text->length;
      }
      StringAppendString(text, &piece);
      StringDestruct(&piece);
    } else {
      DetokenizeToken(ti.input, ti.curr, text);
    }
    if (active_token_expansions != NULL &&
        token_ordinal < active_token_expansions->length &&
        tok != PPTOK(space) && tok != PPTOK(comment)) {
      MacroExpansionAddLineSpan(
          span_start, text->length,
          VectorGet(active_token_expansions, token_ordinal));
    }
    token_ordinal++;
    if (tok != PPTOK(space)) {
      prev_was_separable = separable;
    }
    MoveToNextToken(&ti);
  }
}

static void Detokenize(Preprocessor* p, String* tokens, String* text) {
  DetokenizeEx(p, tokens, text, false);
}

// Returns index after comment close (or eol).
static size_t SkipToEndOfComment(String* line, size_t pos) {
  while (pos < line->length) {
    if (pos + 1 < line->length && line->value[pos] == '*' &&
        line->value[pos + 1] == '/') {
      pos += 2;
      break;
    }
    pos++;
  }
  return pos;
}

// True when `line` ends inside a block comment.  Directives are one logical
// line, so a comment that starts on `#endif /*` and continues on the next
// physical line is still open here.
static bool LineEndsInOpenBlockComment(String* line) {
  bool in_block = false;
  size_t i = 0;
  while (i < line->length) {
    char ch = line->value[i];
    if (in_block) {
      if (ch == '*' && i + 1 < line->length && line->value[i + 1] == '/') {
        in_block = false;
        i += 2;
        continue;
      }
      i++;
      continue;
    }
    if (ch == '/' && i + 1 < line->length && line->value[i + 1] == '/') {
      return false;
    }
    if (ch == '/' && i + 1 < line->length && line->value[i + 1] == '*') {
      in_block = true;
      i += 2;
      continue;
    }
    if (ch == '"' || ch == '\'') {
      char quote = ch;
      i++;
      while (i < line->length) {
        if (line->value[i] == '\\' && i + 1 < line->length) {
          i += 2;
          continue;
        }
        if (line->value[i] == quote) {
          i++;
          break;
        }
        i++;
      }
      continue;
    }
    i++;
  }
  return in_block;
}

// A directive is one logical line, but a block comment on that line may
// continue onto later physical lines.  Append the comment text so the
// directive parser sees a closed comment, and hand any code after `*/`
// back to the lexer as the next source line.
static void SpliceOpenDirectiveComment(Preprocessor* p, String* line) {
  if (p->lex == NULL || p->lex->source == NULL) {
    return;
  }
  while (LineEndsInOpenBlockComment(line) && !SourceEof(p->lex->source)) {
    String next;
    StringInit(&next, NULL);
    SourceReadLine(p->lex->source, &next);
    size_t close = SkipToEndOfComment(&next, 0);
    bool closed = close >= 2 && close <= next.length &&
                  next.value[close - 2] == '*' && next.value[close - 1] == '/';
    StringAppendChar(line, ' ');
    if (!closed) {
      StringAppendSegment(line, next.value, next.length);
      StringDestruct(&next);
      continue;
    }
    StringAppendSegment(line, next.value, close);
    size_t tail = close;
    while (tail < next.length &&
           (next.value[tail] == ' ' || next.value[tail] == '\t')) {
      tail++;
    }
    if (tail < next.length) {
      StringSet(&p->lex->pending_source_line, &next.value[close]);
      p->lex->has_pending_source_line = true;
    }
    StringDestruct(&next);
    return;
  }
  if (LineEndsInOpenBlockComment(line)) {
    PreprocessorError(p, "Unterminated comment");
  }
}

// This skips spaces and tabs, but not newlines.  Comments are also skipped.
// If the 'newline' arg is not NULL a single space will be appended to it for
// all skipped spaces.
static size_t SkipSpacesAndComments(Preprocessor* p, size_t pos, String* line,
                                    String* newline) {
  while (pos < line->length) {
    char ch = line->value[pos];

    // Check for a comment.
    if (ch == '/') {
      // '//' comment?
      if (pos < line->length && line->value[pos + 1] == '/') {
        // Single line comment, ends at end of line.
        pos = line->length;
        if (newline != NULL) {
          StringAppendChar(newline, ' ');
        }
        return pos;
      } else if (pos < line->length - 1 && line->value[pos + 1] == '*') {
        // Multi-line comment.  Read until we find the */ at the end.
        pos += 2;  // Skip /*.
        do {
          do {
            ch = line->value[pos++];
          } while (pos < line->length && ch != '*');
          if (pos >= line->length) {
            break;
          }
          ch = line->value[pos++];
        } while (pos < line->length && ch != '/');
        return pos;
      }
    }
    if (!isblank((unsigned char)line->value[pos])) {
      break;
    }
    pos++;
    if (newline != NULL) {
      StringAppendChar(newline, ' ');
      newline = NULL;  // Only one space appended.
    }
  }
  return pos;
}


// Reads an identifier, appending the result to the 'result' argument
// and returning the updated position in the input line.  Initializes
// result.
static size_t ReadIdentifier(String* line, size_t pos, String* result) {
  StringInit(result, NULL);
  if (LexIdentifierSourceCharByteCount(line->value, pos, line->length,
                                       true) != 0) {
    bool start = true;
    while (pos < line->length) {
      size_t bytes = LexAppendIdentifierSourceChar(
          result, line->value, pos, line->length, start);
      if (bytes == 0) {
        break;
      }
      pos += bytes;
      start = false;
    }
  }
  return pos;
}

// Reads a string, returning the new position in the line.  The result
// is appended to the result argument.
static COMPILER_UNUSED size_t ReadString(String* line, size_t pos, String* result) {
  if (pos < line->length && line->value[pos] == '"') {
    pos++;
    while (pos < line->length) {
      // Escape sequences in the string don't terminate it.
      if (line->value[pos] == '\\') {
        StringAppendChar(result, line->value[pos++]);
        if (pos == line->length) {
          break;
        }
        StringAppendChar(result, line->value[pos++]);
        continue;
      }

      if (line->value[pos] == '"') {
        pos++;
        break;
      }
      StringAppendChar(result, line->value[pos++]);
    }
  }
  return pos;
}

// Checks if the given macro has the same composition as the arguments.
static bool MacroEqual(Macro* macro, bool is_function_like, Vector* args,
                       bool varargs, String* va_args_name,
                       String* replacement_text) {
  if (macro->undefined) {
    return true;
  }
  if (macro->is_function_like != is_function_like ||
      macro->varargs != varargs ||
      !StringEqualString(&macro->va_args_name, va_args_name)) {
    return false;
  }

  // The replacement text has already been tokenized.
  if (!StringEqualString(&macro->replacement_text, replacement_text)) {
    return false;
  }
  if (macro->args.length != args->length) {
    return false;
  }
  for (size_t i = 0; i < args->length; i++) {
    String* old = (String*)macro->args.value.p[i];
    String* new = (String*)args->value.p[i];
    if (!StringEqualString(old, new)) {
      return false;
    }
  }
  return true;
}

typedef enum {
  kIncludeCandidateMissing,
  kIncludeCandidateOpened,
  // The file exists, and its include guard is defined so it would add
  // nothing.  It is not opened.
  kIncludeCandidateGuarded,
} IncludeCandidateResult;

// Opens `path` for #include.  fopen also opens directories on some systems;
// those are not headers (a directory named `new` must not satisfy
// `#include <new>`), so they fail with EISDIR and the search continues.
static FILE* OpenIncludeFile(const char* path) {
  FILE* fp = fopen(path, "r");
  if (fp == NULL) {
    return NULL;
  }
  struct stat st;
  if (fstat(fileno(fp), &st) == 0 && S_ISDIR(st.st_mode)) {
    fclose(fp);
    errno = EISDIR;
    return NULL;
  }
  return fp;
}

static IncludeCandidateResult ProbeIncludeCandidate(Preprocessor* p,
                                                    const char* path,
                                                    FILE** fp) {
  IncludePathFact* fact = FindIncludePathFact(p, path);
  if (fact != NULL) {
    if (fact->guard == NULL) {
      return kIncludeCandidateMissing;
    }
    Macro* guard = HashTableSearch(&p->macros, fact->guard);
    if (guard != NULL && !guard->undefined) {
      return kIncludeCandidateGuarded;
    }
  }
  *fp = OpenIncludeFile(path);
  if (*fp != NULL) {
    return kIncludeCandidateOpened;
  }
  if (fact == NULL &&
      (errno == ENOENT || errno == ENOTDIR || errno == EISDIR)) {
    AddIncludePathFact(p, path, NULL);
  }
  return kIncludeCandidateMissing;
}

// #include "..." searches the directory of the file that contains the
// directive before the -I paths ([cpp.include]).  If the file is there, sets
// `filename` to its pathname and returns it opened, or returns NULL and sets
// `*guarded` when its include guard is already defined.
static FILE* OpenIncludeBesideCurrentFile(Preprocessor* p, String* filename,
                                          bool* guarded) {
  if (p == NULL || p->lex == NULL || p->lex->source == NULL ||
      p->lex->source->filename.value == NULL ||
      p->lex->source->filename.length == 0 || filename == NULL ||
      filename->value == NULL) {
    return NULL;
  }
  const char* current = p->lex->source->filename.value;
  const char* slash = strrchr(current, '/');
  size_t dir_len = slash == NULL ? 0 : (size_t)(slash - current);
  size_t path_len = dir_len + (slash == NULL ? 0 : 1) + filename->length;
  char* path = malloc(path_len + 1);
  if (path == NULL) {
    return NULL;
  }
  if (slash == NULL) {
    memcpy(path, filename->value, filename->length + 1);
  } else {
    memcpy(path, current, dir_len);
    path[dir_len] = '/';
    memcpy(path + dir_len + 1, filename->value, filename->length + 1);
  }
  FILE* fp = NULL;
  if (ProbeIncludeCandidate(p, path, &fp) != kIncludeCandidateMissing) {
    PreprocessorRecordIncludeDependency(path, false);
    StringSet(filename, path);
    *guarded = fp == NULL;
  }
  free(path);
  return fp;
}

// Like OpenIncludeBesideCurrentFile, but searches the directories of `path`
// from index `*start`, setting `*start` to the index where the file is found.
static FILE* FindFileInPath(Preprocessor* p, Vector* path, String* filename,
                            size_t* start, bool* guarded, bool system) {
  char* candidate = NULL;
  size_t capacity = 0;
  FILE* fp = NULL;
  for (size_t i = *start; i < path->length && fp == NULL && !*guarded; i++) {
    String* dir = path->value.p[i];
    size_t needed = dir->length + 1 + filename->length + 1;
    if (needed > capacity) {
      char* grown = realloc(candidate, needed);
      if (grown == NULL) {
        break;
      }
      candidate = grown;
      capacity = needed;
    }
    memcpy(candidate, dir->value, dir->length);
    candidate[dir->length] = '/';
    memcpy(candidate + dir->length + 1, filename->value, filename->length + 1);
    if (ProbeIncludeCandidate(p, candidate, &fp) != kIncludeCandidateMissing) {
      PreprocessorRecordIncludeDependency(candidate, system);
      StringSet(filename, candidate);
      *start = i;
      *guarded = fp == NULL;
    }
  }
  free(candidate);
  return fp;
}

// Type for function to handle preprocessor commands.
typedef void (*PreprocessorCommand)(Preprocessor* p, String* line, size_t pos);

static size_t ReadMacroFormalArguments(Preprocessor* p,
                                       String* line,
                                       size_t pos,
                                       String* macro_name,
                                       Vector* args,
                                       bool* varargs,
                                       String* va_args_name) {
  pos++;  // Skip open paren.
  pos = SkipSpacesAndComments(p, pos, line, NULL);
  
  while (line->value[pos] != ')') {
    String arg;
    
    pos = SkipSpacesAndComments(p, pos, line, NULL);
    
    // Check for ... and if so we terminated the arguments and mark
    // this macro has having a variable number of args.
    if (line->value[pos] == '.' && line->value[pos + 1] == '.' &&
        line->value[pos + 2] == '.') {
      *varargs = true;
      pos += 3;
      break;
    }
    
    // Read the argument name.
    pos = ReadIdentifier(line, pos, &arg);
    
    // Make sure it's not already defined in this macro.
    for (size_t i = 0; i < args->length; i++) {
      if (StringEqualString((String*)args->value.p[i], &arg)) {
        PreprocessorError(p, "Duplicate macro argument %s", arg.value);
        StringDestruct(&arg);
        return pos;
      }
    }
    
    // GNU named variadic parameter: `args...` collects the remaining
    // arguments under that name, the same way `...` uses `__VA_ARGS__`.
    size_t after_name = SkipSpacesAndComments(p, pos, line, NULL);
    if (line->value[after_name] == '.' && line->value[after_name + 1] == '.' &&
        line->value[after_name + 2] == '.') {
      *varargs = true;
      StringSet(va_args_name, arg.value);
      StringDestruct(&arg);
      pos = after_name + 3;
      break;
    }

    // Add argument to the set of known arguments.  NewString copies the name,
    // so the temporary read above is no longer needed.
    VectorAppend(args, NewString(arg.value));
    StringDestruct(&arg);
    
    // Check for more arguments.
    pos = SkipSpacesAndComments(p, pos, line, NULL);
    if (line->value[pos] != ',') {
      break;
    }
    pos++;  // Skip comma.
  }
  if (line->value[pos] != ')') {
    PreprocessorError(p, "Missing ')' for function-like macro %s",
                      macro_name->value);
    return pos;
  }
  pos++;  // Skip close paren.
  return pos;
}

static void CheckHashHash(Preprocessor* p, String* rep) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, rep);
  if (CurrentToken(&ti) == PPTOK(hashhash)) {
    PreprocessorError(p, "## is not allowed at start of replacement text");
  }

  // Move to last token
  while (CurrentToken(&ti) != PPTOK(end)) {
    MoveToNextToken(&ti);
  }
  
  // Ending in ## not allowed.
  if (PrevToken(&ti) == PPTOK(hashhash)) {
    PreprocessorError(p, "## is not allowed at end of replacement text");
  }
}

static void CheckVaOpt(Preprocessor* p, String* rep, bool function_like,
                       bool varargs) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, rep);
  while (CurrentToken(&ti) != PPTOK(end)) {
    if (CurrentToken(&ti) != PPTOK(identifier)) {
      MoveToNextToken(&ti);
      continue;
    }

    String spelling = {0};
    GetCurrentTokenSpelling(&ti, &spelling);
    bool is_va_opt = StringEqual(&spelling, "__VA_OPT__");
    StringDestruct(&spelling);
    if (!is_va_opt) {
      MoveToNextToken(&ti);
      continue;
    }

    if (!LanguageSupportsVaOpt()) {
      PreprocessorError(
          p, "__VA_OPT__ requires C23 or C++20 and is not available in this "
             "language mode");
    }
    if (!function_like || !varargs) {
      PreprocessorError(
          p, "__VA_OPT__ may only appear in the replacement list of a "
             "variadic function-like macro");
    }

    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
    if (CurrentToken(&ti) != PPTOK(openparen)) {
      PreprocessorError(p, "__VA_OPT__ must be followed by a parenthesized "
                           "preprocessing-token sequence");
      continue;
    }

    int depth = 1;
    MoveToNextToken(&ti);
    while (CurrentToken(&ti) != PPTOK(end) && depth != 0) {
      if (CurrentToken(&ti) == PPTOK(identifier)) {
        String nested_spelling = {0};
        GetCurrentTokenSpelling(&ti, &nested_spelling);
        if (StringEqual(&nested_spelling, "__VA_OPT__")) {
          PreprocessorError(p,
                            "__VA_OPT__ cannot be nested within __VA_OPT__");
        }
        StringDestruct(&nested_spelling);
      } else if (CurrentToken(&ti) == PPTOK(openparen)) {
        depth++;
      } else if (CurrentToken(&ti) == PPTOK(closeparen)) {
        depth--;
      }
      MoveToNextToken(&ti);
    }
    if (depth != 0) {
      PreprocessorError(p, "Missing ')' in __VA_OPT__");
      return;
    }
  }
}

static void Define(Preprocessor* p, String* line, size_t pos) {
  if (!p->is_compiled_in) {
    // Ignore this if it is #ifed out.
    return;
  }
  
  // Collect the macro name (the identifier after #define) into a string
  String macro_name;

  size_t name_start = pos;
  pos = ReadIdentifier(line, pos, &macro_name);
  size_t name_end = pos;
  String replacement_text;  // Value of macro.
  bool function_like_macro = false;
  bool varargs = false;
  String va_args_name;
  StringInit(&va_args_name, "");

  // Arguments for function-like macro."
  Vector args = {0};

  // No space allowed before open paren for function-like macro.
  if (line->value[pos] == '(') {
    // Function like macro, collect the arguments.
    function_like_macro = true;
    pos = ReadMacroFormalArguments(p, line, pos, &macro_name, &args, &varargs,
                                   &va_args_name);
  }

  // Skip any spaces or comments before the replacement text.
  pos = SkipSpacesAndComments(p, pos, line, NULL);

  // Read the replacement text.  This just reads up the the end of line, which
  // has already been processed by appending all lines ending in \.  Then we
  // need to tokenize the string.
  String raw_replacement_text;
  StringInit(&raw_replacement_text, &line->value[pos]);
  Tokenize(p, &raw_replacement_text, &replacement_text, 0, true, p->lex->assembler_mode, false);
  
  // Check that ## rules are not violated.
  CheckHashHash(p, &replacement_text);
  CheckVaOpt(p, &replacement_text, function_like_macro, varargs);

  // Check if the macro has already been defined and if so, make sure this
  // definition is the same as the old old.
  Macro* macro = HashTableSearch(&p->macros, macro_name.value);
  if (macro == NULL) {
    macro = NewMacro(macro_name.value, function_like_macro, varargs, &args,
                     &replacement_text,
                     NewSourceLocation(p->lex->source, p->lex->source->lineno,
                                       name_start, name_end));
    size_t replacement_end = line->length;
    if (replacement_end < pos) {
      replacement_end = pos;
    }
    macro->replacement_location =
        NewSourceLocation(p->lex->source, p->lex->source->lineno, pos,
                          replacement_end > pos ? replacement_end : name_end);
    StringSetString(&macro->va_args_name, &va_args_name);
    bool macro_inserted = HashTableInsert(&p->macros, macro);
    assert(macro_inserted);
    (void)macro_inserted;
    // NewMacro copied the arg element pointers into the macro; free our temp
    // vector backing (the strings are now owned by the macro).
    VectorDestruct(&args);
  } else {
    if (!MacroEqual(macro, function_like_macro, &args, varargs, &va_args_name,
                    &replacement_text)) {
      const char* filename;
      int lineno;
      int start, end;
      DecodeSourceLocation(macro->location, &filename, &lineno, &start, &end);
      PreprocessorWarning(p, "macro-redefined",
                          "Macro %s redefined; previously"
                          " defined at %s:%d",
                          macro_name.value, filename, lineno);
    }
    macro->undefined = false;
    macro->is_function_like = function_like_macro;
    macro->varargs = varargs;
    StringSetString(&macro->va_args_name, &va_args_name);
    // #undef + #define must replace formals too: Abseil redefines
    // ABSL_INTERNAL_X_VAL(id) as ABSL_INTERNAL_X_VAL(e) with a different
    // replacement that stringifies `#e`.
    StringSet(&macro->replacement_text, replacement_text.value);
    size_t replacement_end = line->length;
    if (replacement_end < pos) {
      replacement_end = pos;
    }
    macro->location = NewSourceLocation(p->lex->source, p->lex->source->lineno,
                                        name_start, name_end);
    macro->replacement_location =
        NewSourceLocation(p->lex->source, p->lex->source->lineno, pos,
                          replacement_end > pos ? replacement_end : name_end);
    // #undef + #define must replace formals too: Abseil redefines
    // ABSL_INTERNAL_X_VAL(id) as ABSL_INTERNAL_X_VAL(e) with a different
    // replacement that stringifies `#e`.
    VectorDestructWithContents(&macro->args,
                               (VectorElementDestructor)StringDestruct,
                               /*free_element=*/true);
    VectorInit(&macro->args);
    VectorCopy(&macro->args, &args);
    VectorDestruct(&args);
  }

  // We're done with these strings, clean up.
  StringDestruct(&macro_name);
  StringDestruct(&va_args_name);
  StringDestruct(&raw_replacement_text);
  StringDestruct(&replacement_text);
}

// Undefine a macro if it has been defined.  No effect if it is not known.
static void Undef(Preprocessor* p, String* line, size_t pos) {
  if (!p->is_compiled_in) {
    return;
  }
  String macro_name;
  pos = ReadIdentifier(line, pos, &macro_name);
  Macro* macro = HashTableSearch(&p->macros, macro_name.value);
  if (macro != NULL) {
    macro->undefined = true;
  }

  pos = SkipSpacesAndComments(p, pos, line, NULL);
  if (pos < line->length) {
    PreprocessorWarning(p, "extra-tokens", "Extra tokens after #undef");
  }
  StringDestruct(&macro_name);
}

// #include processing.

bool PreprocessorParseIncludeFilename(Preprocessor* p, String* line,
                                      size_t* in_out_pos, String* filename,
                                      bool* system_include) {
  size_t end;
  size_t pos = *in_out_pos;
  if (line->value[pos] == '<') {
    // #include <...>.
    *system_include = true;
    pos++;
    end = pos;
    while (end < line->length) {
      if (line->value[end] == '>') {
        break;
      }
      end++;
    }
    if (end == line->length || line->value[end] != '>') {
      PreprocessorError(p, "Missing > for #include filename");
      return false;
    }
  } else if (line->value[pos] == '"') {
    // #include "...".
    pos++;
    end = pos;
    while (end < line->length) {
      if (line->value[end] == '"') {
        break;
      }
      end++;
    }
    if (end == line->length || line->value[end] != '"') {
      PreprocessorError(p, "Missing closing \" for #include filename");
      return false;
    }
  } else {
    PreprocessorError(p, "Bad #include filename; need <...> or \"...\"");
    return false;
  }

  if (end == pos) {
    PreprocessorError(p, "Empty #include filename");
    return false;
  }

  // Now, 'pos' is the start of the filename and 'end' is the character
  // after the end of it.
  size_t filename_length = end - pos;  // Not including \0.

  // Filename of file to find
  StringInitFromSegment(filename, &line->value[pos], filename_length);
  *in_out_pos = end + 1;
  return true;
}

static void PrintSearchDetails(Preprocessor* p, const char* file, bool system_include) {
  (void)system_include;
  ReportNote(NULL, 0, "Looked in the following locations:");
  // `#include <file>` searches `-I` before the system directories, matching
  // the usual implementation search order.
  for (size_t i = 0; i < p->user_include_paths.length; i++) {
    String pathname = {0};
    StringPrintf(&pathname, "%s/%s",
                 ((String*)p->user_include_paths.value.p[i])->value,
                 file);
    ReportNote(NULL, 0, "  %s", pathname.value);
  }
  for (size_t i = 0; i < p->system_include_paths.length; i++) {
    String pathname = {0};
    StringPrintf(&pathname, "%s/%s",
                 ((String*)p->system_include_paths.value.p[i])->value,
                 file);
    ReportNote(NULL, 0, "  %s", pathname.value);
  }

}

// Canonicalizes `path` to an absolute, symlink-resolved path.  Returns a
// freshly malloc'd string the caller must free; falls back to a copy of `path`
// when realpath fails (e.g. the file no longer exists).
static char* CanonicalizePath(const char* path) {
  char* resolved = realpath(path, NULL);
  return resolved != NULL ? resolved : strdup(path);
}

// Returns true if `path` resolves to a file already marked with #pragma once.
static bool PragmaOnceSeen(Preprocessor* p, const char* path) {
  char* canonical = CanonicalizePath(path);
  bool seen = SetContains(&p->pragma_once_files, canonical);
  free(canonical);
  return seen;
}

// Records that the file at `path` carried a #pragma once so later #includes of
// it are skipped.  Ownership of the canonical path transfers to the set, or it
// is freed if the file was already recorded.
static void PragmaOnceAdd(Preprocessor* p, const char* path) {
  char* canonical = CanonicalizePath(path);
  if (SetContains(&p->pragma_once_files, canonical)) {
    free(canonical);
    return;
  }
  SetInsert(&p->pragma_once_files, canonical);
}

// Map `#include <Framework/Header.h>` onto
// `<sdk>/System/Library/Frameworks/Framework.framework/Headers/Header.h`.
static FILE* OpenDarwinFrameworkInclude(const char* filename) {
  if (filename == NULL) {
    return NULL;
  }
  const char* slash = strchr(filename, '/');
  if (slash == NULL || slash == filename || slash[1] == '\0') {
    return NULL;
  }
  size_t framework_len = (size_t)(slash - filename);
  const char* rest = slash + 1;
  const char* candidates[3];
  int n = 0;
  const char* sdkroot = getenv("SDKROOT");
  if (sdkroot != NULL && sdkroot[0] != '\0') {
    candidates[n++] = sdkroot;
  }
  candidates[n++] =
      "/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/"
      "Developer/SDKs/MacOSX.sdk";
  candidates[n++] = "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk";
  for (int i = 0; i < n; i++) {
    char path[4096];
    int written = snprintf(path, sizeof(path),
                           "%s/System/Library/Frameworks/%.*s.framework/Headers/%s",
                           candidates[i], (int)framework_len, filename, rest);
    if (written < 0 || (size_t)written >= sizeof(path)) {
      continue;
    }
    FILE* fp = OpenIncludeFile(path);
    if (fp != NULL) {
      return fp;
    }
  }
  return NULL;
}

static void DoInclude(Preprocessor* p, String* line, size_t pos,
                      size_t start_index) {
  if (!p->is_compiled_in) {
    return;
  }
  
  String tokenized_line;
  // Tokenize, allowing header names.
  Tokenize(p, line, &tokenized_line, pos,  true, false, true);
  ReplaceMacrosInTokenizedLine(p, &tokenized_line, NULL, true);

  TokenIterator ti;
  TokenIteratorInit(&ti, p, &tokenized_line);

  // Computed includes such as `#include FT_CONFIG_CONFIG_H` expand to
  // `<ftconfig.h>` or `"foo.h"`.  Re-tokenize the expansion so the result
  // is recognized as a header name.
  if (CurrentToken(&ti) != PPTOK(literal) &&
      CurrentToken(&ti) != PPTOK(system_header)) {
    String expanded;
    StringInit(&expanded, NULL);
    Detokenize(p, &tokenized_line, &expanded);
    StringDestruct(&tokenized_line);
    Tokenize(p, &expanded, &tokenized_line, 0, true, false, true);
    StringDestruct(&expanded);
    TokenIteratorInit(&ti, p, &tokenized_line);
  }

  String filename;
  bool system_include = false;
  if (CurrentToken(&ti) == PPTOK(literal)) {
    GetCurrentLiteralContent(&ti, &filename);
  } else if (CurrentToken(&ti) == PPTOK(system_header)) {
    GetCurrentTokenSpelling(&ti, &filename);
    system_include = true;
  } else {
    PreprocessorError(p, "#include needs \"filename\" or <filename>");
    StringDestruct(&tokenized_line);
    return;
  }
  
  FILE* fp = NULL;
  bool guarded = false;
  size_t path_index = start_index;
  bool found_in_system_path = false;
  if (!system_include) {
    // Not a system include (#include "...") so search the including file's
    // directory, then the user include paths.
    if (start_index == 0) {
      fp = OpenIncludeBesideCurrentFile(p, &filename, &guarded);
    }
    if (fp == NULL && !guarded) {
      fp = FindFileInPath(p, &p->user_include_paths, &filename, &path_index,
                          &guarded, false);
    }
  } else {
    // `#include <file>` searches `-I` directories before the system paths.
    fp = FindFileInPath(p, &p->user_include_paths, &filename, &path_index,
                        &guarded, false);
  }
  if (fp == NULL && !guarded) {
    // Not found in user include paths or this was a system include
    // (#include <...>).  Search system include paths.
    fp = FindFileInPath(p, &p->system_include_paths, &filename, &path_index,
                        &guarded, true);
    found_in_system_path = fp != NULL;
  }
  if (guarded) {
    // Rereading the file would skip all of it.
    StringDestruct(&filename);
    StringDestruct(&tokenized_line);
    return;
  }
  if (fp == NULL && start_index == 0) {
    // `#include <CoreFoundation/CFTimeZone.h>` is a framework header.  Clang
    // finds it via -iframework as CoreFoundation.framework/Headers/CFTimeZone.h
    // under the SDK.  DaveCC does not model framework search paths, so try
    // that layout after the ordinary system directories.
    fp = OpenDarwinFrameworkInclude(filename.value);
    found_in_system_path = fp != NULL;
  }
  if (fp == NULL) {
    if (start_index != 0) {
      // For #include_next we don't abort if there is no next include file.
      StringDestruct(&filename);
      StringDestruct(&tokenized_line);
      return;
    }
    // There is no point in continuing to compile if we can't find
    // an include file.  This will generated many, many errors for undefined
    // types and functions.
    PreprocessorError(p, "Fatal error: cannot open include file \"%s\"",
                      filename.value);
    PrintSearchDetails(p, filename.value, system_include);
    exit(1);
  }

  // If this file was previously included and contained a #pragma once, skip it
  // entirely (do not push it as a new source).
  if (PragmaOnceSeen(p, filename.value)) {
    fclose(fp);
    StringDestruct(&filename);
    StringDestruct(&tokenized_line);
    return;
  }

  // We have found the include file, process it as if it was inline
  // in the current source.

  // Allocate a new source provider from the include file and push
  // it as the current source in the Lex.
  Source* include_source = NewSourceFromFile(filename.value, fp);
  if (found_in_system_path) {
    SourceMarkSystemHeader(include_source);
  }
  include_source->prev = p->lex->source;
  if (compiler->print_preprocessor) {
    printf("Including file %s\n", filename.value);
  }
  
  // Save current path index and set new current.
  p->lex->source->path_index = compiler->current_include_path_index;
  compiler->current_include_path_index = path_index;

  p->lex->source = include_source;
  
  // Done with this string since the Source will create a new one.
  StringDestruct(&filename);
  
  StringDestruct(&tokenized_line);

  // We have pushed a new Source provider as the current one
  // for Lex so returning from here will cause
  // the Lex to read the first line in this new source.  The
  // include_source object will be deleted by the Lex when it
  // reaches the end of file.  It will then pop the source to the
  // previous one and continue reading lines.
}

static void Include(Preprocessor* p, String* line, size_t pos) {
  DoInclude(p, line, pos, 0);
}

static void IncludeNext(Preprocessor* p, String* line, size_t pos) {
  DoInclude(p, line, pos, p->lex->source->path_index + 1);
}

// Update the is_compiled_in state based on the if_stack.
// An earlier compiled-out block dominates all lower level
// blocks.
static void UpdateState(Preprocessor* p) {
  for (size_t i = 0; i < p->if_stack.length; i++) {
    if (p->if_stack.value.p[i] == NULL || p->if_stack.value.p[i] == (void*)(-1LL)) {
      p->is_compiled_in = false;
      return;
    }
  }
  p->is_compiled_in = true;
}

static bool EvaluatePreprocessorIntegerExpression(Preprocessor* p,
                                                  String* expr_string,
                                                  bool expand_macros,
                                                  int64_t* result,
                                                  bool* result_is_unsigned) {
  // Allow the lexical analyzer to see the controlling expression.
  p->is_compiled_in = true;

  int lineno = p->lex->source->lineno;
  Lex lex;
  Lex* prev_lex = p->lex;
  LexInitFromString(&lex, p->lex->source->filename.value, expr_string, p);
  lex.source->lineno = lineno - 1;      // Will be incremented on first read.
  lex.preprocessor_mode = true;
  lex.suppress_preprocessing = !expand_macros;
  lex.assembler_mode = p->lex->assembler_mode;
  lex.dollar_is_hex = p->lex->dollar_is_hex;
  LexNextToken(&lex);
  
  Syntax syntax;
  SyntaxInit(&syntax, &lex);
  AbortOnErrorState saved_abort = AbortOnErrorBegin();
  bool evaluated = false;
  if (setjmp(error_abort_state) == 0) {
    ASTNode* expr = SyntaxParseExpression(&syntax, 0);
    if (expr != NULL) {
      expr = AnalyzeExpression(expr);
      evaluated = EvaluateIntegerExpression(expr, result);
      if (evaluated && result_is_unsigned != NULL) {
        *result_is_unsigned =
            expr->type != NULL && TypeIsUnsigned(expr->type);
      }
      // This expression AST is a throwaway used only to compute the #if
      // condition; release it so its type records aren't leaked.
      ASTNodeDelete(expr);
    }
  }
  AbortOnErrorEnd(saved_abort);
  SyntaxDestruct(&syntax);
  // The source borrows the caller-owned expression string, so we can't let
  // SourceDestruct free it (it would free a non-owned string).  Detach the
  // source, destruct the rest of the lexer, then free the source struct and
  // its own strings by hand.
  Source* src = lex.source;
  lex.source = NULL;
  LexDestruct(&lex);
  StringDestruct(&src->filename);
  StringDestruct(&src->original);
  free(src);
  p->lex = prev_lex;

  return evaluated;
}

static void* EvaluateExpression(Preprocessor* p, String* expr_string) {
  static int true_value;
  int64_t value = 0;
  if (!EvaluatePreprocessorIntegerExpression(p, expr_string, true, &value,
                                             NULL)) {
    return NULL;
  }
  return value == 0 ? NULL : &true_value;
}

typedef struct {
  String filename;
  bool system_resource;
  bool unsupported_parameter;
  bool has_limit;
  bool has_offset;
  bool has_prefix;
  bool has_suffix;
  bool has_if_empty;
  uint64_t limit;
  uint64_t offset;
  String prefix;
  String suffix;
  String if_empty;
} EmbedRequest;

static void EmbedRequestDestruct(EmbedRequest* request) {
  StringDestruct(&request->filename);
  StringDestruct(&request->prefix);
  StringDestruct(&request->suffix);
  StringDestruct(&request->if_empty);
}

static bool TokenSpellingEqual(TokenIterator* ti, const char* spelling) {
  String actual = {0};
  GetCurrentTokenSpelling(ti, &actual);
  bool equal = StringEqual(&actual, spelling);
  StringDestruct(&actual);
  return equal;
}

// Collects a pp-balanced-token-seq from a parenthesized embed parameter.  The
// iterator must initially point at the opening parenthesis and is left after
// its matching close.  Delimiters inside literals are part of one literal token
// and therefore do not participate in balancing.
static bool CollectEmbedParameter(Preprocessor* p, TokenIterator* ti,
                                  String* contents) {
  StringInit(contents, NULL);
  if (CurrentToken(ti) != PPTOK(openparen)) {
    PreprocessorError(p, "Expected '(' after #embed parameter name");
    return false;
  }
  MoveToNextToken(ti);

  String delimiters = {0};
  StringAppendChar(&delimiters, '(');
  while (CurrentToken(ti) != PPTOK(end)) {
    PreprocessingToken token = CurrentToken(ti);

    String spelling = {0};
    if (token == PPTOK(openparen)) {
      StringAppendChar(&spelling, '(');
    } else if (token == PPTOK(closeparen)) {
      StringAppendChar(&spelling, ')');
    } else if (token == PPTOK(other_char) ||
               token == PPTOK(other_string)) {
      GetCurrentTokenSpelling(ti, &spelling);
    }

    for (size_t i = 0; i < spelling.length; i++) {
      char ch = spelling.value[i];
      if (i + 1 < spelling.length) {
        char next = spelling.value[i + 1];
        if (ch == '<' && next == ':') {
          ch = '[';
          i++;
        } else if (ch == ':' && next == '>') {
          ch = ']';
          i++;
        } else if (ch == '<' && next == '%') {
          ch = '{';
          i++;
        } else if (ch == '%' && next == '>') {
          ch = '}';
          i++;
        }
      }
      if (ch == '(' || ch == '[' || ch == '{') {
        StringAppendChar(&delimiters, ch);
        continue;
      }
      if (ch != ')' && ch != ']' && ch != '}') {
        continue;
      }
      char expected =
          ch == ')' ? '(' : (ch == ']' ? '[' : '{');
      if (delimiters.length == 0 ||
          delimiters.value[delimiters.length - 1] != expected) {
        PreprocessorError(p, "Unbalanced delimiters in #embed parameter");
        StringDestruct(&spelling);
        StringDestruct(&delimiters);
        return false;
      }
      delimiters.length--;
      delimiters.value[delimiters.length] = '\0';
      if (delimiters.length == 0) {
        StringDestruct(&spelling);
        StringDestruct(&delimiters);
        MoveToNextToken(ti);
        return true;
      }
    }
    StringDestruct(&spelling);

    AppendCurrentToken(ti, contents);
    MoveToNextToken(ti);
  }
  StringDestruct(&delimiters);
  PreprocessorError(p, "Missing or unbalanced ')' in #embed parameter");
  return false;
}

static bool EmbedIntegerExpressionHasForbiddenProbe(Preprocessor* p,
                                                    String* tokens) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  while (CurrentToken(&ti) != PPTOK(end)) {
    if (CurrentToken(&ti) == PPTOK(defined)) {
      return true;
    }
    if (CurrentToken(&ti) == PPTOK(identifier)) {
      String name = {0};
      GetCurrentTokenSpelling(&ti, &name);
      bool forbidden = StringEqual(&name, "__has_include") ||
                       StringEqual(&name, "__has_cpp_attribute") ||
                       StringEqual(&name, "__has_embed");
      StringDestruct(&name);
      if (forbidden) {
        return true;
      }
    }
    MoveToNextToken(&ti);
  }
  return false;
}

static bool EvaluateEmbedIntegerParameter(Preprocessor* p, const char* name,
                                          String* tokens, uint64_t* value) {
  if (tokens->length == 0) {
    PreprocessorError(p, "#embed %s parameter needs an expression", name);
    return false;
  }
  if (EmbedIntegerExpressionHasForbiddenProbe(p, tokens)) {
    PreprocessorError(
        p, "#embed %s expression cannot use a preprocessor probe", name);
    return false;
  }

  String expression = {0};
  Detokenize(p, tokens, &expression);
  StringAppend(&expression, "\n\n");
  int errors_before = NumErrors();
  int64_t signed_value = 0;
  bool is_unsigned = false;
  bool evaluated = EvaluatePreprocessorIntegerExpression(
      p, &expression, false, &signed_value, &is_unsigned);
  StringDestruct(&expression);
  if (!evaluated) {
    if (NumErrors() == errors_before) {
      PreprocessorError(p, "#embed %s parameter is not an integer constant",
                        name);
    }
    return false;
  }
  if (!is_unsigned && signed_value < 0) {
    PreprocessorError(p, "#embed %s parameter cannot be negative", name);
    return false;
  }
  *value = (uint64_t)signed_value;
  return true;
}

static bool ParseEmbedRequest(Preprocessor* p, String* tokens,
                              EmbedRequest* request) {
  memset(request, 0, sizeof(*request));
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  SkipSpaceTokens(&ti);

  if (CurrentToken(&ti) == PPTOK(literal)) {
    GetCurrentLiteralContent(&ti, &request->filename);
  } else if (CurrentToken(&ti) == PPTOK(system_header)) {
    GetCurrentTokenSpelling(&ti, &request->filename);
    request->system_resource = true;
  } else {
    PreprocessorError(p, "#embed needs \"resource\" or <resource>");
    return false;
  }
  if (request->filename.length == 0) {
    PreprocessorError(p, "#embed resource name cannot be empty");
    EmbedRequestDestruct(request);
    memset(request, 0, sizeof(*request));
    return false;
  }
  MoveToNextToken(&ti);

  while (true) {
    SkipSpaceTokens(&ti);
    if (CurrentToken(&ti) == PPTOK(end)) {
      return true;
    }
    if (CurrentToken(&ti) != PPTOK(identifier)) {
      PreprocessorError(p, "Invalid token after #embed resource name");
      EmbedRequestDestruct(request);
      memset(request, 0, sizeof(*request));
      return false;
    }

    String name = {0};
    GetCurrentTokenSpelling(&ti, &name);
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);

    // Vendor parameters have the form vendor::name with optional arguments.
    // DaveCC does not currently support any, but __has_embed must report
    // NOT_FOUND rather than reject a syntactically valid unsupported parameter.
    if (CurrentToken(&ti) == PPTOK(other_string) &&
        TokenSpellingEqual(&ti, "::")) {
      MoveToNextToken(&ti);
      SkipSpaceTokens(&ti);
      if (CurrentToken(&ti) != PPTOK(identifier)) {
        PreprocessorError(p, "Expected parameter name after '::' in #embed");
        StringDestruct(&name);
        EmbedRequestDestruct(request);
        memset(request, 0, sizeof(*request));
        return false;
      }
      MoveToNextToken(&ti);
      SkipSpaceTokens(&ti);
      if (CurrentToken(&ti) == PPTOK(openparen)) {
        String ignored = {0};
        bool collected = CollectEmbedParameter(p, &ti, &ignored);
        StringDestruct(&ignored);
        if (!collected) {
          StringDestruct(&name);
          EmbedRequestDestruct(request);
          memset(request, 0, sizeof(*request));
          return false;
        }
      }
      request->unsupported_parameter = true;
      StringDestruct(&name);
      continue;
    }

    String contents = {0};
    if (!CollectEmbedParameter(p, &ti, &contents)) {
      StringDestruct(&name);
      StringDestruct(&contents);
      EmbedRequestDestruct(request);
      memset(request, 0, sizeof(*request));
      return false;
    }

    bool ok = true;
    if (StringEqual(&name, "limit")) {
      if (request->has_limit) {
        PreprocessorError(p, "Duplicate #embed limit parameter");
        ok = false;
      } else {
        request->has_limit = true;
        ok = EvaluateEmbedIntegerParameter(p, "limit", &contents,
                                           &request->limit);
      }
    } else if (StringEqual(&name, "offset") &&
               CompilerCXXAtLeast(kLanguageStandardCXX29)) {
      if (request->has_offset) {
        PreprocessorError(p, "Duplicate #embed offset parameter");
        ok = false;
      } else {
        request->has_offset = true;
        ok = EvaluateEmbedIntegerParameter(p, "offset", &contents,
                                           &request->offset);
      }
    } else if (StringEqual(&name, "prefix")) {
      if (request->has_prefix) {
        PreprocessorError(p, "Duplicate #embed prefix parameter");
        ok = false;
      } else {
        request->has_prefix = true;
        Detokenize(p, &contents, &request->prefix);
      }
    } else if (StringEqual(&name, "suffix")) {
      if (request->has_suffix) {
        PreprocessorError(p, "Duplicate #embed suffix parameter");
        ok = false;
      } else {
        request->has_suffix = true;
        Detokenize(p, &contents, &request->suffix);
      }
    } else if (StringEqual(&name, "if_empty")) {
      if (request->has_if_empty) {
        PreprocessorError(p, "Duplicate #embed if_empty parameter");
        ok = false;
      } else {
        request->has_if_empty = true;
        Detokenize(p, &contents, &request->if_empty);
      }
    } else {
      PreprocessorError(p, "Unknown #embed parameter %s", name.value);
      ok = false;
    }
    StringDestruct(&contents);
    StringDestruct(&name);
    if (!ok) {
      EmbedRequestDestruct(request);
      memset(request, 0, sizeof(*request));
      return false;
    }
  }
  return true;
}

// Macro-expand an embed operand once, while protecting a directly written
// header-name from expansion.  Retokenizing afterward also recognizes a
// header-name produced by a macro.
static void PrepareEmbedTokens(Preprocessor* p, String* text, size_t start,
                               String* tokens) {
  Tokenize(p, text, tokens, start, true, p->lex->assembler_mode, true);
  ReplaceMacrosInTokenizedLine(p, tokens, NULL, true);
  String expanded = {0};
  Detokenize(p, tokens, &expanded);
  StringDestruct(tokens);
  Tokenize(p, &expanded, tokens, 0, true, p->lex->assembler_mode, true);
  StringDestruct(&expanded);
}

typedef enum {
  kEmbedResourceNotFound,
  kEmbedResourceOpened,
  kEmbedResourceUnprocessable,
} EmbedResourceOpenResult;

static EmbedResourceOpenResult OpenEmbedResourceInPath(
    Vector* path, String* filename, FILE** result) {
  for (size_t i = 0; i < path->length; i++) {
    String pathname = {0};
    StringPrintf(&pathname, "%s/%s", ((String*)path->value.p[i])->value,
                 filename->value);

    struct stat st;
    if (stat(pathname.value, &st) != 0) {
      int stat_error = errno;
      if (stat_error == ENOENT || stat_error == ENOTDIR) {
        StringDestruct(&pathname);
        continue;
      }
      StringSetString(filename, &pathname);
      StringDestruct(&pathname);
      return kEmbedResourceUnprocessable;
    }
    if (!S_ISREG(st.st_mode)) {
      StringSetString(filename, &pathname);
      StringDestruct(&pathname);
      return kEmbedResourceUnprocessable;
    }

    FILE* fp = fopen(pathname.value, "rb");
    if (fp == NULL) {
      StringSetString(filename, &pathname);
      StringDestruct(&pathname);
      return kEmbedResourceUnprocessable;
    }
    StringSetString(filename, &pathname);
    StringDestruct(&pathname);
    *result = fp;
    return kEmbedResourceOpened;
  }
  return kEmbedResourceNotFound;
}

static EmbedResourceOpenResult OpenEmbedResource(Preprocessor* p,
                                                 String* filename,
                                                 bool system_resource,
                                                 FILE** result) {
  *result = NULL;
  EmbedResourceOpenResult open_result = kEmbedResourceNotFound;
  if (!system_resource) {
    open_result =
        OpenEmbedResourceInPath(&p->user_include_paths, filename, result);
  }
  if (open_result == kEmbedResourceNotFound) {
    open_result =
        OpenEmbedResourceInPath(&p->system_include_paths, filename, result);
  }
  return open_result;
}

static bool GetEmbedResourceRange(Preprocessor* p, FILE* fp,
                                  const EmbedRequest* request,
                                  size_t* offset, size_t* count) {
  if (fseek(fp, 0, SEEK_END) != 0) {
    PreprocessorError(p, "Cannot determine #embed resource size");
    return false;
  }
  long end = ftell(fp);
  if (end < 0) {
    PreprocessorError(p, "Cannot determine #embed resource size");
    return false;
  }
  uint64_t size = (uint64_t)end;
  uint64_t actual_offset =
      !request->has_offset
          ? 0
          : (request->offset < size ? request->offset : size);
  uint64_t remaining = size - actual_offset;
  uint64_t actual_count =
      request->has_limit && request->limit < remaining ? request->limit
                                                       : remaining;
  if (actual_count > SIZE_MAX) {
    PreprocessorError(p, "#embed resource is too large for this compiler");
    return false;
  }
  *offset = (size_t)actual_offset;
  *count = (size_t)actual_count;
  return true;
}

static int ProbeEmbedResource(Preprocessor* p, EmbedRequest* request) {
  FILE* fp = NULL;
  EmbedResourceOpenResult open_result = OpenEmbedResource(
      p, &request->filename, request->system_resource, &fp);
  if (open_result == kEmbedResourceNotFound) {
    return 0;
  }
  if (open_result == kEmbedResourceUnprocessable) {
    PreprocessorError(p, "#embed resource \"%s\" cannot be processed",
                      request->filename.value);
    return 0;
  }
  if (request->unsupported_parameter) {
    fclose(fp);
    return 0;  // __STDC_EMBED_NOT_FOUND__
  }
  size_t offset = 0;
  size_t count = 0;
  bool usable = GetEmbedResourceRange(p, fp, request, &offset, &count);
  fclose(fp);
  if (!usable) {
    return 0;
  }
  return count == 0 ? 2 : 1;
}

static void Embed(Preprocessor* p, String* line, size_t pos) {
  if (!p->is_compiled_in) {
    return;
  }
  if (!LanguageSupportsEmbed()) {
    PreprocessorError(p, "Invalid preprocessor directive embed");
    return;
  }

  String tokens = {0};
  PrepareEmbedTokens(p, line, pos, &tokens);
  EmbedRequest request;
  if (!ParseEmbedRequest(p, &tokens, &request)) {
    StringDestruct(&tokens);
    return;
  }
  StringDestruct(&tokens);
  if (request.unsupported_parameter) {
    PreprocessorError(p, "Unsupported implementation-defined #embed parameter");
    EmbedRequestDestruct(&request);
    return;
  }

  FILE* fp = NULL;
  EmbedResourceOpenResult open_result = OpenEmbedResource(
      p, &request.filename, request.system_resource, &fp);
  if (open_result == kEmbedResourceNotFound) {
    PreprocessorError(p, "Cannot open #embed resource \"%s\"",
                      request.filename.value);
    PrintSearchDetails(p, request.filename.value, request.system_resource);
    EmbedRequestDestruct(&request);
    return;
  }
  if (open_result == kEmbedResourceUnprocessable) {
    PreprocessorError(p, "#embed resource \"%s\" cannot be processed",
                      request.filename.value);
    EmbedRequestDestruct(&request);
    return;
  }

  size_t offset = 0;
  size_t count = 0;
  int errors_before = NumErrors();
  if (!GetEmbedResourceRange(p, fp, &request, &offset, &count) ||
      fseek(fp, (long)offset, SEEK_SET) != 0) {
    if (NumErrors() == errors_before) {
      PreprocessorError(p, "Cannot seek in #embed resource \"%s\"",
                        request.filename.value);
    }
    fclose(fp);
    EmbedRequestDestruct(&request);
    return;
  }

  String output = {0};
  if (count == 0) {
    if (request.has_if_empty) {
      StringAppendString(&output, &request.if_empty);
    }
  } else {
    if (request.has_prefix) {
      StringAppendString(&output, &request.prefix);
    }
    for (size_t i = 0; i < count; i++) {
      int byte = fgetc(fp);
      if (byte == EOF) {
        PreprocessorError(p, "Unexpected end of #embed resource \"%s\"",
                          request.filename.value);
        StringDestruct(&output);
        fclose(fp);
        EmbedRequestDestruct(&request);
        return;
      }
      if (i != 0) {
        StringAppendChar(&output, ',');
      }
      StringPrintf(&output, "%d", byte);
    }
    if (request.has_suffix) {
      StringAppendString(&output, &request.suffix);
    }
  }
  fclose(fp);

  StringSetString(line, &output);
  StringDestruct(&output);
  p->directive_produced_output = true;
  EmbedRequestDestruct(&request);
}

// #if processing.
static void If(Preprocessor* p, String* line, size_t pos) {
  // #if processing needs to evaluate the expression only if the current
  // state of conditional processing is true.
  if (!p->is_compiled_in) {
    VectorPush(&p->if_stack, NULL);
    return;
  }

  String controlling_expr;
  StringInit(&controlling_expr, &line->value[pos]);
  StringAppend(&controlling_expr, "\n\n");

  void* controlling_value = EvaluateExpression(p, &controlling_expr);
  VectorPush(&p->if_stack, controlling_value);
  StringDestruct(&controlling_expr);

  // Update is is_compiled_in state.
  UpdateState(p);
}

static void Endif(Preprocessor* p, String* line, size_t pos) {
  if (p->if_stack.length == 0) {
    PreprocessorError(p, "Extraneous #endif");
    return;
  }
  VectorPop(&p->if_stack);
  pos = SkipSpacesAndComments(p, pos, line, NULL);
  if (pos < line->length) {
    PreprocessorWarning(p, "extra-tokens", "Extra tokens after #endif");
  }
  UpdateState(p);
}

bool PreprocessorMacroNameIsDefined(Preprocessor* p, String* name) {
  if (StringEqual(name, "__has_embed")) {
    return LanguageSupportsEmbed();
  }
  if (StringEqual(name, "__has_c_attribute")) {
    return CompilerCAtLeast(kLanguageStandardC23);
  }
  if (StringEqual(name, "__has_include") ||
      StringEqual(name, "__has_include_next") ||
      StringEqual(name, "__has_builtin") ||
      StringEqual(name, "__has_attribute") ||
      StringEqual(name, "__has_cpp_attribute") ||
      StringEqual(name, "__has_feature")) {
    return true;
  }
  Macro* macro = HashTableSearch(&p->macros, name->value);
  return macro != NULL && !macro->undefined;
}

static void Ifndef(Preprocessor* p, String* line, size_t pos) {
  static int macro_not_defined;

  String macro_name;
  pos = ReadIdentifier(line, pos, &macro_name);
  if (macro_name.length == 0) {
    PreprocessorError(p, "Expected macro name after #ifndef");
    // An empty macro name will always be missing.
  }
 
  VectorPush(&p->if_stack, PreprocessorMacroNameIsDefined(p, &macro_name)
                                ? NULL : &macro_not_defined);
  StringDestruct(&macro_name);

  pos = SkipSpacesAndComments(p, pos, line, NULL);
  if (pos < line->length) {
    PreprocessorWarning(p, "extra-tokens", "Extra tokens after #ifndef");
  }
  UpdateState(p);
}

static void Ifdef(Preprocessor* p, String* line, size_t pos) {
  static int macro_defined;

  String macro_name;
  pos = ReadIdentifier(line, pos, &macro_name);
  if (macro_name.length == 0) {
    PreprocessorError(p, "Expected macro name after #ifdef");
    // An empty macro name will always be missing from the table
    // of macros so it won't be found.
  }
  VectorPush(&p->if_stack,
             PreprocessorMacroNameIsDefined(p, &macro_name)
                 ? &macro_defined
                 : NULL);
  StringDestruct(&macro_name);

  pos = SkipSpacesAndComments(p, pos, line, NULL);
  if (pos < line->length) {
    PreprocessorWarning(p, "extra-tokens", "Extra tokens after #ifdef");
  }
  UpdateState(p);
}

static void Elif(Preprocessor* p, String* line, size_t pos) {
  if (p->if_stack.length == 0) {
    PreprocessorError(p, "#elif outside #if..#endif");
    return;
  }

  // #elif needs to evaluate its expression only if the current #if
  // block hasn't ever been compiled in.  This is determined by looking
  // at the top of the if_stack.
  // There are 3 cases:
  // 1. NULL: the #if block has never been compiled in
  // 2. -1: the #if block has been compiled in and all subsequent #elif and
  //        #else are compiled out
  // 3. other value: the most recent #if or #elif was compiled in and we
  //                 now compile out all subsequent blocks.
  void* top_value = p->if_stack.value.p[p->if_stack.length - 1];
  if (top_value == NULL) {
    // Need to evaulate expression.
  } else if (top_value == (void*)(-1LL)) {
    // The #if..#elif... sequence was compiled in at some point.  Leave this
    // as is on the stack.
    return;
  } else {
    // Replace the top of the if_stack with -1 to tell all subsequent #elif
    // and #else that this #if block has been compiled in.
    p->if_stack.value.p[p->if_stack.length - 1] = (void*)(-1LL);
    UpdateState(p);
    return;
  }

  String controlling_expr;
  StringInit(&controlling_expr, &line->value[pos]);
  StringAppend(&controlling_expr, "\n\n");

  void* controlling_value = EvaluateExpression(p, &controlling_expr);

  // Replace the top of the if_stack with the new controlling value.
  p->if_stack.value.p[p->if_stack.length - 1] = controlling_value;

  StringDestruct(&controlling_expr);

  UpdateState(p);
}

static void ElifMacroTest(Preprocessor* p, String* line, size_t pos,
                          bool require_defined, const char* directive) {
  static int condition_true;

  if (!LanguageSupportsElifdef()) {
    PreprocessorError(p, "Invalid preprocessor directive %s", directive);
    return;
  }
  if (p->if_stack.length == 0) {
    PreprocessorError(p, "#%s outside #if..#endif", directive);
    return;
  }

  void* top_value = p->if_stack.value.p[p->if_stack.length - 1];
  if (top_value == (void*)(-1LL)) {
    return;
  }
  if (top_value != NULL) {
    p->if_stack.value.p[p->if_stack.length - 1] = (void*)(-1LL);
    UpdateState(p);
    return;
  }

  String macro_name;
  pos = ReadIdentifier(line, pos, &macro_name);
  if (macro_name.length == 0) {
    PreprocessorError(p, "Expected macro name after #%s", directive);
  }
  bool is_defined = PreprocessorMacroNameIsDefined(p, &macro_name);
  p->if_stack.value.p[p->if_stack.length - 1] =
      require_defined ? (is_defined ? &condition_true : NULL)
                      : (is_defined ? NULL : &condition_true);
  StringDestruct(&macro_name);

  pos = SkipSpacesAndComments(p, pos, line, NULL);
  if (pos < line->length) {
    PreprocessorWarning(p, "extra-tokens", "Extra tokens after #%s",
                        directive);
  }
  UpdateState(p);
}

static void Elifdef(Preprocessor* p, String* line, size_t pos) {
  ElifMacroTest(p, line, pos, true, "elifdef");
}

static void Elifndef(Preprocessor* p, String* line, size_t pos) {
  ElifMacroTest(p, line, pos, false, "elifndef");
}

static void Else(Preprocessor* p, String* line, size_t pos) {
  static int inverted_value;

  if (p->if_stack.length == 0) {
    PreprocessorError(p, "#else outside #if..#endif");
    return;
  }
  // #else sets the top of the if_stack to true only if it current
  // has the value NULL (meaning that no #if or #elif block was compiled in)
  void* top_value = p->if_stack.value.p[p->if_stack.length - 1];
  p->if_stack.value.p[p->if_stack.length - 1] =
      top_value == NULL ? &inverted_value : NULL;

  pos = SkipSpacesAndComments(p, pos, line, NULL);
  if (pos < line->length) {
    PreprocessorWarning(p, "extra-tokens", "Extra tokens after #else");
  }
  UpdateState(p);
}

static void Line(Preprocessor* p, String* line, size_t pos) {
  if (!p->is_compiled_in) {
    return;
  }
  String tokenized_line;
  Tokenize(p, line, &tokenized_line, pos, true, false, false);
  ReplaceMacrosInTokenizedLine(p, &tokenized_line, NULL, true);
  
  TokenIterator ti;
  TokenIteratorInit(&ti, p, &tokenized_line);
  
  int lineno = -1;
  bool error = false;
  
  // Need a line number as a simple digit sequence.
  if (CurrentToken(&ti) == PPTOK(number)) {
    String spelling;
    GetCurrentTokenSpelling(&ti, &spelling);
    uint64_t parsed_lineno = 0;
    for (size_t i = 0; i < spelling.length; i++) {
      if (!isdigit((unsigned char)spelling.value[i])) {
        PreprocessorError(p, "#line needs a simple digit sequence");
        error = true;
        break;
      }
      unsigned digit = (unsigned)(spelling.value[i] - '0');
      if (parsed_lineno > (UINT64_MAX - digit) / 10) {
        PreprocessorError(p, "#line number is too large");
        error = true;
        break;
      }
      parsed_lineno = parsed_lineno * 10 + digit;
    }
    if (!error && (parsed_lineno == 0 || parsed_lineno > INT_MAX)) {
      PreprocessorError(
          p, "#line number must be between 1 and %d", INT_MAX);
      error = true;
    } else if (!error) {
      lineno = (int)parsed_lineno;
    }
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
    StringDestruct(&spelling);
  }
  if (!error && lineno < 0) {
    PreprocessorError(p, "#line directive requires a positive integer line number");
    error = true;
  }
  String filename;
  bool filename_set = false;
  if (!error && CurrentToken(&ti) == PPTOK(literal)) {
    GetCurrentLiteralContent(&ti, &filename);
    filename_set = true;
  }
  
  if (!error) {
    // Set the line number in the source.
    p->lex->source->lineno = lineno - 1;     // Next line will have this number.

    if (filename_set) {
      StringSetString(&p->lex->source->filename, &filename);
      p->lex->source->file_index = -1;
      StringDestruct(&filename);
    }
  }
  StringDestruct(&tokenized_line);
}

static void Error(Preprocessor* p, String* line, size_t pos) {
  if (!p->is_compiled_in) {
    return;
  }
  String error = {0};
  StringAppend(&error, &line->value[pos]);  // Rest of line
  PreprocessorError(p, "%s", error.value);
  StringDestruct(&error);
}

// C++23 [cpp.error].  DaveCC also accepts #warning as an extension in earlier
// language modes, matching its historical behavior and mainstream compilers.
// The pp-token sequence is intentionally not macro-expanded.
static void Warning(Preprocessor* p, String* line, size_t pos) {
  if (!p->is_compiled_in) {
    return;
  }
  String warning = {0};
  StringAppend(&warning, &line->value[pos]);  // Rest of line
  PreprocessorWarning(p, "preprocessor", "%s", warning.value);
  StringDestruct(&warning);
}

static bool MatchIdentifierToken(TokenIterator* ti, const char* spelling) {
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) == PPTOK(identifier)) {
    String v;
    GetCurrentTokenSpelling(ti, &v);
    bool match = StringEqual(&v, spelling);
    StringDestruct(&v);
    if (match) {
      MoveToNextToken(ti);
    }
    return match;
  }
  return false;
}

static bool GetIdentifierToken(TokenIterator* ti, String* spelling) {
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) == PPTOK(identifier)) {
    GetCurrentTokenSpelling(ti, spelling);
    MoveToNextToken(ti);
    return true;
  }
  return false;
}

// Deep-clone macro `m` (which may be NULL or undefined) for the push_macro
// stack.  The clone always carries `name`; if `m` is NULL the clone records
// that the macro was not defined.
static Macro* SnapshotMacro(Macro* m, const char* name) {
  Vector* args = NewVector();
  String empty;
  StringInit(&empty, "");
  String* rep = &empty;
  bool fn = false;
  bool va = false;
  SourceLocation loc = SOURCE_LOCATION_COMMAND_LINE;
  if (m != NULL) {
    for (size_t i = 0; i < m->args.length; i++) {
      VectorAppend(args, NewString(((String*)m->args.value.p[i])->value));
    }
    rep = &m->replacement_text;
    fn = m->is_function_like;
    va = m->varargs;
    loc = m->location;
  }
  Macro* c = NewMacro(name, fn, va, args, rep, loc);
  if (m != NULL) {
    c->replacement_location = m->replacement_location;
    StringSetString(&c->va_args_name, &m->va_args_name);
  }
  c->undefined = (m == NULL) ? true : m->undefined;
  StringDestruct(&empty);
  // NewMacro copied the element pointers into c->args; free our temp vector.
  VectorDestruct(args);
  free(args);
  return c;
}

static void PushMacro(Preprocessor* p, const char* name) {
  Macro* cur = HashTableSearch(&p->macros, (char*)name);
  VectorAppend(&p->macro_stack, SnapshotMacro(cur, name));
}

static void PopMacro(Preprocessor* p, const char* name) {
  // Find the most recently pushed snapshot for this name.
  int idx = -1;
  for (int i = (int)p->macro_stack.length - 1; i >= 0; i--) {
    Macro* s = p->macro_stack.value.p[i];
    if (StringEqual(&s->name, name)) {
      idx = i;
      break;
    }
  }
  if (idx < 0) {
    return;   // No matching push; ignore.
  }
  Macro* snap = p->macro_stack.value.p[idx];
  for (size_t i = (size_t)idx; i + 1 < p->macro_stack.length; i++) {
    p->macro_stack.value.p[i] = p->macro_stack.value.p[i + 1];
  }
  p->macro_stack.length--;

  Macro* cur = HashTableSearch(&p->macros, (char*)name);
  if (cur != NULL) {
    StringSet(&cur->replacement_text, snap->replacement_text.value);
    cur->is_function_like = snap->is_function_like;
    cur->varargs = snap->varargs;
    StringSetString(&cur->va_args_name, &snap->va_args_name);
    cur->undefined = snap->undefined;
    cur->location = snap->location;
    for (size_t i = 0; i < cur->args.length; i++) {
      StringDelete((String*)cur->args.value.p[i]);
    }
    VectorClear(&cur->args);
    for (size_t i = 0; i < snap->args.length; i++) {
      VectorAppend(&cur->args,
                   NewString(((String*)snap->args.value.p[i])->value));
    }
  } else if (!snap->undefined) {
    HashTableInsert(&p->macros, SnapshotMacro(snap, name));
  }
  MacroDestruct(snap);
  free(snap);
}

// Parse a pragma argument of the form ("name") and return the quoted name.
static bool GetPragmaMacroArg(TokenIterator* ti, String* name) {
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(openparen)) {
    return false;
  }
  MoveToNextToken(ti);
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(literal)) {
    return false;
  }
  GetCurrentLiteralContent(ti, name);
  MoveToNextToken(ti);
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) == PPTOK(closeparen)) {
    MoveToNextToken(ti);
  }
  return true;
}

// Reads the message argument of a #pragma message / #pragma GCC warning /
// #pragma GCC error directive.  Accepts both the bare form ("text") and the
// parenthesized form (("text")), and concatenates adjacent string literals
// (e.g. "a" "b").  Returns true and stores the (unquoted) text in *out on
// success; leaves the iterator just past the consumed tokens.
static bool GetPragmaMessageString(TokenIterator* ti, String* out) {
  SkipSpaceTokens(ti);
  bool paren = CurrentToken(ti) == PPTOK(openparen);
  if (paren) {
    MoveToNextToken(ti);
    SkipSpaceTokens(ti);
  }
  if (CurrentToken(ti) != PPTOK(literal)) {
    return false;
  }
  bool got = false;
  while (CurrentToken(ti) == PPTOK(literal)) {
    String piece = {0};
    GetCurrentLiteralContent(ti, &piece);
    StringAppend(out, piece.value);
    StringDestruct(&piece);
    MoveToNextToken(ti);
    SkipSpaceTokens(ti);
    got = true;
  }
  if (paren && CurrentToken(ti) == PPTOK(closeparen)) {
    MoveToNextToken(ti);
  }
  return got;
}

// Handles the tail of a "#pragma <vendor> diagnostic ..." directive, with the
// iterator positioned just after the vendor token.  Supports push, pop, and
// ignored/warning/error "-W<name>", honoring a named warning only when the
// vendor recognizes it.
static void HandleDiagnosticPragma(TokenIterator* ti, DiagnosticVendor vendor) {
  if (!MatchIdentifierToken(ti, "diagnostic")) {
    // Some other vendor pragma we don't implement; ignore it.
    return;
  }
  if (MatchIdentifierToken(ti, "push")) {
    DiagnosticPush();
    return;
  }
  if (MatchIdentifierToken(ti, "pop")) {
    if (compiler->diagnostic_stack.length == 0) {
      PreprocessorWarning(ti->p, "unknown-pragmas",
                          "pragma diagnostic pop without matching push");
    }
    DiagnosticPop();
    return;
  }

  enum { kIgnore, kWarn, kError } action;
  if (MatchIdentifierToken(ti, "ignored")) {
    action = kIgnore;
  } else if (MatchIdentifierToken(ti, "warning")) {
    action = kWarn;
  } else if (MatchIdentifierToken(ti, "error")) {
    action = kError;
  } else {
    // Unknown/unsupported action (e.g. clang's "fatal"); ignore.
    return;
  }

  // The diagnostic is named by a string literal such as "-Wunused-variable".
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(literal)) {
    return;
  }
  String spelling = {0};
  GetCurrentLiteralContent(ti, &spelling);
  MoveToNextToken(ti);

  const char* name = spelling.value;
  if (name[0] == '-' && name[1] == 'W' && DiagnosticVendorKnowsWarning(vendor, name + 2)) {
    name += 2;
    switch (action) {
      case kIgnore:
        DiagnosticIgnore(name);
        break;
      case kWarn:
        DiagnosticWarn(name);
        break;
      case kError:
        DiagnosticError(name);
        break;
    }
  }
  StringDestruct(&spelling);
}

// Reads a non-negative integer token, returning true and storing the value in
// *out on success.  Leaves the iterator unmoved on failure.
static bool GetNumberToken(TokenIterator* ti, int* out) {
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(number)) {
    return false;
  }
  String spelling = {0};
  GetCurrentTokenSpelling(ti, &spelling);
  *out = atoi(spelling.value);
  StringDestruct(&spelling);
  MoveToNextToken(ti);
  return true;
}

// Handles "#pragma pack(...)" in the GCC/MSVC style, with the iterator
// positioned just after the "pack" token.  Supported forms:
//   pack(n)            set the member-alignment cap to n
//   pack()             reset to the default (no cap)
//   pack(push)         save the current value
//   pack(push, n)      save the current value, then set the cap to n
//   pack(pop)          restore the most recently saved value
static void HandlePackPragma(TokenIterator* ti) {
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(openparen)) {
    return;
  }
  MoveToNextToken(ti);

  if (MatchIdentifierToken(ti, "push")) {
    VectorAppend(&compiler->pack_stack,
                 (void*)(intptr_t)compiler->pack_alignment);
    SkipSpaceTokens(ti);
    if (CurrentToken(ti) == PPTOK(comma)) {
      MoveToNextToken(ti);
      int n = 0;
      if (GetNumberToken(ti, &n)) {
        compiler->pack_alignment = n;
      }
    }
  } else if (MatchIdentifierToken(ti, "pop")) {
    if (compiler->pack_stack.length > 0) {
      compiler->pack_alignment = (int)(intptr_t)VectorLast(&compiler->pack_stack);
      VectorPop(&compiler->pack_stack);
    } else {
      compiler->pack_alignment = 0;
    }
  } else {
    int n = 0;
    if (GetNumberToken(ti, &n)) {
      // pack(n): a value of 0 is treated as "reset to default".
      compiler->pack_alignment = n;
    } else {
      // pack(): reset to the default alignment.
      compiler->pack_alignment = 0;
    }
  }

  SkipSpaceTokens(ti);
  if (CurrentToken(ti) == PPTOK(closeparen)) {
    MoveToNextToken(ti);
  }
}

// GNU #pragma weak uses assembler names. Emit at file scope so the
// directive works on either side of the declaration, including an
// undefined reference to an optional library.
static void HandleWeakPragma(Preprocessor* p, TokenIterator* ti) {
  String name = {0}, alias = {0};
  bool valid = GetIdentifierToken(ti, &name);
  SkipSpaceTokens(ti);
  if (valid && ModuleTokenIsPunctuator(ti, "=")) {
    MoveToNextToken(ti);
    valid = GetIdentifierToken(ti, &alias);
    SkipSpaceTokens(ti);
  }
  if (!valid || CurrentToken(ti) != PPTOK(end)) {
    PreprocessorWarning(p, "pragmas", "invalid #pragma weak directive");
  } else {
    String* directive = NewString(".weak ");
    StringAppendString(directive, &name);
    if (alias.length != 0) {
      StringPrintf(directive, "\n.set %s, %s", name.value, alias.value);
    }
    StringAppendChar(directive, '\n');
    VectorAppend(&compiler->toplevel_asm, directive);
  }
  StringDestruct(&alias);
  StringDestruct(&name);
}

static void Pragma(Preprocessor* p, String* line, size_t pos) {
  if (!p->is_compiled_in) {
    return;
  }
  String tokenized_tail;
  Tokenize(p, line, &tokenized_tail, pos, true, false, false);
  
  TokenIterator ti;
  TokenIteratorInit(&ti,p,  &tokenized_tail);
  while (CurrentToken(&ti) != PPTOK(end)) {
    if (MatchIdentifierToken(&ti, "once")) {
      // Mark the current file so subsequent #includes of it are skipped.
      if (p->lex->source->device == kSourceFromFile) {
        PragmaOnceAdd(p, p->lex->source->filename.value);
      }
    } else if (MatchIdentifierToken(&ti, "message")) {
      // #pragma message "text" / #pragma message("text"): emit a note.
      String msg = {0};
      if (GetPragmaMessageString(&ti, &msg)) {
        ReportNote(p->lex->source->filename.value, p->lex->source->lineno,
                   "%s", msg.value);
      }
      StringDestruct(&msg);
    } else if (MatchIdentifierToken(&ti, "davecc")) {
      HandleDiagnosticPragma(&ti, kDiagnosticVendorDavecc);
    } else if (MatchIdentifierToken(&ti, "clang")) {
      if (MatchIdentifierToken(&ti, "system_header")) {
        // Match GCC/Clang: the pragma only affects the remainder of an
        // included header and does not leak into the including source.
        if (p->lex->source->prev != NULL) {
          SourceMarkSystemHeader(p->lex->source);
        }
      } else {
        HandleDiagnosticPragma(&ti, kDiagnosticVendorClang);
      }
    } else if (MatchIdentifierToken(&ti, "gcc") ||
               MatchIdentifierToken(&ti, "GCC")) {
      // #pragma GCC warning "text" and #pragma GCC error "text" emit a
      // diagnostic with user-supplied text; everything else is a diagnostic
      // push/pop/ignored directive.
      if (MatchIdentifierToken(&ti, "system_header")) {
        if (p->lex->source->prev != NULL) {
          SourceMarkSystemHeader(p->lex->source);
        }
      } else if (MatchIdentifierToken(&ti, "warning")) {
        String msg = {0};
        if (GetPragmaMessageString(&ti, &msg)) {
          PreprocessorWarning(p, "pragma-messages", "%s", msg.value);
        }
        StringDestruct(&msg);
      } else if (MatchIdentifierToken(&ti, "error")) {
        String msg = {0};
        if (GetPragmaMessageString(&ti, &msg)) {
          PreprocessorError(p, "%s", msg.value);
        }
        StringDestruct(&msg);
      } else {
        HandleDiagnosticPragma(&ti, kDiagnosticVendorGcc);
      }
    } else if (MatchIdentifierToken(&ti, "weak")) {
      HandleWeakPragma(p, &ti);
      break;
    } else if (MatchIdentifierToken(&ti, "pack")) {
      HandlePackPragma(&ti);
    } else if (MatchIdentifierToken(&ti, "warning")) {
      String warning = {0};
      if (GetIdentifierToken(&ti, &warning)) {
        bool on = MatchIdentifierToken(&ti, "on");
        if (on) {
          EnableWarning(warning.value);
        } else {
          DisableWarning(warning.value);
        }
      }
      StringDestruct(&warning);
    } else if (MatchIdentifierToken(&ti, "push_macro")) {
      String name = {0};
      if (GetPragmaMacroArg(&ti, &name)) {
        PushMacro(p, name.value);
      }
      StringDestruct(&name);
    } else if (MatchIdentifierToken(&ti, "pop_macro")) {
      String name = {0};
      if (GetPragmaMacroArg(&ti, &name)) {
        PopMacro(p, name.value);
      }
      StringDestruct(&name);
    } else {
      PreprocessorWarning(p, "unknown-pragmas", "unknown pragma ignored");
      // Unknown pragma, ignore rest of line.
      break;
    }
  }
  StringDestruct(&tokenized_tail);
}

// Mapping of command (directive) name and function to handle it.
static struct {
  const char* command_name;
  PreprocessorCommand command;
} preprocessor_commands[] = {
    {"define", Define},   {"include", Include},
    {"embed", Embed},
    {"if", If},           {"ifdef", Ifdef},
    {"ifndef", Ifndef},   {"endif", Endif},
    {"elif", Elif},       {"elifdef", Elifdef},
    {"elifndef", Elifndef}, {"else", Else},
    {"line", Line},       {"error", Error},
    {"pragma", Pragma},   {"undef", Undef},
    {"warning", Warning}, {"include_next", IncludeNext},
    {NULL, NULL},
};

// Whether `line` has anything but spaces and comments from `pos` on.
static bool LineHasContentFrom(Preprocessor* p, String* line, size_t pos) {
  for (;;) {
    size_t next = SkipSpacesAndComments(p, pos, line, NULL);
    if (next >= line->length) {
      return false;
    }
    if (next == pos) {
      return true;
    }
    pos = next;
  }
}

// Reads an #if expression that is exactly `!defined(name)` or
// `!defined name`.
static bool ReadNegatedDefinedTest(Preprocessor* p, String* line, size_t pos,
                                   String* name) {
  StringInit(name, NULL);
  if (pos >= line->length || line->value[pos] != '!') {
    return false;
  }
  String word;
  pos = ReadIdentifier(line, SkipSpacesAndComments(p, pos + 1, line, NULL),
                       &word);
  bool is_defined = StringEqual(&word, "defined");
  StringDestruct(&word);
  if (!is_defined) {
    return false;
  }
  pos = SkipSpacesAndComments(p, pos, line, NULL);
  bool parenthesized = pos < line->length && line->value[pos] == '(';
  if (parenthesized) {
    pos = SkipSpacesAndComments(p, pos + 1, line, NULL);
  }
  StringDestruct(name);
  pos = SkipSpacesAndComments(p, ReadIdentifier(line, pos, name), line, NULL);
  if (parenthesized) {
    if (pos >= line->length || line->value[pos] != ')') {
      return false;
    }
    pos = SkipSpacesAndComments(p, pos + 1, line, NULL);
  }
  return name->length != 0 && !LineHasContentFrom(p, line, pos);
}

// Follows whether `src` is wholly enclosed by one #ifndef, given the directive
// `command_name` read from it, before the directive runs.
static void TrackIncludeGuardDirective(Preprocessor* p, Source* src,
                                       String* command_name, String* line,
                                       size_t pos) {
  switch (src->include_guard_state) {
    case kIncludeGuardStart: {
      String name;
      bool opens = false;
      if (StringEqual(command_name, "ifndef")) {
        pos = ReadIdentifier(line, pos, &name);
        opens = name.length != 0 && !LineHasContentFrom(p, line, pos);
      } else if (StringEqual(command_name, "if")) {
        opens = ReadNegatedDefinedTest(p, line, pos, &name);
      } else {
        StringInit(&name, NULL);
      }
      src->include_guard_state = kIncludeGuardNone;
      if (opens) {
        src->include_guard = strdup(name.value);
        if (src->include_guard != NULL) {
          src->include_guard_state = kIncludeGuardOpen;
          src->include_guard_depth = p->if_stack.length + 1;
        }
      }
      StringDestruct(&name);
      break;
    }
    case kIncludeGuardOpen:
      if (p->if_stack.length != src->include_guard_depth) {
        break;
      }
      if (StringEqual(command_name, "endif")) {
        src->include_guard_state = kIncludeGuardClosed;
      } else if (StringEqual(command_name, "else") ||
                 StringEqual(command_name, "elif") ||
                 StringEqual(command_name, "elifdef") ||
                 StringEqual(command_name, "elifndef")) {
        src->include_guard_state = kIncludeGuardNone;
      }
      break;
    case kIncludeGuardClosed:
      src->include_guard_state = kIncludeGuardNone;
      break;
    case kIncludeGuardNone:
      break;
  }
}

void PreprocessorFinishIncludedSource(Lex* lex) {
  Preprocessor* p = lex->preprocessor;
  Source* source = lex->source;
  if (source->include_guard_state != kIncludeGuardClosed || lex->in_comment) {
    return;
  }
  // Keyed by the path the file was opened with, which #line does not change.
  char* guard = source->include_guard;
  source->include_guard = NULL;
  IncludePathFact* fact = FindIncludePathFact(p, source->original.value);
  if (fact != NULL) {
    free(fact->guard);
    fact->guard = guard;
  } else {
    AddIncludePathFact(p, source->original.value, guard);
  }
}

bool PreprocessorParseDirective(Preprocessor* p, String* line) {
  p->directive_produced_output = false;
  Source* src = p->lex->source;
  bool track_guard =
      src != NULL && src->include_guard_state != kIncludeGuardNone;
  size_t pos = 0;
  if (p->lex->in_comment) {
    pos = SkipToEndOfComment(line, pos);
  }
  pos = SkipSpacesAndComments(p, pos, line, NULL);
  // `#` or the digraph `%:`. `%:%:` is `##`, not a directive.
  bool directive_hash = pos < line->length && line->value[pos] == '#';
  bool directive_digraph = false;
  if (!directive_hash && pos + 1 < line->length && line->value[pos] == '%' &&
      line->value[pos + 1] == ':') {
    bool hash_hash = pos + 3 < line->length && line->value[pos + 2] == '%' &&
                     line->value[pos + 3] == ':';
    directive_digraph = !hash_hash;
  }
  if (!directive_hash && !directive_digraph) {
    if (track_guard && src->include_guard_state != kIncludeGuardOpen &&
        LineHasContentFrom(p, line, pos)) {
      src->include_guard_state = kIncludeGuardNone;
    }
    return false;
  }
  pos += directive_digraph ? 2 : 1;

  // Pull continuation lines of a block comment onto this directive before
  // skipping the comment or tokenizing the command.  `#define` otherwise
  // reads those lines into the replacement text and loses whatever follows
  // `*/`.
  if (LineEndsInOpenBlockComment(line)) {
    SpliceOpenDirectiveComment(p, line);
  }

  pos = SkipSpacesAndComments(p, pos, line, NULL);

  String command_name = {0};

  // Directive names are identifiers, so `#if(1)`, `#if!0`, and
  // `#include<stdio.h>` end the name at the first non-identifier character.
  if (pos < line->length &&
      (isalpha((unsigned char)line->value[pos]) || line->value[pos] == '_')) {
    while (pos < line->length &&
           (isalnum((unsigned char)line->value[pos]) ||
            line->value[pos] == '_')) {
      StringAppendChar(&command_name, line->value[pos]);
      pos++;
    }
  }

  // pos is the index of the character after the last in the command name.
  pos = SkipSpacesAndComments(p, pos, line, NULL);

  if (CompilerCXXAtLeast(kLanguageStandardCXX20) &&
      !p->module_file_started && !StringEqual(&command_name, "line") &&
      (p->lex == NULL || p->lex->source == NULL ||
       !StringEqual(&p->lex->source->filename, "builtin"))) {
    p->module_leading_group_has_other_content = true;
  }

  PreprocessorCommand command = NULL;
  for (size_t i = 0; preprocessor_commands[i].command_name != NULL; i++) {
    if (StringEqual(&command_name, preprocessor_commands[i].command_name)) {
      command = preprocessor_commands[i].command;
      break;
    }
  }
  if (track_guard) {
    TrackIncludeGuardDirective(p, src, &command_name, line, pos);
  }
  if (command == NULL) {
    // A line containing only `#` is a null directive and is ignored.
    if (command_name.length == 0) {
      StringDestruct(&command_name);
      return true;
    }
    // Unknown preprocessor command, we have an unknown preprocessor directive.
    // Only give this error if the line is compiled in.
    if (p->is_compiled_in) {
      PreprocessorError(p, "Invalid preprocessor directive %s",
                          command_name.value);
    }
    StringDestruct(&command_name);
    return true;
  }

  // Run the command parser.
  command(p, line, pos);

  StringDestruct(&command_name);
  return true;
}

bool PreprocessorDirectiveProducedOutput(Preprocessor* p) {
  return p->directive_produced_output;
}

bool PreprocessorHasInclude(Preprocessor* p, String* filename,
                            bool system_include) {
  FILE* fp = NULL;
  bool guarded = false;
  size_t path_index = 0;
  if (!system_include) {
    fp = OpenIncludeBesideCurrentFile(p, filename, &guarded);
    if (fp == NULL && !guarded) {
      fp = FindFileInPath(p, &p->user_include_paths, filename, &path_index,
                          &guarded, false);
    }
  } else {
    fp = FindFileInPath(p, &p->user_include_paths, filename, &path_index,
                        &guarded, false);
  }
  if (fp == NULL && !guarded) {
    // Not found in user include paths or this was a system include
    // (#include <...>).  Search system include paths.
    fp = FindFileInPath(p, &p->system_include_paths, filename, &path_index,
                        &guarded, true);
  }
  if (fp != NULL) {
    fclose(fp);
  }
  return fp != NULL || guarded;
}

bool PreprocessorHasIncludeNext(Preprocessor* p, String* filename,
                                bool system_include) {
  FILE* fp = NULL;
  bool guarded = false;
  size_t path_index = compiler->current_include_path_index + 1;
  if (!system_include) {
    // Not a system include (#include "...") so search user include
    // paths.
    fp = FindFileInPath(p, &p->user_include_paths, filename, &path_index,
                        &guarded, false);
  }
  if (fp == NULL && !guarded) {
    // Not found in user include paths or this was a system include
    // (#include <...>).  Search system include paths.
    fp = FindFileInPath(p, &p->system_include_paths, filename, &path_index,
                        &guarded, true);
  }
  if (fp != NULL) {
    fclose(fp);
  }
  return fp != NULL || guarded;
}

//
// Macro replacement.
//

Macro* PreprocessorFindMacro(Preprocessor* p, String* macro_name) {
  return HashTableSearch(&p->macros, macro_name->value);
}

bool PreprocessorLineIsCompiledIn(Preprocessor* p) { return p->is_compiled_in; }

typedef struct CollectedMacroArg {
  String tokens;
  Vector expansions;
} CollectedMacroArg;

static CollectedMacroArg* NewCollectedMacroArg(void) {
  CollectedMacroArg* arg = malloc(sizeof(CollectedMacroArg));
  StringInit(&arg->tokens, NULL);
  VectorInit(&arg->expansions);
  return arg;
}

static void CollectedMacroArgDestruct(CollectedMacroArg* arg) {
  StringDestruct(&arg->tokens);
  VectorDestruct(&arg->expansions);
}

static void CollectedMacroArgDelete(CollectedMacroArg* arg) {
  if (arg == NULL) {
    return;
  }
  CollectedMacroArgDestruct(arg);
  free(arg);
}

static CollectedMacroArg* FindMacroArg(Map* args, String* name) {
  MapKeyType key;
  key.p = name;
  return MapFind(args, key);
}

// Collect the actual arguments from the source code.
static void CollectActualArguments(Preprocessor* p,
                                     TokenIterator* ti,
                                     String* tokens,
                                     Macro* macro,
                                     Map* args,
                                     CollectedMacroArg* va_args,
                                     bool whole_input) {
  int formal_index = 0;
  int actual_index = 0;
  bool too_many_args = false;
  bool separate_va_arg = false;
  bool end = false;
  bool next_follows_space = false;
  size_t ordinal =
      active_token_expansions != NULL ? TokenOrdinalAt(ti->input, ti->curr) : 0;
    
  while (!end && CurrentToken(ti) != PPTOK(closeparen)) {
    CollectedMacroArg* actual = NewCollectedMacroArg();
    int num_nested_brackets = 1;
    bool actual_ended_with_comma = false;
    bool actual_has_token = false;
    bool last_actual_was_space = false;
    bool actual_follows_space = next_follows_space;
    next_follows_space = false;
    while (!end) {
      PreprocessingToken tok = CurrentToken(ti);
      if (tok == PPTOK(end)) {
        if (whole_input) {
          // No more input available.
          end = true;
          break;
        }
        // In a function-like macro invocation the language allows newline
        // characters to be treated as spaces.  This means we need to read
        // another line when we encounter the end of line.
        String newline = {0};
        SourceReadLine(p->lex->source, &newline);
        // Append newly read chars to the current tokens.  The expansion
        // map must grow with those tokens or a later splice of the
        // invocation (common for multi-line Abseil macros) indexes past
        // the map and aborts in VectorDeleteElement.
        size_t old_length = tokens->length;
        size_t old_token_count = CountPreprocessingTokens(tokens);
        String line_tokens = {0};
        Tokenize(p, &newline, &line_tokens, 0, true, p->lex->assembler_mode,
                 false);
        if (line_tokens.length > 0) {
          // Newlines act as white space between tokens of a macro argument.
          // HandleSpacesAndComments strips leading/trailing line spaces, so
          // explicitly separate the previous line's last token from the new
          // line's first token.
          if (actual_has_token && !last_actual_was_space) {
            StringAppendChar(tokens, PPTOK(space));
          }
          StringAppendString(tokens, &line_tokens);
          AppendTokenExpansionSlots(tokens, old_token_count);
          ti->next = FindNextTokenIndex(ti);
        }
        StringDestruct(&line_tokens);
        StringDestruct(&newline);
        // A comment-only or blank continuation produces no tokens.  That is
        // not end-of-file; keep reading so `F(1 + // c \n 2)` sees `2`.
        if (CurrentToken(ti) == PPTOK(end) && tokens->length == old_length &&
            SourceEof(p->lex->source)) {
          end = true;
        }
        continue;
      }
      if (tok == PPTOK(openparen)) {
        num_nested_brackets++;
      } else if (tok == PPTOK(closeparen)) {
        num_nested_brackets--;
        if (num_nested_brackets == 0) {
          // Close paren at end of actual.
          break;
        }
      }
      if (tok == PPTOK(comma)) {
        if (num_nested_brackets == 1) {
          // Comma outside of nested brackets, end of actual.
          MoveToNextToken(ti);
          ordinal++;
          next_follows_space = IsSpaceToken(ti);
          while (IsSpaceToken(ti)) {
            MoveToNextToken(ti);
            ordinal++;
          }
          actual_ended_with_comma = true;
          break;
        }
      }
      
      if (tok == PPTOK(comment)) {
        if (actual_has_token && !last_actual_was_space) {
          StringAppendChar(&actual->tokens, PPTOK(space));
          VectorAppend(&actual->expansions, NULL);
          last_actual_was_space = true;
        }
        MoveToNextToken(ti);
        ordinal++;
        continue;
      }
      if (tok != PPTOK(space)) {
        actual_has_token = true;
        last_actual_was_space = false;
      } else {
        last_actual_was_space = true;
      }
      AppendCurrentToken(ti, &actual->tokens);
      MacroExpansion* tok_exp =
          (active_token_expansions != NULL &&
           ordinal < active_token_expansions->length)
              ? VectorGet(active_token_expansions, ordinal)
              : NULL;
      VectorAppend(&actual->expansions, tok_exp);
      MoveToNextToken(ti);
      ordinal++;
    }
    // `Z( )` and `Z(/* note */)` pass no arguments to a macro without
    // parameters; only white space separates the parentheses.
    if (macro->args.length == 0 && !macro->varargs && actual_index == 0 &&
        !actual_has_token && !actual_ended_with_comma) {
      CollectedMacroArgDelete(actual);
      break;
    }
    
    if (actual_index >= macro->args.length) {
      if (macro->varargs) {
        // Append actual arg to the va_args string, separated by comma from
        // the previous one.  The white space after the comma is kept so
        // `#__VA_ARGS__` spells `a, b` as written.
        if (separate_va_arg) {
          StringAppendChar(&va_args->tokens, PPTOK(comma));
          VectorAppend(&va_args->expansions, NULL);
          if (actual_follows_space) {
            StringAppendChar(&va_args->tokens, PPTOK(space));
            VectorAppend(&va_args->expansions, NULL);
          }
        }
        StringAppendString(&va_args->tokens, &actual->tokens);
        for (size_t ei = 0; ei < actual->expansions.length; ei++) {
          VectorAppend(&va_args->expansions,
                       VectorGet(&actual->expansions, ei));
        }
        separate_va_arg = true;
        if (actual_ended_with_comma &&
            CurrentToken(ti) == PPTOK(closeparen)) {
          // Preserve a trailing comma that is part of the variadic argument
          // itself (for example, F(,) when F has only `...`).
          StringAppendChar(&va_args->tokens, PPTOK(comma));
          VectorAppend(&va_args->expansions, NULL);
        }
      } else {
        // Note the fact that we have too many arguments for an non-varargs
        // macro.
        too_many_args = true;
      }
      CollectedMacroArgDelete(actual);
    } else {
      MapKeyValue arg;
      arg.key.p = macro->args.value.p[formal_index];
      arg.value.p = actual;
      MapInsert(args, arg);
      formal_index++;
    }
    actual_index++;
  }
  // If the last actual value is empty we will have terminated the loop
  // early (on the close paren).
  if (actual_index < macro->args.length) {
    MapKeyValue arg;
    arg.key.p = macro->args.value.p[formal_index];
    arg.value.p = NewCollectedMacroArg();
    MapInsert(args, arg);
    actual_index++;
    formal_index++;
  }
  if (CurrentToken(ti) != PPTOK(closeparen)) {
    PreprocessorError(p, "Missing ')' for function like macro arguments");
  } else {
    MoveToNextToken(ti);
  }
  
  if (too_many_args) {
    PreprocessorError(
                      p, "Too many actual arguments for macro %s; expected %zd, got %d",
                      macro->name.value, macro->args.length, actual_index);
  }
  if (actual_index < macro->args.length) {
    PreprocessorError(
                      p, "Insufficient actual arguments for macro %s; expected %zd, got %d",
                      macro->name.value, macro->args.length, actual_index);
  }
}

static bool IsPreprocessingPunctuator(String* spelling) {
  static const char* const punctuators[] = {
      "{",   "}",   "[",   "]",   "#",   "##",  "(",   ")",   "<:",
      ":>",  "<%",  "%>",  "%:",  "%:%:", ";",   ":",   "...", "?",
      "::",  ".",   ".*",  "->",  "->*", "~",   "!",   "+",   "-",
      "*",   "/",   "%",   "^",   "&",   "|",   "=",   "+=",  "-=",
      "*=",  "/=",  "%=",  "^=",  "&=",  "|=",  "==",  "!=",  "<",
      ">",   "<=",  ">=",  "<=>", "&&",  "||",  "<<",  ">>",  "<<=",
      ">>=", "++",  "--",  ",",
  };
  for (size_t i = 0; i < sizeof(punctuators) / sizeof(punctuators[0]); i++) {
    if (StringEqual(spelling, punctuators[i])) {
      return true;
    }
  }
  return false;
}

static bool TokenizedPasteIsSinglePreprocessingToken(Preprocessor* p,
                                                     String* tokens) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  SkipSpaceTokens(&ti);
  PreprocessingToken token = CurrentToken(&ti);
  if (token == PPTOK(end) || token == PPTOK(comment) ||
      token == PPTOK(placemarker) || token == PPTOK(space)) {
    return false;
  }
  size_t token_index = ti.curr;
  MoveToNextToken(&ti);
  SkipSpaceTokens(&ti);
  if (CurrentToken(&ti) != PPTOK(end)) {
    return false;
  }
  if (token == PPTOK(other_string)) {
    String spelling = {0};
    AppendTokenSpelling(tokens, token_index, &spelling);
    bool valid = IsPreprocessingPunctuator(&spelling);
    StringDestruct(&spelling);
    return valid;
  }
  if (token == PPTOK(other_char)) {
    unsigned char ch = (unsigned char)tokens->value[token_index + 1];
    if (ch == '\'' || ch == '"') {
      return false;
    }
    bool basic_graphic = ch >= 0x21 && ch <= 0x7e;
    if (!CompilerCXXAtLeast(kLanguageStandardCXX26) &&
        (ch == '$' || ch == '@' || ch == '`')) {
      basic_graphic = false;
    }
    return basic_graphic;
  }
  return true;
}

// The current token is ##. Join the previous and next tokens, then re-tokenize
// the result. P2621 requires the concatenation to produce exactly one valid
// preprocessing token and permits it to form a universal-character-name.
static void Paste(TokenIterator* ti) {
  PreprocessingToken prev = PrevToken(ti);
  PreprocessingToken next = NextToken(ti);
  // Placemarker tokens (introduced for empty macro arguments) paste away: the
  // result of pasting with a placemarker is just the other operand (which may
  // itself be a placemarker).  In every case we simply erase the ## token and
  // leave any placemarker(s) for RemovePlacemarkers to clean up afterwards.
  // NextToken does not skip whitespace, and a substituted empty argument is
  // a placemarker that may be separated from ## by a space.
  TokenIterator next_operand = *ti;
  MoveToNextToken(&next_operand);
  SkipSpaceTokens(&next_operand);
  PreprocessingToken next_significant = CurrentToken(&next_operand);
  if (prev == PPTOK(placemarker) || next == PPTOK(placemarker) ||
      next_significant == PPTOK(placemarker)) {
    // GNU extension: when the right operand of ## is a macro parameter whose
    // argument is empty, a comma immediately before the ## is deleted.
    // `, ## __VA_ARGS__` and `, ## args` rely on this.
    if (next_significant == PPTOK(placemarker) && prev == PPTOK(comma) &&
        ti->prev < ti->input->length) {
      size_t comma_index = ti->prev;
      size_t hash_end = ti->next;
      String empty = {0};
      SpliceTokenExpansions(ti->input, comma_index, hash_end, &empty, NULL,
                            NULL);
      StringErase(ti->input, comma_index, hash_end - comma_index);
      ti->curr = comma_index;
      ti->next = FindNextTokenIndex(ti);
      return;
    }
    EraseCurrentToken(ti);
    return;
  }
  
  // Not a placemarker in previous or next.
  size_t prev_index = ti->prev;
  MoveToNextToken(ti);
  SkipSpaceTokens(ti);
  size_t next_index = ti->curr;
  size_t end_index = ti->next;
  String pasted = {0};
  DetokenizeToken(ti->input, prev_index, &pasted);
  DetokenizeToken(ti->input, next_index, &pasted);
  
  // Re-tokenizing is what makes a UCN or identifier formed by ## available for
  // subsequent macro replacement. It also distinguishes valid multi-character
  // punctuators such as >>= from invalid combinations such as **.
  String tokenized_paste = {0};
  if (CompilerIsCXX()) {
    // Do not feed a newly formed comment opener to the general tokenizer:
    // comment collection can read subsequent physical source lines, whereas
    // paste validation must be local to the two operands.
    bool forms_comment =
        pasted.length >= 2 && pasted.value[0] == '/' &&
        (pasted.value[1] == '/' || pasted.value[1] == '*');
    if (!forms_comment) {
      Tokenize(ti->p, &pasted, &tokenized_paste, 0, true,
               ti->p->lex->assembler_mode, false);
    }
    if (forms_comment ||
        !TokenizedPasteIsSinglePreprocessingToken(ti->p,
                                                  &tokenized_paste)) {
      PreprocessorError(ti->p,
                        "token paste result '%s' is not a valid "
                        "preprocessing token",
                        pasted.value);
      StringClear(&tokenized_paste);
      static const char invalid_paste[] = "__invalid_token_paste";
      StringAppendChar(&tokenized_paste, PPTOK(identifier));
      EncodeLength(&tokenized_paste, sizeof(invalid_paste) - 1);
      StringAppend(&tokenized_paste, invalid_paste);
    }
  } else {
    StringAppendChar(&tokenized_paste, PPTOK(other_string));
    EncodeLength(&tokenized_paste, pasted.length);
    StringAppendString(&tokenized_paste, &pasted);
  }
  StringDestruct(&pasted);
  MacroExpansion* left_expansion = NULL;
  if (active_token_expansions != NULL) {
    size_t ordinal = TokenOrdinalAt(ti->input, prev_index);
    if (ordinal < active_token_expansions->length) {
      left_expansion = VectorGet(active_token_expansions, ordinal);
    }
  }
  SpliceTokenExpansions(ti->input, prev_index, end_index, &tokenized_paste,
                        NULL, left_expansion);
  StringReplaceString(ti->input,
                      prev_index,
                      end_index - prev_index,
                      &tokenized_paste);
  StringDestruct(&tokenized_paste);
  
  // The current token is now the original previous.
  ti->curr = prev_index;
  ti->next = FindNextTokenIndex(ti);
}



// Index of the previous non-space, non-comment token, or SIZE_MAX if none.
static size_t FindPrevSignificantIndex(String* tokens, size_t curr) {
  TokenIterator walk;
  TokenIteratorInit(&walk, NULL, tokens);
  size_t prev_sig = (size_t)-1;
  while (walk.curr < curr && CurrentToken(&walk) != PPTOK(end)) {
    PreprocessingToken tok = CurrentToken(&walk);
    if (tok != PPTOK(space) && tok != PPTOK(comment)) {
      prev_sig = walk.curr;
    }
    MoveToNextToken(&walk);
  }
  return prev_sig;
}

// GNU `, ## __VA_ARGS__` / `, ## args`: when the variable argument is not
// empty, the comma stays an argument separator and ## is discarded rather
// than pasted onto the first token of that argument.
static void DropGnuCommaVaHashhash(TokenIterator* ti) {
  size_t hash_index = FindPrevSignificantIndex(ti->input, ti->curr);
  if (hash_index == (size_t)-1 ||
      (PreprocessingToken)ti->input->value[hash_index] != PPTOK(hashhash)) {
    return;
  }
  size_t comma_index = FindPrevSignificantIndex(ti->input, hash_index);
  if (comma_index == (size_t)-1 ||
      (PreprocessingToken)ti->input->value[comma_index] != PPTOK(comma)) {
    return;
  }
  size_t va_index = ti->curr;
  size_t va_end = ti->next;
  TokenIterator hash;
  TokenIteratorInit(&hash, ti->p, ti->input);
  hash.curr = hash_index;
  hash.next = FindNextTokenIndex(&hash);
  size_t hash_len = hash.next - hash.curr;
  EraseCurrentToken(&hash);
  // The replacement scan advances from the current token, so leave the
  // iterator on the last token of the substituted argument.  Parking it on
  // the first token would walk `va->type` and replace `type` as a parameter.
  size_t arg_start = va_index - hash_len;
  size_t arg_end = va_end - hash_len;
  ti->curr = arg_start;
  ti->next = FindNextTokenIndex(ti);
  while (ti->next < arg_end && CurrentToken(ti) != PPTOK(end)) {
    MoveToNextToken(ti);
  }
  ti->prev = FindPrevSignificantIndex(ti->input, ti->curr);
  if (ti->prev == (size_t)-1) {
    ti->prev = 0;
  }
}

static void PasteTokens(Preprocessor* p, String* tokens) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  while (CurrentToken(&ti) != PPTOK(end)) {
    if (CurrentToken(&ti) == PPTOK(hashhash)) {
      Paste(&ti);
    }
    MoveToNextToken(&ti);
  }
}

static void RemovePlacemarkers(Preprocessor* p, String* tokens) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  while (CurrentToken(&ti) != PPTOK(end)) {
    if (CurrentToken(&ti) == PPTOK(placemarker)) {
      EraseCurrentToken(&ti);
      continue;
    }
    MoveToNextToken(&ti);
  }
}

static void ReplaceFunctionLikeMacroText(TokenIterator* ti,
                                     size_t macro_name_token_index,
                                     String* tokens, Vector* expansions) {
  SpliceTokenExpansions(ti->input, macro_name_token_index, ti->curr, tokens,
                        expansions, NULL);
  StringReplaceString(ti->input,
                      macro_name_token_index,
                      ti->curr - macro_name_token_index,
                      tokens);
  ti->next = macro_name_token_index + tokens->length;
}

static bool ContainsPreprocessingTokens(Preprocessor* p, String* tokens) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokens);
  while (CurrentToken(&ti) != PPTOK(end)) {
    if (CurrentToken(&ti) != PPTOK(space) &&
        CurrentToken(&ti) != PPTOK(comment)) {
      return true;
    }
    MoveToNextToken(&ti);
  }
  return false;
}

static void ExpandVaOpt(Preprocessor* p, String* rep, bool has_va_args) {
  TokenIterator ti;
  TokenIteratorInit(&ti, p, rep);
  while (CurrentToken(&ti) != PPTOK(end)) {
    if (CurrentToken(&ti) != PPTOK(identifier)) {
      MoveToNextToken(&ti);
      continue;
    }

    String spelling = {0};
    GetCurrentTokenSpelling(&ti, &spelling);
    bool is_va_opt = StringEqual(&spelling, "__VA_OPT__");
    StringDestruct(&spelling);
    if (!is_va_opt) {
      MoveToNextToken(&ti);
      continue;
    }

    size_t va_opt_start = ti.curr;
    MoveToNextToken(&ti);
    SkipSpaceTokens(&ti);
    if (CurrentToken(&ti) != PPTOK(openparen)) {
      // This was diagnosed while the replacement list was defined.
      return;
    }

    size_t contents_start = ti.next;
    int depth = 1;
    MoveToNextToken(&ti);
    while (CurrentToken(&ti) != PPTOK(end)) {
      if (CurrentToken(&ti) == PPTOK(openparen)) {
        depth++;
      } else if (CurrentToken(&ti) == PPTOK(closeparen)) {
        depth--;
        if (depth == 0) {
          break;
        }
      }
      MoveToNextToken(&ti);
    }
    if (depth != 0) {
      // This was diagnosed while the replacement list was defined.
      return;
    }

    size_t contents_end = ti.curr;
    size_t va_opt_end = ti.next;
    String replacement = {0};
    if (has_va_args) {
      StringInitFromSegment(&replacement, &rep->value[contents_start],
                            contents_end - contents_start);
    } else {
      // Like an empty macro argument, an omitted __VA_OPT__ contributes a
      // placemarker so a neighboring ## still has a well-defined operand.
      StringAppendChar(&replacement, PPTOK(placemarker));
    }
    SpliceTokenExpansions(rep, va_opt_start, va_opt_end, &replacement, NULL,
                          NULL);
    StringReplaceString(rep, va_opt_start, va_opt_end - va_opt_start,
                        &replacement);
    StringDestruct(&replacement);

    // Restart at the replacement point so nested __VA_OPT__ occurrences in
    // retained contents are processed as well.
    TokenIteratorInit(&ti, p, rep);
    while (CurrentToken(&ti) != PPTOK(end) && ti.curr < va_opt_start) {
      MoveToNextToken(&ti);
    }
  }
}

// Process any macros and arguments in the replacement text. This also
// handles the # operator.
// An argument macro-replaced for parameter substitution.  Each argument is
// replaced once per invocation and reused at every occurrence of its
// parameter, so `__COUNTER__` in an argument yields a single value.
static MacroExpansion* ExpansionWithAncestor(MacroExpansion* child,
                                             MacroExpansion* ancestor);

typedef struct ExpandedMacroArgument {
  const CollectedMacroArg* actual;
  String tokens;
  Vector expansions;
} ExpandedMacroArgument;

static ExpandedMacroArgument* ExpandMacroArgumentOnce(
    Preprocessor* p, Vector* expanded_args, const CollectedMacroArg* actual,
    MacroExpansion* expansion) {
  for (size_t i = 0; i < expanded_args->length; i++) {
    ExpandedMacroArgument* entry = VectorGet(expanded_args, i);
    if (entry->actual == actual) {
      return entry;
    }
  }
  ExpandedMacroArgument* entry = malloc(sizeof(ExpandedMacroArgument));
  entry->actual = actual;
  StringInit(&entry->tokens, actual->tokens.value);
  VectorInit(&entry->expansions);
  for (size_t i = 0; i < actual->expansions.length; i++) {
    VectorAppend(&entry->expansions, VectorGet(&actual->expansions, i));
  }
  ReplaceMacrosInTokenizedLine(p, &entry->tokens, &entry->expansions, true);
  for (size_t i = 0; i < entry->expansions.length; i++) {
    VectorSet(&entry->expansions, i,
              ExpansionWithAncestor(VectorGet(&entry->expansions, i),
                                    expansion));
  }
  VectorAppend(expanded_args, entry);
  return entry;
}

static void ExpandedMacroArgumentsDestruct(Vector* expanded_args) {
  for (size_t i = 0; i < expanded_args->length; i++) {
    ExpandedMacroArgument* entry = VectorGet(expanded_args, i);
    VectorDestruct(&entry->expansions);
    StringDestruct(&entry->tokens);
    free(entry);
  }
  VectorDestruct(expanded_args);
}

static bool ExpansionIsRescannedIn(MacroExpansion* expansion,
                                   MacroExpansion* outer) {
  while (expansion != NULL && expansion != outer) {
    expansion = expansion->rescanned_in;
  }
  return expansion != NULL;
}

static void ProcessFunctionLikeReplacementText(Preprocessor* p,
                                   Macro* macro,
                                   TokenIterator* ti,
                                   size_t macro_name_token_index,
                                   Map* args,
                                   CollectedMacroArg* va_args) {
  // Copy replacement text tokens.
  String rep;
  StringInit(&rep, macro->replacement_text.value);
  MacroExpansion* parent = NULL;
  if (active_token_expansions != NULL) {
    size_t ordinal = TokenOrdinalAt(ti->input, macro_name_token_index);
    if (ordinal < active_token_expansions->length) {
      parent = VectorGet(active_token_expansions, ordinal);
    }
  }
  SourceLocation invocation = SOURCE_LOCATION_MISSING;
  if (p->lex != NULL && p->lex->source != NULL) {
    invocation =
        NewSourceLocation(p->lex->source, p->lex->source->lineno, 0, 1);
  }
  SourceLocation definition = macro->replacement_location;
  if (definition == SOURCE_LOCATION_MISSING ||
      definition == SOURCE_LOCATION_COMMAND_LINE) {
    definition = macro->location;
  }
  MacroExpansion* expansion =
      NewMacroExpansion(macro->name.value, definition, invocation, parent);
  // `f(2)(9)` with `#define f(a) a*g` and `#define g(a) f(a)`: the rescan of
  // f's replacement is over once g has read its arguments from the tokens
  // after it, so f may be replaced again.
  if (parent != NULL) {
    size_t end = TokenOrdinalAt(ti->input, ti->curr);
    MacroExpansion* closing =
        end > 0 && end <= active_token_expansions->length
            ? VectorGet(active_token_expansions, end - 1)
            : NULL;
    while (expansion->rescanned_in != NULL &&
           !ExpansionIsRescannedIn(closing, expansion->rescanned_in)) {
      expansion->rescanned_in = expansion->rescanned_in->rescanned_in;
    }
  }
  Vector rep_map;
  InitTokenExpansions(&rep_map, &rep, expansion);
  Vector* saved_map = SwapActiveTokenExpansions(&rep_map);

  // __VA_OPT__ controls preprocessing tokens before parameter replacement,
  // stringification, token pasting, and the final rescan.
  ExpandVaOpt(p, &rep, ContainsPreprocessingTokens(p, &va_args->tokens));
  
  // Iterator for passing over replacement text (tokens).
  TokenIterator rep_ti;
  TokenIteratorInit(&rep_ti, p, &rep);
  Vector expanded_args;
  VectorInit(&expanded_args);
  
  // Replace all arguments in replacement text by their actual value.
  while (CurrentToken(&rep_ti) != PPTOK(end)) {
    switch (CurrentToken(&rep_ti)) {
      case PPTOK(identifier): {
        String possible_arg;
        GetCurrentTokenSpelling(&rep_ti, &possible_arg);
        if (MacroNamesVaArgs(macro, &possible_arg)) {
          if (macro->varargs) {
            if (va_args->tokens.length == 0) {
              String placemarker = {0};
              StringAppendChar(&placemarker, PPTOK(placemarker));
              ReplaceCurrentToken(&rep_ti, &placemarker);
              StringDestruct(&placemarker);
            } else if (PrevToken(&rep_ti) == PPTOK(hashhash) ||
                       NextToken(&rep_ti) == PPTOK(hashhash)) {
              ReplaceCurrentTokenWithExpansions(&rep_ti, &va_args->tokens,
                                                &va_args->expansions);
              DropGnuCommaVaHashhash(&rep_ti);
            } else {
              ExpandedMacroArgument* expanded = ExpandMacroArgumentOnce(
                  p, &expanded_args, va_args, expansion);
              ReplaceCurrentTokenWithExpansions(&rep_ti, &expanded->tokens,
                                                &expanded->expansions);
            }
          } else {
            PreprocessorError(p, "Use of __VA_ARGS__ outside of varargs macro");
          }
        } else {
          CollectedMacroArg* actual = FindMacroArg(args, &possible_arg);
          if (actual != NULL) {
            // 6.10.3.1 Argument substitution
            // 1 After the arguments for the invocation of a function-like macro
            // have been identified, argument substitution takes place. A parameter
            // in the replacement list, unless preceded by a # or ## preprocessing
            // token or followed by a ## preprocessing token (see below), is
            // replaced by the corresponding argument after all macros contained
            // therein have been expanded. Before being substituted, each
            // argument’s preprocessing tokens are completely macro replaced
            // as if they formed the rest of the preprocessing file;
            // no other preprocessing tokens are available.
            if (PrevToken(&rep_ti) == PPTOK(hash)) {
              break;
            }
            if (actual->tokens.length == 0) {
              String p = {0};
              StringAppendChar(&p, PPTOK(placemarker));
              ReplaceCurrentToken(&rep_ti, &p);
              StringDestruct(&p);
            } else {
              if (PrevToken(&rep_ti) == PPTOK(hashhash) ||
                  NextToken(&rep_ti) == PPTOK(hashhash)) {
                // Preceded or followed by ##, the macros in the argument
                // are not expanded.
                ReplaceCurrentTokenWithExpansions(&rep_ti, &actual->tokens,
                                                  &actual->expansions);
              } else {
                ExpandedMacroArgument* expanded = ExpandMacroArgumentOnce(
                    p, &expanded_args, actual, expansion);
                ReplaceCurrentTokenWithExpansions(&rep_ti, &expanded->tokens,
                                                  &expanded->expansions);
              }
            }
          }
        }
        StringDestruct(&possible_arg);
        break;
      }
      case PPTOK(hash): {
        // In assembler mode `#` is also an immediate prefix (`#0`,
        // `#(expr)`); as in GNU cpp, it only stringizes a macro parameter.
        if (p->lex != NULL && p->lex->assembler_mode) {
          TokenIterator peek = rep_ti;
          MoveToNextToken(&peek);
          SkipSpaceTokens(&peek);
          bool names_param = false;
          if (CurrentToken(&peek) == PPTOK(identifier)) {
            String name;
            GetCurrentTokenSpelling(&peek, &name);
            names_param = MacroNamesVaArgs(macro, &name) ||
                          FindMacroArg(args, &name) != NULL;
            StringDestruct(&name);
          }
          if (!names_param) {
            break;
          }
        }
        EraseCurrentToken(&rep_ti);      // Remove # token.
        SkipSpaceTokens(&rep_ti);
        String possible_arg;
        GetCurrentTokenSpelling(&rep_ti, &possible_arg);

        CollectedMacroArg* actual =
            MacroNamesVaArgs(macro, &possible_arg)
                ? va_args
                : FindMacroArg(args, &possible_arg);
        if (actual == NULL) {
          PreprocessorError(p,
                            "# is not followed by a macro argument name (got '%s')",
                            possible_arg.value != NULL ? possible_arg.value
                                                       : "");
        } else {
          // Detokenize the actual value.
          String detokenized = {0};
          Detokenize(p, &actual->tokens, &detokenized);
          // White space before the first and after the last token is
          // deleted (6.10.3.2p2).
          size_t first = 0;
          while (first < detokenized.length &&
                 isspace((unsigned char)detokenized.value[first])) {
            first++;
          }
          StringErase(&detokenized, 0, first);
          size_t last = detokenized.length;
          while (last > 0 &&
                 isspace((unsigned char)detokenized.value[last - 1])) {
            last--;
          }
          StringErase(&detokenized, last, detokenized.length - last);

          // The literal token stores its content already escaped (e.g. an
          // embedded " becomes \").  Escape into a temporary first so the
          // encoded token length matches the bytes actually appended; encoding
          // the unescaped length here desynchronizes the token stream and sends
          // the tokenizer into an infinite loop on any argument containing a
          // character that must be escaped.
          String escaped = {0};
          StringEscape(&detokenized, &escaped);

          String literal = {0};
          // Append a PPTOK(literal) to the temp value.
          StringAppendChar(&literal, PPTOK(literal));
          EncodeLength(&literal, escaped.length + 2);
          StringAppendChar(&literal, '"');
          StringAppendString(&literal, &escaped);
          StringAppendChar(&literal, '"');
          ReplaceCurrentToken(&rep_ti, &literal);
          StringDestruct(&detokenized);
          StringDestruct(&escaped);
          StringDestruct(&literal);
        }
        break;
      }
        
      default:
        break;
   }
    MoveToNextToken(&rep_ti);
  }
  ExpandedMacroArgumentsDestruct(&expanded_args);
  
  // Paste tokens either side of ## in replacement text.
  PasteTokens(p, &rep);
  
  // Remove placemarker tokens.
  RemovePlacemarkers(p, &rep);
  
  SwapActiveTokenExpansions(saved_map);
  // Rescan replacement text for more macros to replace.  Only the rescan
  // disables the macro (6.10.3.4p2); its arguments were replaced with it
  // still enabled, so `CAT(a, IF(c))` may expand a nested CAT from IF.
  MacroDisable(macro);
  ReplaceMacrosInTokenizedLine(p, &rep, &rep_map, true);
  MacroEnable(macro);
  
  // Replace macro name and args with replacement text.
  ReplaceFunctionLikeMacroText(ti, macro_name_token_index, &rep, &rep_map);
  VectorDestruct(&rep_map);
  StringDestruct(&rep);
}

static void DeleteActualArg(MapKeyValue* kv, void* data) {
  CollectedMacroArgDelete(kv->value.p);
}

// Newlines between a function-like macro name and `(` are white space
// (C 6.10.3).  The source-line scan only has the current line, so pull
// following lines until a non-space token is visible.
static void ReadFollowingLinesUntilToken(Preprocessor* p, TokenIterator* ti,
                                         String* tokens, bool whole_input) {
  if (whole_input || tokens == NULL) {
    return;
  }
  while (CurrentToken(ti) == PPTOK(end) && p->lex != NULL &&
         p->lex->source != NULL && !SourceEof(p->lex->source)) {
    String newline = {0};
    SourceReadLine(p->lex->source, &newline);
    size_t old_token_count = CountPreprocessingTokens(tokens);
    String line_tokens = {0};
    Tokenize(p, &newline, &line_tokens, 0, true, p->lex->assembler_mode, false);
    if (line_tokens.length > 0) {
      StringAppendChar(tokens, PPTOK(space));
      StringAppendString(tokens, &line_tokens);
      AppendTokenExpansionSlots(tokens, old_token_count);
      ti->next = FindNextTokenIndex(ti);
      if (CurrentToken(ti) == PPTOK(end)) {
        MoveToNextToken(ti);
      }
    }
    StringDestruct(&line_tokens);
    StringDestruct(&newline);
    SkipSpaceTokens(ti);
    if (CurrentToken(ti) != PPTOK(end)) {
      break;
    }
  }
}

// We have a function-like macro invokation.  It will be followed by
// a set of actual arguments.  Returns false, leaving `ti` on the name, when
// no '(' follows.
static bool ReplaceFunctionLikeMacro(Preprocessor* p, Macro* macro,
                                     TokenIterator* ti,
                                     String* tokens,
                                      bool whole_input) {
  // Save current token (the macro name).  We need to replace the
  // function-like macro name and its args with its replacement text.
  TokenIterator name = *ti;
  size_t current_token_index = ti->curr;
  MoveToNextToken(ti);
  SkipSpaceTokens(ti);      // Space between macro and ( is OK.
  ReadFollowingLinesUntilToken(p, ti, tokens, whole_input);
  
  if (CurrentToken(ti) != PPTOK(openparen)) {
    // Missing open paren means that we don't replace the macro.
    *ti = name;
    return false;
  }
  MoveToNextToken(ti);
  
  // Collect the actual arguments.
  // Mapping of formal to actual for each argument.
  Map args;
  MapInitForStringKeys(&args);
  CollectedMacroArg va_args;
  StringInit(&va_args.tokens, NULL);
  VectorInit(&va_args.expansions);
  CollectActualArguments(p, ti, tokens, macro, &args, &va_args, whole_input);

  // Now we process the macro replacement list, replacing all formal arguments
  // by their actuals.  This handles # operator.
  ProcessFunctionLikeReplacementText(p, macro, ti, current_token_index,
                                     &args, &va_args);
  
  // Now delete the args and va_args.  Note that we don't delete key
  // in the args map since this is owned by the macro itself.  The
  // actual is deleted.
  MapTraverse(&args, DeleteActualArg, NULL);
  MapDestruct(&args);
  CollectedMacroArgDestruct(&va_args);
  return true;
}

// The rescan of a replacement continues into the tokens after it
// (6.10.3.4p1), so a function-like macro name ending the replacement can take
// its arguments from there: `CAT(IF_, c)(a, b)`.  Moves `ti` back so the
// caller's next step revisits that name, unless it was painted during the
// rescan by naming the replaced macro or one still being expanded.
static void RevisitTrailingMacroName(Preprocessor* p, TokenIterator* ti,
                                     size_t start, Macro* replaced) {
  TokenIterator walk = *ti;
  walk.curr = start;
  walk.next = FindNextTokenIndex(&walk);
  size_t end = ti->next;
  TokenIterator last = {0};
  bool found = false;
  while (walk.curr < end) {
    if (!IsSpaceToken(&walk)) {
      last = walk;
      found = true;
    }
    MoveToNextToken(&walk);
  }
  if (!found || CurrentToken(&last) != PPTOK(identifier)) {
    return;
  }
  String spelling;
  GetCurrentTokenSpelling(&last, &spelling);
  Macro* macro = HashTableSearch(&p->macros, spelling.value);
  StringDestruct(&spelling);
  if (macro == NULL || macro == replaced || !macro->enabled ||
      macro->undefined || !macro->is_function_like) {
    return;
  }
  ti->prev = last.prev;
  ti->curr = last.prev;
  ti->next = last.curr;
}

// Destringizes the content of a string literal as required by the _Pragma
// operator: the surrounding quotes are already absent from the token spelling,
// so we only need to turn \" into " and \\ into \.
static void DestringizePragma(const char* s, String* out) {
  StringInit(out, NULL);
  for (size_t i = 0; s[i] != '\0'; i++) {
    if (s[i] == '\\' && (s[i + 1] == '"' || s[i + 1] == '\\')) {
      i++;
    }
    StringAppendChar(out, s[i]);
  }
}

// Handles the _Pragma("...") operator with the iterator positioned at the
// _Pragma token.  On success the whole `_Pragma ( "..." )` span is removed from
// the token stream and the destringized content is processed as if it had
// appeared in a #pragma directive.  On a malformed use the iterator is left
// untouched (and _Pragma stays in the stream as an ordinary identifier).
static void ProcessPragmaOperator(Preprocessor* p, TokenIterator* ti) {
  size_t start = ti->curr;
  size_t orig_prev = ti->prev;
  size_t orig_next = ti->next;

  MoveToNextToken(ti);
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(openparen)) {
    goto bail;
  }
  MoveToNextToken(ti);
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(literal) &&
      CurrentToken(ti) != PPTOK(wide_literal)) {
    goto bail;
  }
  String content = {0};
  GetCurrentLiteralContent(ti, &content);
  MoveToNextToken(ti);
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(closeparen)) {
    StringDestruct(&content);
    goto bail;
  }
  size_t end = ti->next;  // Index just past the closing paren.

  String pragma_text = {0};
  DestringizePragma(content.value, &pragma_text);
  Pragma(p, &pragma_text, 0);
  StringDestruct(&pragma_text);
  StringDestruct(&content);

  // Remove the entire _Pragma(...) span, leaving an empty replacement so the
  // caller's MoveToNextToken lands on the following token (cf.
  // ReplaceCurrentToken with empty text).
  String empty = {0};
  SpliceTokenExpansions(ti->input, start, end, &empty, NULL, NULL);
  StringErase(ti->input, start, end - start);
  ti->prev = orig_prev;
  ti->curr = start;
  ti->next = start;
  return;

bail:
  ti->prev = orig_prev;
  ti->curr = start;
  ti->next = orig_next;
}

// Handles __has_embed(...) while macro-replacing a #if expression.  Doing this
// at preprocessing-token level allows the ordinary expression parser to see
// only the resulting integer constant.
static void ProcessHasEmbedOperator(Preprocessor* p, TokenIterator* ti) {
  size_t start = ti->curr;
  size_t original_prev = ti->prev;
  size_t original_next = ti->next;

  MoveToNextToken(ti);
  SkipSpaceTokens(ti);
  if (CurrentToken(ti) != PPTOK(openparen)) {
    goto bail;
  }
  MoveToNextToken(ti);

  String arguments = {0};
  int depth = 1;
  while (CurrentToken(ti) != PPTOK(end)) {
    PreprocessingToken token = CurrentToken(ti);
    if (token == PPTOK(openparen)) {
      depth++;
    } else if (token == PPTOK(closeparen)) {
      depth--;
      if (depth == 0) {
        break;
      }
    }
    AppendCurrentToken(ti, &arguments);
    MoveToNextToken(ti);
  }
  if (CurrentToken(ti) != PPTOK(closeparen)) {
    PreprocessorError(p, "Missing ')' after __has_embed");
    StringDestruct(&arguments);
    goto bail;
  }
  size_t end = ti->next;

  String argument_text = {0};
  Detokenize(p, &arguments, &argument_text);
  StringDestruct(&arguments);
  String prepared = {0};
  PrepareEmbedTokens(p, &argument_text, 0, &prepared);
  StringDestruct(&argument_text);

  int value = 0;
  EmbedRequest request;
  if (ParseEmbedRequest(p, &prepared, &request)) {
    value = ProbeEmbedResource(p, &request);
    EmbedRequestDestruct(&request);
  }
  StringDestruct(&prepared);

  String replacement_text = {0};
  StringPrintf(&replacement_text, "%d", value);
  String replacement_tokens = {0};
  Tokenize(p, &replacement_text, &replacement_tokens, 0, true,
           p->lex->assembler_mode, false);
  StringDestruct(&replacement_text);
  SpliceTokenExpansions(ti->input, start, end, &replacement_tokens, NULL,
                        NULL);
  StringReplaceString(ti->input, start, end - start, &replacement_tokens);
  ti->prev = original_prev;
  ti->curr = start;
  ti->next = start + replacement_tokens.length;
  StringDestruct(&replacement_tokens);
  return;

bail:
  ti->prev = original_prev;
  ti->curr = start;
  ti->next = original_next;
}

static MacroExpansion* ExpansionWithAncestor(MacroExpansion* child,
                                             MacroExpansion* ancestor) {
  if (child == NULL) {
    return ancestor;
  }
  if (ancestor == NULL || child == ancestor) {
    return child;
  }
  MacroExpansion* expansion = NewMacroExpansion(
      child->name, child->definition, child->invocation,
      ExpansionWithAncestor(child->parent, ancestor));
  if (child->rescanned_in != child->parent) {
    expansion->rescanned_in =
        ExpansionWithAncestor(child->rescanned_in, ancestor);
  }
  return expansion;
}

static MacroExpansion* ExpansionForCurrentToken(TokenIterator* ti, Macro* macro,
                                                Preprocessor* p) {
  MacroExpansion* parent = NULL;
  if (active_token_expansions != NULL) {
    size_t ordinal = TokenOrdinalAt(ti->input, ti->curr);
    if (ordinal < active_token_expansions->length) {
      parent = VectorGet(active_token_expansions, ordinal);
    }
  }
  SourceLocation invocation = SOURCE_LOCATION_MISSING;
  if (p->lex != NULL && p->lex->source != NULL) {
    invocation =
        NewSourceLocation(p->lex->source, p->lex->source->lineno, 0, 1);
  }
  SourceLocation definition = macro->replacement_location;
  if (definition == SOURCE_LOCATION_MISSING ||
      definition == SOURCE_LOCATION_COMMAND_LINE) {
    definition = macro->location;
  }
  return NewMacroExpansion(macro->name.value, definition, invocation, parent);
}

static bool TokenPaintedForMacro(TokenIterator* ti, Macro* macro) {
  if (active_token_expansions == NULL || macro == NULL) {
    return false;
  }
  size_t ordinal = TokenOrdinalAt(ti->input, ti->curr);
  if (ordinal >= active_token_expansions->length) {
    return false;
  }
  for (MacroExpansion* exp = VectorGet(active_token_expansions, ordinal);
       exp != NULL; exp = exp->rescanned_in) {
    if (exp->name != NULL && StringEqual(&macro->name, exp->name)) {
      return true;
    }
  }
  return false;
}

// A function-like name that was not followed by `(` stays a name even if a
// later macro expands to a leading `(`.  GCC leaves `FOO args1(x)` as
// `FOO (x)`, and fontconfig relies on that to define `FcCacheDir`.
static MacroExpansion not_invoked_function_like_macro;

static bool TokenIsUninvokedFunctionLikeMacro(TokenIterator* ti) {
  if (active_token_expansions == NULL) {
    return false;
  }
  size_t ordinal = TokenOrdinalAt(ti->input, ti->curr);
  if (ordinal >= active_token_expansions->length) {
    return false;
  }
  return VectorGet(active_token_expansions, ordinal) ==
         &not_invoked_function_like_macro;
}

static void MarkUninvokedFunctionLikeMacro(TokenIterator* ti) {
  if (active_token_expansions == NULL) {
    return;
  }
  size_t ordinal = TokenOrdinalAt(ti->input, ti->curr);
  if (ordinal < active_token_expansions->length) {
    VectorSet(active_token_expansions, ordinal,
              &not_invoked_function_like_macro);
  }
}

// We have a possible macro name.  See if it's a macro or other special
// name and if so, replace it by the replacement text.
static void ProcessPossibleMacro(Preprocessor* p,
                                   String* possible_macro_name,
                                   String* tokenized_line,
                                   TokenIterator* ti,
                                   bool whole_input) {
  String replacement = {0};
  if (StringEqual(possible_macro_name, "_Pragma")) {
    ProcessPragmaOperator(p, ti);
  } else if (StringEqual(possible_macro_name, "__has_embed") &&
             LanguageSupportsEmbed() &&
             p->lex->preprocessor_mode) {
    ProcessHasEmbedOperator(p, ti);
  } else if (StringEqual(possible_macro_name, "__FILE__")) {
    StringAppendChar(&replacement, '"');
    StringAppend(&replacement, p->lex->source->filename.value);
    StringAppendChar(&replacement, '"');
    TokenizeAndReplaceCurrentToken(ti, &replacement, p->lex->assembler_mode);
  } else if (StringEqual(possible_macro_name, "__LINE__")) {
    StringPrintf(&replacement, "%d", p->lex->source->lineno);
    TokenizeAndReplaceCurrentToken(ti, &replacement, p->lex->assembler_mode);
  } else if (StringEqual(possible_macro_name, "__COUNTER__")) {
    StringPrintf(&replacement, "%d", p->counter);
    p->counter++;
    TokenizeAndReplaceCurrentToken(ti, &replacement, p->lex->assembler_mode);
  } else if (StringEqual(possible_macro_name, "__func__") ||
             StringEqual(possible_macro_name, "__FUNCTION__") ||
             StringEqual(possible_macro_name, "__PRETTY_FUNCTION__")) {
    if (compiler->current_function != NULL) {
      StringPrintf(
                   &replacement, "\"%s\"",
                   compiler->current_function->info.function.symbol->name.value);
      TokenizeAndReplaceCurrentToken(ti, &replacement, p->lex->assembler_mode);
    }
  } else {
    // Not a predefined macro, let's try a user-defined one.
    Macro* macro = HashTableSearch(&p->macros, possible_macro_name->value);
    if (macro != NULL && macro->enabled && !macro->undefined &&
        !TokenPaintedForMacro(ti, macro) &&
        !TokenIsUninvokedFunctionLikeMacro(ti)) {
      size_t start = ti->curr;
      if (macro->is_function_like) {
        // Function-like macro, more complex processing needed.
        if (ReplaceFunctionLikeMacro(p, macro, ti, tokenized_line,
                                     whole_input)) {
          RevisitTrailingMacroName(p, ti, start, macro);
        } else if (!whole_input) {
          // Only the source-line scan decides that a name is not an
          // invocation.  A replacement rescan can see the name before the
          // following `(` from the rest of the line is visible.
          MarkUninvokedFunctionLikeMacro(ti);
        }
      } else {
        MacroDisable(macro);
        // Object-like macro.  Handle ## by pasting adjacent tokens.
        StringSet(&replacement, macro->replacement_text.value);
        MacroExpansion* expansion = ExpansionForCurrentToken(ti, macro, p);
        Vector replacement_map;
        InitTokenExpansions(&replacement_map, &replacement, expansion);
        Vector* saved_map = SwapActiveTokenExpansions(&replacement_map);
        PasteTokens(p, &replacement);
        // Remove placemarker tokens.
        RemovePlacemarkers(p, &replacement);
        SwapActiveTokenExpansions(saved_map);
        
        // Rescan the replacement text for more macros.  This macro is
        // disabled so it won't be replaced.
        ReplaceMacrosInTokenizedLine(p, &replacement, &replacement_map, true);
        
        // Replace the current token with the new replacement text.
        ReplaceCurrentTokenWithExpansions(ti, &replacement, &replacement_map);
        VectorDestruct(&replacement_map);
        MacroEnable(macro);
        RevisitTrailingMacroName(p, ti, start, macro);
      }
    }
  }
  StringDestruct(&replacement);
}

static void ReplaceMacrosInTokenizedLine(Preprocessor* p,
                                         String* tokenized_line,
                                         Vector* expansions,
                                         bool whole_input) {
  Vector local_map;
  Vector* map = expansions;
  if (map == NULL) {
    InitTokenExpansions(&local_map, tokenized_line, NULL);
    map = &local_map;
  }
  Vector* saved_map = SwapActiveTokenExpansions(map);
  TokenIterator ti;
  TokenIteratorInit(&ti, p, tokenized_line);
  while (CurrentToken(&ti) != PPTOK(end)) {
    PreprocessingToken tok = CurrentToken(&ti);
    if (tok == PPTOK(identifier) || tok == PPTOK(other_string)) {
      String possible_macro_name;
      GetCurrentTokenSpelling(&ti, &possible_macro_name);
      
      // See if it's a macro or special name.
      ProcessPossibleMacro(p, &possible_macro_name, tokenized_line,
                           &ti, whole_input);
      
      StringDestruct(&possible_macro_name);
    }
    MoveToNextToken(&ti);
  }
  SwapActiveTokenExpansions(saved_map);
  if (expansions == NULL) {
    VectorDestruct(&local_map);
  }
}

// Replace all macros in the given source line.  This can also read
// additional lines for macros that span multiple lines.  The string
// pointed to by 'line' is overwritten by the processed source text.
void PreprocessorReplaceMacros(Preprocessor* p, String* line) {
  if (line->length == 0) {
    return;
  }
  String tokenized_line;
  size_t start = 0;
  if (p->lex->in_comment) {
    start = SkipToEndOfComment(line, 0);
  }
  Tokenize(p, line, &tokenized_line, start, true, p->lex->assembler_mode, false);
  bool source_module_line = PrepareModuleTokens(p, &tokenized_line);
  Vector token_expansions;
  InitTokenExpansions(&token_expansions, &tokenized_line, NULL);
  int limit = 20;
  while (--limit > 0) {
    String copy;
    StringInit(&copy, tokenized_line.value);
    Vector copy_expansions;
    VectorInit(&copy_expansions);
    VectorCopy(&copy_expansions, &token_expansions);
    ReplaceMacrosInTokenizedLine(p, &copy, &copy_expansions, false);
    if (StringEqualString(&tokenized_line, &copy)) {
      StringDestruct(&copy);
      VectorDestruct(&copy_expansions);
      break;
    }
    StringDestruct(&tokenized_line);
    VectorDestruct(&token_expansions);
    StringInit(&tokenized_line, copy.value);
    StringDestruct(&copy);
    token_expansions = copy_expansions;
  }
  if (limit == 0) {
    PreprocessorError(p, "Infinite macro expansion detected");
  }
  ValidateExpandedModuleTokens(p, &tokenized_line, source_module_line);
  
  // Detokenize new line into output.
  if (start != 0) {
    // If we started out in a comment, put the comment back at the
    // start of the line.
    line->length = start;
  } else {
    StringClear(line);
  }
  // Avoid accidental token pasting when re-lexing the detokenized C line, but
  // not in assembler mode where lines are machine-generated and have their own
  // lexical rules (e.g. "*/" comment terminators and "#-32" immediates that
  // must not have spaces inserted).
  MacroExpansionBeginLine();
  Vector* saved_map = SwapActiveTokenExpansions(&token_expansions);
  DetokenizeEx(p, &tokenized_line, line, !p->lex->assembler_mode);
  SwapActiveTokenExpansions(saved_map);
  VectorDestruct(&token_expansions);
  StringDestruct(&tokenized_line);
}


