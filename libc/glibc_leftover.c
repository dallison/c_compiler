/* Remaining glibc ABI names used by Debian utilities. Compiled only into
 * libcdaveos.so. */

#include <aliases.h>
#include <argz.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <gshadow.h>
#include <grp.h>
#include <netdb.h>
#include <netinet/ether.h>
#include <pwd.h>
#include <shadow.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/capability.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <syscall.h>
#include <time.h>
#include <ttyent.h>
#include <unistd.h>
#include <utmpx.h>
#include <poll.h>
#include <pthread.h>
#include <resolv.h>
#include <wchar.h>
#include <sys/socket.h>
#include <locale.h>
#include <langinfo.h>
#include <wctype.h>
#include <sys/auxv.h>
#include <sched.h>
#include <link.h>
#include <elf.h>
#include <dlfcn.h>
#include <limits.h>
#include <linux/limits.h>
#include <davecc_daveos_syscalls.h>

void* rawmemchr(const void* s, int c);
int strncasecmp(const char* a, const char* b, size_t n);
int strcoll_l(const char* a, const char* b, locale_t loc);
size_t strxfrm_l(char* dest, const char* src, size_t n, locale_t loc);
double strtod_l(const char* nptr, char** endptr, locale_t loc);
float strtof_l(const char* nptr, char** endptr, locale_t loc);
size_t strftime_l(char* s, size_t max, const char* format, const struct tm* tm,
                  locale_t loc);
char* nl_langinfo_l(nl_item item, locale_t loc);
int wcscoll_l(const wchar_t* a, const wchar_t* b, locale_t loc);
size_t wcsxfrm_l(wchar_t* dest, const wchar_t* src, size_t n, locale_t loc);
wint_t towlower_l(wint_t c, locale_t loc);
wint_t towupper_l(wint_t c, locale_t loc);

extern int* __davecc_errno_location(void);
extern __thread int __h_errno;
extern struct __res_state _res;
extern FILE* __last_file;
extern char* tzname[];
extern long timezone;
extern int daylight;
extern int __davecc_cookie_attach(FILE* stream, void* cookie,
                                  ssize_t (*read_fn)(void*, char*, size_t),
                                  ssize_t (*write_fn)(void*, const char*,
                                                      size_t),
                                  int (*seek_fn)(void*, long long*, int),
                                  int (*close_fn)(void*));

int __daylight = 0;
long __timezone = 0;
char* __tzname[2] = {"UTC", "UTC"};

void (*error_print_progname)(void) = NULL;

static int FailSys(long result) {
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return (int)result;
}

int sigsetmask(int mask) {
  sigset_t set;
  sigset_t old;
  sigemptyset(&set);
  for (int sig = 1; sig < 32; sig++) {
    if ((mask & (1 << (sig - 1))) != 0) {
      sigaddset(&set, sig);
    }
  }
  if (sigprocmask(SIG_SETMASK, &set, &old) != 0) {
    return -1;
  }
  int previous = 0;
  for (int sig = 1; sig < 32; sig++) {
    if (sigismember(&old, sig)) {
      previous |= 1 << (sig - 1);
    }
  }
  return previous;
}

static void TimevalToTimespec(const struct timeval times[2],
                              struct timespec ts[2]) {
  ts[0].tv_sec = times[0].tv_sec;
  ts[0].tv_nsec = times[0].tv_usec * 1000;
  ts[1].tv_sec = times[1].tv_sec;
  ts[1].tv_nsec = times[1].tv_usec * 1000;
}

int lutimes(const char* path, const struct timeval times[2]) {
  struct timespec ts[2];
  if (times == NULL) {
    return utimensat(AT_FDCWD, path, NULL, AT_SYMLINK_NOFOLLOW);
  }
  TimevalToTimespec(times, ts);
  return utimensat(AT_FDCWD, path, ts, AT_SYMLINK_NOFOLLOW);
}

int futimesat(int dirfd, const char* path, const struct timeval times[2]) {
  struct timespec ts[2];
  if (times == NULL) {
    return utimensat(dirfd, path, NULL, 0);
  }
  TimevalToTimespec(times, ts);
  return utimensat(dirfd, path, ts, 0);
}

int mkstemps(char* template_name, int suffixlen) {
  if (template_name == NULL || suffixlen < 0) {
    errno = EINVAL;
    return -1;
  }
  size_t length = strlen(template_name);
  if ((size_t)suffixlen > length) {
    errno = EINVAL;
    return -1;
  }
  size_t stem = length - (size_t)suffixlen;
  if (stem < 6) {
    errno = EINVAL;
    return -1;
  }
  for (size_t i = 0; i < 6; i++) {
    if (template_name[stem - 6 + i] != 'X') {
      errno = EINVAL;
      return -1;
    }
  }
  unsigned long value =
      (unsigned long)time(NULL) ^ (unsigned long)(uintptr_t)template_name;
  static const char alphabet[] =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  for (int attempt = 0; attempt != 100; ++attempt) {
    unsigned long current = value + (unsigned long)attempt * 1103515245UL;
    for (size_t index = stem - 6; index != stem; ++index) {
      current = current * 1664525UL + 1013904223UL;
      template_name[index] = alphabet[current % (sizeof(alphabet) - 1)];
    }
    int fd = open(template_name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd >= 0) {
      return fd;
    }
    if (errno != EEXIST) {
      return -1;
    }
  }
  errno = EEXIST;
  return -1;
}

void __fpurge(FILE* stream) {
  if (stream == NULL) {
    return;
  }
  stream->rindex = 0;
  stream->rlimit = 0;
  stream->windex = 0;
  stream->unget_index = 0;
  stream->eof_flag = 0;
}

int vdprintf(int fd, const char* format, va_list ap) {
  size_t cap = 128;
  for (;;) {
    char* buf = malloc(cap);
    if (buf == NULL) {
      errno = ENOMEM;
      return -1;
    }
    va_list copy;
    va_copy(copy, ap);
    int written = vsnprintf(buf, cap, format, copy);
    va_end(copy);
    if (written < 0) {
      free(buf);
      return -1;
    }
    if ((size_t)written < cap) {
      ssize_t n = write(fd, buf, (size_t)written);
      free(buf);
      if (n < 0) {
        return -1;
      }
      return (int)n;
    }
    free(buf);
    cap *= 2;
  }
}

int dprintf(int fd, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  int result = vdprintf(fd, format, ap);
  va_end(ap);
  return result;
}

int __dprintf_chk(int fd, int flag, const char* format, ...) {
  (void)flag;
  va_list ap;
  va_start(ap, format);
  int result = vdprintf(fd, format, ap);
  va_end(ap);
  return result;
}

static unsigned short rand48_x[3] = {0x330e, 0xabcd, 0x1234};
static unsigned short rand48_a[3] = {0xe66d, 0xdeec, 0x0005};
static unsigned short rand48_c = 0xb;

static void Rand48Step(unsigned short x[3]) {
  unsigned long acc =
      (unsigned long)rand48_a[0] * x[0] + rand48_c;
  x[0] = (unsigned short)acc;
  acc = (acc >> 16) + (unsigned long)rand48_a[0] * x[1] +
        (unsigned long)rand48_a[1] * x[0];
  x[1] = (unsigned short)acc;
  acc = (acc >> 16) + (unsigned long)rand48_a[0] * x[2] +
        (unsigned long)rand48_a[1] * x[1] + (unsigned long)rand48_a[2] * x[0];
  x[2] = (unsigned short)acc;
}

long jrand48(unsigned short xsubi[3]) {
  Rand48Step(xsubi);
  return (long)(((unsigned long)xsubi[2] << 16) | xsubi[1]);
}

void mtrace(void) {}
void muntrace(void) {}

error_t argz_create_sep(const char* string, int sep, char** argz,
                        size_t* argz_len) {
  if (argz == NULL || argz_len == NULL) {
    return EINVAL;
  }
  *argz = NULL;
  *argz_len = 0;
  if (string == NULL || string[0] == '\0') {
    return 0;
  }
  size_t len = strlen(string);
  char* out = malloc(len + 1);
  if (out == NULL) {
    return ENOMEM;
  }
  size_t n = 0;
  int last_sep = 1;
  for (size_t i = 0; i < len; i++) {
    if ((unsigned char)string[i] == (unsigned char)sep) {
      if (!last_sep) {
        out[n++] = '\0';
        last_sep = 1;
      }
    } else {
      out[n++] = string[i];
      last_sep = 0;
    }
  }
  if (!last_sep) {
    out[n++] = '\0';
  }
  *argz = out;
  *argz_len = n;
  return 0;
}

error_t argz_create(char* const argv[], char** argz, size_t* argz_len) {
  size_t n = 0;
  for (int i = 0; argv != NULL && argv[i] != NULL; i++) {
    n += strlen(argv[i]) + 1;
  }
  char* out = n == 0 ? NULL : malloc(n);
  if (n != 0 && out == NULL) {
    return ENOMEM;
  }
  size_t off = 0;
  for (int i = 0; argv != NULL && argv[i] != NULL; i++) {
    size_t len = strlen(argv[i]) + 1;
    memcpy(out + off, argv[i], len);
    off += len;
  }
  *argz = out;
  *argz_len = n;
  return 0;
}

size_t argz_count(const char* argz, size_t argz_len) {
  size_t count = 0;
  for (size_t i = 0; i < argz_len; i++) {
    if (argz[i] == '\0') {
      count++;
    }
  }
  return count;
}

void argz_stringify(char* argz, size_t len, int sep) {
  if (len == 0) {
    return;
  }
  for (size_t i = 0; i + 1 < len; i++) {
    if (argz[i] == '\0') {
      argz[i] = (char)sep;
    }
  }
}

char* argz_next(const char* argz, size_t argz_len, const char* entry) {
  if (argz == NULL || argz_len == 0) {
    return NULL;
  }
  if (entry == NULL) {
    return (char*)argz;
  }
  const char* end = argz + argz_len;
  const char* p = entry;
  while (p < end && *p != '\0') {
    p++;
  }
  if (p < end) {
    p++;
  }
  return p < end ? (char*)p : NULL;
}

static int NftwWalk(char* path, size_t path_cap,
                    int (*fn)(const char*, const struct stat*, int, struct FTW*),
                    int flags, int level, dev_t root_dev) {
  struct stat st;
  struct FTW ftw;
  int follow = (flags & FTW_PHYS) == 0;
  int rc = follow ? stat(path, &st) : lstat(path, &st);
  ftw.level = level;
  const char* slash = strrchr(path, '/');
  ftw.base = slash != NULL ? (int)(slash + 1 - path) : 0;
  if (rc != 0) {
    return fn(path, &st, FTW_NS, &ftw);
  }
  if ((flags & FTW_MOUNT) != 0 && st.st_dev != root_dev) {
    return 0;
  }
  int type = FTW_F;
  if (S_ISLNK(st.st_mode)) {
    type = FTW_SL;
    if (follow) {
      struct stat target;
      if (stat(path, &target) != 0) {
        type = FTW_SLN;
      }
    }
  } else if (S_ISDIR(st.st_mode)) {
    type = FTW_D;
  }
  if (type != FTW_D || (flags & FTW_DEPTH) == 0) {
    int result = fn(path, &st, type, &ftw);
    if (result != 0) {
      return result;
    }
  }
  if (!S_ISDIR(st.st_mode) || type == FTW_SL) {
    if ((flags & FTW_DEPTH) != 0 && type != FTW_D) {
      return fn(path, &st, type, &ftw);
    }
    return 0;
  }
  DIR* dir = opendir(path);
  if (dir == NULL) {
    return fn(path, &st, FTW_DNR, &ftw);
  }
  size_t base_len = strlen(path);
  struct dirent* entry;
  while ((entry = readdir(dir)) != NULL) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
      continue;
    }
    size_t name_len = strlen(entry->d_name);
    if (base_len + 1 + name_len + 1 > path_cap) {
      closedir(dir);
      errno = ENAMETOOLONG;
      return -1;
    }
    if (base_len == 0 || path[base_len - 1] != '/') {
      path[base_len] = '/';
      memcpy(path + base_len + 1, entry->d_name, name_len + 1);
    } else {
      memcpy(path + base_len, entry->d_name, name_len + 1);
    }
    int result = NftwWalk(path, path_cap, fn, flags, level + 1, root_dev);
    path[base_len] = '\0';
    if (result != 0) {
      closedir(dir);
      return result;
    }
  }
  closedir(dir);
  if ((flags & FTW_DEPTH) != 0) {
    return fn(path, &st, FTW_DP, &ftw);
  }
  return 0;
}

int nftw(const char* path,
         int (*fn)(const char*, const struct stat*, int, struct FTW*),
         int nopenfd, int flags) {
  (void)nopenfd;
  if (path == NULL || fn == NULL) {
    errno = EINVAL;
    return -1;
  }
  char buf[4096];
  size_t len = strlen(path);
  if (len + 1 > sizeof(buf)) {
    errno = ENAMETOOLONG;
    return -1;
  }
  memcpy(buf, path, len + 1);
  struct stat st;
  if (lstat(path, &st) != 0) {
    struct FTW ftw = {0, 0};
    return fn(path, &st, FTW_NS, &ftw);
  }
  char cwd[4096];
  int have_cwd = 0;
  if ((flags & FTW_CHDIR) != 0 && getcwd(cwd, sizeof(cwd)) != NULL) {
    have_cwd = 1;
  }
  int result = NftwWalk(buf, sizeof(buf), fn, flags, 0, st.st_dev);
  if (have_cwd) {
    (void)chdir(cwd);
  }
  return result;
}

int ftw(const char* path, int (*fn)(const char*, const struct stat*, int),
        int nopenfd) {
  (void)nopenfd;
  (void)path;
  (void)fn;
  errno = ENOSYS;
  return -1;
}

static char utmpx_file[256] = "/var/run/utmpx";

int utmpxname(const char* file) {
  if (file == NULL) {
    errno = EINVAL;
    return -1;
  }
  size_t n = strlen(file);
  if (n + 1 > sizeof(utmpx_file)) {
    errno = ENAMETOOLONG;
    return -1;
  }
  memcpy(utmpx_file, file, n + 1);
  return 0;
}

struct utmpx* pututxline(const struct utmpx* ut) { return (struct utmpx*)ut; }

void updwtmpx(const char* file, const struct utmpx* ut) {
  (void)file;
  (void)ut;
}

static struct ttyent tty_console = {"console", "login", "vt100", TTY_ON, NULL,
                                    NULL};
static struct ttyent tty_tty = {"tty", "login", "vt100", TTY_ON, NULL, NULL};

struct ttyent* getttynam(const char* name) {
  if (name == NULL) {
    return NULL;
  }
  if (strcmp(name, "console") == 0) {
    return &tty_console;
  }
  if (strcmp(name, "tty") == 0) {
    return &tty_tty;
  }
  return NULL;
}

struct ttyent* getttyent(void) { return NULL; }
int setttyent(void) { return 1; }
int endttyent(void) { return 1; }

int scandirat(int dirfd, const char* dir, struct dirent*** namelist,
              int (*filter)(const struct dirent*),
              int (*compar)(const struct dirent**, const struct dirent**)) {
  if (dir == NULL || namelist == NULL) {
    errno = EINVAL;
    return -1;
  }
  int fd = openat(dirfd, dir, O_RDONLY | O_DIRECTORY);
  if (fd < 0) {
    return -1;
  }
  DIR* directory = fdopendir(fd);
  if (directory == NULL) {
    close(fd);
    return -1;
  }
  struct dirent** list = NULL;
  size_t count = 0;
  size_t capacity = 0;
  struct dirent* entry;
  while ((entry = readdir(directory)) != NULL) {
    if (filter != NULL && !filter(entry)) {
      continue;
    }
    if (count == capacity) {
      size_t next = capacity == 0 ? 8 : capacity * 2;
      struct dirent** grown = realloc(list, next * sizeof(*grown));
      if (grown == NULL) {
        for (size_t i = 0; i < count; i++) {
          free(list[i]);
        }
        free(list);
        closedir(directory);
        errno = ENOMEM;
        return -1;
      }
      list = grown;
      capacity = next;
    }
    struct dirent* copy = malloc(sizeof(*copy));
    if (copy == NULL) {
      for (size_t i = 0; i < count; i++) {
        free(list[i]);
      }
      free(list);
      closedir(directory);
      errno = ENOMEM;
      return -1;
    }
    *copy = *entry;
    list[count++] = copy;
  }
  closedir(directory);
  if (compar != NULL && count > 1) {
    qsort(list, count, sizeof(*list),
          (int (*)(const void*, const void*))compar);
  }
  *namelist = list;
  return (int)count;
}

#ifndef TIOCGSID
#define TIOCGSID 0x5429
#endif

pid_t tcgetsid(int fd) {
  pid_t sid = 0;
  if (ioctl(fd, TIOCGSID, &sid) != 0) {
    return -1;
  }
  return sid;
}

int vhangup(void) { return FailSys(syscall(SYS_vhangup)); }

int unshare(int flags) { return FailSys(syscall(SYS_unshare, flags)); }

int setns(int fd, int nstype) { return FailSys(syscall(SYS_setns, fd, nstype)); }

int capget(cap_user_header_t header, cap_user_data_t data) {
  return FailSys(syscall(SYS_capget, header, data));
}

int capset(cap_user_header_t header, const cap_user_data_t data) {
  return FailSys(syscall(SYS_capset, header, data));
}

int signalfd(int fd, const sigset_t* mask, int flags) {
  if (mask == NULL) {
    errno = EFAULT;
    return -1;
  }
  unsigned long kernel_mask = mask->__bits[0];
  return FailSys(syscall(SYS_signalfd4, fd, &kernel_mask, sizeof(kernel_mask),
                         flags));
}

in_addr_t inet_addr(const char* text) {
  struct in_addr addr;
  if (inet_aton(text, &addr) == 0) {
    return INADDR_NONE;
  }
  return addr.s_addr;
}

struct hostent* gethostbyname2(const char* name, int family) {
  if (family != AF_INET) {
    h_errno = HOST_NOT_FOUND;
    __h_errno = HOST_NOT_FOUND;
    return NULL;
  }
  return gethostbyname(name);
}

void sethostent(int stayopen) { (void)stayopen; }
void endhostent(void) {}
struct hostent* gethostent(void) { return NULL; }

static int serv_index;
static const char* serv_names[] = {"http", "https", "ssh", "ftp", "domain",
                                   "smtp"};

void setservent(int stayopen) {
  (void)stayopen;
  serv_index = 0;
}
void endservent(void) { serv_index = 0; }
struct servent* getservent(void) {
  if (serv_index >= 6) {
    return NULL;
  }
  return getservbyname(serv_names[serv_index++], "tcp");
}

struct protoent {
  char* p_name;
  char** p_aliases;
  int p_proto;
};

static char* proto_aliases[1];
static struct protoent proto_entry;

static struct protoent* FillProto(const char* name, int proto) {
  proto_aliases[0] = NULL;
  proto_entry.p_name = (char*)name;
  proto_entry.p_aliases = proto_aliases;
  proto_entry.p_proto = proto;
  return &proto_entry;
}

struct protoent* getprotobyname(const char* name) {
  if (name == NULL) {
    return NULL;
  }
  if (strcmp(name, "tcp") == 0) {
    return FillProto("tcp", 6);
  }
  if (strcmp(name, "udp") == 0) {
    return FillProto("udp", 17);
  }
  if (strcmp(name, "icmp") == 0) {
    return FillProto("icmp", 1);
  }
  return NULL;
}

struct protoent* getprotobynumber(int proto) {
  if (proto == 6) {
    return FillProto("tcp", 6);
  }
  if (proto == 17) {
    return FillProto("udp", 17);
  }
  if (proto == 1) {
    return FillProto("icmp", 1);
  }
  return NULL;
}

static int proto_index;
void setprotoent(int stayopen) {
  (void)stayopen;
  proto_index = 0;
}
void endprotoent(void) { proto_index = 0; }
struct protoent* getprotoent(void) {
  if (proto_index == 0) {
    proto_index = 1;
    return FillProto("tcp", 6);
  }
  if (proto_index == 1) {
    proto_index = 2;
    return FillProto("udp", 17);
  }
  if (proto_index == 2) {
    proto_index = 3;
    return FillProto("icmp", 1);
  }
  return NULL;
}

struct netent {
  char* n_name;
  char** n_aliases;
  int n_addrtype;
  uint32_t n_net;
};
struct rpcent {
  char* r_name;
  char** r_aliases;
  int r_number;
};

void setaliasent(void) {}
void endaliasent(void) {}
struct aliasent* getaliasent(void) { return NULL; }
struct aliasent* getaliasbyname(const char* name) {
  (void)name;
  return NULL;
}
void setnetent(int stayopen) { (void)stayopen; }
void endnetent(void) {}
struct netent* getnetent(void) { return NULL; }
struct netent* getnetbyname(const char* name) {
  (void)name;
  return NULL;
}
struct netent* getnetbyaddr(uint32_t net, int type) {
  (void)net;
  (void)type;
  return NULL;
}
void setnetgrent(const char* netgroup) { (void)netgroup; }
void endnetgrent(void) {}
int getnetgrent(char** host, char** user, char** domain) {
  (void)host;
  (void)user;
  (void)domain;
  return 0;
}
int innetgr(const char* netgroup, const char* host, const char* user,
            const char* domain) {
  (void)netgroup;
  (void)host;
  (void)user;
  (void)domain;
  return 0;
}
void setrpcent(int stayopen) { (void)stayopen; }
void endrpcent(void) {}
struct rpcent* getrpcent(void) { return NULL; }
struct rpcent* getrpcbyname(const char* name) {
  (void)name;
  return NULL;
}
struct rpcent* getrpcbynumber(int number) {
  (void)number;
  return NULL;
}
void setsgent(void) {}
void endsgent(void) {}
struct sgrp* getsgent(void) { return NULL; }
struct sgrp* getsgnam(const char* name) {
  (void)name;
  return NULL;
}

int putpwent(const struct passwd* p, FILE* stream) {
  if (p == NULL || stream == NULL) {
    errno = EINVAL;
    return -1;
  }
  return fprintf(stream, "%s:%s:%d:%d:%s:%s:%s\n", p->pw_name, p->pw_passwd,
                 (int)p->pw_uid, (int)p->pw_gid, p->pw_gecos, p->pw_dir,
                 p->pw_shell) < 0
             ? -1
             : 0;
}

int putgrent(const struct group* g, FILE* stream) {
  if (g == NULL || stream == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (fprintf(stream, "%s:%s:%d:", g->gr_name, g->gr_passwd, (int)g->gr_gid) <
      0) {
    return -1;
  }
  if (g->gr_mem != NULL) {
    for (int i = 0; g->gr_mem[i] != NULL; i++) {
      if (fprintf(stream, "%s%s", i == 0 ? "" : ",", g->gr_mem[i]) < 0) {
        return -1;
      }
    }
  }
  return fputc('\n', stream) == EOF ? -1 : 0;
}

int putspent(const struct spwd* p, FILE* stream) {
  if (p == NULL || stream == NULL) {
    errno = EINVAL;
    return -1;
  }
  return fprintf(stream, "%s:%s:%ld:%ld:%ld:%ld:%ld:%ld:%lx\n", p->sp_namp,
                 p->sp_pwdp, p->sp_lstchg, p->sp_min, p->sp_max, p->sp_warn,
                 p->sp_inact, p->sp_expire, p->sp_flag) < 0
             ? -1
             : 0;
}

int putsgent(const struct sgrp* g, void* stream) {
  (void)g;
  (void)stream;
  errno = ENOSYS;
  return -1;
}

int __nss_configure_lookup(const char* db, const char* service) {
  (void)db;
  (void)service;
  return 0;
}

struct dynarray_header {
  size_t used;
  size_t allocated;
  void* array;
};

int __libc_dynarray_resize(struct dynarray_header* list, size_t size,
                           void* scratch, size_t element_size) {
  (void)scratch;
  if (list == NULL || element_size == 0) {
    return 0;
  }
  if (size <= list->allocated) {
    list->used = size;
    return 1;
  }
  void* grown = realloc(list->array, size * element_size);
  if (grown == NULL) {
    return 0;
  }
  list->array = grown;
  list->allocated = size;
  list->used = size;
  return 1;
}

struct scratch_buffer {
  void* data;
  size_t length;
  union {
    unsigned long long align;
    char space[1024];
  } space;
};

int __libc_scratch_buffer_grow(struct scratch_buffer* buffer) {
  if (buffer == NULL) {
    return 0;
  }
  size_t next = buffer->length * 2;
  if (next < 2048) {
    next = 2048;
  }
  void* grown;
  if (buffer->data == buffer->space.space) {
    grown = malloc(next);
    if (grown != NULL) {
      memcpy(grown, buffer->data, buffer->length);
    }
  } else {
    grown = realloc(buffer->data, next);
  }
  if (grown == NULL) {
    if (buffer->data != buffer->space.space) {
      free(buffer->data);
    }
    buffer->data = buffer->space.space;
    buffer->length = sizeof(buffer->space.space);
    return 0;
  }
  buffer->data = grown;
  buffer->length = next;
  return 1;
}

static int HexNibble(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

struct ether_addr* ether_aton(const char* asc) {
  static struct ether_addr addr;
  if (asc == NULL) {
    return NULL;
  }
  for (int i = 0; i < 6; i++) {
    int hi = HexNibble(asc[0]);
    int lo = HexNibble(asc[1]);
    if (hi < 0 || lo < 0) {
      return NULL;
    }
    addr.ether_addr_octet[i] = (unsigned char)((hi << 4) | lo);
    asc += 2;
    if (i != 5) {
      if (*asc != ':' && *asc != '-') {
        return NULL;
      }
      asc++;
    }
  }
  return &addr;
}

char* ether_ntoa(const struct ether_addr* addr) {
  static char text[18];
  static const char hex[] = "0123456789abcdef";
  if (addr == NULL) {
    return NULL;
  }
  for (int i = 0; i < 6; i++) {
    text[i * 3] = hex[addr->ether_addr_octet[i] >> 4];
    text[i * 3 + 1] = hex[addr->ether_addr_octet[i] & 0xf];
    text[i * 3 + 2] = i == 5 ? '\0' : ':';
  }
  return text;
}

int ether_ntohost(char* hostname, const struct ether_addr* addr) {
  (void)hostname;
  (void)addr;
  return -1;
}

int ether_hostton(const char* hostname, struct ether_addr* addr) {
  (void)hostname;
  (void)addr;
  return -1;
}

typedef struct {
  ssize_t (*read)(void*, char*, size_t);
  ssize_t (*write)(void*, const char*, size_t);
  int (*seek)(void*, long long*, int);
  int (*close)(void*);
} cookie_io_functions_t;

FILE* fopencookie(void* cookie, const char* mode, cookie_io_functions_t funcs) {
  (void)mode;
  FILE* fp = malloc(sizeof(FILE) + BUFSIZ);
  if (fp == NULL) {
    errno = ENOMEM;
    return NULL;
  }
  memset(fp, 0, sizeof(FILE));
  fp->buf = (char*)fp + sizeof(FILE);
  fp->fd = -1;
  fp->bufsize = BUFSIZ;
  fp->buffering_mode = _IOFBF;
  fp->fd_pos_valid = 1;
  fp->next = NULL;
  if (__davecc_cookie_attach(fp, cookie, funcs.read, funcs.write, funcs.seek,
                             funcs.close) != 0) {
    free(fp);
    return NULL;
  }
  fp->prev = __last_file;
  if (__last_file != NULL) {
    __last_file->next = fp;
  }
  __last_file = fp;
  return fp;
}

void* __libc_stack_end = NULL;

const char* gnu_get_libc_version(void) { return "2.36"; }

long __sysconf(int name) { return sysconf(name); }

int fallocate64(int fd, int mode, off_t offset, off_t len) {
  return fallocate(fd, mode, offset, len);
}

int rand_r(unsigned int* seed) {
  if (seed == NULL) {
    errno = EINVAL;
    return 0;
  }
  *seed = *seed * 1103515245u + 12345u;
  return (int)((*seed / 65536u) % 32768u);
}

int gettid(void) { return (int)syscall(SYS_gettid); }

int __res_ninit(res_state statp) {
  (void)statp;
  return res_init();
}

void __res_nclose(res_state statp) {
  (void)statp;
  res_close();
}

struct __res_state* __res_state(void) { return &_res; }

struct mmsghdr {
  struct msghdr msg_hdr;
  unsigned int msg_len;
};

int recvmmsg(int sockfd, struct mmsghdr* msgvec, unsigned int vlen, int flags,
             struct timespec* timeout) {
  (void)timeout;
  if (msgvec == NULL) {
    errno = EFAULT;
    return -1;
  }
  unsigned int i = 0;
  for (; i < vlen; i++) {
    ssize_t n = recvmsg(sockfd, &msgvec[i].msg_hdr, flags);
    if (n < 0) {
      return i == 0 ? -1 : (int)i;
    }
    msgvec[i].msg_len = (unsigned int)n;
    flags |= MSG_DONTWAIT;
  }
  return (int)i;
}

typedef void (*AtForkFn)(void);
static AtForkFn g_atfork_prepare[32];
static AtForkFn g_atfork_parent[32];
static AtForkFn g_atfork_child[32];
static int g_atfork_count;

int __register_atfork(void (*prepare)(void), void (*parent)(void),
                      void (*child)(void), void* dso) {
  (void)dso;
  if (g_atfork_count >= 32) {
    return ENOMEM;
  }
  g_atfork_prepare[g_atfork_count] = prepare;
  g_atfork_parent[g_atfork_count] = parent;
  g_atfork_child[g_atfork_count] = child;
  g_atfork_count++;
  return 0;
}

typedef struct ThreadDtor {
  void (*fn)(void*);
  void* arg;
  struct ThreadDtor* next;
} ThreadDtor;

static pthread_key_t g_thread_dtor_key;
static int g_thread_dtor_ready;

static void RunThreadDtors(void* value) {
  ThreadDtor* cur = (ThreadDtor*)value;
  while (cur != NULL) {
    ThreadDtor* next = cur->next;
    if (cur->fn != NULL) {
      cur->fn(cur->arg);
    }
    free(cur);
    cur = next;
  }
}

int __cxa_thread_atexit_impl(void (*fn)(void*), void* arg, void* dso) {
  (void)dso;
  if (!g_thread_dtor_ready) {
    if (pthread_key_create(&g_thread_dtor_key, RunThreadDtors) != 0) {
      return -1;
    }
    g_thread_dtor_ready = 1;
  }
  ThreadDtor* node = (ThreadDtor*)malloc(sizeof(ThreadDtor));
  if (node == NULL) {
    return -1;
  }
  node->fn = fn;
  node->arg = arg;
  node->next = (ThreadDtor*)pthread_getspecific(g_thread_dtor_key);
  return pthread_setspecific(g_thread_dtor_key, node);
}

unsigned long __getauxval(unsigned long type) { return getauxval(type); }

int __xstat(int ver, const char* path, struct stat* buf) {
  (void)ver;
  return stat(path, buf);
}

int __open64_2(const char* path, int flags) { return open(path, flags); }

int __openat64_2(int dirfd, const char* path, int flags) {
  return openat(dirfd, path, flags);
}

int __poll_chk(struct pollfd* fds, nfds_t nfds, int timeout, size_t fdslen) {
  if (nfds > 0 && fdslen < (size_t)nfds * sizeof(struct pollfd)) {
    errno = EINVAL;
    return -1;
  }
  return poll(fds, nfds, timeout);
}

int __vsprintf_chk(char* s, int flag, size_t slen, const char* format,
                   va_list ap) {
  (void)flag;
  if (s == NULL || format == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (slen == 0) {
    errno = ERANGE;
    return -1;
  }
  return vsnprintf(s, slen, format, ap);
}

void* __rawmemchr(const void* s, int c) { return rawmemchr(s, c); }

struct tm* __gmtime_r(const time_t* timep, struct tm* result) {
  return gmtime_r(timep, result);
}

locale_t __newlocale(int category_mask, const char* locale, locale_t base) {
  return newlocale(category_mask, locale, base);
}

locale_t __duplocale(locale_t locobj) { return duplocale(locobj); }

void __freelocale(locale_t locobj) { freelocale(locobj); }

locale_t __uselocale(locale_t newloc) { return uselocale(newloc); }

int __strcoll_l(const char* a, const char* b, locale_t loc) {
  return strcoll_l(a, b, loc);
}

size_t __strxfrm_l(char* dest, const char* src, size_t n, locale_t loc) {
  return strxfrm_l(dest, src, n, loc);
}

double __strtod_l(const char* nptr, char** endptr, locale_t loc) {
  return strtod_l(nptr, endptr, loc);
}

float __strtof_l(const char* nptr, char** endptr, locale_t loc) {
  return strtof_l(nptr, endptr, loc);
}

size_t __strftime_l(char* s, size_t max, const char* format, const struct tm* tm,
                    locale_t loc) {
  return strftime_l(s, max, format, tm, loc);
}

char* __nl_langinfo_l(nl_item item, locale_t loc) {
  return nl_langinfo_l(item, loc);
}

int __wcscoll_l(const wchar_t* a, const wchar_t* b, locale_t loc) {
  return wcscoll_l(a, b, loc);
}

size_t __wcsxfrm_l(wchar_t* dest, const wchar_t* src, size_t n, locale_t loc) {
  return wcsxfrm_l(dest, src, n, loc);
}

size_t __wcsftime_l(wchar_t* s, size_t max, const wchar_t* format,
                    const struct tm* tm, locale_t loc) {
  (void)loc;
  return wcsftime(s, max, format, tm);
}

wint_t __towlower_l(wint_t c, locale_t loc) { return towlower_l(c, loc); }

wint_t __towupper_l(wint_t c, locale_t loc) { return towupper_l(c, loc); }

wctype_t __wctype_l(const char* property, locale_t loc) {
  (void)loc;
  return wctype(property);
}

int __iswctype_l(wint_t c, wctype_t desc, locale_t loc) {
  (void)loc;
  return iswctype(c, desc);
}

char* strerror_l(int errnum, locale_t loc) {
  (void)loc;
  return strerror(errnum);
}

int __res_init(void) { return res_init(); }

int res_nquery(res_state statp, const char* dname, int class_, int type,
               unsigned char* answer, int anslen) {
  (void)statp;
  return res_query(dname, class_, type, answer, anslen);
}

int res_nsearch(res_state statp, const char* dname, int class_, int type,
                unsigned char* answer, int anslen) {
  (void)statp;
  return res_search(dname, class_, type, answer, anslen);
}

int __libc_dn_expand(const unsigned char* msg, const unsigned char* eomorig,
                     const unsigned char* comp_dn, char* exp_dn, int length) {
  return dn_expand(msg, eomorig, comp_dn, exp_dn, length);
}

int ns_name_uncompress(const unsigned char* msg, const unsigned char* eom,
                       const unsigned char* src, char* dst, size_t dstsiz) {
  return dn_expand(msg, eom, src, dst, (int)dstsiz);
}

int __libc_ns_makecanon(const char* src, char* dst, size_t dstsize) {
  size_t n;
  if (src == NULL || dst == NULL || dstsize == 0) {
    errno = EINVAL;
    return -1;
  }
  n = strlen(src);
  if (n + 2 > dstsize) {
    errno = EMSGSIZE;
    return -1;
  }
  memcpy(dst, src, n);
  if (n == 0 || dst[n - 1] != '.') {
    dst[n++] = '.';
  }
  dst[n] = '\0';
  return 0;
}

int __libc_ns_samename(const char* a, const char* b) {
  size_t na;
  size_t nb;
  if (a == NULL || b == NULL) {
    return 0;
  }
  na = strlen(a);
  nb = strlen(b);
  if (na > 0 && a[na - 1] == '.') {
    na--;
  }
  if (nb > 0 && b[nb - 1] == '.') {
    nb--;
  }
  if (na != nb) {
    return 0;
  }
  return strncasecmp(a, b, na) == 0;
}

int res_hnok(const char* name) {
  if (name == NULL || name[0] == '\0') {
    return 0;
  }
  for (; *name != '\0'; name++) {
    unsigned char c = (unsigned char)*name;
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_')) {
      return 0;
    }
  }
  return 1;
}

int res_dnok(const char* name) { return res_hnok(name) || (name != NULL && name[0] == '\0'); }

int __libc_res_nameinquery(const char* name, int type, int class_,
                           const unsigned char* buf, const unsigned char* eom) {
  (void)name;
  (void)type;
  (void)class_;
  (void)buf;
  (void)eom;
  return 0;
}

int __libc_res_queriesmatch(const unsigned char* buf1, const unsigned char* eom1,
                            const unsigned char* buf2,
                            const unsigned char* eom2) {
  (void)buf1;
  (void)eom1;
  (void)buf2;
  (void)eom2;
  return 0;
}

const char* inet_nsap_ntoa(int len, const unsigned char* binary, char* ascii) {
  static char buf[64];
  char* out = ascii != NULL ? ascii : buf;
  int i;
  if (binary == NULL || len <= 0) {
    out[0] = '\0';
    return out;
  }
  if (len > 20) {
    len = 20;
  }
  out[0] = '0';
  out[1] = 'x';
  for (i = 0; i < len; i++) {
    static const char hex[] = "0123456789abcdef";
    out[2 + i * 2] = hex[binary[i] >> 4];
    out[3 + i * 2] = hex[binary[i] & 0xf];
  }
  out[2 + len * 2] = '\0';
  return out;
}

__thread struct __res_state* __resp;
int __libc_single_threaded = 0;

static void EnsureResp(void) {
  if (__resp == NULL) {
    __resp = &_res;
  }
}

struct DaveccResolvContext {
  struct __res_state* resp;
};

static __thread struct DaveccResolvContext g_resolv_ctx;

void* __resolv_context_get(void) {
  EnsureResp();
  if ((_res.options & RES_INIT) == 0) {
    res_init();
  }
  g_resolv_ctx.resp = __resp;
  return &g_resolv_ctx;
}

void* __resolv_context_get_override(struct __res_state* statp) {
  EnsureResp();
  g_resolv_ctx.resp = statp != NULL ? statp : __resp;
  return &g_resolv_ctx;
}

void __resolv_context_put(void* ctx) { (void)ctx; }

void __res_iclose(res_state statp, int free_addr) {
  (void)statp;
  (void)free_addr;
  res_close();
}

const struct sockaddr* __res_get_nsaddr(void* ctx, unsigned int n) {
  struct DaveccResolvContext* c = (struct DaveccResolvContext*)ctx;
  struct __res_state* st = c != NULL && c->resp != NULL ? c->resp : &_res;
  if (n >= (unsigned int)st->nscount) {
    return NULL;
  }
  return (const struct sockaddr*)&st->nsaddr_list[n];
}

int __res_context_query(void* ctx, const char* dname, int class_, int type,
                        unsigned char* answer, int anslen) {
  (void)ctx;
  return res_query(dname, class_, type, answer, anslen);
}

int __res_context_search(void* ctx, const char* dname, int class_, int type,
                         unsigned char* answer, int anslen) {
  (void)ctx;
  return res_search(dname, class_, type, answer, anslen);
}

const char* __res_context_hostalias(void* ctx, const char* name, char* dst,
                                    size_t siz) {
  (void)ctx;
  (void)name;
  (void)dst;
  (void)siz;
  return NULL;
}

static int CopyHostent(struct hostent* src, struct hostent* ret, char* buf,
                       size_t buflen, struct hostent** result, int* h_errnop) {
  size_t need;
  size_t nlen;
  char* p;
  if (result != NULL) {
    *result = NULL;
  }
  if (src == NULL) {
    if (h_errnop != NULL) {
      *h_errnop = h_errno != 0 ? h_errno : HOST_NOT_FOUND;
    }
    return HOST_NOT_FOUND;
  }
  nlen = strlen(src->h_name) + 1;
  need = nlen + sizeof(char*) * 2 + (size_t)src->h_length + sizeof(char*);
  if (buf == NULL || buflen < need) {
    if (h_errnop != NULL) {
      *h_errnop = TRY_AGAIN;
    }
    return ERANGE;
  }
  p = buf;
  memcpy(p, src->h_name, nlen);
  ret->h_name = p;
  p += nlen;
  p = (char*)(((uintptr_t)p + sizeof(char*) - 1) & ~(sizeof(char*) - 1));
  ret->h_aliases = (char**)p;
  ret->h_aliases[0] = NULL;
  p += sizeof(char*);
  memcpy(p, src->h_addr_list[0], (size_t)src->h_length);
  ret->h_addr_list = (char**)(p + src->h_length);
  ret->h_addr_list[0] = p;
  ret->h_addr_list[1] = NULL;
  ret->h_addrtype = src->h_addrtype;
  ret->h_length = src->h_length;
  if (result != NULL) {
    *result = ret;
  }
  if (h_errnop != NULL) {
    *h_errnop = 0;
  }
  return 0;
}

int gethostbyname_r(const char* name, struct hostent* ret, char* buf,
                    size_t buflen, struct hostent** result, int* h_errnop) {
  return CopyHostent(gethostbyname(name), ret, buf, buflen, result, h_errnop);
}

int gethostbyname2_r(const char* name, int family, struct hostent* ret,
                     char* buf, size_t buflen, struct hostent** result,
                     int* h_errnop) {
  return CopyHostent(gethostbyname2(name, family), ret, buf, buflen, result,
                     h_errnop);
}

int gethostbyaddr_r(const void* addr, socklen_t len, int type,
                    struct hostent* ret, char* buf, size_t buflen,
                    struct hostent** result, int* h_errnop) {
  return CopyHostent(gethostbyaddr(addr, len, type), ret, buf, buflen, result,
                     h_errnop);
}

static int CopyProto(struct protoent* src, struct protoent* ret, char* buf,
                     size_t buflen, struct protoent** result) {
  size_t nlen;
  char* p;
  if (result != NULL) {
    *result = NULL;
  }
  if (src == NULL) {
    return ENOENT;
  }
  nlen = strlen(src->p_name) + 1;
  if (buf == NULL || buflen < nlen + sizeof(char*)) {
    return ERANGE;
  }
  p = buf;
  memcpy(p, src->p_name, nlen);
  ret->p_name = p;
  p += nlen;
  p = (char*)(((uintptr_t)p + sizeof(char*) - 1) & ~(sizeof(char*) - 1));
  ret->p_aliases = (char**)p;
  ret->p_aliases[0] = NULL;
  ret->p_proto = src->p_proto;
  if (result != NULL) {
    *result = ret;
  }
  return 0;
}

int getprotobyname_r(const char* name, struct protoent* ret, char* buf,
                     size_t buflen, struct protoent** result) {
  return CopyProto(getprotobyname(name), ret, buf, buflen, result);
}

int getprotobynumber_r(int proto, struct protoent* ret, char* buf, size_t buflen,
                       struct protoent** result) {
  return CopyProto(getprotobynumber(proto), ret, buf, buflen, result);
}

int sendmmsg(int sockfd, struct mmsghdr* msgvec, unsigned int vlen, int flags) {
  unsigned int i = 0;
  if (msgvec == NULL) {
    errno = EFAULT;
    return -1;
  }
  for (; i < vlen; i++) {
    ssize_t n = sendmsg(sockfd, &msgvec[i].msg_hdr, flags);
    if (n < 0) {
      return i == 0 ? -1 : (int)i;
    }
    msgvec[i].msg_len = (unsigned int)n;
  }
  return (int)i;
}

int close_range(unsigned int first, unsigned int last, int flags) {
  unsigned int fd;
  (void)flags;
  if (first > last) {
    errno = EINVAL;
    return -1;
  }
  if (last > 1048576u) {
    last = 1048576u;
  }
  for (fd = first; fd <= last; fd++) {
    close((int)fd);
  }
  return 0;
}

int clearenv(void) {
  if (environ != NULL) {
    environ[0] = NULL;
  }
  return 0;
}

char* get_current_dir_name(void) {
  char* buf = (char*)malloc(PATH_MAX);
  if (buf == NULL) {
    return NULL;
  }
  if (getcwd(buf, PATH_MAX) == NULL) {
    free(buf);
    return NULL;
  }
  return buf;
}

size_t malloc_usable_size(void* ptr) {
  (void)ptr;
  return 0;
}

int name_to_handle_at(int dirfd, const char* path, void* handle, int* mount_id,
                      int flags) {
  (void)dirfd;
  (void)path;
  (void)handle;
  (void)mount_id;
  (void)flags;
  errno = ENOSYS;
  return -1;
}

int parse_printf_format(const char* fmt, size_t n, int* argtypes) {
  (void)fmt;
  (void)n;
  (void)argtypes;
  return 0;
}

int sigisemptyset(const sigset_t* set) {
  int sig;
  if (set == NULL) {
    errno = EINVAL;
    return -1;
  }
  for (sig = 1; sig < 64; sig++) {
    if (sigismember(set, sig) == 1) {
      return 0;
    }
  }
  return 1;
}

int __fsetlocking(FILE* fp, int type) {
  (void)fp;
  (void)type;
  return 0;
}

char* bind_textdomain_codeset(const char* domainname, const char* codeset) {
  (void)domainname;
  return (char*)(codeset != NULL ? codeset : "UTF-8");
}

int backtrace(void** buffer, int size) {
  (void)buffer;
  (void)size;
  return 0;
}

char** backtrace_symbols(void* const* buffer, int size) {
  (void)buffer;
  (void)size;
  return NULL;
}

int _dl_find_object(void* address, void* result) {
  struct {
    unsigned long long dlfo_flags;
    void* dlfo_map_start;
    void* dlfo_map_end;
    void* dlfo_link_map;
    void* dlfo_eh_frame;
  } * out = result;
  uintptr_t addr = (uintptr_t)address;
  int64_t index;
  if (result == NULL) {
    return -1;
  }
  for (index = 0;; index++) {
    struct DaveOsDlPhdr object;
    long rc = syscall(DAVEOS_SYS_DL_ITERATE, index, &object);
    if (rc <= 0) {
      return -1;
    }
    if (addr < (uintptr_t)object.map_start ||
        addr >= (uintptr_t)object.map_end) {
      continue;
    }
    out->dlfo_flags = 0;
    out->dlfo_map_start = (void*)(uintptr_t)object.map_start;
    out->dlfo_map_end = (void*)(uintptr_t)object.map_end;
    out->dlfo_link_map = NULL;
    out->dlfo_eh_frame = NULL;
    {
      uintptr_t base = (uintptr_t)(object.load_bias != 0 ? object.load_bias
                                                         : object.map_start);
      const ElfW(Ehdr)* ehdr = (const ElfW(Ehdr)*)base;
      if (ehdr->e_ident[0] == 0x7f && ehdr->e_ident[1] == 'E') {
        const ElfW(Phdr)* phdr =
            (const ElfW(Phdr)*)(base + (uintptr_t)ehdr->e_phoff);
        ElfW(Half) i;
        for (i = 0; i < ehdr->e_phnum; i++) {
          if (phdr[i].p_type == 0x6474e550u) { /* PT_GNU_EH_FRAME */
            out->dlfo_eh_frame =
                (void*)(base + (uintptr_t)phdr[i].p_vaddr);
            break;
          }
        }
      }
    }
    return 0;
  }
}

struct random_data {
  int32_t* fptr;
  int32_t* rptr;
  int32_t* state;
  int rand_type;
  int rand_deg;
  int rand_sep;
  int32_t* end_ptr;
};

int initstate_r(unsigned int seed, char* statebuf, size_t statelen,
                struct random_data* buf) {
  if (buf == NULL || statebuf == NULL || statelen < sizeof(int32_t)) {
    errno = EINVAL;
    return -1;
  }
  buf->state = (int32_t*)statebuf;
  buf->state[0] = (int32_t)(seed == 0 ? 1 : seed);
  buf->fptr = buf->state;
  buf->rptr = buf->state;
  buf->end_ptr = buf->state;
  buf->rand_type = 0;
  buf->rand_deg = 0;
  buf->rand_sep = 0;
  return 0;
}

int random_r(struct random_data* buf, int32_t* result) {
  if (buf == NULL || buf->state == NULL || result == NULL) {
    errno = EINVAL;
    return -1;
  }
  buf->state[0] = buf->state[0] * 1103515245 + 12345;
  *result = (int32_t)((buf->state[0] / 65536) % 32768);
  return 0;
}

int pthread_attr_setinheritsched(pthread_attr_t* attr, int inheritsched) {
  if (attr == NULL) return EINVAL;
  if (inheritsched != 0 && inheritsched != 1) return EINVAL;
  return 0;
}

int pthread_attr_setschedpolicy(pthread_attr_t* attr, int policy) {
  if (attr == NULL) return EINVAL;
  if (policy != SCHED_OTHER && policy != SCHED_FIFO && policy != SCHED_RR) {
    return EINVAL;
  }
  return 0;
}

int pthread_getaffinity_np(pthread_t thread, size_t cpusetsize,
                           cpu_set_t* mask) {
  (void)thread;
  if (mask == NULL || cpusetsize == 0) return EINVAL;
  if (sched_getaffinity(0, cpusetsize, mask) != 0) {
    return errno;
  }
  return 0;
}

int pthread_mutexattr_setprotocol(pthread_mutexattr_t* attr, int protocol) {
  if (attr == NULL) return EINVAL;
  if (protocol != 0 && protocol != 1 && protocol != 2) return EINVAL;
  return 0;
}

int pthread_rwlockattr_init(pthread_rwlockattr_t* attr) {
  if (attr == NULL) return EINVAL;
  attr->dummy = 0;
  return 0;
}

int pthread_rwlockattr_destroy(pthread_rwlockattr_t* attr) {
  if (attr == NULL) return EINVAL;
  return 0;
}

int pthread_rwlockattr_setkind_np(pthread_rwlockattr_t* attr, int pref) {
  if (attr == NULL) return EINVAL;
  attr->dummy = pref;
  return 0;
}

int dladdr1(const void* address, Dl_info* info, void** extra, int flags) {
  (void)extra;
  (void)flags;
  return dladdr(address, info);
}

typedef struct {
  struct _ftsent* fts_cur;
  struct _ftsent* fts_child;
  struct _ftsent** fts_array;
  int fts_dev;
  char* fts_path;
  int fts_rfd;
  int fts_pathlen;
  int fts_nitems;
  int (*fts_compar)(const void*, const void*);
  int fts_options;
} FTS;

typedef struct _ftsent {
  struct _ftsent* fts_cycle;
  struct _ftsent* fts_parent;
  struct _ftsent* fts_link;
  long fts_number;
  void* fts_pointer;
  char* fts_accpath;
  char* fts_path;
  int fts_errno;
  int fts_symfd;
  unsigned short fts_pathlen;
  unsigned short fts_namelen;
  unsigned long fts_ino;
  unsigned long fts_dev;
  unsigned long fts_nlink;
  short fts_level;
  unsigned short fts_info;
  unsigned short fts_flags;
  unsigned short fts_instr;
  struct stat* fts_statp;
  char fts_name[256];
} FTSENT;

#define FTS_ROOTPARENTLEVEL -1
#define FTS_D 1
#define FTS_F 8
#define FTS_NS 10
#define FTS_DP 6
#define FTS_SLNONE 13

FTS* fts_open(char* const* path_argv, int options,
              int (*compar)(const FTSENT**, const FTSENT**)) {
  FTS* fts;
  (void)options;
  (void)compar;
  if (path_argv == NULL || path_argv[0] == NULL) {
    errno = EINVAL;
    return NULL;
  }
  fts = (FTS*)calloc(1, sizeof(*fts));
  if (fts == NULL) {
    return NULL;
  }
  fts->fts_path = strdup(path_argv[0]);
  fts->fts_options = options;
  fts->fts_rfd = -1;
  return fts;
}

FTSENT* fts_read(FTS* fts) {
  FTSENT* ent;
  struct stat st;
  if (fts == NULL) {
    errno = EINVAL;
    return NULL;
  }
  if (fts->fts_cur != NULL) {
    return NULL;
  }
  ent = (FTSENT*)calloc(1, sizeof(*ent));
  if (ent == NULL) {
    return NULL;
  }
  ent->fts_path = fts->fts_path;
  ent->fts_accpath = fts->fts_path;
  strncpy(ent->fts_name, fts->fts_path, sizeof(ent->fts_name) - 1);
  ent->fts_namelen = (unsigned short)strlen(ent->fts_name);
  ent->fts_pathlen = ent->fts_namelen;
  ent->fts_level = 0;
  if (stat(fts->fts_path, &st) != 0) {
    ent->fts_info = FTS_NS;
    ent->fts_errno = errno;
  } else if (S_ISDIR(st.st_mode)) {
    ent->fts_info = FTS_D;
  } else {
    ent->fts_info = FTS_F;
  }
  fts->fts_cur = (struct _ftsent*)ent;
  return ent;
}

int fts_set(FTS* fts, FTSENT* f, int instr) {
  (void)fts;
  if (f == NULL) {
    errno = EINVAL;
    return -1;
  }
  f->fts_instr = (unsigned short)instr;
  return 0;
}

int fts_close(FTS* fts) {
  if (fts == NULL) {
    errno = EINVAL;
    return -1;
  }
  free(fts->fts_cur);
  free(fts->fts_path);
  free(fts);
  return 0;
}
