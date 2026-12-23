#include <errno.h>
#include <fcntl.h>
#include <syscall.h>

long lseek(int fd, fpos_t pos, int whence) {
  long result = syscall(SYS_LSEEK, fd, pos, whence);
#if defined(__DAVECC_DAVEOS__)
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
#endif
  return result;
}

long lseek64(int fd, fpos_t pos, int whence) {
  return lseek(fd, pos, whence);
}
