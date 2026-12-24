//
//  linker_main.c
//  linkerlibrary
//
//  Created by David Allison on 6/27/19.
//  Copyright © 2019 David Allison. All rights reserved.
//
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "linker_main.h"
#include <string.h>
#include "linker_dynamic.h"
#include <stdlib.h>

static bool FileHasPrefix(const char* path, const char* prefix, size_t n) {
  FILE* fp = fopen(path, "rb");
  if (fp == NULL) {
    return false;
  }
  char buf[8];
  size_t got = fread(buf, 1, n, fp);
  fclose(fp);
  return got == n && memcmp(buf, prefix, n) == 0;
}

static bool FileIsElfRelocatable(const char* path) {
  FILE* fp = fopen(path, "rb");
  if (fp == NULL) {
    return false;
  }
  unsigned char buf[18];
  size_t got = fread(buf, 1, sizeof(buf), fp);
  fclose(fp);
  if (got < 18 || buf[0] != 0x7f || buf[1] != 'E' || buf[2] != 'L' ||
      buf[3] != 'F') {
    return false;
  }
  // e_type is at offset 16.  ET_REL is 1.  ELFDATA2LSB is 1.
  unsigned type = buf[5] == 1 ? (unsigned)buf[16] | ((unsigned)buf[17] << 8)
                              : ((unsigned)buf[16] << 8) | (unsigned)buf[17];
  return type == 1;
}

/* Shared objects are named libfoo.so or a versioned libfoo.so.1 / .so.1.0. */
static bool IsSharedLibraryArg(String* arg) {
  if (StringEndsWith(arg, ".so")) {
    return true;
  }
  const char* slash = strrchr(arg->value, '/');
  const char* base = slash != NULL ? slash + 1 : arg->value;
  const char* so = strstr(base, ".so.");
  if (so == NULL) {
    return false;
  }
  const char* p = so + 4;
  if (*p < '0' || *p > '9') {
    return false;
  }
  for (; *p != '\0'; p++) {
    if ((*p < '0' || *p > '9') && *p != '.') {
      return false;
    }
  }
  return true;
}

// Built-in MEMORY/SECTIONS layouts live in linker_script.c.  -T/--script
// selects a GNU ld / LLVM lld linker script; -t still picks a built-in
// layout name (program, rom, introm) when no script is given.
String* Link(int argc, char** argv) {
  Linker linker;
  LinkerInit(&linker);
  
  bool output_set = false;
  
  Vector object_files = {0};
  Vector static_library_names = {0};
  Vector whole_static_library_names = {0};
  Vector dynamic_library_names = {0};
  Vector library_search_dirs = {0};
  Vector library_searches = {0};
  const char* config_file = NULL;     // -T / --script
  const char* layout_type_name = "program";  // -t layout-type
  const char* command_line_entry = NULL;
  bool whole_archive = false;
  
  // Process all input args and flags.
  for (int i = 1; i < argc; i++) {
    if (argv[i][0] == '-') {
      // Check for whole-word arguments first.
      bool option_ok = false;
      if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0 ||
          strcmp(argv[i], "-V") == 0) {
        // Libtool and configure identify a GNU-compatible linker from this
        // line.  daveld accepts the GNU ld options those tools emit.
        printf("GNU ld (daveld) 0.1\n");
        exit(0);
      } else if (strcmp(argv[i], "-shared") == 0) {
        linker.building_dso = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-pie") == 0 ||
                 strcmp(argv[i], "--pie") == 0) {
        linker.building_pie = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-r") == 0 ||
                 strcmp(argv[i], "--relocatable") == 0) {
        linker.relocatable = true;
        linker.fully_static = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-bind-now") == 0) {
        linker.bind_now = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-defer-init") == 0) {
        linker.defer_program_init = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-Xsymbol-tables") == 0) {
          linker.print_symbol_tables = true;
          option_ok = true;
      } else if (strcmp(argv[i], "-Xrelocations") == 0) {
            linker.print_relocations = true;
            option_ok = true;
      } else if (strcmp(argv[i], "-Xsections") == 0) {
              linker.print_sections = true;
              option_ok = true;
      } else if (strcmp(argv[i], "--gc-sections") == 0) {
        linker.gc_sections = true;
        option_ok = true;
      } else if (strcmp(argv[i], "--no-gc-sections") == 0) {
        linker.gc_sections = false;
        option_ok = true;
      } else if (strcmp(argv[i], "--print-gc-sections") == 0) {
        linker.print_gc_sections = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-static") == 0) {
        linker.fully_static = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-dynamic") == 0) {
        linker.fully_static = false;
        option_ok = true;
      } else if (strcmp(argv[i], "-pthread") == 0 ||
                 strcmp(argv[i], "-pthreads") == 0) {
        /* Host packages pass -pthread; DaveOS libc is already threaded. */
        option_ok = true;
      } else if (strcmp(argv[i], "--as-needed") == 0 ||
                 strcmp(argv[i], "--no-as-needed") == 0 ||
                 strcmp(argv[i], "-as-needed") == 0 ||
                 strcmp(argv[i], "-no-as-needed") == 0) {
        /* DaveOS records every DT_NEEDED library that is named on the
         * command line.  GNU --as-needed would drop unused ones; accepting
         * the flag keeps JDK and libtool link lines working. */
        option_ok = true;
      } else if (strcmp(argv[i], "--export-dynamic") == 0 ||
                 strcmp(argv[i], "-export-dynamic") == 0 ||
                 strcmp(argv[i], "-E") == 0) {
        /* Every global with default visibility is always exported. */
        option_ok = true;
      } else if (strcmp(argv[i], "--disable-new-dtags") == 0) {
        linker.rpath_is_rpath = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-z") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "-z needs a keyword\n");
          break;
        }
        if (strcmp(argv[i], "origin") == 0) {
          linker.origin_flag = true;
        } else if (strcmp(argv[i], "defs") == 0) {
          linker.no_undefined = true;
        } else if (strcmp(argv[i], "nodefs") == 0) {
          linker.no_undefined = false;
        } else if (strcmp(argv[i], "now") == 0) {
          linker.bind_now = true;
        } else if (strcmp(argv[i], "lazy") == 0) {
          linker.bind_now = false;
        } else {
          fprintf(stderr, "Unknown -z keyword %s\n", argv[i]);
          break;
        }
        option_ok = true;
      } else if (strcmp(argv[i], "-whole-archive") == 0 ||
                 strcmp(argv[i], "--whole-archive") == 0) {
        whole_archive = true;
        option_ok = true;
      } else if (strcmp(argv[i], "-no-whole-archive") == 0 ||
                 strcmp(argv[i], "--no-whole-archive") == 0) {
        whole_archive = false;
        option_ok = true;
      } else if (strcmp(argv[i], "-rpath") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "-rpath needs a path\n");
          break;
        }
        VectorAppend(&linker.rpath, NewString(argv[i]));
        option_ok = true;
      } else if (strcmp(argv[i], "-soname") == 0 ||
                 strcmp(argv[i], "--soname") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "-soname needs a name\n");
          break;
        }
        StringSet(&linker.soname, argv[i]);
        option_ok = true;
      } else if (strncmp(argv[i], "-soname=", 8) == 0) {
        StringSet(&linker.soname, argv[i] + 8);
        option_ok = true;
        } else if (strcmp(argv[i], "-chdir") == 0) {
          i++;
          if (i >= argc) {
            fprintf(stderr, "-chdir needs a dir\n");
            break;
          }
          if (chdir(argv[i]) != 0) {
            fprintf(stderr, "cannot chdir to %s: %s\n", argv[i],
                    strerror(errno));
            break;
          }
          option_ok = true;
      } else if (strcmp(argv[i], "--version-script") == 0 ||
                 strcmp(argv[i], "-version-script") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "--version-script needs a file\n");
          break;
        }
        StringSet(&linker.version_script, argv[i]);
        option_ok = true;
      } else if (strncmp(argv[i], "--version-script=", 17) == 0) {
        StringSet(&linker.version_script, argv[i] + 17);
        option_ok = true;
      } else if (strncmp(argv[i], "-version-script=", 16) == 0) {
        StringSet(&linker.version_script, argv[i] + 16);
        option_ok = true;
      } else if (strcmp(argv[i], "-origin") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "-origin needs a value\n");
          break;
        }
        linker.origin = strtoll(argv[i], NULL, 0);
        option_ok = true;
      } else if (strcmp(argv[i], "-e") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "-e needs a value\n");
          break;
        }
        StringSet(&linker.entry_symbol, argv[i]);
        command_line_entry = argv[i];
        option_ok = true;
      } else if (strcmp(argv[i], "--dynamic-linker") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "--dynamic-linker needs a path\n");
          break;
        }
        StringSet(&linker.interpreter, argv[i]);
        option_ok = true;
      } else if (strncmp(argv[i], "--dynamic-linker=", 17) == 0) {
        StringSet(&linker.interpreter, argv[i] + 17);
        option_ok = true;
      } else if (strcmp(argv[i], "-T") == 0 ||
                 strcmp(argv[i], "--script") == 0) {
        i++;
        if (i >= argc) {
          fprintf(stderr, "%s needs a linker script\n", argv[i - 1]);
          break;
        }
        config_file = argv[i];
        option_ok = true;
      } else if (strncmp(argv[i], "--script=", 9) == 0) {
        config_file = argv[i] + 9;
        option_ok = true;
      } else if (strncmp(argv[i], "--layout=", 9) == 0) {
        layout_type_name = argv[i] + 9;
        option_ok = true;
      }
      if (!option_ok) {
        // Not a word argument, check of letter args.
        switch (argv[i][1]) {
          case 'L': {
            // Library search path entry.
            String* path = NewString(&argv[i][2]);
            VectorAppend(&library_search_dirs, path);
            break;
          case 'l': {
            // Library using search path.
            String* lib = NewString(&argv[i][2]);
            VectorAppend(&library_searches, lib);
            break;
          }
          case 'o':
            i++;
            if (i >= argc) {
              fprintf(stderr, "-o needs an output filename\n");
              break;
            }
            StringSet(&linker.output_filename, argv[i]);
            output_set = true;
            break;
          case 'I':
            // Set interpreter.
            StringSet(&linker.interpreter, &argv[i][2]);
            break;
          case 'T':
            // GNU ld / lld: -Tscript or -T script.
            if (argv[i][2] == '\0') {
              i++;
              if (i >= argc) {
                fprintf(stderr, "-T needs a linker script\n");
                break;
              }
              config_file = argv[i];
            } else {
              config_file = &argv[i][2];
            }
            break;
          case 't':
            // Layout type.
            layout_type_name = &argv[i][2];
            break;
          default:
            fprintf(stderr, "Unknown option %s\n", argv[i]);
            break;
          }
        }
      }
    } else {
      String arg;
      StringInit(&arg, argv[i]);
      // Static libraries end in ".a". Bazel names an alwayslink archive
      // ".lo". zlib and libtool also emit ".lo" files that are ELF
      // relocatable objects, so the suffix alone is not enough.
      if (StringEndsWith(&arg, ".lo") &&
          FileHasPrefix(argv[i], "!<arch>\n", 8)) {
        VectorAppend(&whole_static_library_names, (void*)argv[i]);
      } else if (StringEndsWith(&arg, ".a") ||
                 FileHasPrefix(argv[i], "!<arch>\n", 8)) {
        VectorAppend(whole_archive ? &whole_static_library_names
                                  : &static_library_names,
                     (void*)argv[i]);
      } else if (StringEndsWith(&arg, ".o") || StringEndsWith(&arg, ".lo") ||
                 FileIsElfRelocatable(argv[i])) {
        String* filename = NewString(argv[i]);
        VectorAppend(&object_files, filename);
      } else if (IsSharedLibraryArg(&arg)) {
        VectorAppend(&dynamic_library_names, (void*)argv[i]);
      } else {
        fprintf(stderr, "Unknown file type %s\n", argv[i]);
      }
      StringDestruct(&arg);
    }
  }
  
  if (linker.building_pie &&
      (linker.building_dso || linker.relocatable || linker.fully_static)) {
    fprintf(stderr, "-pie cannot be combined with -shared, -r, or -static\n");
    return NULL;
  }

  if (!output_set) {
    if (linker.relocatable) {
      StringSet(&linker.output_filename, "a.o");
    } else if (linker.building_dso) {
      // If we are building a shared object find the
      // first .o file and set the output to the same
      // name with the extension .so
      for (size_t i = 0; i < object_files.length; i++) {
        String* filename = object_files.value.p[i];
        if (StringEndsWith(filename, ".o") || StringEndsWith(filename, ".lo")) {
          size_t trim = StringEndsWith(filename, ".lo") ? 3 : 2;
          StringSubstring(filename, 0, filename->length - trim,
                          &linker.output_filename);
          StringAppend(&linker.output_filename, ".so");
          break;
        }
      }
    }
  }
  
  // Read all the object files.
  for (size_t i = 0; i < object_files.length; i++) {
    String* filename = object_files.value.p[i];
    bool ok = LinkerReadObjectFile(&linker, filename);
    if (!ok) {
      fprintf(stderr, "Failed to read object file %s\n", filename->value);
    }
    StringDestruct(filename);
  }
  
  if (linker.elf_machine_type == 0) {
    fprintf(stderr, "No files to link\n");
    return NULL;
  }

  LinkerInitArchitecture(&linker);
  LinkerInitConfigLayout(&linker, config_file, layout_type_name);
  // An explicit -e takes precedence over ENTRY() in the script.
  if (command_line_entry != NULL) {
    StringSet(&linker.entry_symbol, command_line_entry);
  }
  LinkerInitDynamic(&linker);
  
  for (size_t i = 0; i < library_search_dirs.length; i++) {
    LinkerAddLibrarySearchDir(&linker, library_search_dirs.value.p[i]);
  }

  int num_errors = 0;
  for (size_t i = 0; i < library_searches.length; i++) {
    String* lib = library_searches.value.p[i];
    bool found = LinkerAddLibrary(&linker, lib->value);
    if (!found) {
      fprintf(stderr, "Unable to find library %s\n", lib->value);
      num_errors++;
    }
    StringDelete(lib);
  }

  // Add all static and dynamic libraries.
  for (size_t i = 0; i < static_library_names.length; i++) {
    LinkerAddStaticLibrary(&linker, static_library_names.value.p[i]);
  }
  for (size_t i = 0; i < whole_static_library_names.length; i++) {
    LinkerAddWholeStaticLibrary(
        &linker, whole_static_library_names.value.p[i]);
  }
  for (size_t i = 0; i < dynamic_library_names.length; i++) {
    LinkerAddDynamicLibrary(&linker, dynamic_library_names.value.p[i]);
  }
  
  // Done with temporary vectors.
  VectorDestruct(&object_files);
  VectorDestruct(&static_library_names);
  VectorDestruct(&whole_static_library_names);
  VectorDestruct(&dynamic_library_names);
  VectorDestruct(&library_search_dirs);
  VectorDestruct(&library_searches);
  if (num_errors != 0) {
    return NULL;
  }
  if (!linker.fully_static) {
    DynamicLinkerInventSymbols(&linker, linker.dynamic_linker);
  }
  
  // Link all the files together.
  LinkerLinkAllFiles(&linker);
  
  if (linker.num_errors != 0) {
    LinkerDestruct(&linker);
    return NULL;
  }
  // Open the output file and write the ELF file.
  String* output = NewString(linker.output_filename.value);
  FILE* fp = fopen(linker.output_filename.value, "w");
  if (fp == NULL) {
    fprintf(stderr, "Can't open output file %s: %s\n",
            linker.output_filename.value, strerror(errno));
    return NULL;
  }
  int ok = LinkerWriteOutput(&linker, fp);
  fclose(fp);
  if (ok && !linker.building_dso && !linker.relocatable &&
      chmod(linker.output_filename.value, 0755) != 0) {
    fprintf(stderr, "Can't make output file executable %s: %s\n",
            linker.output_filename.value, strerror(errno));
    ok = 0;
  }
  
  // We're done.
  LinkerDestruct(&linker);
  return ok ? output : NULL;
}
