//
//  glibc_compat.c
//  c_compiler
//
//  glibc ABI names that GCC/Clang-linked Linux binaries expect from libc.so.6.
//  Compiled only into libcdaveos.so.
//

#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

extern int* __davecc_errno_location(void);

int* __errno_location(void) {
  return __davecc_errno_location();
}

uintptr_t __stack_chk_guard = (uintptr_t)0x9e3779b97f4a7c15ULL;

void __stack_chk_fail(void) {
  static const char msg[] = "stack smashing detected\n";
  (void)write(2, msg, sizeof(msg) - 1);
  abort();
}
