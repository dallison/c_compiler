//
//  fseek.c
//  c_compiler
//
//  Created by David Allison on 12/22/21.
//  Copyright © 2021 David Allison. All rights reserved.
//

#include <stdio.h>
#include <unistd.h>

#if !defined(__6502__)
extern long __davecc_stdio_seek(FILE* stream, long offset, int whence);
#endif

#if !defined(__6502__)
static long LogicalPos(FILE* stream) {
  return stream->fd_pos - (stream->rlimit - stream->rindex) -
         stream->unget_index;
}
#endif

int fseek(FILE *stream, long int offset, int whence) {
  if (stream->windex != 0 && fflush(stream) == EOF) {
    return -1;
  }

#if !defined(__6502__)
  if (stream->fd_pos_valid && whence != SEEK_END) {
    long target = (whence == SEEK_SET) ? offset : LogicalPos(stream) + offset;
    long buf_start = stream->fd_pos - stream->rlimit;
    if (stream->buf != NULL && stream->rlimit > 0 && target >= buf_start &&
        target <= stream->fd_pos) {
      stream->rindex = (int)(target - buf_start);
      stream->unget_index = 0;
      stream->eof_flag = 0;
      return 0;
    }
    if (target != stream->fd_pos) {
      long e = __davecc_stdio_seek(stream, target, SEEK_SET);
      if (e == -1) {
        return -1;
      }
      stream->fd_pos = e;
    }
    stream->rindex = 0;
    stream->rlimit = 0;
    stream->eof_flag = 0;
    stream->unget_index = 0;
    return 0;
  }
#endif

  if (whence == SEEK_CUR) {
    offset -= (stream->rlimit - stream->rindex) + stream->unget_index;
  }
#if defined(__6502__)
  long e = lseek(stream->fd, offset, whence);
#else
  long e = __davecc_stdio_seek(stream, offset, whence);
#endif
  if (e == -1) {
    return -1;
  }
#if !defined(__6502__)
  stream->fd_pos = e;
  stream->fd_pos_valid = 1;
#endif
  stream->rindex = 0;
  stream->rlimit = 0;
  stream->eof_flag = 0;
  stream->unget_index = 0;
  return 0;
}

long int ftell(FILE *stream) {
  if (stream->windex != 0 && fflush(stream) == EOF) {
    return -1;
  }
#if !defined(__6502__)
  if (stream->fd_pos_valid) {
    return LogicalPos(stream);
  }
#endif
#if defined(__6502__)
  long position = lseek(stream->fd, 0, SEEK_CUR);
#else
  long position = __davecc_stdio_seek(stream, 0, SEEK_CUR);
#endif
  if (position == -1) {
    return -1;
  }
#if !defined(__6502__)
  stream->fd_pos = position;
  stream->fd_pos_valid = 1;
#endif
  return position - (stream->rlimit - stream->rindex) - stream->unget_index;
}

int fgetpos(FILE * restrict stream, fpos_t * restrict pos) {
  long p = ftell(stream);
  if (p == -1) {
    return -1;
  }
  *pos = p;
  return 0;
}

int fsetpos(FILE *stream, const fpos_t *pos) {
  return fseek(stream, *pos, SEEK_SET);
}

void rewind(FILE *stream) {
  int e = fseek(stream, 0, SEEK_SET);
  if (e == 0) {
    stream->eof_flag = 0;
  }
}

int fseeko(FILE *stream, off_t offset, int whence) {
  return fseek(stream, (long)offset, whence);
}

off_t ftello(FILE *stream) {
  return (off_t)ftell(stream);
}
