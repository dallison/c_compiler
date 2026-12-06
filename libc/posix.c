//
//  posix.c
//  c_compiler
//
//  Created by David Allison on 1/18/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#include <errno.h>
#include <fcntl.h>
#include <syscall.h>
#include <stddef.h>
#include <stdarg.h>
#if defined(__DAVECC_DAVEOS__)
#include <pthread.h>
#endif

// open/close/read/lseek live in posix_open.c, posix_close.c, posix_read.c
// and posix_lseek.c so they only link when used.  write/abort/_Exit stay
// here; virtually every program needs them.
#if defined(__p_code__)
static int PCodeWrite(int fd, const char* buffer, size_t len) {
  (void)fd;
  (void)buffer;
  (void)len;
  return asm(
      "ldw r0, [ap, #16]\n"
      "ldx r1, [ap, #20]\n"
      "ldx r2, [ap, #28]\n"
      "esc #2");
}

ssize_t write(int fd, const void* buffer, size_t len) {
  ssize_t result = PCodeWrite(fd, buffer, len);
  if (result > 0) {
    __builtin_observable_checkpoint();
  }
  return result;
}

__attribute__((noreturn)) void abort() {
  asm("esc #11");
}

void _Exit(int status) {
  (void)status;
  asm(
      "ldw r0, [ap, #16]\n"
      "esc #12");
}
#else
ssize_t write(int fd, const void* buffer, size_t len) {
#if defined(__DAVECC_DAVEOS__)
  pthread_testcancel();
#endif
  ssize_t result = syscall(SYS_WRITE, fd, buffer, len);
#if defined(__DAVECC_DAVEOS__)
  pthread_testcancel();
#endif
  if (result > 0) {
    __builtin_observable_checkpoint();
  }
#if defined(__DAVECC_DAVEOS__)
  /* Kernel: -DAVEOS_E*. -1 is ENOENT because DAVEOS_ENOENT is 1. */
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
#endif
  return result;
}

__attribute__((noreturn)) void abort() {
  syscall(SYS_ABORT);
}

void _Exit(int status) {
  syscall(SYS_EXIT, status);
}
#endif

void _exit(int status) {
  _Exit(status);
}
