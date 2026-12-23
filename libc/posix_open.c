#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <syscall.h>

#if defined(__DAVECC_DAVEOS__)
static int DaveosRet(long result) {
  if (result >= 0) return (int)result;
  errno = (int)-result;
  return -1;
}
#endif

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
#if defined(__DAVECC_DAVEOS__)
  return DaveosRet(syscall(SYS_openat, AT_FDCWD, filename, flags, mode));
#elif defined(__DAVECC_NATIVE_LINUX__)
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
#if defined(__DAVECC_DAVEOS__)
  return DaveosRet(syscall(SYS_openat, dirfd, filename, flags, mode));
#else
  return syscall(SYS_openat, dirfd, filename, flags, mode);
#endif
}
#endif

int open64(const char* filename, int flags, ...) {
  va_list ap;
  va_start(ap, flags);
  int mode = 0;
  if (flags & O_CREAT) {
    mode = va_arg(ap, int);
  }
  va_end(ap);
  return open(filename, flags, mode);
}

#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
int openat64(int dirfd, const char* filename, int flags, ...) {
  va_list ap;
  va_start(ap, flags);
  int mode = 0;
  if (flags & O_CREAT) {
    mode = va_arg(ap, int);
  }
  va_end(ap);
  return openat(dirfd, filename, flags, mode);
}
#endif

int creat64(const char* filename, unsigned short mode) {
  return open(filename, O_CREAT | O_WRONLY | O_TRUNC, mode);
}
