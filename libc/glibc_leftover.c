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

extern int* __davecc_errno_location(void);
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
