//
//  lfs64.c
//  c_compiler
//
// The Large File Support names (`fopen64`, `getrlimit64`, ...).  off_t is
// 64 bits wide on DaveOS, so each is its plain counterpart under another name.
//

#if defined(__DAVECC_DAVEOS__)

#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/statfs.h>
#include <sys/uio.h>
#include <unistd.h>

FILE* fopen64(const char* restrict filename, const char* restrict mode) {
  return fopen(filename, mode);
}

FILE* freopen64(const char* restrict filename, const char* restrict mode,
                FILE* restrict stream) {
  return freopen(filename, mode, stream);
}

FILE* tmpfile64(void) { return tmpfile(); }

int fseeko64(FILE* stream, off64_t offset, int whence) {
  return fseeko(stream, offset, whence);
}

off64_t ftello64(FILE* stream) { return ftello(stream); }

int fgetpos64(FILE* restrict stream, fpos64_t* restrict pos) {
  return fgetpos(stream, pos);
}

int fsetpos64(FILE* stream, const fpos64_t* pos) {
  return fsetpos(stream, pos);
}

int mkstemp64(char* template_name) { return mkstemp(template_name); }

ssize_t preadv64(int fd, const struct iovec* iov, int iovcnt, off64_t offset) {
  return preadv(fd, iov, iovcnt, offset);
}

ssize_t pwritev64(int fd, const struct iovec* iov, int iovcnt,
                  off64_t offset) {
  return pwritev(fd, iov, iovcnt, offset);
}

int lockf64(int fd, int cmd, off64_t len) { return lockf(fd, cmd, len); }

int posix_fallocate64(int fd, off64_t offset, off64_t len) {
  return posix_fallocate(fd, offset, len);
}

int statfs64(const char* path, struct statfs64* buf) {
  return statfs(path, (struct statfs*)buf);
}

int fstatfs64(int fd, struct statfs64* buf) {
  return fstatfs(fd, (struct statfs*)buf);
}

int getrlimit64(int resource, struct rlimit64* limit) {
  return getrlimit(resource, (struct rlimit*)limit);
}

int setrlimit64(int resource, const struct rlimit64* limit) {
  return setrlimit(resource, (const struct rlimit*)limit);
}

int prlimit64(pid_t pid, int resource, const struct rlimit64* new_limit,
              struct rlimit64* old_limit) {
  return prlimit(pid, resource, (const struct rlimit*)new_limit,
                 (struct rlimit*)old_limit);
}

int glob64(const char* pattern, int flags, int (*errfunc)(const char*, int),
           glob64_t* pglob) {
  return glob(pattern, flags, errfunc, pglob);
}

void globfree64(glob64_t* pglob) { globfree(pglob); }

#endif  // __DAVECC_DAVEOS__
