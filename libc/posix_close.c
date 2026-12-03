#include <errno.h>
#include <syscall.h>

int close(int fd) {
#if defined(__DAVECC_DAVEOS__)
  long result = syscall(SYS_CLOSE, fd);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return (int)result;
#else
  return syscall(SYS_CLOSE, fd);
#endif
}
