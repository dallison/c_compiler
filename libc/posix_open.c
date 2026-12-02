#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <syscall.h>

// The open function can take an extra arg for the open mode
// if O_CREAT is in the flags.
int open(const char* filename, int flags, ...) {
  va_list ap;
  va_start(ap, flags);
  int mode = 0;
  if (flags & O_CREAT) {
    mode = va_arg(ap, int);
  }
  va_end(ap);
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
  return syscall(SYS_openat, AT_FDCWD, filename, flags, mode);
#else
  return syscall(SYS_OPEN, filename, flags, mode);
#endif
}

#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
// openat: a relative |filename| resolves from |dirfd| (a directory fd, or
// AT_FDCWD for the cwd). Absolute names ignore |dirfd|.
int openat(int dirfd, const char* filename, int flags, ...) {
  va_list ap;
  va_start(ap, flags);
  int mode = 0;
  if (flags & O_CREAT) {
    mode = va_arg(ap, int);
  }
  va_end(ap);
  return syscall(SYS_openat, dirfd, filename, flags, mode);
}
#endif
