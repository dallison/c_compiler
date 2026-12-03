#ifndef davecc_sys_uio_h
#define davecc_sys_uio_h

#if defined(__DAVECC_NATIVE_DARWIN__)
#include_next <sys/uio.h>
#else

#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

struct iovec {
  void* iov_base;
  size_t iov_len;
};

ssize_t readv(int fd, const struct iovec* iov, int iovcnt);
ssize_t writev(int fd, const struct iovec* iov, int iovcnt);

#ifdef __cplusplus
}
#endif

#endif

#endif /* davecc_sys_uio_h */
