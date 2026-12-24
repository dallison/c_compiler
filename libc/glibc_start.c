//
//  glibc_start.c
//  c_compiler
//
//  glibc-ABI process entry for Linux-linked dynamic programs.
//
//  A program linked against the glibc soname (libc.so.6) and crt1.o calls
//  __libc_start_main(main, argc, argv, init, fini, rtld_fini, stack_end)
//  from its _start.  DaveOS maps libc.so.6 to libcdaveos.so, so this is the
//  definition that call lands on.  DaveOS's own crt0 does the same work
//  directly; this only adapts the glibc calling convention.
//
//  This file is compiled only into libcdaveos.so.  The static DaveOS archives
//  must not carry a second entry point.
//

#include <stdlib.h>

extern void __davecc_program_init(void);
extern void __davecc_environ_init(char** environment);
extern void __davecc_set_program_invocation(char** argv);

// glibc 2.34+ passes init == NULL and runs .init_array from the program
// initializer, and fini/rtld_fini are handled by exit().  Only main, argc,
// argv and the environment are needed.
int __libc_start_main(int (*main_fn)(int, char**, char**), int argc,
                      char** argv, void (*init)(void), void (*fini)(void),
                      void (*rtld_fini)(void), void* stack_end) {
  (void)init;
  (void)fini;
  (void)rtld_fini;
  (void)stack_end;
  // envp follows argv[argc] (NULL).
  char** envp = argv + argc + 1;
  __davecc_environ_init(envp);
  __davecc_set_program_invocation(argv);
  __davecc_program_init();
  exit(main_fn(argc, argv, envp));
}
