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

#ifndef IOV_MAX
#define IOV_MAX 1024
#endif
#ifndef UIO_MAXIOV
#define UIO_MAXIOV 1024
#endif

struct iovec {
  void* iov_base;
  size_t iov_len;
};

ssize_t readv(int fd, const struct iovec* iov, int iovcnt);
ssize_t writev(int fd, const struct iovec* iov, int iovcnt);
ssize_t preadv(int fd, const struct iovec* iov, int iovcnt, off_t offset);
ssize_t pwritev(int fd, const struct iovec* iov, int iovcnt, off_t offset);
#if defined(__DAVECC_DAVEOS__)
ssize_t preadv64(int fd, const struct iovec* iov, int iovcnt, long offset);
ssize_t pwritev64(int fd, const struct iovec* iov, int iovcnt, long offset);
#endif

#ifdef __cplusplus
}
#endif

#endif

#endif /* davecc_sys_uio_h */
