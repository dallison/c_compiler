#include <errno.h>
#include <stddef.h>
#include <syscall.h>

#if defined(__p_code__)
ssize_t read(int fd, char* buffer, size_t len) {
  (void)fd;
  (void)buffer;
  (void)len;
  return asm(
      "ldw r0, [ap, #16]\n"
      "ldx r1, [ap, #20]\n"
      "ldx r2, [ap, #28]\n"
      "esc #3");
}
#elif defined(__DAVECC_DAVEOS__)
ssize_t read(int fd, char* buffer, size_t len) {
  long result = syscall(SYS_READ, fd, buffer, len);
  /* Kernel: -DAVEOS_E*. -1 is ENOENT because DAVEOS_ENOENT is 1. */
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return result;
}
#else
ssize_t read(int fd, char* buffer, size_t len) {
  return syscall(SYS_READ, fd, buffer, len);
}
#endif
