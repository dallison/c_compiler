//
//  stdio.c
//  c_compiler
//
//  Created by David Allison on 12/2/21.
//  Copyright © 2021 David Allison. All rights reserved.
//

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>

#define STATIC static

#if defined(DAVECC_PAGED_LIBC)

typedef char paged_file_is_32[(sizeof(FILE) == 32) ? 1 : -1];

static void ClearBytes(unsigned char* p, int n) {
  int i;
  for (i = 0; i < n; i++) {
    p[i] = 0;
  }
}

// Fill the cassette output buffer. The sideways image cannot hold the
// initializers: those addresses are main RAM, and only the primary image
// runs this. A later image's init must not wipe the streams.
void __paged_init_stdio(void) {
  FILE* in = (FILE*)PAGED_STDIN_FILE;
  FILE* out = (FILE*)PAGED_STDOUT_FILE;
  FILE* err = (FILE*)PAGED_STDERR_FILE;
  ClearBytes((unsigned char*)PAGED_STDIN_FILE,
             (PAGED_STDERR_PTR + 2) - PAGED_STDIN_FILE);
  in->fd = 0;
  in->buf = (char*)PAGED_STDIN_BUF;
  in->bufsize = BUFSIZ;
  in->buffering_mode = _IOLBF;
  in->next = out;
  out->fd = 1;
  out->buf = (char*)PAGED_STDOUT_BUF;
  out->bufsize = BUFSIZ;
  out->buffering_mode = _IOLBF;
  out->prev = in;
  out->next = err;
  err->fd = 2;
  err->buffering_mode = _IONBF;
  err->prev = out;
  stdin = in;
  stdout = out;
  stderr = err;
  __all_files = in;
  __last_file = err;
}

FILE* __all_files;
FILE* __last_file;

#else

STATIC char __davecc_stdin_buffer[BUFSIZ];
STATIC char __davecc_stdout_buffer[BUFSIZ];

STATIC FILE __davecc_stdin, __davecc_stdout, __davecc_stderr;
STATIC FILE __davecc_stdin = {.fd = 0,
                              .buf = __davecc_stdin_buffer,
                              .bufsize = BUFSIZ,
                              .buffering_mode = _IOLBF,
                              .prev = NULL,
                              .next = &__davecc_stdout};
STATIC FILE __davecc_stdout = {.fd = 1,
                               .buf = __davecc_stdout_buffer,
                               .bufsize = BUFSIZ,
                               .buffering_mode = _IOLBF,
                               .prev = &__davecc_stdin,
                               .next = &__davecc_stderr};
STATIC FILE __davecc_stderr = {
    .fd = 2, .buffering_mode = _IONBF, .prev = &__davecc_stdout};

FILE* stdin = &__davecc_stdin;
FILE* stdout = &__davecc_stdout;
FILE* stderr = &__davecc_stderr;

FILE* __all_files = &__davecc_stdin;
FILE* __last_file = &__davecc_stderr;

#endif

void __davecc_stdio_fini(void) {
  fflush(NULL);
}

#include <syscall.h>

#if defined(__DAVECC_HAS_THREADS__)
#include <pthread.h>

static pthread_mutex_t stdio_file_lock;
static pthread_once_t stdio_file_lock_once = PTHREAD_ONCE_INIT;

static void StdioFileLockInit(void) {
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
  pthread_mutex_init(&stdio_file_lock, &attr);
  pthread_mutexattr_destroy(&attr);
}

void flockfile(FILE* stream) {
  (void)stream;
  pthread_once(&stdio_file_lock_once, StdioFileLockInit);
  pthread_mutex_lock(&stdio_file_lock);
}

int ftrylockfile(FILE* stream) {
  (void)stream;
  pthread_once(&stdio_file_lock_once, StdioFileLockInit);
  return pthread_mutex_trylock(&stdio_file_lock);
}

void funlockfile(FILE* stream) {
  (void)stream;
  pthread_mutex_unlock(&stdio_file_lock);
}
#elif !defined(__6502__)
// One thread, so the lock is always free.
void flockfile(FILE* stream) { (void)stream; }

int ftrylockfile(FILE* stream) {
  (void)stream;
  return 0;
}

void funlockfile(FILE* stream) { (void)stream; }
#endif

// setbuf/setvbuf are in stdio_setvbuf.c and feof/ferror/clearerr are in
// stdio_flags.c so this file (pulled in by the stdin/stdout/stderr globals)
// stays minimal.
