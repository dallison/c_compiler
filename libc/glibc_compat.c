//
//  glibc_compat.c
//  c_compiler
//
//  glibc ABI names that GCC/Clang-linked Linux binaries expect from libc.so.6.
//  Compiled only into libcdaveos.so.
//

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <libgen.h>
#include <limits.h>
#include <locale.h>
#include <regex.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <strings.h>
/* stdio.h makes fileno a static inline. Linux binaries need a real export. */
#define fileno __davecc_inline_fileno
#include <stdio.h>
#undef fileno
#include <stdlib.h>
#include <davecc/malloc_internal.h>
#include <string.h>
#include <setjmp.h>
#include <signal.h>
#include <syslog.h>
#include <sys/random.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <syscall.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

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

int __wprintf_chk(int flag, const wchar_t* format, ...) {
  va_list ap;
  (void)flag;
  va_start(ap, format);
  int n = vwprintf(format, ap);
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

extern void (*error_print_progname)(void);

void error(int status, int errnum, const char* format, ...) {
  va_list ap;
  const char* name = program_invocation_name != NULL ? program_invocation_name
                                                     : "program";
  if (error_print_progname != NULL) {
    error_print_progname();
  } else {
    (void)fprintf(stderr, "%s: ", name);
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

enum {
  FNM_PATHNAME = 1 << 0,
  FNM_NOESCAPE = 1 << 1,
  FNM_PERIOD = 1 << 2,
  FNM_LEADING_DIR = 1 << 3,
  FNM_CASEFOLD = 1 << 4,
  FNM_NOMATCH = 1
};

static int fnm_fold(int c, int flags) {
  if ((flags & FNM_CASEFOLD) != 0 && c >= 0 && c <= 255) {
    return tolower(c);
  }
  return c;
}

static int fnm_class(const char* name, int c) {
  if (strcmp(name, "alnum") == 0) return isalnum(c);
  if (strcmp(name, "alpha") == 0) return isalpha(c);
  if (strcmp(name, "blank") == 0) return isblank(c);
  if (strcmp(name, "cntrl") == 0) return iscntrl(c);
  if (strcmp(name, "digit") == 0) return isdigit(c);
  if (strcmp(name, "graph") == 0) return isgraph(c);
  if (strcmp(name, "lower") == 0) return islower(c);
  if (strcmp(name, "print") == 0) return isprint(c);
  if (strcmp(name, "punct") == 0) return ispunct(c);
  if (strcmp(name, "space") == 0) return isspace(c);
  if (strcmp(name, "upper") == 0) return isupper(c);
  if (strcmp(name, "xdigit") == 0) return isxdigit(c);
  return 0;
}

static const char* fnm_bracket(const char* pattern, int c, int flags,
                               int* matched) {
  int negate = 0;
  int found = 0;
  int folded = fnm_fold(c, flags);
  const char* scan = pattern;
  if (*scan == '!' || *scan == '^') scan++;
  if (*scan == ']') scan++;
  while (*scan != '\0' && *scan != ']') {
    if ((flags & FNM_NOESCAPE) == 0 && *scan == '\\' && scan[1] != '\0') {
      scan += 2;
    } else {
      scan++;
    }
  }
  if (*scan != ']') {
    *matched = folded == fnm_fold('[', flags);
    return pattern - 1;
  }
  if (*pattern == '!' || *pattern == '^') {
    negate = 1;
    pattern++;
  }
  if (*pattern == ']') {
    if (folded == fnm_fold(']', flags)) found = 1;
    pattern++;
  }
  while (*pattern != '\0' && *pattern != ']') {
    if (pattern[0] == '[' && pattern[1] == ':') {
      const char* end = strstr(pattern + 2, ":]");
      if (end != NULL) {
        char name[16];
        size_t n = (size_t)(end - (pattern + 2));
        if (n < sizeof(name)) {
          memcpy(name, pattern + 2, n);
          name[n] = '\0';
          if (fnm_class(name, c) || fnm_class(name, folded)) found = 1;
        }
        pattern = end + 2;
        continue;
      }
    }
    int start = (unsigned char)*pattern++;
    if ((flags & FNM_NOESCAPE) == 0 && start == '\\' && *pattern != '\0') {
      start = (unsigned char)*pattern++;
    }
    int stop = start;
    if (*pattern == '-' && pattern[1] != '\0' && pattern[1] != ']') {
      pattern++;
      stop = (unsigned char)*pattern++;
      if ((flags & FNM_NOESCAPE) == 0 && stop == '\\' && *pattern != '\0') {
        stop = (unsigned char)*pattern++;
      }
    }
    int lo = fnm_fold(start, flags);
    int hi = fnm_fold(stop, flags);
    if (lo > hi) {
      int tmp = lo;
      lo = hi;
      hi = tmp;
    }
    if (folded >= lo && folded <= hi) found = 1;
  }
  if (*pattern == ']') pattern++;
  *matched = negate ? !found : found;
  return pattern;
}

static int fnm_match(const char* pattern, const char* string, int flags,
                     int at_start) {
  while (*pattern != '\0') {
    if (*pattern == '*') {
      while (*pattern == '*') pattern++;
      if ((flags & FNM_PERIOD) != 0 && at_start && *string == '.') {
        return FNM_NOMATCH;
      }
      if (*pattern == '\0') {
        if ((flags & FNM_PATHNAME) != 0 && strchr(string, '/') != NULL) {
          if ((flags & FNM_LEADING_DIR) != 0) return 0;
          return FNM_NOMATCH;
        }
        return 0;
      }
      for (;;) {
        if (fnm_match(pattern, string, flags, at_start) == 0) return 0;
        if (*string == '\0') return FNM_NOMATCH;
        if ((flags & FNM_PATHNAME) != 0 && *string == '/') return FNM_NOMATCH;
        string++;
        at_start = 0;
      }
    }
    if (*string == '\0') return FNM_NOMATCH;
    if ((flags & FNM_PERIOD) != 0 && at_start && *string == '.' &&
        *pattern != '.') {
      return FNM_NOMATCH;
    }
    if (*pattern == '?') {
      if ((flags & FNM_PATHNAME) != 0 && *string == '/') return FNM_NOMATCH;
      pattern++;
      string++;
      at_start = (flags & FNM_PATHNAME) != 0 && string[-1] == '/';
      continue;
    }
    if (*pattern == '[') {
      int matched = 0;
      if ((flags & FNM_PATHNAME) != 0 && *string == '/') return FNM_NOMATCH;
      pattern = fnm_bracket(pattern + 1, (unsigned char)*string, flags, &matched);
      if (!matched) return FNM_NOMATCH;
      string++;
      at_start = (flags & FNM_PATHNAME) != 0 && string[-1] == '/';
      continue;
    }
    int pc = (unsigned char)*pattern++;
    if ((flags & FNM_NOESCAPE) == 0 && pc == '\\') {
      if (*pattern == '\0') return FNM_NOMATCH;
      pc = (unsigned char)*pattern++;
    }
    if (fnm_fold(pc, flags) != fnm_fold((unsigned char)*string, flags)) {
      return FNM_NOMATCH;
    }
    int slash = *string == '/';
    string++;
    at_start = (flags & FNM_PATHNAME) != 0 && slash;
  }
  if (*string == '\0') return 0;
  if ((flags & FNM_LEADING_DIR) != 0 && *string == '/') return 0;
  return FNM_NOMATCH;
}

int fnmatch(const char* pattern, const char* string, int flags) {
  if (pattern == NULL || string == NULL) return FNM_NOMATCH;
  return fnm_match(pattern, string, flags, 1);
}

static int in_ranges(unsigned int value, const unsigned int* ranges, int count) {
  int lo = 0;
  int hi = count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    unsigned int start = ranges[mid * 2];
    unsigned int stop = ranges[mid * 2 + 1];
    if (value < start) {
      hi = mid - 1;
    } else if (value > stop) {
      lo = mid + 1;
    } else {
      return 1;
    }
  }
  return 0;
}

int wcwidth(wchar_t value) {
  static const unsigned int combining[] = {
      0x0300, 0x036f, 0x0483, 0x0489, 0x0591, 0x05bd, 0x05bf, 0x05bf, 0x05c1,
      0x05c2, 0x05c4, 0x05c5, 0x05c7, 0x05c7, 0x0610, 0x061a, 0x064b, 0x065f,
      0x0670, 0x0670, 0x06d6, 0x06dc, 0x06df, 0x06e4, 0x06e7, 0x06e8, 0x06ea,
      0x06ed, 0x0711, 0x0711, 0x0730, 0x074a, 0x07a6, 0x07b0, 0x07eb, 0x07f3,
      0x0816, 0x0819, 0x081b, 0x0823, 0x0825, 0x0827, 0x0829, 0x082d, 0x0859,
      0x085b, 0x08d3, 0x08e1, 0x08e3, 0x0903, 0x093a, 0x093c, 0x093e, 0x094f,
      0x0951, 0x0957, 0x0962, 0x0963, 0x0981, 0x0983, 0x09bc, 0x09bc, 0x09be,
      0x09c4, 0x09c7, 0x09c8, 0x09cb, 0x09cd, 0x09d7, 0x09d7, 0x09e2, 0x09e3,
      0x0a01, 0x0a03, 0x0a3c, 0x0a3c, 0x0a3e, 0x0a42, 0x0a47, 0x0a48, 0x0a4b,
      0x0a4d, 0x0a51, 0x0a51, 0x0a70, 0x0a71, 0x0a75, 0x0a75, 0x0a81, 0x0a83,
      0x0abc, 0x0abc, 0x0abe, 0x0ac5, 0x0ac7, 0x0ac9, 0x0acb, 0x0acd, 0x0ae2,
      0x0ae3, 0x0b01, 0x0b03, 0x0b3c, 0x0b3c, 0x0b3e, 0x0b44, 0x0b47, 0x0b48,
      0x0b4b, 0x0b4d, 0x0b56, 0x0b57, 0x0b62, 0x0b63, 0x0b82, 0x0b82, 0x0bbe,
      0x0bc2, 0x0bc6, 0x0bc8, 0x0bca, 0x0bcd, 0x0bd7, 0x0bd7, 0x0c00, 0x0c04,
      0x0c3e, 0x0c44, 0x0c46, 0x0c48, 0x0c4a, 0x0c4d, 0x0c55, 0x0c56, 0x0c62,
      0x0c63, 0x0c81, 0x0c83, 0x0cbc, 0x0cbc, 0x0cbe, 0x0cc4, 0x0cc6, 0x0cc8,
      0x0cca, 0x0ccd, 0x0cd5, 0x0cd6, 0x0ce2, 0x0ce3, 0x0d01, 0x0d03, 0x0d3e,
      0x0d44, 0x0d46, 0x0d48, 0x0d4a, 0x0d4d, 0x0d57, 0x0d57, 0x0d62, 0x0d63,
      0x0d82, 0x0d83, 0x0dca, 0x0dca, 0x0dcf, 0x0dd4, 0x0dd6, 0x0dd6, 0x0dd8,
      0x0ddf, 0x0df2, 0x0df3, 0x0e31, 0x0e31, 0x0e34, 0x0e3a, 0x0e47, 0x0e4e,
      0x0eb1, 0x0eb1, 0x0eb4, 0x0ebc, 0x0ec8, 0x0ecd, 0x0f18, 0x0f19, 0x0f35,
      0x0f35, 0x0f37, 0x0f37, 0x0f39, 0x0f39, 0x0f3e, 0x0f3f, 0x0f71, 0x0f84,
      0x0f86, 0x0f87, 0x0f8d, 0x0f97, 0x0f99, 0x0fbc, 0x0fc6, 0x0fc6, 0x102b,
      0x103e, 0x1056, 0x1059, 0x105e, 0x1060, 0x1062, 0x1064, 0x1067, 0x106d,
      0x1071, 0x1074, 0x1082, 0x108d, 0x108f, 0x108f, 0x109a, 0x109d, 0x135d,
      0x135f, 0x1712, 0x1714, 0x1732, 0x1734, 0x1752, 0x1753, 0x1772, 0x1773,
      0x17b4, 0x17d3, 0x17dd, 0x17dd, 0x180b, 0x180d, 0x1885, 0x1886, 0x18a9,
      0x18a9, 0x1920, 0x192b, 0x1930, 0x193b, 0x1a17, 0x1a1b, 0x1a55, 0x1a5e,
      0x1a60, 0x1a7c, 0x1a7f, 0x1a7f, 0x1ab0, 0x1abe, 0x1b00, 0x1b04, 0x1b34,
      0x1b44, 0x1b6b, 0x1b73, 0x1b80, 0x1b82, 0x1ba1, 0x1bad, 0x1be6, 0x1bf3,
      0x1c24, 0x1c37, 0x1cd0, 0x1cd2, 0x1cd4, 0x1ce8, 0x1ced, 0x1ced, 0x1cf4,
      0x1cf4, 0x1cf7, 0x1cf9, 0x1dc0, 0x1df9, 0x1dfb, 0x1dff, 0x20d0, 0x20f0,
      0x2cef, 0x2cf1, 0x2d7f, 0x2d7f, 0x2de0, 0x2dff, 0x302a, 0x302f, 0x3099,
      0x309a, 0xa66f, 0xa672, 0xa674, 0xa67d, 0xa69e, 0xa69f, 0xa6f0, 0xa6f1,
      0xa802, 0xa802, 0xa806, 0xa806, 0xa80b, 0xa80b, 0xa823, 0xa827, 0xa880,
      0xa881, 0xa8b4, 0xa8c5, 0xa8e0, 0xa8f1, 0xa926, 0xa92d, 0xa947, 0xa953,
      0xa980, 0xa983, 0xa9b3, 0xa9c0, 0xa9e5, 0xa9e5, 0xaa29, 0xaa36, 0xaa43,
      0xaa43, 0xaa4c, 0xaa4d, 0xaa7b, 0xaa7d, 0xaab0, 0xaab0, 0xaab2, 0xaab4,
      0xaab7, 0xaab8, 0xaabe, 0xaabf, 0xaac1, 0xaac1, 0xaaeb, 0xaaef, 0xaaf5,
      0xaaf6, 0xabe3, 0xabea, 0xabec, 0xabed, 0xfb1e, 0xfb1e, 0xfe00, 0xfe0f,
      0xfe20, 0xfe2f, 0x101fd, 0x101fd, 0x102e0, 0x102e0, 0x10376, 0x1037a,
      0x10a01, 0x10a03, 0x10a05, 0x10a06, 0x10a0c, 0x10a0f, 0x10a38, 0x10a3a,
      0x10a3f, 0x10a3f, 0x10ae5, 0x10ae6, 0x11000, 0x11002, 0x11038, 0x11046,
      0x1107f, 0x11082, 0x110b0, 0x110ba, 0x11100, 0x11102, 0x11127, 0x11134,
      0x11145, 0x11146, 0x11173, 0x11173, 0x11180, 0x11182, 0x111b3, 0x111c0,
      0x111c9, 0x111cc, 0x1122c, 0x11237, 0x1123e, 0x1123e, 0x112df, 0x112ea,
      0x11300, 0x11303, 0x1133b, 0x1133c, 0x1133e, 0x11344, 0x11347, 0x11348,
      0x1134b, 0x1134d, 0x11357, 0x11357, 0x11362, 0x11363, 0x11366, 0x1136c,
      0x11370, 0x11374, 0x16af0, 0x16af4, 0x16b30, 0x16b36, 0x16f51, 0x16f7e,
      0x1bc9d, 0x1bc9e, 0x1d165, 0x1d169, 0x1d16d, 0x1d172, 0x1d17b, 0x1d182,
      0x1d185, 0x1d18b, 0x1d1aa, 0x1d1ad, 0x1d242, 0x1d244, 0x1da00, 0x1da36,
      0x1da3b, 0x1da6c, 0x1da75, 0x1da75, 0x1da84, 0x1da84, 0x1da9b, 0x1da9f,
      0x1daa1, 0x1daaf, 0x1e000, 0x1e006, 0x1e008, 0x1e018, 0x1e01b, 0x1e021,
      0x1e023, 0x1e024, 0x1e026, 0x1e02a, 0x1e8d0, 0x1e8d6, 0x1e944, 0x1e94a,
      0xe0100, 0xe01ef};
  static const unsigned int wide[] = {
      0x1100,  0x115f,  0x231a,  0x231b,  0x2329,  0x232a,  0x23e9,  0x23ec,
      0x23f0,  0x23f0,  0x23f3,  0x23f3,  0x25fd,  0x25fe,  0x2614,  0x2615,
      0x2648,  0x2653,  0x267f,  0x267f,  0x2693,  0x2693,  0x26a1,  0x26a1,
      0x26aa,  0x26ab,  0x26bd,  0x26be,  0x26c4,  0x26c5,  0x26ce,  0x26ce,
      0x26d4,  0x26d4,  0x26ea,  0x26ea,  0x26f2,  0x26f3,  0x26f5,  0x26f5,
      0x26fa,  0x26fa,  0x26fd,  0x26fd,  0x2705,  0x2705,  0x270a,  0x270b,
      0x2728,  0x2728,  0x274c,  0x274c,  0x274e,  0x274e,  0x2753,  0x2755,
      0x2757,  0x2757,  0x2795,  0x2797,  0x27b0,  0x27b0,  0x27bf,  0x27bf,
      0x2b1b,  0x2b1c,  0x2b50,  0x2b50,  0x2b55,  0x2b55,  0x2e80,  0x2e99,
      0x2e9b,  0x2ef3,  0x2f00,  0x2fd5,  0x2ff0,  0x2ffb,  0x3000,  0x303e,
      0x3041,  0x3096,  0x3099,  0x30ff,  0x3105,  0x312f,  0x3131,  0x318e,
      0x3190,  0x31ba,  0x31c0,  0x31e3,  0x31f0,  0x321e,  0x3220,  0x3247,
      0x3250,  0x32fe,  0x3300,  0x4dbf,  0x4e00,  0xa48c,  0xa490,  0xa4c6,
      0xa960,  0xa97c,  0xac00,  0xd7a3,  0xf900,  0xfaff,  0xfe10,  0xfe19,
      0xfe30,  0xfe6b,  0xff01,  0xff60,  0xffe0,  0xffe6,  0x16fe0, 0x16fe3,
      0x17000, 0x187f1, 0x18800, 0x18af2, 0x1b000, 0x1b11e, 0x1b170, 0x1b2fb,
      0x1f004, 0x1f004, 0x1f0cf, 0x1f0cf, 0x1f18e, 0x1f18e, 0x1f191, 0x1f19a,
      0x1f200, 0x1f202, 0x1f210, 0x1f23b, 0x1f240, 0x1f248, 0x1f250, 0x1f251,
      0x1f260, 0x1f265, 0x1f300, 0x1f320, 0x1f32d, 0x1f335, 0x1f337, 0x1f37c,
      0x1f37e, 0x1f393, 0x1f3a0, 0x1f3ca, 0x1f3cf, 0x1f3d3, 0x1f3e0, 0x1f3f0,
      0x1f3f4, 0x1f3f4, 0x1f3f8, 0x1f43e, 0x1f440, 0x1f440, 0x1f442, 0x1f4fc,
      0x1f4ff, 0x1f53d, 0x1f54b, 0x1f54e, 0x1f550, 0x1f567, 0x1f57a, 0x1f57a,
      0x1f595, 0x1f596, 0x1f5a4, 0x1f5a4, 0x1f5fb, 0x1f64f, 0x1f680, 0x1f6c5,
      0x1f6cc, 0x1f6cc, 0x1f6d0, 0x1f6d2, 0x1f6eb, 0x1f6ec, 0x1f6f4, 0x1f6f9,
      0x1f910, 0x1f93e, 0x1f940, 0x1f970, 0x1f973, 0x1f976, 0x1f97a, 0x1f9a2,
      0x1f9b0, 0x1f9b9, 0x1f9c0, 0x1f9c2, 0x1f9d0, 0x1f9ff, 0x20000, 0x2fffd,
      0x30000, 0x3fffd};
  unsigned int wc = (unsigned int)value;
  if (value == 0) return 0;
  if (wc < 32u || (wc >= 0x7fu && wc < 0xa0u)) return -1;
  if (wc > 0x10ffffu || (wc >= 0xd800u && wc <= 0xdfffu)) return -1;
  if (in_ranges(wc, combining, (int)(sizeof(combining) / sizeof(combining[0]) / 2))) {
    return 0;
  }
  if (in_ranges(wc, wide, (int)(sizeof(wide) / sizeof(wide[0]) / 2))) return 2;
  return 1;
}

int wcswidth(const wchar_t* string, size_t count) {
  int width = 0;
  if (string == NULL) return -1;
  for (size_t i = 0; i < count && string[i] != 0; i++) {
    int w = wcwidth(string[i]);
    if (w < 0) return -1;
    width += w;
  }
  return width;
}

wint_t btowc(int c) {
  if (c == EOF) return WEOF;
  unsigned char byte = (unsigned char)c;
  if (byte < 0x80) return (wint_t)byte;
  return WEOF;
}

int wctob(wint_t c) {
  if (c == WEOF) return EOF;
  if (c < 0x80) return (int)c;
  return EOF;
}

int rpmatch(const char* response) {
  regex_t yes;
  regex_t no;
  int result = -1;
  if (response == NULL) return -1;
  if (regcomp(&yes, nl_langinfo(YESEXPR), REG_EXTENDED | REG_NOSUB) != 0) {
    return -1;
  }
  if (regcomp(&no, nl_langinfo(NOEXPR), REG_EXTENDED | REG_NOSUB) != 0) {
    regfree(&yes);
    return -1;
  }
  if (regexec(&yes, response, 0, NULL, 0) == 0) {
    result = 1;
  } else if (regexec(&no, response, 0, NULL, 0) == 0) {
    result = 0;
  }
  regfree(&yes);
  regfree(&no);
  return result;
}

int mkostemp(char* template_name, int flags) {
  if (template_name == NULL) {
    errno = EINVAL;
    return -1;
  }
  size_t length = strlen(template_name);
  size_t start = length;
  while (start != 0 && template_name[start - 1] == 'X') --start;
  if (length - start < 6) {
    errno = EINVAL;
    return -1;
  }
  unsigned long value =
      (unsigned long)time(NULL) ^ (unsigned long)(uintptr_t)template_name;
  static const char alphabet[] =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  for (int attempt = 0; attempt != 100; ++attempt) {
    unsigned long current = value + (unsigned long)attempt * 1103515245UL;
    for (size_t index = start; index != length; ++index) {
      current = current * 1664525UL + 1013904223UL;
      template_name[index] = alphabet[current % (sizeof(alphabet) - 1)];
    }
    int fd = open(template_name, O_RDWR | O_CREAT | O_EXCL | flags, 0600);
    if (fd >= 0) return fd;
    if (errno != EEXIST) return -1;
  }
  errno = EEXIST;
  return -1;
}

int mkostemp64(char* template_name, int flags) {
  return mkostemp(template_name, flags);
}

char* canonicalize_file_name(const char* name) { return realpath(name, NULL); }

int __libc_current_sigrtmin(void) { return SIGRTMIN; }

int __libc_current_sigrtmax(void) { return SIGRTMAX; }

int statx(int dirfd, const char* path, int flags, unsigned int mask,
          struct statx* buf) {
  long result = syscall(SYS_statx, (long)dirfd, (long)path, (long)flags,
                        (long)mask, (long)buf);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return 0;
}

int fallocate(int fd, int mode, off_t offset, off_t len) {
  long result =
      syscall(SYS_fallocate, (long)fd, (long)mode, (long)offset, (long)len);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return 0;
}

int __fwriting(FILE* stream) {
  if (stream == NULL) return 0;
  return stream->windex >= 0;
}

void __syslog_chk(int priority, int flag, const char* format, ...) {
  va_list ap;
  (void)flag;
  va_start(ap, format);
  vsyslog(priority, format, ap);
  va_end(ap);
}

char* __fgets_chk(char* s, size_t size, int n, FILE* stream) {
  if (n > 0 && (size_t)n > size) __chk_fail();
  return fgets(s, n, stream);
}

char* __fgets_unlocked_chk(char* s, size_t size, int n, FILE* stream) {
  return __fgets_chk(s, size, n, stream);
}

size_t __fread_chk(void* ptr, size_t ptrlen, size_t size, size_t n,
                   FILE* stream) {
  if (size != 0 && n > ptrlen / size) __chk_fail();
  return fread(ptr, size, n, stream);
}

ssize_t __read_chk(int fd, void* buf, size_t nbytes, size_t buflen) {
  if (nbytes > buflen) __chk_fail();
  return read(fd, buf, nbytes);
}

cpu_set_t* __sched_cpualloc(size_t count) {
  size_t bytes = (count + 7) / 8;
  if (bytes < sizeof(cpu_set_t)) bytes = sizeof(cpu_set_t);
  return (cpu_set_t*)__libc_calloc(1, bytes);
}

void __sched_cpufree(cpu_set_t* set) { __libc_free(set); }

int __sched_cpucount(size_t setsize, const cpu_set_t* setp) {
  int count = 0;
  const unsigned char* bytes = (const unsigned char*)setp;
  if (setp == NULL) return 0;
  for (size_t i = 0; i < setsize; i++) {
    unsigned char b = bytes[i];
    while (b != 0) {
      count += b & 1;
      b = (unsigned char)(b >> 1);
    }
  }
  return count;
}

int setreuid(uid_t ruid, uid_t euid) {
  return setresuid(ruid, euid, (uid_t)-1);
}

int setregid(gid_t rgid, gid_t egid) {
  return setresgid(rgid, egid, (gid_t)-1);
}

char* __xpg_basename(char* path) { return basename(path); }

/* __xpg_strerror_r lives in strerror.c with the XSI ABI. */

int lckpwdf(void) { return 0; }
int ulckpwdf(void) { return 0; }

int euidaccess(const char* path, int mode) { return access(path, mode); }
int eaccess(const char* path, int mode) { return access(path, mode); }

int getdomainname(char* name, size_t len) {
  struct utsname u;
  size_t n;
  if (name == NULL || len == 0) {
    errno = EINVAL;
    return -1;
  }
  if (uname(&u) != 0) return -1;
  n = strlen(u.nodename) + 1;
  if (n > len) n = len;
  memcpy(name, u.nodename, n);
  if (n == len) name[len - 1] = '\0';
  return 0;
}

const char _libc_intl_domainname[] = "libc";

int syncfs(int fd) {
  long result = syscall(SYS_syncfs, fd);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return 0;
}

int __getpagesize(void) { return getpagesize(); }

char* fgets_unlocked(char* s, int n, FILE* stream) { return fgets(s, n, stream); }

long random(void) { return rand(); }
void srandom(unsigned int seed) { srand(seed); }

long gethostid(void) { return 0; }

int setdomainname(const char* name, size_t len) {
  (void)name;
  (void)len;
  return 0;
}

extern __thread int __h_errno;

int* __h_errno_location(void) {
  return &__h_errno;
}

int personality(unsigned long persona) {
  long result = syscall(SYS_personality, (long)persona);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return (int)result;
}

int pselect(int nfds, fd_set* readfds, fd_set* writefds, fd_set* exceptfds,
            const struct timespec* timeout, const sigset_t* sigmask) {
  struct timeval tv;
  struct timeval* tvp = NULL;
  sigset_t oldmask;
  int result;
  int saved;
  if (timeout != NULL) {
    if (timeout->tv_sec < 0 || timeout->tv_nsec < 0 ||
        timeout->tv_nsec >= 1000000000L) {
      errno = EINVAL;
      return -1;
    }
    tv.tv_sec = timeout->tv_sec;
    tv.tv_usec = timeout->tv_nsec / 1000;
    tvp = &tv;
  }
  if (sigmask != NULL) sigprocmask(SIG_SETMASK, sigmask, &oldmask);
  result = select(nfds, readfds, writefds, exceptfds, tvp);
  saved = errno;
  if (sigmask != NULL) sigprocmask(SIG_SETMASK, &oldmask, NULL);
  errno = saved;
  return result;
}

int renameat2(int olddirfd, const char* oldpath, int newdirfd,
              const char* newpath, unsigned int flags) {
  long result = syscall(SYS_renameat2, olddirfd, oldpath, newdirfd, newpath,
                        (long)flags);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return 0;
}

ssize_t splice(int fd_in, off_t* off_in, int fd_out, off_t* off_out, size_t len,
               unsigned int flags) {
  long result = syscall(SYS_splice, fd_in, off_in, fd_out, off_out, (long)len,
                        (long)flags);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return (ssize_t)result;
}

double strtod_l(const char* nptr, char** endptr, locale_t loc) {
  (void)loc;
  return strtod(nptr, endptr);
}
float strtof_l(const char* nptr, char** endptr, locale_t loc) {
  (void)loc;
  return strtof(nptr, endptr);
}
long double strtold_l(const char* nptr, char** endptr, locale_t loc) {
  (void)loc;
  return strtold(nptr, endptr);
}
long strtol_l(const char* nptr, char** endptr, int base, locale_t loc) {
  (void)loc;
  return strtol(nptr, endptr, base);
}
long long strtoll_l(const char* nptr, char** endptr, int base, locale_t loc) {
  (void)loc;
  return strtoll(nptr, endptr, base);
}
unsigned long strtoul_l(const char* nptr, char** endptr, int base,
                        locale_t loc) {
  (void)loc;
  return strtoul(nptr, endptr, base);
}
unsigned long long strtoull_l(const char* nptr, char** endptr, int base,
                              locale_t loc) {
  (void)loc;
  return strtoull(nptr, endptr, base);
}

int strcasecmp_l(const char* a, const char* b, locale_t loc) {
  (void)loc;
  return strcasecmp(a, b);
}
int strncasecmp_l(const char* a, const char* b, size_t n, locale_t loc) {
  (void)loc;
  return strncasecmp(a, b, n);
}
int strcoll_l(const char* a, const char* b, locale_t loc) {
  (void)loc;
  return strcoll(a, b);
}
size_t strxfrm_l(char* dest, const char* src, size_t n, locale_t loc) {
  (void)loc;
  return strxfrm(dest, src, n);
}

int toupper_l(int c, locale_t loc) {
  (void)loc;
  return toupper(c);
}
int tolower_l(int c, locale_t loc) {
  (void)loc;
  return tolower(c);
}
int isalnum_l(int c, locale_t loc) {
  (void)loc;
  return isalnum(c);
}
int isalpha_l(int c, locale_t loc) {
  (void)loc;
  return isalpha(c);
}
int isblank_l(int c, locale_t loc) {
  (void)loc;
  return isblank(c);
}
int iscntrl_l(int c, locale_t loc) {
  (void)loc;
  return iscntrl(c);
}
int isdigit_l(int c, locale_t loc) {
  (void)loc;
  return isdigit(c);
}
int isgraph_l(int c, locale_t loc) {
  (void)loc;
  return isgraph(c);
}
int islower_l(int c, locale_t loc) {
  (void)loc;
  return islower(c);
}
int isprint_l(int c, locale_t loc) {
  (void)loc;
  return isprint(c);
}
int ispunct_l(int c, locale_t loc) {
  (void)loc;
  return ispunct(c);
}
int isspace_l(int c, locale_t loc) {
  (void)loc;
  return isspace(c);
}
int isupper_l(int c, locale_t loc) {
  (void)loc;
  return isupper(c);
}
int isxdigit_l(int c, locale_t loc) {
  (void)loc;
  return isxdigit(c);
}

size_t strftime_l(char* s, size_t max, const char* format, const struct tm* tm,
                  locale_t loc) {
  (void)loc;
  return strftime(s, max, format, tm);
}
char* nl_langinfo_l(nl_item item, locale_t loc) {
  (void)loc;
  return nl_langinfo(item);
}

size_t mbrtowc_l(wchar_t* output, const char* string, size_t count,
                 mbstate_t* state, locale_t loc) {
  (void)loc;
  return mbrtowc(output, string, count, state);
}
size_t wcrtomb_l(char* output, wchar_t value, mbstate_t* state, locale_t loc) {
  (void)loc;
  return wcrtomb(output, value, state);
}
size_t mbsrtowcs_l(wchar_t* output, const char** source, size_t count,
                   mbstate_t* state, locale_t loc) {
  (void)loc;
  return mbsrtowcs(output, source, count, state);
}
size_t wcsrtombs_l(char* output, const wchar_t** source, size_t count,
                   mbstate_t* state, locale_t loc) {
  (void)loc;
  return wcsrtombs(output, source, count, state);
}
int wcscoll_l(const wchar_t* a, const wchar_t* b, locale_t loc) {
  (void)loc;
  return wcscoll(a, b);
}
size_t wcsxfrm_l(wchar_t* dest, const wchar_t* src, size_t n, locale_t loc) {
  (void)loc;
  return wcsxfrm(dest, src, n);
}
wint_t towupper_l(wint_t c, locale_t loc) {
  (void)loc;
  return towupper(c);
}
wint_t towlower_l(wint_t c, locale_t loc) {
  (void)loc;
  return towlower(c);
}
int iswalnum_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswalnum(c);
}
int iswalpha_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswalpha(c);
}
int iswspace_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswspace(c);
}
int iswprint_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswprint(c);
}
int iswblank_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswblank(c);
}
int iswcntrl_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswcntrl(c);
}
int iswdigit_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswdigit(c);
}
int iswlower_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswlower(c);
}
int iswpunct_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswpunct(c);
}
int iswupper_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswupper(c);
}
int iswxdigit_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswxdigit(c);
}
int iswgraph_l(wint_t c, locale_t loc) {
  (void)loc;
  return iswgraph(c);
}

size_t __mbrlen(const char* string, size_t count, mbstate_t* state) {
  return mbrlen(string, count, state);
}

wchar_t* wcsdup(const wchar_t* string) {
  if (string == NULL) {
    errno = EINVAL;
    return NULL;
  }
  size_t n = wcslen(string) + 1;
  wchar_t* copy = (wchar_t*)malloc(n * sizeof(wchar_t));
  if (copy == NULL) {
    return NULL;
  }
  return wmemcpy(copy, string, n);
}

size_t mbsnrtowcs(wchar_t* restrict output, const char** restrict source,
                  size_t source_bytes, size_t count, mbstate_t* restrict state) {
  if (source == NULL || *source == NULL) {
    errno = EINVAL;
    return (size_t)-1;
  }
  mbstate_t local;
  if (state == NULL) {
    memset(&local, 0, sizeof(local));
    state = &local;
  }
  const char* current = *source;
  const char* end = current + source_bytes;
  size_t written = 0;
  while (current < end && *current != '\0') {
    wchar_t value;
    size_t avail = (size_t)(end - current);
    size_t consumed = mbrtowc(&value, current, avail, state);
    if (consumed == (size_t)-1) {
      if (output != NULL) {
        *source = current;
      }
      return (size_t)-1;
    }
    if (consumed == (size_t)-2) {
      break;
    }
    if (consumed == 0) {
      consumed = 1;
    }
    if (output != NULL) {
      if (written == count) {
        *source = current;
        return written;
      }
      output[written] = value;
    }
    written++;
    current += consumed;
  }
  if (output != NULL) {
    if (written < count) {
      output[written] = L'\0';
    }
    *source = (current < end && *current == '\0') ? NULL : current;
  }
  return written;
}

char* mktemp(char* template_name) {
  if (template_name == NULL) {
    errno = EINVAL;
    return NULL;
  }
  size_t length = strlen(template_name);
  if (length < 6) {
    errno = EINVAL;
    template_name[0] = '\0';
    return NULL;
  }
  size_t start = length - 6;
  for (size_t i = start; i < length; i++) {
    if (template_name[i] != 'X') {
      errno = EINVAL;
      template_name[0] = '\0';
      return NULL;
    }
  }
  static const char alphabet[] =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  unsigned long value =
      (unsigned long)time(NULL) ^ (unsigned long)(uintptr_t)template_name;
  for (int attempt = 0; attempt < 100; attempt++) {
    unsigned long current = value + (unsigned long)attempt * 1103515245UL;
    for (size_t i = start; i < length; i++) {
      template_name[i] = alphabet[current % 62];
      current /= 62;
    }
    if (access(template_name, F_OK) != 0 && errno == ENOENT) {
      return template_name;
    }
  }
  template_name[0] = '\0';
  errno = EEXIST;
  return NULL;
}
