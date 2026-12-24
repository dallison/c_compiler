//
//  glibc_compat.c
//  c_compiler
//
//  glibc ABI names that GCC/Clang-linked Linux binaries expect from libc.so.6.
//  Compiled only into libcdaveos.so.
//

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int* __davecc_errno_location(void);

int* __errno_location(void) {
  return __davecc_errno_location();
}

uintptr_t __stack_chk_guard = (uintptr_t)0x9e3779b97f4a7c15ULL;

void __stack_chk_fail(void) {
  static const char msg[] = "stack smashing detected\n";
  (void)write(2, msg, sizeof(msg) - 1);
  abort();
}

void __chk_fail(void) {
  static const char msg[] = "buffer overflow detected\n";
  (void)write(2, msg, sizeof(msg) - 1);
  abort();
}

char* program_invocation_name;
char* program_invocation_short_name;

void __davecc_set_program_invocation(char** argv) {
  char* name = (argv != NULL && argv[0] != NULL) ? argv[0] : (char*)"";
  program_invocation_name = name;
  char* slash = strrchr(name, '/');
  program_invocation_short_name = slash != NULL ? slash + 1 : name;
}

/* glibc little-endian ctype bits. Tables are indexed by c+128 so EOF works. */
enum {
  kISupper = 0x0100,
  kISlower = 0x0200,
  kISalpha = 0x0400,
  kISdigit = 0x0800,
  kISxdigit = 0x1000,
  kISspace = 0x2000,
  kISprint = 0x4000,
  kISgraph = 0x8000,
  kISblank = 0x0001,
  kIScntrl = 0x0002,
  kISpunct = 0x0004,
  kISalnum = 0x0008
};

static unsigned short ctype_b[384];
static int ctype_tolower[384];
static int ctype_toupper[384];
static const unsigned short* ctype_b_ptr = ctype_b + 128;
static const int* ctype_tolower_ptr = ctype_tolower + 128;
static const int* ctype_toupper_ptr = ctype_toupper + 128;
static int ctype_ready;

static void ctype_init(void) {
  if (ctype_ready) {
    return;
  }
  for (int i = 0; i < 384; i++) {
    int c = i - 128;
    unsigned short bits = 0;
    int lower = c;
    int upper = c;
    if (c >= 0 && c <= 255) {
      if (c <= 0x1f || c == 0x7f) {
        bits |= kIScntrl;
      }
      if (c == ' ' || (c >= 0x09 && c <= 0x0d)) {
        bits |= kISspace;
      }
      if (c == ' ' || c == '\t') {
        bits |= kISblank;
      }
      if (c >= '0' && c <= '9') {
        bits |= kISdigit | kISxdigit | kISalnum | kISprint | kISgraph;
      }
      if (c >= 'A' && c <= 'Z') {
        bits |= kISupper | kISalpha | kISalnum | kISprint | kISgraph;
        lower = c - 'A' + 'a';
      }
      if (c >= 'a' && c <= 'z') {
        bits |= kISlower | kISalpha | kISalnum | kISprint | kISgraph;
        upper = c - 'a' + 'A';
      }
      if ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')) {
        bits |= kISxdigit;
      }
      if (c >= 0x21 && c <= 0x7e && (bits & (kISalnum)) == 0) {
        bits |= kISpunct | kISprint | kISgraph;
      }
      if (c == ' ') {
        bits |= kISprint;
      }
    }
    ctype_b[i] = bits;
    ctype_tolower[i] = lower;
    ctype_toupper[i] = upper;
  }
  ctype_ready = 1;
}

const unsigned short** __ctype_b_loc(void) {
  ctype_init();
  return &ctype_b_ptr;
}

const int** __ctype_tolower_loc(void) {
  ctype_init();
  return &ctype_tolower_ptr;
}

const int** __ctype_toupper_loc(void) {
  ctype_init();
  return &ctype_toupper_ptr;
}

static void chk_len(size_t n, size_t destlen) {
  if (n > destlen) {
    __chk_fail();
  }
}

void* __memcpy_chk(void* dest, const void* src, size_t n, size_t destlen) {
  chk_len(n, destlen);
  return memcpy(dest, src, n);
}

void* __memmove_chk(void* dest, const void* src, size_t n, size_t destlen) {
  chk_len(n, destlen);
  return memmove(dest, src, n);
}

void* __memset_chk(void* dest, int c, size_t n, size_t destlen) {
  chk_len(n, destlen);
  return memset(dest, c, n);
}

char* __strcpy_chk(char* dest, const char* src, size_t destlen) {
  size_t n = strlen(src) + 1;
  chk_len(n, destlen);
  return strcpy(dest, src);
}

char* __strcat_chk(char* dest, const char* src, size_t destlen) {
  size_t n = strlen(dest) + strlen(src) + 1;
  chk_len(n, destlen);
  return strcat(dest, src);
}

char* __strncpy_chk(char* dest, const char* src, size_t n, size_t destlen) {
  chk_len(n, destlen);
  return strncpy(dest, src, n);
}

int __printf_chk(int flag, const char* format, ...) {
  va_list ap;
  (void)flag;
  va_start(ap, format);
  int n = vprintf(format, ap);
  va_end(ap);
  return n;
}

int __fprintf_chk(FILE* stream, int flag, const char* format, ...) {
  va_list ap;
  (void)flag;
  va_start(ap, format);
  int n = vfprintf(stream, format, ap);
  va_end(ap);
  return n;
}

int __sprintf_chk(char* s, int flag, size_t slen, const char* format, ...) {
  va_list ap;
  (void)flag;
  va_start(ap, format);
  int n = vsnprintf(s, slen, format, ap);
  va_end(ap);
  if (n >= 0 && (size_t)n >= slen) {
    __chk_fail();
  }
  return n;
}

int __snprintf_chk(char* s, size_t maxlen, int flag, size_t slen,
                   const char* format, ...) {
  va_list ap;
  (void)flag;
  chk_len(maxlen, slen);
  va_start(ap, format);
  int n = vsnprintf(s, maxlen, format, ap);
  va_end(ap);
  return n;
}

int __vprintf_chk(int flag, const char* format, va_list ap) {
  (void)flag;
  return vprintf(format, ap);
}

int __vfprintf_chk(FILE* stream, int flag, const char* format, va_list ap) {
  (void)flag;
  return vfprintf(stream, format, ap);
}

int __isoc99_sscanf(const char* s, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  int n = vsscanf(s, format, ap);
  va_end(ap);
  return n;
}

int __isoc99_scanf(const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  int n = vscanf(format, ap);
  va_end(ap);
  return n;
}

int __isoc99_fscanf(FILE* stream, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  int n = vfscanf(stream, format, ap);
  va_end(ap);
  return n;
}

int __isoc99_vsscanf(const char* s, const char* format, va_list ap) {
  return vsscanf(s, format, ap);
}

int __isoc99_vscanf(const char* format, va_list ap) {
  return vscanf(format, ap);
}

int __isoc99_vfscanf(FILE* stream, const char* format, va_list ap) {
  return vfscanf(stream, format, ap);
}

long __isoc23_strtol(const char* nptr, char** endptr, int base) {
  return strtol(nptr, endptr, base);
}

long __isoc99_strtol(const char* nptr, char** endptr, int base) {
  return strtol(nptr, endptr, base);
}

unsigned long __isoc23_strtoul(const char* nptr, char** endptr, int base) {
  return strtoul(nptr, endptr, base);
}

unsigned long __isoc99_strtoul(const char* nptr, char** endptr, int base) {
  return strtoul(nptr, endptr, base);
}

long long __isoc23_strtoll(const char* nptr, char** endptr, int base) {
  return strtoll(nptr, endptr, base);
}

unsigned long long __isoc23_strtoull(const char* nptr, char** endptr, int base) {
  return strtoull(nptr, endptr, base);
}

double __isoc23_strtod(const char* nptr, char** endptr) {
  return strtod(nptr, endptr);
}

float __isoc23_strtof(const char* nptr, char** endptr) {
  return strtof(nptr, endptr);
}

void error(int status, int errnum, const char* format, ...) {
  va_list ap;
  const char* name = program_invocation_name != NULL ? program_invocation_name
                                                     : "program";
  (void)fprintf(stderr, "%s: ", name);
  va_start(ap, format);
  (void)vfprintf(stderr, format, ap);
  va_end(ap);
  if (errnum != 0) {
    (void)fprintf(stderr, ": %s", strerror(errnum));
  }
  (void)fputc('\n', stderr);
  if (status != 0) {
    exit(status);
  }
}
