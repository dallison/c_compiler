//
//  stdio.h
//  c_compiler
//
//  Created by David Allison on 1/11/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef stdio_h
#define stdio_h

#ifdef __DAVECC__
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EOF (-1)
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void*)0)
#endif

#ifndef __FPOS_T
#if defined(__6502__)
typedef int fpos_t;
#else
typedef long fpos_t;
#endif
#define __FPOS_T
#endif

#ifndef __SIZE_T
#if defined(__LP64__)
typedef unsigned long size_t;
#else
typedef unsigned int size_t;
#endif
#define __SIZE_T
#endif

#ifndef __SSIZE_T
#if defined(__LP64__)
typedef long ssize_t;
#else
typedef int ssize_t;
#endif
#define __SSIZE_T
#endif

#ifndef __OFF_T
#define __OFF_T
#if defined(__DAVECC_NATIVE_DARWIN__)
typedef long long off_t;
#else
typedef long off_t;
#endif
#endif

#ifndef __mode_t
#define __mode_t
#if defined(__6502__)
typedef char mode_t;
#elif defined(__DAVECC_NATIVE_DARWIN__)
typedef unsigned short mode_t;
#else
typedef int mode_t;
#endif
#endif
#if defined(__6502__)
typedef char char_t;
#else
typedef int char_t;
#endif

typedef struct FILE {
  int fd;         // OS file descriptor.
  char* buf;      // Buffer (or NULL).
  int bufsize;    // Buffer size (or 0).
  int rindex;     // Read index into buf.
  int rlimit;     // Limit of chars to read.
  int windex;     // Write index.
  mode_t buffering_mode;   // _IOFBF, _IOLBF or _IONBF
  char buffer_owned;    // The buffer is owned by this FILE.
  char unget_index;     // Index into unget_buf for ungotten bytes.
  char eof_flag;        // 1 if EOF reached.
  char error_flag;      // 1 for error condition.
  signed char orientation;  // -1 byte, 0 unoriented, 1 wide.
  char unget_buf[10];   // Buffer for unget.
  struct FILE* prev;
  struct FILE* next;
#if !defined(__6502__)
  /* Cached OS offset after the last read/write into the buffer. */
  long fd_pos;
  char fd_pos_valid;
#endif
} FILE;

// Buffering modes.
#define _IOFBF 1        // Full buffering.
#define _IOLBF 2        // Line buffering.
#define _IONBF 3        // No buffering.

// Default buffer size.
#if defined(__6502__)
#define BUFSIZ 64
#else
#define BUFSIZ 4096
#endif

#define FOPEN_MAX 16
#if defined(__6502__)
#define FILENAME_MAX 16
#else
#define FILENAME_MAX 256
#endif
#define L_tmpnam 16
#if defined(__DAVECC_DAVEOS__)
#define P_tmpdir "/tmp"
#endif

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define TMP_MAX 256

// Paged BBC libc keeps the three standard streams in the cassette output
// buffer so every sideways bank can dereference them. Each FILE is 32
// bytes. The pointers themselves sit after the two 64-byte buffers.
#if defined(__6502__) && (defined(__DAVECC_PAGED_LIBC__) || defined(DAVECC_PAGED_LIBC))
#define PAGED_STDIN_FILE 0x0900
#define PAGED_STDOUT_FILE 0x0920
#define PAGED_STDERR_FILE 0x0940
#define PAGED_STDIN_BUF 0x0960
#define PAGED_STDOUT_BUF 0x09A0
#define PAGED_STDIN_PTR 0x09E0
#define PAGED_STDOUT_PTR 0x09E2
#define PAGED_STDERR_PTR 0x09E4
#define stdin (*(FILE**)PAGED_STDIN_PTR)
#define stdout (*(FILE**)PAGED_STDOUT_PTR)
#define stderr (*(FILE**)PAGED_STDERR_PTR)
#else
extern FILE* stdout;
extern FILE* stdin;
extern FILE* stderr;
#endif

extern FILE* __all_files;
extern FILE* __last_file;


int remove(const char *filename);
int rename(const char *old, const char *newpath);
FILE *tmpfile(void);
char *tmpnam(char *s);
#if defined(__DAVECC_DAVEOS__)
/* off_t is 64 bits wide, so these are the plain functions. */
typedef fpos_t fpos64_t;
FILE *fopen64(const char * restrict filename, const char * restrict mode);
FILE *freopen64(const char * restrict filename, const char * restrict mode,
     FILE * restrict stream);
FILE *tmpfile64(void);
int fseeko64(FILE *stream, long offset, int whence);
long ftello64(FILE *stream);
int fgetpos64(FILE * restrict stream, fpos64_t * restrict pos);
int fsetpos64(FILE *stream, const fpos64_t *pos);
#endif
int fclose(FILE *stream);
int fflush(FILE *stream);
FILE *fopen(const char * restrict filename,
     const char * restrict mode);
FILE *fdopen(int fd, const char *mode);
FILE *popen(const char *command, const char *mode);
int pclose(FILE *stream);
static inline int fileno(FILE* file) {
  return file == NULL ? -1 : file->fd;
}
FILE *freopen(const char * restrict filename,
     const char * restrict mode,
     FILE * restrict stream);
void setbuf(FILE * restrict stream,
     char * restrict buf);
int setvbuf(FILE * restrict stream,
     char * restrict buf,
            mode_t mode, size_t size);
int fprintf(FILE * restrict stream,
     const char * restrict format, ...);
int fscanf(FILE * restrict stream,
           const char * restrict format, ...);
int printf(const char * restrict format, ...);
int scanf(const char * restrict format, ...);
int snprintf(char * restrict s, size_t n,
     const char * restrict format, ...);
int sprintf(char * restrict s,
     const char * restrict format, ...);
int sscanf(const char * restrict s,
     const char * restrict format, ...);
int vfprintf(FILE * restrict stream,
             const char * restrict format, va_list arg);
int vfscanf(FILE * restrict stream,
            const char * restrict format, va_list arg);
int vprintf(const char * restrict format, va_list arg);
int vscanf(const char * restrict format, va_list arg);
int vsnprintf(char * restrict s, size_t n,
              const char * restrict format, va_list arg);
int vsprintf(char * restrict s,
             const char * restrict format, va_list arg);
int vsscanf(const char * restrict s,
            const char * restrict format, va_list arg);
int fgetc(FILE *stream);
char *fgets(char * restrict s, int n,
     FILE * restrict stream);
ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *stream);
ssize_t getline(char **lineptr, size_t *n, FILE *stream);
int fputc(int c, FILE *stream);
int putc(int c, FILE *stream);
int fputs(const char * restrict s,
     FILE * restrict stream);
int getc(FILE *stream);
int getc_unlocked(FILE *stream);
FILE *open_memstream(char **bufp, size_t *sizep);
int getchar(void);
char *gets(char *s);
int putchar(int c);
int puts(const char *s);
int ungetc(int c, FILE *stream);
size_t fread(void * restrict ptr, size_t size, size_t nmemb, FILE * restrict stream);
size_t fwrite(const void * restrict ptr, size_t size, size_t nmemb,
FILE * restrict stream);
int fgetpos(FILE * restrict stream, fpos_t * restrict pos);
int fseek(FILE *stream, long int offset, int whence);
int fseeko(FILE *stream, off_t offset, int whence);
int fsetpos(FILE *stream, const fpos_t *pos);
long int ftell(FILE *stream);
off_t ftello(FILE *stream);
void rewind(FILE *stream);
void clearerr(FILE *stream);
int feof(FILE *stream);
int ferror(FILE *stream);
void perror(const char *s);
char* strerror(int errnum);
void flockfile(FILE* stream);
int ftrylockfile(FILE* stream);
void funlockfile(FILE* stream);

#ifdef __cplusplus
}
#endif

#endif
#endif /* stdio_h */
