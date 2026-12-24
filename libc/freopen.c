//
//  freopen.c
//  c_compiler
//

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

extern void __davecc_memstream_detach(FILE* stream);

// Translates an fopen mode to open(2) flags, or returns -1.
static int OpenFlags(const char* mode) {
  int access;
  int flags;
  if (*mode == 'r') {
    access = O_RDONLY;
    flags = 0;
  } else if (*mode == 'w') {
    access = O_WRONLY;
    flags = O_CREAT | O_TRUNC;
  } else if (*mode == 'a') {
    access = O_WRONLY;
    flags = O_CREAT | O_APPEND;
  } else {
    return -1;
  }
  for (const char* m = mode + 1; *m != '\0'; m++) {
    if (*m == '+') {
      access = O_RDWR;
    } else if (*m == 'x' && *mode == 'w') {
      flags |= O_EXCL;
    } else if (*m == 'e') {
      flags |= O_CLOEXEC;
    } else if (*m != 'b') {
      return -1;
    }
  }
  return access | flags;
}

// Applies a new mode to the file `stream` already has open.
static int ChangeMode(int fd, int flags) {
  int current = fcntl(fd, F_GETFL);
  if (current == -1) {
    return -1;
  }
  int have = current & O_ACCMODE;
  if (have != O_RDWR && have != (flags & O_ACCMODE)) {
    errno = EBADF;
    return -1;
  }
  if ((flags & O_TRUNC) != 0 && ftruncate(fd, 0) != 0 && errno != EINVAL) {
    return -1;
  }
  return fcntl(fd, F_SETFL, (current & ~O_APPEND) | (flags & O_APPEND));
}

// Opens `filename` on the descriptor the stream already uses, so
// freopen(..., stdout) leaves descriptor 1 naming the new file.
static int OpenOn(int fd, const char* filename, int flags) {
  int opened = open(filename, flags, 0666);
  if (opened == -1) {
    return -1;
  }
  if (opened == fd) {
    return 0;
  }
  int result = dup2(opened, fd);
  int error = errno;
  close(opened);
  errno = error;
  if (result != -1 && (flags & O_CLOEXEC) != 0) {
    fcntl(fd, F_SETFD, FD_CLOEXEC);
  }
  return result == -1 ? -1 : 0;
}

FILE* freopen(const char* restrict filename, const char* restrict mode,
              FILE* restrict stream) {
  if (stream == NULL) {
    errno = EINVAL;
    return NULL;
  }
  // A failure to write out the old contents does not stop the reopen.
  fflush(stream);
  __davecc_memstream_detach(stream);
  int flags = mode != NULL ? OpenFlags(mode) : -1;
  int result = -1;
  if (flags == -1) {
    errno = EINVAL;
  } else if (filename == NULL) {
    result = ChangeMode(stream->fd, flags);
  } else {
    result = OpenOn(stream->fd, filename, flags);
  }
  stream->windex = 0;
  stream->rindex = 0;
  stream->rlimit = 0;
  stream->unget_index = 0;
  stream->eof_flag = 0;
  stream->error_flag = 0;
  stream->orientation = 0;
  if (result == -1) {
    int error = errno;
    fclose(stream);
    errno = error;
    return NULL;
  }
#if !defined(__6502__)
  long position = (flags & O_APPEND) != 0 ? lseek(stream->fd, 0, SEEK_END)
                                          : lseek(stream->fd, 0, SEEK_CUR);
  stream->fd_pos = position >= 0 ? position : 0;
  stream->fd_pos_valid = position >= 0;
#endif
  return stream;
}
