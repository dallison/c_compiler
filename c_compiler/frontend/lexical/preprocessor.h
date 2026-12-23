//
//  preprocessor.h
//  c_compiler
//
//  Created by David Allison on 11/13/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#ifndef preprocessor_h
#define preprocessor_h

#include "dstring.h"
#include "hashtable.h"
#include "set.h"
#include "source.h"
#include "vector.h"
#include "binary_tree.h"

// This is a macro defined using #define (or predefined).  Macros are held
// in a hash table of binary trees so the lookup is quick.
typedef struct Macro {
  BinaryTreeNode header;    // Embedded binary tree node.
  String name;              // Macro name.
  Vector args;              // Arg names (for function-like macro).
  String replacement_text;  // Value of macro (tokenized).
  bool is_function_like;    // Is the macro a function-like macro?
  bool undefined;           // If the user says #undef, this is true.
  bool varargs;             // Variable args.
  // GNU named variadic parameter (`args...`).  Empty means `__VA_ARGS__`.
  String va_args_name;
  bool enabled;             // Macro is enabled.
  SourceLocation location;  // Where the macro name was defined.
  SourceLocation replacement_location;  // Replacement list in the #define.
} Macro;

Macro* NewMacro(const char* name, bool is_function_like, bool varargs,
                Vector* args, String* replacement_text,
                SourceLocation location);
void MacroDestruct(Macro* macro);
void MacroDisable(Macro* macro);
void MacroEnable(Macro* macro);

typedef struct {
  HashTable macros;
  Vector if_stack;
  Vector user_include_paths;
  Vector system_include_paths;
  Vector macro_stack;   // Saved macros for #pragma push_macro/pop_macro.
  // Canonical (realpath) paths of files that contained a #pragma once and so
  // must not be included again.  Elements are owned char* and freed on destruct.
  Set pragma_once_files;
  // What is known about include-search candidates, so a missing one is probed
  // only once and a guarded header is not reread.  Open addressing; entries
  // with a NULL path are empty.
  struct IncludePathFact* include_path_facts;
  size_t include_path_fact_capacity;  // Zero or a power of two.
  size_t include_path_fact_count;
  struct Lex* lex;
  bool is_compiled_in;  // Is the current state compiled in?
  // Set when a directive such as #embed replaces itself with ordinary
  // preprocessing tokens that must be passed to the lexer without another
  // round of macro expansion.
  bool directive_produced_output;
  // Phase-4 module-file state. Before the first module directive, only #line
  // directives (plus whitespace/comments) may occur.
  bool module_leading_group_has_other_content;
  bool module_file_started;
  // GCC/Clang `__COUNTER__`.  Starts at 0 and increments on each expansion
  // in this translation unit.
  int counter;
} Preprocessor;

void PreprocessorInit(Preprocessor* p);
void PreprocessorDestruct(Preprocessor* p);
void PreprocessorReset(Preprocessor* p);
void PreprocessorAddUserIncludePath(Preprocessor* p, const char* path);

// Header dependencies for -MD/-MF depfiles.  Every header that #include
// resolves (opened or skipped by its include guard) is recorded once, in
// first-seen order, for the translation unit being compiled.  The caller
// resets the list before each translation unit.
void PreprocessorResetIncludeDependencies(void);
void PreprocessorRecordIncludeDependency(const char* path, bool system);
const Vector* PreprocessorIncludeDependencies(void);
const char* PreprocessorIncludeDependencyPath(size_t index);
bool PreprocessorIncludeDependencyIsSystem(size_t index);
void PreprocessorAddSystemIncludePath(Preprocessor* p, const char* path);
void PreprocessorInsertSystemIncludePath(Preprocessor* p, int index,
                                         const char* path);
void PreprocessorClearSystemIncludePaths(Preprocessor* p);
void PreprocessorDefineMacro(Preprocessor* p, const char* macro_name,
                             const char* value);
void PreprocessorUndefineMacro(Preprocessor* p, String* macro_name);

// Header-unit support. Collection appends borrowed Macro* definitions created
// by source files (excluding command-line/predefined state). Import validates
// conflicts before copying a definition into this preprocessor.
void PreprocessorCollectHeaderUnitMacros(Preprocessor* p, Vector* out);
bool PreprocessorCanImportMacro(Preprocessor* p, const Macro* macro);
bool PreprocessorImportMacro(Preprocessor* p, const Macro* macro,
                             bool* inserted);

void PreprocessorReplaceMacros(Preprocessor* p, String* line);

bool PreprocessorParseDirective(Preprocessor* p, String* line);
bool PreprocessorDirectiveProducedOutput(Preprocessor* p);
Macro* PreprocessorFindMacro(Preprocessor* p, String* macro_name);
bool PreprocessorMacroNameIsDefined(Preprocessor* p, String* macro_name);
void PreprocessorWarning(Preprocessor* preprocessor, const char* warn,
                         const char* error, ...);

bool PreprocessorLineIsCompiledIn(Preprocessor* p);
// Called when `lex` has read all of its current, included source, before
// deleting it.
void PreprocessorFinishIncludedSource(struct Lex* lex);

void PreprocessorPrintStats(Preprocessor* p, FILE* fp);

void PreprocessorDefineArchitectureMacros(Preprocessor* p);

bool PreprocessorParseIncludeFilename(Preprocessor* p, String* line,
                                      size_t* pos, String* filename,
                                      bool* system_include);

bool PreprocessorHasInclude(Preprocessor* p, String* filename,
                            bool system_include);
bool PreprocessorHasIncludeNext(Preprocessor* p, String* filename,
                                bool system_include);

void PreprocessorCopyOptions(Preprocessor* to, Preprocessor* from);
void PreprocessorCopyMacros(Preprocessor* to, Preprocessor* from);

#endif /* preprocessor_h */
