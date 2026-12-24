//
//  glibc_compat.c
//  c_compiler
//
//  glibc ABI names that GCC/Clang-linked Linux binaries expect from libc.so.6.
//  Compiled only into libcdaveos.so.
//

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
/* stdio.h makes fileno a static inline. Linux binaries need a real export. */
#define fileno __davecc_inline_fileno
#include <stdio.h>
#undef fileno
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <syslog.h>
#include <sys/random.h>
#include <sys/select.h>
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
char* __progname;
char* __progname_full;

void __davecc_set_program_invocation(char** argv) {
  char* name = (argv != NULL && argv[0] != NULL) ? argv[0] : (char*)"";
  program_invocation_name = name;
  __progname_full = name;
  char* slash = strrchr(name, '/');
  program_invocation_short_name = slash != NULL ? slash + 1 : name;
  __progname = program_invocation_short_name;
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

int fileno(FILE* file) {
  return file == NULL ? -1 : file->fd;
}

size_t __ctype_get_mb_cur_max(void) {
  return 4;
}

int fputc_unlocked(int c, FILE* stream) {
  return fputc(c, stream);
}

int fputs_unlocked(const char* s, FILE* stream) {
  return fputs(s, stream);
}

int __overflow(FILE* stream, int c) {
  if (stream == NULL) {
    return EOF;
  }
  if (fflush(stream) != 0) {
    return EOF;
  }
  if (c == EOF) {
    return 0;
  }
  return fputc(c, stream);
}

size_t __fpending(FILE* stream) {
  if (stream == NULL || stream->windex < 0) {
    return 0;
  }
  return (size_t)stream->windex;
}

int __freading(FILE* stream) {
  if (stream == NULL) {
    return 0;
  }
  return stream->rindex < stream->rlimit || stream->unget_index > 0;
}

char* stpcpy(char* dest, const char* src) {
  while ((*dest = *src) != '\0') {
    dest++;
    src++;
  }
  return dest;
}

char* bindtextdomain(const char* domainname, const char* dirname) {
  (void)domainname;
  return (char*)(dirname != NULL ? dirname : "/usr/share/locale");
}

char* textdomain(const char* domainname) {
  return (char*)(domainname != NULL ? domainname : "messages");
}

char* dcgettext(const char* domainname, const char* msgid, int category) {
  (void)domainname;
  (void)category;
  return (char*)msgid;
}

char* dgettext(const char* domainname, const char* msgid) {
  return dcgettext(domainname, msgid, 0);
}

char* gettext(const char* msgid) {
  return dcgettext(NULL, msgid, 0);
}

void __assert_fail(const char* assertion, const char* file, unsigned int line,
                   const char* function) {
  (void)fprintf(stderr, "%s:%u: %s: assertion `%s' failed\n",
                file != NULL ? file : "unknown", line,
                function != NULL ? function : "",
                assertion != NULL ? assertion : "");
  abort();
}

ssize_t copy_file_range(int fd_in, off_t* off_in, int fd_out, off_t* off_out,
                        size_t len, unsigned int flags) {
  if (flags != 0) {
    errno = EINVAL;
    return -1;
  }
  if (len == 0) {
    return 0;
  }
  char buf[4096];
  size_t chunk = len < sizeof(buf) ? len : sizeof(buf);
  ssize_t nread;
  if (off_in != NULL) {
    nread = pread(fd_in, buf, chunk, *off_in);
  } else {
    nread = read(fd_in, buf, chunk);
  }
  if (nread <= 0) {
    return nread;
  }
  ssize_t nwritten;
  if (off_out != NULL) {
    nwritten = pwrite(fd_out, buf, (size_t)nread, *off_out);
  } else {
    nwritten = write(fd_out, buf, (size_t)nread);
  }
  if (nwritten < 0) {
    return -1;
  }
  if (off_in != NULL) {
    *off_in += nwritten;
  }
  if (off_out != NULL) {
    *off_out += nwritten;
  }
  return nwritten;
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

void error_at_line(int status, int errnum, const char* filename,
                   unsigned int linenum, const char* format, ...) {
  va_list ap;
  const char* name = program_invocation_name != NULL ? program_invocation_name
                                                     : "program";
  (void)fprintf(stderr, "%s:", name);
  if (filename != NULL) {
    (void)fprintf(stderr, "%s:%u: ", filename, linenum);
  } else {
    (void)fputc(' ', stderr);
  }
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

static void err_vprint(int errnum, const char* format, va_list ap, int with_err) {
  const char* name = program_invocation_short_name != NULL
                         ? program_invocation_short_name
                         : "program";
  (void)fprintf(stderr, "%s: ", name);
  if (format != NULL) {
    (void)vfprintf(stderr, format, ap);
  }
  if (with_err) {
    (void)fprintf(stderr, ": %s", strerror(errnum));
  }
  (void)fputc('\n', stderr);
}

void vwarn(const char* format, va_list ap) {
  err_vprint(errno, format, ap, 1);
}

void vwarnx(const char* format, va_list ap) {
  err_vprint(0, format, ap, 0);
}

void warn(const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  vwarn(format, ap);
  va_end(ap);
}

void warnx(const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  vwarnx(format, ap);
  va_end(ap);
}

void verr(int status, const char* format, va_list ap) {
  vwarn(format, ap);
  exit(status);
}

void verrx(int status, const char* format, va_list ap) {
  vwarnx(format, ap);
  exit(status);
}

void err(int status, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  verr(status, format, ap);
  va_end(ap);
}

void errx(int status, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  verrx(status, format, ap);
  va_end(ap);
}

size_t fwrite_unlocked(const void* ptr, size_t size, size_t n, FILE* stream) {
  return fwrite(ptr, size, n, stream);
}

size_t fread_unlocked(void* ptr, size_t size, size_t n, FILE* stream) {
  return fread(ptr, size, n, stream);
}

int fflush_unlocked(FILE* stream) {
  return fflush(stream);
}

void clearerr_unlocked(FILE* stream) {
  clearerr(stream);
}

int __uflow(FILE* stream) {
  return getc(stream);
}

int __underflow(FILE* stream) {
  int c = getc(stream);
  if (c != EOF) {
    (void)ungetc(c, stream);
  }
  return c;
}

ssize_t __getdelim(char** lineptr, size_t* n, int delim, FILE* stream) {
  return getdelim(lineptr, n, delim, stream);
}

void* rawmemchr(const void* s, int c) {
  const unsigned char* p = (const unsigned char*)s;
  unsigned char ch = (unsigned char)c;
  while (*p != ch) {
    p++;
  }
  return (void*)p;
}

void* memrchr(const void* s, int c, size_t n) {
  const unsigned char* p = (const unsigned char*)s + n;
  unsigned char ch = (unsigned char)c;
  while (n-- > 0) {
    p--;
    if (*p == ch) {
      return (void*)p;
    }
  }
  return NULL;
}

void* memmem(const void* haystack, size_t haystacklen, const void* needle,
             size_t needlelen) {
  const unsigned char* h = (const unsigned char*)haystack;
  const unsigned char* n = (const unsigned char*)needle;
  if (needlelen == 0) {
    return (void*)haystack;
  }
  if (haystacklen < needlelen) {
    return NULL;
  }
  for (size_t i = 0; i + needlelen <= haystacklen; i++) {
    if (h[i] == n[0] && memcmp(h + i, n, needlelen) == 0) {
      return (void*)(h + i);
    }
  }
  return NULL;
}

char* strchrnul(const char* s, int c) {
  char ch = (char)c;
  while (*s != '\0' && *s != ch) {
    s++;
  }
  return (char*)s;
}

char* stpncpy(char* dest, const char* src, size_t n) {
  size_t i = 0;
  for (; i < n && src[i] != '\0'; i++) {
    dest[i] = src[i];
  }
  char* end = dest + i;
  for (; i < n; i++) {
    dest[i] = '\0';
  }
  return end;
}

char* __stpcpy(char* dest, const char* src) {
  return stpcpy(dest, src);
}

int vasprintf(char** strp, const char* format, va_list ap) {
  va_list aq;
  if (strp == NULL) {
    errno = EINVAL;
    return -1;
  }
  va_copy(aq, ap);
  int n = vsnprintf(NULL, 0, format, aq);
  va_end(aq);
  if (n < 0) {
    return -1;
  }
  char* s = (char*)malloc((size_t)n + 1);
  if (s == NULL) {
    return -1;
  }
  int m = vsnprintf(s, (size_t)n + 1, format, ap);
  if (m < 0) {
    free(s);
    return -1;
  }
  *strp = s;
  return m;
}

int asprintf(char** strp, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  int n = vasprintf(strp, format, ap);
  va_end(ap);
  return n;
}

int __vsnprintf_chk(char* s, size_t maxlen, int flag, size_t slen,
                    const char* format, va_list ap) {
  (void)flag;
  chk_len(maxlen, slen);
  return vsnprintf(s, maxlen, format, ap);
}

int __vasprintf_chk(char** strp, int flag, const char* format, va_list ap) {
  (void)flag;
  return vasprintf(strp, format, ap);
}

int __asprintf_chk(char** strp, int flag, const char* format, ...) {
  va_list ap;
  (void)flag;
  va_start(ap, format);
  int n = vasprintf(strp, format, ap);
  va_end(ap);
  return n;
}

char* __stpncpy_chk(char* dest, const char* src, size_t n, size_t destlen) {
  chk_len(n, destlen);
  return stpncpy(dest, src, n);
}

char* __stpcpy_chk(char* dest, const char* src, size_t destlen) {
  size_t n = strlen(src) + 1;
  chk_len(n, destlen);
  return stpcpy(dest, src);
}

char* __strncat_chk(char* dest, const char* src, size_t n, size_t destlen) {
  size_t dest_len = strlen(dest);
  size_t src_len = strlen(src);
  if (src_len > n) {
    src_len = n;
  }
  chk_len(dest_len + src_len + 1, destlen);
  return strncat(dest, src, n);
}

void __explicit_bzero_chk(void* s, size_t n, size_t destlen) {
  chk_len(n, destlen);
  explicit_bzero(s, n);
}

char* __realpath_chk(const char* path, char* resolved, size_t resolvedlen) {
  if (resolvedlen < PATH_MAX) {
    __chk_fail();
  }
  return realpath(path, resolved);
}

size_t __fread_unlocked_chk(void* ptr, size_t ptrlen, size_t size, size_t n,
                            FILE* stream) {
  if (size != 0 && n > ptrlen / size) {
    __chk_fail();
  }
  return fread(ptr, size, n, stream);
}

void __vsyslog_chk(int priority, int flag, const char* format, va_list ap) {
  (void)flag;
  vsyslog(priority, format, ap);
}

int __open_2(const char* path, int flags) {
  if ((flags & O_CREAT) != 0) {
    __chk_fail();
  }
  return open(path, flags);
}

int __openat_2(int dirfd, const char* path, int flags) {
  if ((flags & O_CREAT) != 0) {
    __chk_fail();
  }
  return openat(dirfd, path, flags);
}

long __fdelt_chk(long d) {
  if (d < 0 || d >= FD_SETSIZE) {
    __chk_fail();
  }
  return d / (long)(8 * sizeof(long));
}

void __longjmp_chk(jmp_buf env, int val) {
  longjmp(env, val);
}

int creat(const char* filename, unsigned int mode) {
  return open(filename, O_CREAT | O_WRONLY | O_TRUNC, mode);
}

int getdtablesize(void) {
  long n = sysconf(_SC_OPEN_MAX);
  if (n <= 0) {
    return OPEN_MAX;
  }
  return (int)n;
}

char* secure_getenv(const char* name) {
  return getenv(name);
}

void setlinebuf(FILE* stream) {
  (void)setvbuf(stream, NULL, _IOLBF, 0);
}

static void arc4random_fill(void* buf, size_t n) {
  unsigned char* p = (unsigned char*)buf;
  while (n > 0) {
    ssize_t got = getrandom(p, n, 0);
    if (got <= 0) {
      abort();
    }
    p += (size_t)got;
    n -= (size_t)got;
  }
}

uint32_t arc4random(void) {
  uint32_t value;
  arc4random_fill(&value, sizeof(value));
  return value;
}

void arc4random_buf(void* buf, size_t n) {
  arc4random_fill(buf, n);
}

uint32_t arc4random_uniform(uint32_t upper_bound) {
  if (upper_bound < 2) {
    return 0;
  }
  uint32_t min = (uint32_t)(-upper_bound) % upper_bound;
  for (;;) {
    uint32_t value = arc4random();
    if (value >= min) {
      return value % upper_bound;
    }
  }
}

char* __dcgettext(const char* domainname, const char* msgid, int category) {
  return dcgettext(domainname, msgid, category);
}

char* dcngettext(const char* domainname, const char* msgid,
                 const char* msgid_plural, unsigned long n, int category) {
  (void)domainname;
  (void)category;
  return (char*)(n == 1 ? msgid : msgid_plural);
}

char* dngettext(const char* domainname, const char* msgid,
                const char* msgid_plural, unsigned long n) {
  return dcngettext(domainname, msgid, msgid_plural, n, 0);
}

char* ngettext(const char* msgid, const char* msgid_plural, unsigned long n) {
  return dcngettext(NULL, msgid, msgid_plural, n, 0);
}
