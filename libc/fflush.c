//
//  fflush.c
//  c_compiler
//
//  Created by David Allison on 12/2/21.
//  Copyright © 2021 David Allison. All rights reserved.
//

#include <stdio.h>
#include <fcntl.h>
#include <stdlib.h>
#include <errno.h>

extern int __davecc_memstream_sync(FILE* stream);
#if !defined(__6502__)
extern ssize_t __davecc_stdio_write(FILE* stream, const void* buf, size_t n);
#endif

int fflush(FILE *stream) {
  if (stream == NULL) {
    // Flush all files.
    FILE* fp = __all_files;
    while (fp != NULL) {
      fflush(fp);   // Ignore error if any.
      fp = fp->next;
    }
    return 0;
  }
  
  if (stream->buf != NULL) {
    // Flush any input chars not read.
    stream->rlimit = stream->rindex = 0;
    
    // Flush output to OS.
    ssize_t remaining = stream->windex;           // Bytes remaining to write.
    stream->windex = 0;
    const char* buf = stream->buf;
    
    // The call to write may not write all bytes in one call.
    while (remaining > 0) {
      ssize_t nbytes = remaining;
#if defined(__6502__)
      ssize_t n = write(stream->fd, buf, remaining);
#else
      ssize_t n = __davecc_stdio_write(stream, buf, (size_t)remaining);
#endif
      if (n < 0) {
        stream->error_flag = 1;
        return EOF;
      }
#if !defined(__6502__)
      if (stream->fd_pos_valid) {
        stream->fd_pos += n;
      }
#endif
      // Update for next iteration.
      remaining -= n;
      buf += n;
    }
  }
  if (__davecc_memstream_sync(stream) != 0) {
    stream->error_flag = 1;
    return EOF;
  }
  return 0;
}
