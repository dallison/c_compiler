//
//  fputc.c
//  c_compiler
//
//  Created by David Allison on 12/2/21.
//  Copyright © 2021 David Allison. All rights reserved.
//

#include <stdio.h>
#include <fcntl.h>
#include <stdlib.h>

#if !defined(__6502__)
extern ssize_t __davecc_stdio_write(FILE* stream, const void* buf, size_t n);
#endif

extern void Break();
extern void (*__davecc_stdio_fini_hook)(void);
void __davecc_stdio_fini(void);

int fputc(int c, FILE* stream) {
  if (stream->orientation == 0) {
    stream->orientation = -1;
  }
  if (stream->buf == NULL) {
    char ch = c;
    ssize_t remaining = 1;
    while (remaining > 0) {
#if defined(__6502__)
      ssize_t n = write(stream->fd, &ch, 1);
#else
      ssize_t n = __davecc_stdio_write(stream, &ch, 1);
#endif
      if (n < 0) {
        return EOF;
      }
#if !defined(__6502__)
      if (stream->fd_pos_valid) {
        stream->fd_pos += n;
      }
#endif
      remaining -= n;
    }
    return (unsigned char)c;
  }
  if (__davecc_stdio_fini_hook == NULL) {
    __davecc_stdio_fini_hook = __davecc_stdio_fini;
  }
  // Buffer full?
  if (stream->windex == stream->bufsize) {
    int e = fflush(stream);
    if (e != 0) {
      return e;
    }
  }
  // Add to next position in buffer.
  stream->buf[stream->windex++] = c;

  if (c == '\n' && stream->buffering_mode == _IOLBF) {
    // Flush on newline.
    if (fflush(stream) != 0) {
      return EOF;
    }
  }
  return (unsigned char)c;
}

int putc(int c, FILE* stream) {
  return fputc(c, stream);
}

int putchar(int c) {
  return fputc(c, stdout);
}

