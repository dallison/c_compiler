#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <dirent.h>
#include <sched.h>
#include <sys/resource.h>
#include <signal.h>
#include <sys/auxv.h>
#include <link.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <sys/poll.h>
#include <sys/select.h>
#include <unistd.h>

#if !defined(__DAVECC_NATIVE_LINUX__) && !defined(__DAVECC_NATIVE_DARWIN__)

#include <arpa/inet.h>
#include <netinet/in.h>
#include <syscall.h>
#if defined(__DAVECC_DAVEOS__)
#include <davecc_daveos_syscalls.h>
#include <vdso_daveos.h>
#endif

static int Fail(long result) {
  if (result >= 0) return (int)result;
  errno = (int)-result;
  return -1;
}

static long FailLong(long result) {
  if (result >= 0) return result;
  errno = (int)-result;
  return -1;
}

int shm_open(const char* name, int oflag, ...) {
  va_list ap;
  va_start(ap, oflag);
  int mode = 0;
  if ((oflag & O_CREAT) != 0) mode = va_arg(ap, int);
  va_end(ap);
  return Fail(syscall(SYS_SHM_OPEN, name, oflag, mode));
}

int shm_unlink(const char* name) {
  return Fail(syscall(SYS_SHM_UNLINK, name));
}

int ftruncate(int fd, off_t length) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_FTRUNCATE, fd, (long)length));
#else
  int64_t wide = (int64_t)length;
  return Fail(syscall(SYS_FTRUNCATE, fd, &wide));
#endif
}

int socket(int domain, int type, int protocol) {
  return Fail(syscall(SYS_SOCKET, domain, type, protocol));
}

int socketpair(int domain, int type, int protocol, int sv[2]) {
  return Fail(syscall(SYS_SOCKETPAIR, domain, type, protocol, sv));
}

int bind(int sockfd, const struct sockaddr* addr, socklen_t addrlen) {
  return Fail(syscall(SYS_BIND, sockfd, addr, addrlen));
}

int listen(int sockfd, int backlog) {
  return Fail(syscall(SYS_LISTEN, sockfd, backlog));
}

int accept(int sockfd, struct sockaddr* addr, socklen_t* addrlen) {
  return Fail(syscall(SYS_ACCEPT, sockfd, addr, addrlen));
}

int connect(int sockfd, const struct sockaddr* addr, socklen_t addrlen) {
  return Fail(syscall(SYS_CONNECT, sockfd, addr, addrlen));
}

ssize_t send(int sockfd, const void* buf, size_t len, int flags) {
#if defined(__DAVECC_DAVEOS__)
  return (ssize_t)FailLong(
      syscall(SYS_SEND, sockfd, buf, len, flags, 0, 0));
#else
  return (ssize_t)FailLong(syscall(SYS_SEND, sockfd, buf, len, flags));
#endif
}

ssize_t recv(int sockfd, void* buf, size_t len, int flags) {
#if defined(__DAVECC_DAVEOS__)
  return (ssize_t)FailLong(
      syscall(SYS_RECV, sockfd, buf, len, flags, 0, 0));
#else
  return (ssize_t)FailLong(syscall(SYS_RECV, sockfd, buf, len, flags));
#endif
}

ssize_t sendmsg(int sockfd, const struct msghdr* msg, int flags) {
  return (ssize_t)FailLong(syscall(SYS_SENDMSG, sockfd, msg, flags));
}

ssize_t recvmsg(int sockfd, struct msghdr* msg, int flags) {
  return (ssize_t)FailLong(syscall(SYS_RECVMSG, sockfd, msg, flags));
}

ssize_t readv(int fd, const struct iovec* iov, int iovcnt) {
#if defined(__DAVECC_DAVEOS__) || defined(__DAVECC_NATIVE_LINUX__)
  return (ssize_t)FailLong(syscall(SYS_readv, fd, iov, iovcnt));
#else
  /* Freestanding guests have no readv SVC — gather with read(2). */
  ssize_t total = 0;
  if (iovcnt < 0) {
    errno = EINVAL;
    return -1;
  }
  for (int i = 0; i < iovcnt; i++) {
    if (iov[i].iov_len == 0) {
      continue;
    }
    ssize_t n = read(fd, iov[i].iov_base, iov[i].iov_len);
    if (n < 0) {
      return total > 0 ? total : -1;
    }
    total += n;
    if ((size_t)n < iov[i].iov_len) {
      break;
    }
  }
  return total;
#endif
}

ssize_t writev(int fd, const struct iovec* iov, int iovcnt) {
#if defined(__DAVECC_DAVEOS__) || defined(__DAVECC_NATIVE_LINUX__)
  return (ssize_t)FailLong(syscall(SYS_writev, fd, iov, iovcnt));
#else
  ssize_t total = 0;
  if (iovcnt < 0) {
    errno = EINVAL;
    return -1;
  }
  for (int i = 0; i < iovcnt; i++) {
    if (iov[i].iov_len == 0) {
      continue;
    }
    ssize_t n = write(fd, iov[i].iov_base, iov[i].iov_len);
    if (n < 0) {
      return total > 0 ? total : -1;
    }
    total += n;
    if ((size_t)n < iov[i].iov_len) {
      break;
    }
  }
  return total;
#endif
}

int shutdown(int sockfd, int how) {
  return Fail(syscall(SYS_SHUTDOWN, sockfd, how));
}

struct __davecc_sockopt {
  int32_t fd;
  int32_t level;
  int32_t name;
  int32_t pad;
  uint64_t value;
  uint64_t length;
};

int setsockopt(int sockfd, int level, int optname, const void* optval,
               socklen_t optlen) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_SETSOCKOPT, sockfd, level, optname, optval,
                      (long)optlen));
#else
  struct __davecc_sockopt args;
  args.fd = sockfd;
  args.level = level;
  args.name = optname;
  args.pad = 0;
  args.value = (uint64_t)(uintptr_t)optval;
  args.length = optlen;
  return Fail(syscall(SYS_SETSOCKOPT, &args));
#endif
}

int getsockopt(int sockfd, int level, int optname, void* optval,
               socklen_t* optlen) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_GETSOCKOPT, sockfd, level, optname, optval, optlen));
#else
  struct __davecc_sockopt args;
  args.fd = sockfd;
  args.level = level;
  args.name = optname;
  args.pad = 0;
  args.value = (uint64_t)(uintptr_t)optval;
  args.length = (uint64_t)(uintptr_t)optlen;
  return Fail(syscall(SYS_GETSOCKOPT, &args));
#endif
}

int getsockname(int sockfd, struct sockaddr* addr, socklen_t* addrlen) {
  return Fail(syscall(SYS_GETSOCKNAME, sockfd, addr, addrlen));
}

int getpeername(int sockfd, struct sockaddr* addr, socklen_t* addrlen) {
  return Fail(syscall(SYS_GETPEERNAME, sockfd, addr, addrlen));
}

int pipe(int* fildes) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_PIPE, fildes, 0));
#else
  return Fail(syscall(SYS_PIPE, fildes));
#endif
}

int pipe2(int* fildes, int flags) {
  if (pipe(fildes) != 0) return -1;
  if ((flags & O_NONBLOCK) != 0) {
    if (fcntl(fildes[0], F_SETFL, O_NONBLOCK) != 0 ||
        fcntl(fildes[1], F_SETFL, O_NONBLOCK) != 0) {
      int saved = errno;
      close(fildes[0]);
      close(fildes[1]);
      errno = saved;
      return -1;
    }
  }
  if ((flags & O_CLOEXEC) != 0) {
    if (fcntl(fildes[0], F_SETFD, FD_CLOEXEC) != 0 ||
        fcntl(fildes[1], F_SETFD, FD_CLOEXEC) != 0) {
      int saved = errno;
      close(fildes[0]);
      close(fildes[1]);
      errno = saved;
      return -1;
    }
  }
  return 0;
}

int fcntl(int fd, int cmd, ...) {
  long arg = 0;
#ifndef F_GET_SEALS
#define F_GET_SEALS 1034
#endif
  if (cmd != F_GETFL && cmd != F_GETFD && cmd != F_GETPIPE_SZ &&
      cmd != F_GET_SEALS) {
    va_list ap;
    va_start(ap, cmd);
    if (cmd == F_GETLK || cmd == F_SETLK || cmd == F_SETLKW ||
        cmd == F_OFD_GETLK || cmd == F_OFD_SETLK || cmd == F_OFD_SETLKW) {
      arg = (long)(uintptr_t)va_arg(ap, void*);
    } else {
      arg = va_arg(ap, int);
    }
    va_end(ap);
  }
  return Fail(syscall(SYS_FCNTL, fd, cmd, arg));
}

pid_t getpid(void) { return (pid_t)syscall(SYS_GETPID); }

int gethostname(char* name, size_t size) {
  return Fail(syscall(SYS_GETHOSTNAME, name, size));
}

int unlink(const char* path) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_UNLINK, AT_FDCWD, path, 0));
#else
  return Fail(syscall(SYS_UNLINK, path));
#endif
}

int dup(int oldfd) { return Fail(syscall(SYS_DUP, oldfd)); }

int dup2(int oldfd, int newfd) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_DUP2, oldfd, newfd, 0));
#else
  return Fail(syscall(SYS_DUP2, oldfd, newfd));
#endif
}

mode_t umask(mode_t mask) {
#if defined(__DAVECC_DAVEOS__)
  /* The kernel applies this mask to open and mkdir. The call returns the
   * previous mask and does not fail. */
  return (mode_t)syscall(SYS_umask, (unsigned)(mask & 0777));
#else
  static mode_t current = 022;
  mode_t previous = current;
  current = mask & 0777;
  return previous;
#endif
}

#if !defined(__DAVECC_DAVEOS__)
void* dlopen(const char* path, int mode) {
  (void)path;
  (void)mode;
  errno = ENOSYS;
  return NULL;
}

void* dlsym(void* handle, const char* symbol) {
  (void)handle;
  (void)symbol;
  errno = ENOSYS;
  return NULL;
}

int dlclose(void* handle) {
  (void)handle;
  return 0;
}

char* dlerror(void) { return (char*)"dynamic loading is not available"; }
#endif

#if defined(__DAVECC_DAVEOS__)
struct IfNode {
  struct ifaddrs ifa;
  struct IfNode* next;
  char name[IF_NAMESIZE];
  struct sockaddr_storage addr;
  struct sockaddr_storage mask;
};

static int IfList(struct daveos_iflist* info, int max) {
  long n = syscall(DAVEOS_SYS_NETIF, DAVEOS_NETIF_LIST, info, max);
  if (n < 0) {
    errno = (int)-n;
    return -1;
  }
  return (int)n;
}

static void MaskFromPrefix(unsigned char* out, unsigned prefix) {
  unsigned i;
  memset(out, 0, 16);
  if (prefix > 128) prefix = 128;
  for (i = 0; i < prefix / 8; i++) out[i] = 0xff;
  if ((prefix % 8) != 0 && prefix < 128) {
    out[prefix / 8] = (unsigned char)(0xffu << (8 - (prefix % 8)));
  }
}
#endif

int getifaddrs(struct ifaddrs** list) {
  if (list != NULL) *list = NULL;
#if !defined(__DAVECC_DAVEOS__)
  errno = ENOSYS;
  return -1;
#else
  struct daveos_iflist info[32];
  struct IfNode* head = NULL;
  struct IfNode* tail = NULL;
  int n;
  int i;
  if (list == NULL) {
    errno = EINVAL;
    return -1;
  }
  n = IfList(info, 32);
  if (n < 0) return -1;
  for (i = 0; i < n && i < 32; i++) {
    int fam;
    for (fam = 0; fam < 2; fam++) {
      struct IfNode* node;
      struct sockaddr_in* v4;
      struct sockaddr_in6* v6;
      int v6ok = info[i].v6_on != 0;
      int v4ok = info[i].addr != 0 || info[i].netmask != 0;
      if (fam == 0 && !v4ok) continue;
      if (fam == 1 && !v6ok) continue;
      node = (struct IfNode*)malloc(sizeof(*node));
      if (node == NULL) {
        freeifaddrs(head != NULL ? &head->ifa : NULL);
        errno = ENOMEM;
        return -1;
      }
      memset(node, 0, sizeof(*node));
      memcpy(node->name, info[i].name, sizeof(node->name));
      node->name[sizeof(node->name) - 1] = '\0';
      node->ifa.ifa_name = node->name;
      node->ifa.ifa_flags = info[i].flags;
      if (fam == 0) {
        v4 = (struct sockaddr_in*)&node->addr;
        v4->sin_family = AF_INET;
        v4->sin_addr.s_addr = htonl(info[i].addr);
        node->ifa.ifa_addr = (struct sockaddr*)v4;
        v4 = (struct sockaddr_in*)&node->mask;
        v4->sin_family = AF_INET;
        v4->sin_addr.s_addr = htonl(info[i].netmask);
        node->ifa.ifa_netmask = (struct sockaddr*)v4;
      } else {
        unsigned char mask[16];
        v6 = (struct sockaddr_in6*)&node->addr;
        v6->sin6_family = AF_INET6;
        memcpy(v6->sin6_addr.s6_addr, info[i].addr6, 16);
        node->ifa.ifa_addr = (struct sockaddr*)v6;
        MaskFromPrefix(mask, info[i].prefix6);
        v6 = (struct sockaddr_in6*)&node->mask;
        v6->sin6_family = AF_INET6;
        memcpy(v6->sin6_addr.s6_addr, mask, 16);
        node->ifa.ifa_netmask = (struct sockaddr*)v6;
      }
      if (tail != NULL) tail->ifa.ifa_next = &node->ifa;
      else head = node;
      tail = node;
      node->next = NULL;
    }
  }
  *list = head != NULL ? &head->ifa : NULL;
  return 0;
#endif
}

void freeifaddrs(struct ifaddrs* list) {
  while (list != NULL) {
#if defined(__DAVECC_DAVEOS__)
    struct IfNode* node = (struct IfNode*)list;
    struct ifaddrs* next = list->ifa_next;
    free(node);
    list = next;
#else
    (void)list;
    return;
#endif
  }
}

unsigned int if_nametoindex(const char* name) {
#if !defined(__DAVECC_DAVEOS__)
  (void)name;
  return 0;
#else
  struct daveos_iflist info[32];
  int n;
  int i;
  if (name == NULL || name[0] == '\0') {
    errno = EINVAL;
    return 0;
  }
  n = IfList(info, 32);
  if (n < 0) return 0;
  for (i = 0; i < n && i < 32; i++) {
    if (strcmp(info[i].name, name) == 0) return (unsigned)info[i].index;
  }
  errno = ENODEV;
  return 0;
#endif
}

char* if_indextoname(unsigned int index, char* name) {
#if !defined(__DAVECC_DAVEOS__)
  (void)index;
  (void)name;
  return NULL;
#else
  struct daveos_iflist info[32];
  int n;
  int i;
  if (name == NULL || index == 0) {
    errno = EINVAL;
    return NULL;
  }
  n = IfList(info, 32);
  if (n < 0) return NULL;
  for (i = 0; i < n && i < 32; i++) {
    if ((unsigned)info[i].index == index) {
      memcpy(name, info[i].name, IF_NAMESIZE);
      name[IF_NAMESIZE - 1] = '\0';
      return name;
    }
  }
  errno = ENXIO;
  return NULL;
#endif
}

#if defined(__DAVECC_DAVEOS__)
/* Pass the kernel errno through. |inval_errno| replaces anything except
 * EFAULT, so TIOCSCTTY can stay EPERM while a bad pointer stays EFAULT. */
static int IoctlResult(long rc, int inval_errno) {
  if (rc >= 0) return 0;
  int err = (int)-rc;
  if (inval_errno != 0 && err != EFAULT) {
    errno = inval_errno;
  } else {
    errno = err;
  }
  return -1;
}
#endif

int ioctl(int fd, unsigned long request, ...) {
  if (request == FIONBIO || request == FIONREAD) {
    /* Kernel: FIONBIO sets O_NONBLOCK on the open file; FIONREAD writes the
     * bytes readable now (pipe buffer or regular file remainder). */
    va_list ap;
    va_start(ap, request);
    void* value = va_arg(ap, void*);
    va_end(ap);
    if (value == NULL) {
      errno = EFAULT;
      return -1;
    }
#if defined(__DAVECC_DAVEOS__) || defined(__DAVECC_NATIVE_LINUX__)
    long rc = syscall(SYS_ioctl, fd, (long)request, value);
    if (rc < 0) {
#if defined(__DAVECC_DAVEOS__)
      return IoctlResult(rc, 0);
#else
      errno = ENOTTY;
      return -1;
#endif
    }
    return 0;
#else
    (void)fd;
    (void)value;
    errno = ENOTTY;
    return -1;
#endif
  }
  if (request == TIOCGWINSZ) {
    va_list ap;
    va_start(ap, request);
    struct winsize* window = va_arg(ap, struct winsize*);
    va_end(ap);
    if (window == NULL) {
      errno = EFAULT;
      return -1;
    }
#if defined(__DAVECC_DAVEOS__)
    long rc = syscall(SYS_ioctl, fd, (long)TIOCGWINSZ, window);
    if (rc < 0) {
      return IoctlResult(rc, 0);
    }
#else
    (void)fd;
    window->ws_row = 24;
    window->ws_col = 80;
    window->ws_xpixel = 0;
    window->ws_ypixel = 0;
#endif
    return 0;
  }
#if defined(__DAVECC_DAVEOS__)
  if (request == TIOCSWINSZ) {
    va_list ap;
    va_start(ap, request);
    struct winsize* window = va_arg(ap, struct winsize*);
    va_end(ap);
    if (window == NULL) {
      errno = EFAULT;
      return -1;
    }
    long rc = syscall(SYS_ioctl, fd, (long)TIOCSWINSZ, window);
    if (rc < 0) {
      return IoctlResult(rc, 0);
    }
    return 0;
  }
  if (request == TIOCSCTTY) {
    long rc = syscall(SYS_ioctl, fd, (long)TIOCSCTTY, 0);
    if (rc < 0) {
      return IoctlResult(rc, EPERM);
    }
    return 0;
  }
  if (request == TIOCGPGRP) {
    va_list ap;
    va_start(ap, request);
    pid_t* pg = va_arg(ap, pid_t*);
    va_end(ap);
    if (pg == NULL) {
      errno = EFAULT;
      return -1;
    }
    long rc = syscall(SYS_ioctl, fd, (long)TIOCGPGRP, pg);
    if (rc < 0) {
      return IoctlResult(rc, 0);
    }
    return 0;
  }
  if (request == TIOCSPGRP) {
    va_list ap;
    va_start(ap, request);
    pid_t* pg = va_arg(ap, pid_t*);
    va_end(ap);
    if (pg == NULL) {
      errno = EFAULT;
      return -1;
    }
    long rc = syscall(SYS_ioctl, fd, (long)TIOCSPGRP, pg);
    if (rc < 0) {
      return IoctlResult(rc, EPERM);
    }
    return 0;
  }
  /* Any other request belongs to the device (the framebuffer, a driver's
   * own commands). The kernel answers it or says ENOTTY. */
  va_list ap;
  va_start(ap, request);
  void* arg = va_arg(ap, void*);
  va_end(ap);
  long rc = syscall(SYS_ioctl, fd, (long)request, arg);
  return IoctlResult(rc, 0);
#else
  (void)fd;
#endif
  errno = ENOTTY;
  return -1;
}

static uint16_t Swap16(uint16_t value) {
  return (uint16_t)((value << 8) | (value >> 8));
}

static uint32_t Swap32(uint32_t value) {
  return (value << 24) | ((value << 8) & 0x00ff0000u) |
         ((value >> 8) & 0x0000ff00u) | (value >> 24);
}

uint16_t htons(uint16_t value) { return Swap16(value); }
uint16_t ntohs(uint16_t value) { return Swap16(value); }
uint32_t htonl(uint32_t value) { return Swap32(value); }
uint32_t ntohl(uint32_t value) { return Swap32(value); }

static int ParseV4(const char* text, unsigned char* out) {
  unsigned parts[4];
  const char* cursor = text;
  for (int i = 0; i < 4; i++) {
    if (*cursor < '0' || *cursor > '9') return 0;
    unsigned value = 0;
    int digits = 0;
    while (*cursor >= '0' && *cursor <= '9') {
      value = value * 10u + (unsigned)(*cursor - '0');
      if (value > 255) return 0;
      cursor++;
      digits++;
      if (digits > 3) return 0;
    }
    if (digits == 0) return 0;
    parts[i] = value;
    if (i < 3) {
      if (*cursor != '.') return 0;
      cursor++;
    }
  }
  if (*cursor != '\0') return 0;
  out[0] = (unsigned char)parts[0];
  out[1] = (unsigned char)parts[1];
  out[2] = (unsigned char)parts[2];
  out[3] = (unsigned char)parts[3];
  return 1;
}

static int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int ParseV6(const char* text, unsigned char* out) {
  unsigned char buf[16];
  int zeros = -1;
  int filled = 0;
  const char* p = text;
  memset(buf, 0, sizeof(buf));
  if (*p == ':') {
    if (p[1] != ':') return 0;
    p += 2;
    zeros = 0;
    if (*p == '\0') {
      memset(out, 0, 16);
      return 1;
    }
  }
  while (*p != '\0') {
    if (*p == ':' || filled > 14) return 0;
    const char* mark = p;
    int dotted = 0;
    while (*mark != '\0' && *mark != ':') {
      if (*mark == '.') dotted = 1;
      mark++;
    }
    if (dotted) {
      char v4text[16];
      int n = (int)(mark - p);
      unsigned char v4[4];
      if (n <= 0 || n >= (int)sizeof(v4text)) return 0;
      memcpy(v4text, p, (size_t)n);
      v4text[n] = '\0';
      if (ParseV4(v4text, v4) != 1 || filled > 12) return 0;
      memcpy(buf + filled, v4, 4);
      filled += 4;
      p = mark;
    } else {
      unsigned value = 0;
      int digits = 0;
      for (;;) {
        int d = HexValue(*p);
        if (d < 0) break;
        if (digits == 4) return 0;
        value = (value << 4) | (unsigned)d;
        p++;
        digits++;
      }
      if (digits == 0 || (*p != '\0' && *p != ':')) return 0;
      buf[filled++] = (unsigned char)(value >> 8);
      buf[filled++] = (unsigned char)value;
    }
    if (*p == '\0') break;
    if (*p != ':') return 0;
    p++;
    if (*p == ':') {
      if (zeros >= 0) return 0;
      zeros = filled;
      p++;
      if (*p == '\0') break;
    }
  }
  if (zeros >= 0) {
    int tail = filled - zeros;
    int pad = 16 - filled;
    if (pad <= 0 || tail < 0) return 0;
    memmove(buf + zeros + pad, buf + zeros, (size_t)tail);
    memset(buf + zeros, 0, (size_t)pad);
    filled = 16;
  }
  if (filled != 16) return 0;
  memcpy(out, buf, 16);
  return 1;
}

static int FormatV4(const unsigned char* in, char* text) {
  int n = 0;
  for (int i = 0; i < 4; i++) {
    unsigned value = in[i];
    char digits[3];
    int count = 0;
    do {
      digits[count++] = (char)('0' + value % 10);
      value /= 10;
    } while (value != 0);
    while (count > 0) text[n++] = digits[--count];
    if (i < 3) text[n++] = '.';
  }
  text[n] = '\0';
  return n;
}

static int FormatV6(const unsigned char* in, char* text) {
  int mapped = 1;
  int i;
  for (i = 0; i < 10; i++) {
    if (in[i] != 0) mapped = 0;
  }
  if (mapped && in[10] == 0xff && in[11] == 0xff) {
    char tail[16];
    int n;
    FormatV4(in + 12, tail);
    text[0] = ':';
    text[1] = ':';
    text[2] = 'f';
    text[3] = 'f';
    text[4] = 'f';
    text[5] = 'f';
    text[6] = ':';
    n = 7;
    for (i = 0; tail[i] != '\0'; i++) text[n++] = tail[i];
    text[n] = '\0';
    return n;
  }
  int best_start = -1;
  int best_len = 0;
  int run = -1;
  for (i = 0; i < 8; i++) {
    int zero = in[i * 2] == 0 && in[i * 2 + 1] == 0;
    if (zero) {
      if (run < 0) run = i;
    } else if (run >= 0) {
      int len = i - run;
      if (len > best_len) {
        best_len = len;
        best_start = run;
      }
      run = -1;
    }
  }
  if (run >= 0 && 8 - run > best_len) {
    best_len = 8 - run;
    best_start = run;
  }
  if (best_len < 2) best_start = -1;
  int n = 0;
  i = 0;
  while (i < 8) {
    unsigned value;
    char digits[4];
    int count;
    if (i == best_start) {
      if (n == 0 || text[n - 1] != ':') text[n++] = ':';
      text[n++] = ':';
      i += best_len;
      continue;
    }
    if (n > 0 && text[n - 1] != ':') text[n++] = ':';
    value = ((unsigned)in[i * 2] << 8) | in[i * 2 + 1];
    count = 0;
    do {
      unsigned d = value & 0xfu;
      digits[count++] = (char)(d < 10 ? '0' + d : 'a' + (d - 10));
      value >>= 4;
    } while (value != 0);
    while (count > 0) text[n++] = digits[--count];
    i++;
  }
  text[n] = '\0';
  return n;
}

int inet_pton(int family, const char* text, void* destination) {
  if (text == NULL || destination == NULL ||
      (family != AF_INET && family != AF_INET6)) {
    errno = EAFNOSUPPORT;
    return -1;
  }
  if (family == AF_INET6) return ParseV6(text, destination);
  return ParseV4(text, destination);
}

const char* inet_ntop(int family, const void* source, char* destination,
                      unsigned int size) {
  char text[INET6_ADDRSTRLEN];
  int n;
  if (source == NULL || destination == NULL ||
      (family != AF_INET && family != AF_INET6)) {
    errno = EAFNOSUPPORT;
    return NULL;
  }
  if (family == AF_INET6) n = FormatV6(source, text);
  else n = FormatV4(source, text);
  if ((unsigned)n + 1 > size) {
    errno = ENOSPC;
    return NULL;
  }
  memcpy(destination, text, (size_t)n + 1);
  return destination;
}

int inet_ptoa(const char* presentation, uint32_t* addr) {
  if (presentation == NULL || addr == NULL) {
    errno = EINVAL;
    return -1;
  }
  unsigned char octets[4];
  int ok = inet_pton(AF_INET, presentation, octets);
  if (ok != 1) {
    return ok;
  }
  *addr = ((uint32_t)octets[0] << 24) | ((uint32_t)octets[1] << 16) |
          ((uint32_t)octets[2] << 8) | (uint32_t)octets[3];
  return 1;
}

const char* inet_atop(uint32_t addr, char* destination, unsigned int size) {
  if (destination == NULL) {
    errno = EINVAL;
    return NULL;
  }
  unsigned char octets[4];
  octets[0] = (unsigned char)(addr >> 24);
  octets[1] = (unsigned char)(addr >> 16);
  octets[2] = (unsigned char)(addr >> 8);
  octets[3] = (unsigned char)addr;
  return inet_ntop(AF_INET, octets, destination, size);
}

ssize_t sendto(int sockfd, const void* buf, size_t len, int flags,
               const struct sockaddr* dest, socklen_t destlen) {
  if (dest == 0 || destlen == 0) {
    return send(sockfd, buf, len, flags);
  }
  struct iovec iov;
  iov.iov_base = (void*)buf;
  iov.iov_len = len;
  struct msghdr msg;
  memset(&msg, 0, sizeof(msg));
  msg.msg_name = (void*)dest;
  msg.msg_namelen = destlen;
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  return sendmsg(sockfd, &msg, flags);
}

ssize_t recvfrom(int sockfd, void* buf, size_t len, int flags,
                 struct sockaddr* src, socklen_t* srclen) {
  if (src == 0 || srclen == 0) {
    return recv(sockfd, buf, len, flags);
  }
  struct iovec iov;
  iov.iov_base = buf;
  iov.iov_len = len;
  struct msghdr msg;
  memset(&msg, 0, sizeof(msg));
  msg.msg_name = src;
  msg.msg_namelen = *srclen;
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  ssize_t n = recvmsg(sockfd, &msg, flags);
  if (n >= 0) {
    *srclen = msg.msg_namelen;
  }
  return n;
}

#if !defined(__DAVECC_DAVEOS__)
int kill(pid_t pid, int signal_number) {
  if (signal_number != 0) {
    errno = ENOSYS;
    return -1;
  }
  if (pid == getpid()) return 0;
  errno = ESRCH;
  return -1;
}
#endif

#if !defined(__DAVECC_DAVEOS__)
int clone(int (*function)(void*), void* child_stack, int flags, void* argument,
          ...) {
  (void)function;
  (void)child_stack;
  (void)flags;
  (void)argument;
  errno = ENOSYS;
  return -1;
}
#endif

struct hostent* gethostbyname(const char* name) {
  /* Minimal resolver for DaveOS / freestanding: localhost + dotted IPv4. */
  static char hostname[256];
  static char* aliases[1];
  static char addr_buf[4];
  static char* addr_list[2];
  static struct hostent he;
  in_addr_t addr;

  if (name == NULL || name[0] == '\0') {
    return NULL;
  }
  if (strcmp(name, "localhost") == 0) {
    addr = htonl(INADDR_LOOPBACK);
  } else if (inet_pton(AF_INET, name, &addr) != 1) {
    return NULL;
  }

  size_t nlen = strlen(name);
  if (nlen >= sizeof(hostname)) {
    return NULL;
  }
  memcpy(hostname, name, nlen + 1);
  memcpy(addr_buf, &addr, 4);
  aliases[0] = NULL;
  addr_list[0] = addr_buf;
  addr_list[1] = NULL;
  he.h_name = hostname;
  he.h_aliases = aliases;
  he.h_addrtype = AF_INET;
  he.h_length = 4;
  he.h_addr_list = addr_list;
  return &he;
}

struct hostent* gethostbyaddr(const void* addr, socklen_t len, int type) {
  static char hostname[256];
  static char* aliases[1];
  static char addr_buf[4];
  static char* addr_list[2];
  static struct hostent he;

  if (addr == NULL || type != AF_INET || len != 4) {
    return NULL;
  }
  memcpy(addr_buf, addr, 4);
  in_addr_t ip;
  memcpy(&ip, addr, 4);
  if (ip == htonl(INADDR_LOOPBACK)) {
    strcpy(hostname, "localhost");
  } else if (inet_ntop(AF_INET, addr, hostname, sizeof(hostname)) == NULL) {
    return NULL;
  }
  aliases[0] = NULL;
  addr_list[0] = addr_buf;
  addr_list[1] = NULL;
  he.h_name = hostname;
  he.h_aliases = aliases;
  he.h_addrtype = AF_INET;
  he.h_length = 4;
  he.h_addr_list = addr_list;
  return &he;
}

enum { kGuestDirNameMax = 1024 };

struct DaveccDir {
  int handle;
  struct dirent entry;
};

typedef struct {
  uint32_t type;
  uint32_t reserved;
  char name[kGuestDirNameMax];
} GuestDirEntry;

DIR* opendir(const char* name) {
  long handle = syscall(SYS_FS_OPEN_DIRECTORY, name);
  if (handle < 0) {
    errno = (int)-handle;
    return NULL;
  }
  DIR* directory = (DIR*)malloc(sizeof(*directory));
  if (directory == NULL) {
    syscall(SYS_FS_CLOSE_DIRECTORY, handle);
    errno = ENOMEM;
    return NULL;
  }
  directory->handle = (int)handle;
  directory->entry.d_ino = 0;
  directory->entry.d_name[0] = '\0';
  return directory;
}

struct dirent* readdir(DIR* directory) {
  if (directory == NULL) {
    errno = EBADF;
    return NULL;
  }
  GuestDirEntry entry;
  long result =
      syscall(SYS_FS_READ_DIRECTORY, directory->handle, &entry);
  if (result <= 0) {
    if (result < 0) errno = (int)-result;
    return NULL;
  }
  size_t length = 0;
  while (length < sizeof(entry.name) && entry.name[length] != '\0') {
    length++;
  }
  if (length > NAME_MAX) length = NAME_MAX;
  memcpy(directory->entry.d_name, entry.name, length);
  directory->entry.d_name[length] = '\0';
  directory->entry.d_ino = 0;
  return &directory->entry;
}

int closedir(DIR* directory) {
  if (directory == NULL) {
    errno = EBADF;
    return -1;
  }
  long result = syscall(SYS_FS_CLOSE_DIRECTORY, directory->handle);
  free(directory);
  return Fail(result);
}

int dirfd(DIR* directory) {
  if (directory == NULL) {
    errno = EBADF;
    return -1;
  }
  return directory->handle;
}

ssize_t readlink(const char* path, char* buffer, size_t size) {
  if (path == NULL || buffer == NULL) {
    errno = EINVAL;
    return -1;
  }
  #if defined(__DAVECC_DAVEOS__)
  return (ssize_t)FailLong(syscall(SYS_readlinkat, AT_FDCWD, path, buffer, size));
#else
  return (ssize_t)FailLong(syscall(SYS_FS_READ_SYMLINK, path, buffer, size));
#endif
}

int symlink(const char* target, const char* linkpath) {
  if (target == NULL || linkpath == NULL) {
    errno = EINVAL;
    return -1;
  }
  #if defined(__DAVECC_DAVEOS__)
  long result = syscall(SYS_symlinkat, target, AT_FDCWD, linkpath);
#else
  long result = syscall(SYS_FS_CREATE_SYMLINK, target, linkpath);
#endif
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return 0;
}

int link(const char* target, const char* linkpath) {
  if (target == NULL || linkpath == NULL) {
    errno = EINVAL;
    return -1;
  }
  #if defined(__DAVECC_DAVEOS__)
  long result = syscall(SYS_linkat, AT_FDCWD, target, AT_FDCWD, linkpath, 0);
#else
  long result = syscall(SYS_FS_CREATE_HARD_LINK, target, linkpath);
#endif
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return 0;
}

#if !defined(__DAVECC_DAVEOS__)
int select(int nfds, fd_set* readfds, fd_set* writefds, fd_set* exceptfds,
           struct timeval* timeout) {
  (void)nfds;
  (void)readfds;
  (void)writefds;
  (void)exceptfds;
  (void)timeout;
  errno = ENOSYS;
  return -1;
}
#endif

int flock(int fd, int operation) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_flock, fd, operation));
#else
  (void)operation;
  if (fd < 0) {
    errno = EBADF;
    return -1;
  }
  return 0;
#endif
}

int dl_iterate_phdr(int (*callback)(struct dl_phdr_info* info, size_t size,
                                    void* data),
                    void* data) {
  (void)callback;
  (void)data;
  return 0;
}

#if !defined(__DAVECC_DAVEOS__)
int sigaltstack(const stack_t* stack, stack_t* old_stack) {
  (void)stack;
  (void)old_stack;
  return 0;
}
#endif

int sched_getcpu(void) {
#if defined(__DAVECC_DAVEOS__)
  unsigned cpu = 0;
  if (__daveos_vdso_getcpu(&cpu, NULL) == 0) {
    return (int)cpu;
  }
  if (syscall(SYS_getcpu, &cpu, NULL, NULL) == 0) {
    return (int)cpu;
  }
#endif
  return 0;
}

#if defined(__DAVECC_DAVEOS__)
unsigned long getauxval(unsigned long type) {
  /* Auxv follows the environ NULL terminator on the initial stack. */
  extern char** environ;
  if (environ == NULL) {
    return 0;
  }
  char** e = environ;
  while (*e != NULL) {
    e++;
  }
  e++;
  for (;;) {
    unsigned long key = (unsigned long)(uintptr_t)e[0];
    unsigned long val = (unsigned long)(uintptr_t)e[1];
    if (key == 0) { /* AT_NULL */
      return 0;
    }
    if (key == type) {
      return val;
    }
    e += 2;
  }
}
#else
unsigned long getauxval(unsigned long type) {
  (void)type;
  return 0;
}
#endif

int getpagesize(void) { return 4096; }

#if !defined(__DAVECC_DAVEOS__)
unsigned sleep(unsigned seconds) {
  (void)seconds;
  return 0;
}
#endif

#if defined(__DAVECC_DAVEOS__)
uid_t getuid(void) {
  return (uid_t)FailLong(syscall(SYS_getuid));
}

uid_t geteuid(void) {
  return (uid_t)FailLong(syscall(SYS_geteuid));
}

gid_t getgid(void) {
  return (gid_t)FailLong(syscall(SYS_getgid));
}

gid_t getegid(void) {
  return (gid_t)FailLong(syscall(SYS_getegid));
}

int getgroups(int size, gid_t* list) {
  long n = syscall(SYS_getgroups, (long)size, list);
  return Fail((int)n);
}

int setuid(uid_t uid) {
  return Fail(syscall(SYS_setuid, (long)uid));
}

int seteuid(uid_t uid) {
  return Fail(syscall(DAVEOS_SYS_SETEUID, (long)uid));
}

int setgid(gid_t gid) {
  return Fail(syscall(SYS_setgid, (long)gid));
}

int setegid(gid_t gid) {
  return Fail(syscall(DAVEOS_SYS_SETEGID, (long)gid));
}

int setresuid(uid_t ruid, uid_t euid, uid_t suid) {
  return Fail(syscall(SYS_setresuid, (long)ruid, (long)euid, (long)suid));
}

int setresgid(gid_t rgid, gid_t egid, gid_t sgid) {
  return Fail(syscall(SYS_setresgid, (long)rgid, (long)egid, (long)sgid));
}

int setgroups(int size, const gid_t* list) {
  return Fail(syscall(SYS_setgroups, (long)size, list));
}

int daemon(int nochdir, int noclose) {
  pid_t pid = fork();
  if (pid < 0) {
    return -1;
  }
  if (pid > 0) {
    _exit(0);
  }
  if (setsid() < 0) {
    return -1;
  }
  if (!nochdir) {
    (void)chdir("/");
  }
  if (!noclose) {
    int fd = open("/dev/null", O_RDWR);
    if (fd >= 0) {
      (void)dup2(fd, 0);
      (void)dup2(fd, 1);
      (void)dup2(fd, 2);
      if (fd > 2) {
        (void)close(fd);
      }
    }
  }
  return 0;
}

int chown(const char* path, uid_t owner, gid_t group) {
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_fchownat, AT_FDCWD, path, (long)owner, (long)group, 0));
}

int lchown(const char* path, uid_t owner, gid_t group) {
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_fchownat, AT_FDCWD, path, (long)owner, (long)group, 0x100));
}
#else
uid_t getuid(void) { return 0; }

uid_t geteuid(void) { return 0; }

gid_t getgid(void) { return 0; }

gid_t getegid(void) { return 0; }

int getgroups(int size, gid_t* list) {
  if (size < 0) {
    errno = EINVAL;
    return -1;
  }
  if (size > 0) {
    if (list == NULL) {
      errno = EFAULT;
      return -1;
    }
    list[0] = 0;
  }
  return 1;
}

int setuid(uid_t uid) {
  (void)uid;
  errno = ENOSYS;
  return -1;
}

int seteuid(uid_t uid) {
  (void)uid;
  errno = ENOSYS;
  return -1;
}

int setgid(gid_t gid) {
  (void)gid;
  errno = ENOSYS;
  return -1;
}

int setegid(gid_t gid) {
  (void)gid;
  errno = ENOSYS;
  return -1;
}

int setresuid(uid_t ruid, uid_t euid, uid_t suid) {
  (void)ruid;
  (void)euid;
  (void)suid;
  errno = ENOSYS;
  return -1;
}

int setresgid(gid_t rgid, gid_t egid, gid_t sgid) {
  (void)rgid;
  (void)egid;
  (void)sgid;
  errno = ENOSYS;
  return -1;
}

int setgroups(int size, const gid_t* list) {
  (void)size;
  (void)list;
  errno = ENOSYS;
  return -1;
}

int daemon(int nochdir, int noclose) {
  (void)nochdir;
  (void)noclose;
  errno = ENOSYS;
  return -1;
}

int chown(const char* path, uid_t owner, gid_t group) {
  (void)path;
  (void)owner;
  (void)group;
  errno = ENOSYS;
  return -1;
}

int lchown(const char* path, uid_t owner, gid_t group) {
  (void)path;
  (void)owner;
  (void)group;
  errno = ENOSYS;
  return -1;
}
#endif

int rename(const char* from, const char* to) {
  if (from == NULL || to == NULL) {
    errno = EINVAL;
    return -1;
  }
  #if defined(__DAVECC_DAVEOS__)
  long result = syscall(SYS_renameat, AT_FDCWD, from, AT_FDCWD, to);
#else
  long result = syscall(SYS_FS_RENAME, from, to);
#endif
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return 0;
}

#if !defined(__DAVECC_DAVEOS__)
int execvp(const char* file, char** argv) {
  (void)file;
  (void)argv;
  errno = ENOSYS;
  return -1;
}

int execl(const char* path, ...) {
  (void)path;
  errno = ENOSYS;
  return -1;
}

int execle(const char* path, ...) {
  (void)path;
  errno = ENOSYS;
  return -1;
}

int execlp(const char* file, ...) {
  (void)file;
  errno = ENOSYS;
  return -1;
}
#endif

#if !defined(__DAVECC_DAVEOS__)
int execv(const char* path, char** argv) {
  (void)path;
  (void)argv;
  errno = ENOSYS;
  return -1;
}

int execve(const char* path, char** argv, char** envp) {
  (void)path;
  (void)argv;
  (void)envp;
  errno = ENOSYS;
  return -1;
}
#endif

#if !defined(__DAVECC_DAVEOS__)
unsigned alarm(unsigned seconds) {
  (void)seconds;
  return 0;
}
#endif

#if !defined(__DAVECC_DAVEOS__)
int sigaction(int signal_number, const struct sigaction* action,
              struct sigaction* old_action) {
  (void)signal_number;
  (void)action;
  if (old_action != NULL) {
    old_action->sa_handler = SIG_DFL;
    old_action->sa_flags = 0;
  }
  return 0;
}
#endif

#if !defined(__DAVECC_DAVEOS__)
int getrlimit(int resource, struct rlimit* limit) {
  (void)resource;
  if (limit == NULL) {
    errno = EFAULT;
    return -1;
  }
  limit->rlim_cur = 1024;
  limit->rlim_max = 1024;
  return 0;
}

int setrlimit(int resource, const struct rlimit* limit) {
  (void)resource;
  (void)limit;
  return 0;
}
#endif

#if defined(__DAVECC_DAVEOS__)
#include <aio.h>
#include <mqueue.h>
#include <pthread.h>
#include <threads.h>

mqd_t mq_open(const char* name, int oflag, ...) {
  int mode = 0;
  struct mq_attr* attr = NULL;
  if ((oflag & O_CREAT) != 0) {
    va_list ap;
    va_start(ap, oflag);
    mode = va_arg(ap, int);
    attr = va_arg(ap, struct mq_attr*);
    va_end(ap);
  }
  return (mqd_t)Fail(syscall(SYS_mq_open, name, oflag, mode, attr));
}

int mq_close(mqd_t mqdes) { return close(mqdes); }

int mq_unlink(const char* name) {
  return Fail(syscall(SYS_mq_unlink, name));
}

int mq_timedsend(mqd_t mqdes, const char* msg_ptr, size_t msg_len,
                 unsigned int msg_prio, const struct timespec* abs_timeout) {
  return Fail(syscall(SYS_mq_timedsend, mqdes, msg_ptr, msg_len, msg_prio,
                      abs_timeout));
}

ssize_t mq_timedreceive(mqd_t mqdes, char* msg_ptr, size_t msg_len,
                        unsigned int* msg_prio,
                        const struct timespec* abs_timeout) {
  return (ssize_t)Fail(syscall(SYS_mq_timedreceive, mqdes, msg_ptr, msg_len,
                               msg_prio, abs_timeout));
}

int mq_send(mqd_t mqdes, const char* msg_ptr, size_t msg_len,
            unsigned int msg_prio) {
  return mq_timedsend(mqdes, msg_ptr, msg_len, msg_prio, NULL);
}

ssize_t mq_receive(mqd_t mqdes, char* msg_ptr, size_t msg_len,
                   unsigned int* msg_prio) {
  return mq_timedreceive(mqdes, msg_ptr, msg_len, msg_prio, NULL);
}

int mq_getattr(mqd_t mqdes, struct mq_attr* attr) {
  return Fail(syscall(SYS_mq_getsetattr, mqdes, 0, attr));
}

int mq_setattr(mqd_t mqdes, const struct mq_attr* newattr,
               struct mq_attr* oldattr) {
  return Fail(syscall(SYS_mq_getsetattr, mqdes, newattr, oldattr));
}

/* One process-wide SIGEV_THREAD target. Signal 31 stays blocked so the
 * default action cannot kill the process; a helper sigwaits and starts
 * the notify function. timer_create uses the same pattern on signal 64. */
#define MQ_NOTE_SIG 31

struct MqNoteJob {
  void (*fn)(union sigval);
  union sigval value;
};

static struct MqNoteJob mq_note;
static int mq_note_started;

static void* MqNoteRun(void* arg) {
  struct MqNoteJob* job = (struct MqNoteJob*)arg;
  job->fn(job->value);
  free(job);
  return NULL;
}

static void* MqNoteWaiter(void* unused) {
  sigset_t set;
  (void)unused;
  sigemptyset(&set);
  sigaddset(&set, MQ_NOTE_SIG);
  for (;;) {
    int sig = 0;
    struct MqNoteJob* job;
    pthread_t thread;
    if (sigwait(&set, &sig) != 0) continue;
    job = (struct MqNoteJob*)malloc(sizeof(*job));
    if (job == NULL) continue;
    *job = mq_note;
    if (job->fn == NULL || pthread_create(&thread, NULL, MqNoteRun, job) != 0) {
      free(job);
      continue;
    }
    pthread_detach(thread);
  }
  return NULL;
}

int mq_notify(mqd_t mqdes, const struct sigevent* notification) {
  struct sigevent sev;
  sigset_t block;
  pthread_t thread;
  if (notification == NULL || notification->sigev_notify != SIGEV_THREAD) {
    return Fail(syscall(SYS_mq_notify, mqdes, notification));
  }
  if (notification->sigev_notify_function == NULL) {
    errno = EINVAL;
    return -1;
  }
  sigemptyset(&block);
  sigaddset(&block, MQ_NOTE_SIG);
  if (pthread_sigmask(SIG_BLOCK, &block, NULL) != 0) return -1;
  mq_note.fn = notification->sigev_notify_function;
  mq_note.value = notification->sigev_value;
  if (!mq_note_started) {
    if (pthread_create(&thread, NULL, MqNoteWaiter, NULL) != 0) {
      errno = EAGAIN;
      return -1;
    }
    pthread_detach(thread);
    mq_note_started = 1;
  }
  memset(&sev, 0, sizeof(sev));
  sev.sigev_notify = SIGEV_SIGNAL;
  sev.sigev_signo = MQ_NOTE_SIG;
  sev.sigev_value = notification->sigev_value;
  return Fail(syscall(SYS_mq_notify, mqdes, &sev));
}

#define AIO_LIVE 16

static struct aiocb* aio_live[AIO_LIVE];
static int aio_live_lock;

static void AioLock(void) {
  int expected = 0;
  while (!__atomic_compare_exchange_n(&aio_live_lock, &expected, 1, 0,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
  }
}

static void AioUnlock(void) {
  __atomic_store_n(&aio_live_lock, 0, __ATOMIC_RELEASE);
}

static int AioTrack(struct aiocb* cb) {
  int i;
  int slot = -1;
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    if (aio_live[i] == NULL && slot < 0) slot = i;
  }
  if (slot >= 0) aio_live[slot] = cb;
  AioUnlock();
  return slot >= 0 ? 0 : -1;
}

static void AioUntrack(struct aiocb* cb) {
  int i;
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    if (aio_live[i] == cb) aio_live[i] = NULL;
  }
  AioUnlock();
}

#if !defined(__DAVECC_DAVEOS__)
static void* AioWorker(void* arg) {
  struct aiocb* cb = (struct aiocb*)arg;
  int state = 1;
  ssize_t n;
  if (!__atomic_compare_exchange_n(&cb->__state, &state, 2, 0, __ATOMIC_ACQ_REL,
                                   __ATOMIC_ACQUIRE)) {
    cb->__error = ECANCELED;
    cb->__result = -1;
  } else if (cb->aio_lio_opcode == LIO_WRITE) {
    n = pwrite(cb->aio_fildes, (const void*)cb->aio_buf, cb->aio_nbytes,
               cb->aio_offset);
    if (n < 0) {
      cb->__error = errno;
      cb->__result = -1;
    } else {
      cb->__error = 0;
      cb->__result = (long)n;
    }
  } else {
    n = pread(cb->aio_fildes, (void*)cb->aio_buf, cb->aio_nbytes,
              cb->aio_offset);
    if (n < 0) {
      cb->__error = errno;
      cb->__result = -1;
    } else {
      cb->__error = 0;
      cb->__result = (long)n;
    }
  }
  __atomic_store_n(&cb->__state, 3, __ATOMIC_RELEASE);
  (void)__davecc_addr_wake(&cb->__state, 1);
  return NULL;
}
#endif

static int AioSubmit(struct aiocb* cb, int opcode) {
  pthread_t thread;
  if (cb == NULL || (cb->aio_nbytes != 0 && cb->aio_buf == NULL) ||
      cb->aio_fildes < 0) {
    errno = EINVAL;
    return -1;
  }
  if (AioTrack(cb) != 0) {
    errno = EAGAIN;
    return -1;
  }
  cb->aio_lio_opcode = opcode;
  cb->__error = EINPROGRESS;
  cb->__result = 0;
  __atomic_store_n(&cb->__state, 1, __ATOMIC_RELEASE);
#if defined(__DAVECC_DAVEOS__)
  {
    struct daveos_aio_req req;
    memset(&req, 0, sizeof(req));
    req.fd = cb->aio_fildes;
    req.writing = opcode == LIO_WRITE;
    req.buf = (unsigned long long)(uintptr_t)cb->aio_buf;
    req.len = (unsigned long long)cb->aio_nbytes;
    req.off = (unsigned long long)cb->aio_offset;
    req.state = (unsigned long long)(uintptr_t)&cb->__state;
    req.error = (unsigned long long)(uintptr_t)&cb->__error;
    req.result = (unsigned long long)(uintptr_t)&cb->__result;
    if (Fail(syscall(DAVEOS_SYS_AIO, &req)) < 0) {
      __atomic_store_n(&cb->__state, 0, __ATOMIC_RELEASE);
      AioUntrack(cb);
      return -1;
    }
  }
  (void)thread;
  return 0;
#else
  if (pthread_create(&thread, NULL, AioWorker, cb) != 0) {
    __atomic_store_n(&cb->__state, 0, __ATOMIC_RELEASE);
    AioUntrack(cb);
    errno = EAGAIN;
    return -1;
  }
  pthread_detach(thread);
  return 0;
#endif
}

int aio_read(struct aiocb* cb) { return AioSubmit(cb, LIO_READ); }

int aio_write(struct aiocb* cb) { return AioSubmit(cb, LIO_WRITE); }

int aio_error(const struct aiocb* cb) {
  int state;
  if (cb == NULL) {
    errno = EINVAL;
    return -1;
  }
  state = __atomic_load_n(&cb->__state, __ATOMIC_ACQUIRE);
  if (state == 0) {
    errno = EINVAL;
    return -1;
  }
  if (state == 4) return ECANCELED;
  if (state != 3) return EINPROGRESS;
  return cb->__error;
}

ssize_t aio_return(struct aiocb* cb) {
  int state;
  int err;
  if (cb == NULL) {
    errno = EINVAL;
    return -1;
  }
  state = __atomic_load_n(&cb->__state, __ATOMIC_ACQUIRE);
  if (state != 3 && state != 4) {
    errno = EINVAL;
    return -1;
  }
  err = state == 4 ? ECANCELED : cb->__error;
  __atomic_store_n(&cb->__state, 0, __ATOMIC_RELEASE);
  AioUntrack(cb);
  if (err != 0) {
    errno = err;
    return -1;
  }
  return (ssize_t)cb->__result;
}

int aio_cancel(int fd, struct aiocb* cb) {
  int i;
  int canceled = 0;
  int pending = 0;
  if (cb != NULL) {
    int state = 1;
    if (cb->aio_fildes != fd) {
      errno = EINVAL;
      return -1;
    }
    if (__atomic_compare_exchange_n(&cb->__state, &state, 4, 0, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
      return AIO_CANCELED;
    }
    if (state == 3 || state == 4 || state == 0) return AIO_ALLDONE;
    return AIO_NOTCANCELED;
  }
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    struct aiocb* live = aio_live[i];
    int state;
    if (live == NULL || live->aio_fildes != fd) continue;
    state = 1;
    if (__atomic_compare_exchange_n(&live->__state, &state, 4, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      canceled++;
    } else if (state != 3 && state != 0 && state != 4) {
      pending++;
    }
  }
  AioUnlock();
  if (pending != 0) return AIO_NOTCANCELED;
  if (canceled != 0) return AIO_CANCELED;
  return AIO_ALLDONE;
}

static long long AioMonotonicUs(void) {
  struct timespec now;
  if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
  return (long long)now.tv_sec * 1000000LL + now.tv_nsec / 1000LL;
}

int aio_suspend(const struct aiocb* const list[], int nent,
                const struct timespec* timeout) {
  long long remain = -1;
  long long start;
  if (nent < 0 || (nent > 0 && list == NULL)) {
    errno = EINVAL;
    return -1;
  }
  if (timeout != NULL) {
    if (timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000L) {
      errno = EINVAL;
      return -1;
    }
    remain = (long long)timeout->tv_sec * 1000000LL + timeout->tv_nsec / 1000LL;
    if (remain < 0) remain = 0;
  }
  start = AioMonotonicUs();
  for (;;) {
    int i;
    const struct aiocb* wait = NULL;
    int any = 0;
    for (i = 0; i < nent; i++) {
      int state;
      if (list[i] == NULL) continue;
      any = 1;
      state = __atomic_load_n(&list[i]->__state, __ATOMIC_ACQUIRE);
      if (state == 3 || state == 4) return 0;
      if (state != 0) wait = list[i];
    }
    if (!any || wait == NULL) return 0;
    if (remain == 0) {
      errno = EAGAIN;
      return -1;
    }
    {
      int expected = __atomic_load_n(&wait->__state, __ATOMIC_ACQUIRE);
      long long slice = remain;
      int waited;
      if (expected == 3 || expected == 4) return 0;
      if (remain >= 0) {
        long long used = AioMonotonicUs() - start;
        if (used >= remain) {
          errno = EAGAIN;
          return -1;
        }
        slice = remain - used;
      }
      waited = __davecc_addr_wait(&wait->__state, &expected, sizeof(expected),
                                  slice);
      if (waited == thrd_timedout) {
        errno = EAGAIN;
        return -1;
      }
    }
  }
}

int lio_listio(int mode, struct aiocb* const list[], int nent,
               struct sigevent* sevp) {
  int i;
  (void)sevp;
  if ((mode != LIO_WAIT && mode != LIO_NOWAIT) || nent < 0 ||
      (nent > 0 && list == NULL)) {
    errno = EINVAL;
    return -1;
  }
  for (i = 0; i < nent; i++) {
    int rc;
    if (list[i] == NULL || list[i]->aio_lio_opcode == LIO_NOP) continue;
    if (list[i]->aio_lio_opcode == LIO_READ) rc = aio_read(list[i]);
    else if (list[i]->aio_lio_opcode == LIO_WRITE) rc = aio_write(list[i]);
    else {
      errno = EINVAL;
      return -1;
    }
    if (rc != 0) return -1;
  }
  if (mode == LIO_WAIT) {
    return aio_suspend((const struct aiocb* const*)list, nent, NULL);
  }
  return 0;
}
#endif

struct AiStorage {
  struct addrinfo ai;
  struct sockaddr_storage ss;
  struct AiStorage* link;
  char canon[256];
};

static int ParseService(const char* service, int numeric_only, uint16_t* port) {
  static const struct {
    const char* name;
    unsigned port;
  } kNames[] = {
      {"echo", 7},   {"discard", 9}, {"ftp", 21},  {"ssh", 22},
      {"telnet", 23}, {"smtp", 25},  {"domain", 53}, {"http", 80},
      {"pop3", 110}, {"ntp", 123},   {"imap", 143}, {"https", 443},
  };
  unsigned value;
  const char* p;
  int i;
  if (service == NULL) {
    *port = 0;
    return 0;
  }
  if (service[0] == '\0') return EAI_SERVICE;
  value = 0;
  p = service;
  if (*p >= '0' && *p <= '9') {
    while (*p >= '0' && *p <= '9') {
      value = value * 10u + (unsigned)(*p - '0');
      if (value > 65535u) return EAI_SERVICE;
      p++;
    }
    if (*p == '\0') {
      *port = (uint16_t)value;
      return 0;
    }
  }
  if (numeric_only) return EAI_SERVICE;
  for (i = 0; i < (int)(sizeof(kNames) / sizeof(kNames[0])); i++) {
    if (strcmp(service, kNames[i].name) == 0) {
      *port = (uint16_t)kNames[i].port;
      return 0;
    }
  }
  return EAI_SERVICE;
}

static struct AiStorage* AiPush(struct AiStorage** head, struct AiStorage** tail,
                                int family, int socktype, int protocol,
                                uint16_t port, const unsigned char* addr,
                                int addr_len) {
  struct AiStorage* node = (struct AiStorage*)malloc(sizeof(*node));
  struct sockaddr_in* v4;
  struct sockaddr_in6* v6;
  if (node == NULL) return NULL;
  memset(node, 0, sizeof(*node));
  if (family == AF_INET6) {
    v6 = (struct sockaddr_in6*)&node->ss;
    v6->sin6_family = AF_INET6;
    v6->sin6_port = htons(port);
    if (addr != NULL) memcpy(v6->sin6_addr.s6_addr, addr, 16);
    node->ai.ai_addrlen = sizeof(*v6);
  } else {
    v4 = (struct sockaddr_in*)&node->ss;
    v4->sin_family = AF_INET;
    v4->sin_port = htons(port);
    if (addr != NULL && addr_len >= 4) memcpy(&v4->sin_addr, addr, 4);
    node->ai.ai_addrlen = sizeof(*v4);
  }
  node->ai.ai_family = family;
  node->ai.ai_socktype = socktype;
  node->ai.ai_protocol = protocol;
  node->ai.ai_addr = (struct sockaddr*)&node->ss;
  if (*tail != NULL) (*tail)->ai.ai_next = &node->ai;
  else *head = node;
  *tail = node;
  return node;
}

#if defined(__DAVECC_DAVEOS__)
static int ReadWhole(const char* path, char* buf, int cap) {
  int fd = open(path, O_RDONLY);
  int n = 0;
  if (fd < 0 || cap < 2) return -1;
  while (n < cap - 1) {
    int r = (int)read(fd, buf + n, (size_t)(cap - 1 - n));
    if (r < 0) {
      close(fd);
      return -1;
    }
    if (r == 0) break;
    n += r;
  }
  close(fd);
  buf[n] = '\0';
  return n;
}

static int NameEq(const char* a, const char* b) {
  return strcmp(a, b) == 0;
}

/* 1 = found, 0 = not in the file. */
static int HostsLookup(const char* node, int want4, int want6,
                       unsigned char* v4, unsigned char* v6, int* have4,
                       int* have6) {
  char buf[4096];
  char* p;
  if (ReadWhole("/etc/hosts", buf, (int)sizeof(buf)) < 0) return 0;
  p = buf;
  while (*p != '\0') {
    char* line = p;
    char* sp;
    unsigned char addr[16];
    int is6 = 0;
    int parsed = 0;
    while (*p != '\0' && *p != '\n') p++;
    if (*p == '\n') *p++ = '\0';
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0' || *line == '#') continue;
    sp = line;
    while (*sp != '\0' && *sp != ' ' && *sp != '\t' && *sp != '#') sp++;
    if (*sp != '\0') *sp++ = '\0';
    if (inet_pton(AF_INET, line, addr) == 1) {
      parsed = 1;
    } else if (inet_pton(AF_INET6, line, addr) == 1) {
      parsed = 1;
      is6 = 1;
    }
    if (!parsed) continue;
    while (*sp == ' ' || *sp == '\t') sp++;
    while (*sp != '\0' && *sp != '#') {
      char* name = sp;
      int match;
      while (*sp != '\0' && *sp != ' ' && *sp != '\t' && *sp != '#') sp++;
      if (*sp != '\0') *sp++ = '\0';
      match = NameEq(name, node);
      while (*sp == ' ' || *sp == '\t') sp++;
      if (!match) continue;
      if (!is6 && want4 && !*have4) {
        memcpy(v4, addr, 4);
        *have4 = 1;
      }
      if (is6 && want6 && !*have6) {
        memcpy(v6, addr, 16);
        *have6 = 1;
      }
    }
  }
  return *have4 || *have6;
}

static int SkipDnsName(const unsigned char* msg, int len, int off) {
  int guard = 0;
  while (off < len && guard < 64) {
    unsigned n = msg[off];
    if (n == 0) return off + 1;
    if ((n & 0xc0) == 0xc0) {
      if (off + 1 >= len) return -1;
      return off + 2;
    }
    if ((n & 0xc0) != 0) return -1;
    off += 1 + (int)n;
    guard++;
  }
  return -1;
}

static int DnsOne(unsigned ns, const char* node, int qtype, unsigned char* out,
                  int outlen) {
  unsigned char req[512];
  unsigned char resp[512];
  const char* p = node;
  int off = 12;
  int id = 0x186;
  int fd;
  struct sockaddr_in to;
  struct pollfd pfd;
  int n;
  int an;
  int i;
  memset(req, 0, sizeof(req));
  req[0] = (unsigned char)(id >> 8);
  req[1] = (unsigned char)id;
  req[2] = 0x01; /* RD */
  req[5] = 1;    /* QDCOUNT */
  while (*p != '\0') {
    const char* dot = p;
    int lab;
    while (*dot != '\0' && *dot != '.') dot++;
    lab = (int)(dot - p);
    if (lab <= 0 || lab > 63 || off + 1 + lab >= (int)sizeof(req) - 5) return -1;
    req[off++] = (unsigned char)lab;
    memcpy(req + off, p, (size_t)lab);
    off += lab;
    if (*dot == '.') p = dot + 1;
    else p = dot;
  }
  req[off++] = 0;
  req[off++] = 0;
  req[off++] = (unsigned char)qtype;
  req[off++] = 0;
  req[off++] = 1; /* IN */
  fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  if (fcntl(fd, F_SETFL, O_NONBLOCK) != 0) {
    close(fd);
    return -1;
  }
  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(53);
  to.sin_addr.s_addr = htonl(ns);
  if (sendto(fd, req, (size_t)off, 0, (struct sockaddr*)&to, sizeof(to)) != off) {
    close(fd);
    return -1;
  }
  pfd.fd = fd;
  pfd.events = POLLIN;
  pfd.revents = 0;
  if (poll(&pfd, 1, 1000) <= 0) {
    close(fd);
    return -1;
  }
  n = (int)recvfrom(fd, resp, sizeof(resp), 0, NULL, NULL);
  close(fd);
  if (n < 12) return -1;
  if ((resp[3] & 0x0f) == 3) return 0; /* NXDOMAIN */
  if ((resp[3] & 0x0f) != 0) return -1;
  an = (resp[6] << 8) | resp[7];
  off = SkipDnsName(resp, n, 12);
  if (off < 0 || off + 4 > n) return 0;
  off += 4; /* qtype qclass */
  for (i = 0; i < an; i++) {
    int type;
    int rdlen;
    off = SkipDnsName(resp, n, off);
    if (off < 0 || off + 10 > n) return 0;
    type = (resp[off] << 8) | resp[off + 1];
    rdlen = (resp[off + 8] << 8) | resp[off + 9];
    off += 10;
    if (off + rdlen > n) return 0;
    if (type == qtype && rdlen == outlen) {
      memcpy(out, resp + off, (size_t)outlen);
      return 1;
    }
    off += rdlen;
  }
  return 0;
}

/* 1 = an address, 0 = no such name, -1 = the server did not answer. */
static int DnsLookup(const char* node, int want4, int want6, unsigned char* v4,
                     unsigned char* v6, int* have4, int* have6) {
  char buf[1024];
  char* p;
  unsigned ns = 0;
  int saw = 0;
  int rc;
  if (ReadWhole("/etc/resolv.conf", buf, (int)sizeof(buf)) < 0) return 0;
  p = buf;
  while (*p != '\0' && ns == 0) {
    char* line = p;
    while (*p != '\0' && *p != '\n') p++;
    if (*p == '\n') *p++ = '\0';
    while (*line == ' ' || *line == '\t') line++;
    if (strncmp(line, "nameserver", 10) != 0) continue;
    line += 10;
    while (*line == ' ' || *line == '\t') line++;
    if (inet_pton(AF_INET, line, &ns) != 1) {
      ns = 0;
      continue;
    }
    ns = ntohl(ns);
  }
  if (ns == 0) return 0;
  if (want4 && !*have4) {
    rc = DnsOne(ns, node, 1, v4, 4);
    if (rc < 0) return -1;
    if (rc > 0) {
      *have4 = 1;
      saw = 1;
    }
  }
  if (want6 && !*have6) {
    rc = DnsOne(ns, node, 28, v6, 16);
    if (rc < 0) return saw ? 1 : -1;
    if (rc > 0) {
      *have6 = 1;
      saw = 1;
    }
  }
  return saw;
}
#endif

int getaddrinfo(const char* node, const char* service,
                const struct addrinfo* hints, struct addrinfo** result) {
  int flags = 0;
  int family = AF_UNSPEC;
  int socktype = 0;
  int protocol = 0;
  int numeric_host = 0;
  int numeric_serv = 0;
  uint16_t port = 0;
  int prc;
  unsigned char v6[16];
  unsigned char v4[4];
  int have6 = 0;
  int have4 = 0;
  int want6;
  int want4;
  struct AiStorage* head = NULL;
  struct AiStorage* tail = NULL;
  const unsigned char* addr6 = NULL;
  const unsigned char* addr4 = NULL;
  static const unsigned char kLoop6[16] = {0, 0, 0, 0, 0, 0, 0, 0,
                                            0, 0, 0, 0, 0, 0, 0, 1};
  static const unsigned char kLoop4[4] = {127, 0, 0, 1};
  if (result == NULL) return EAI_FAIL;
  *result = NULL;
  if (hints != NULL) {
    flags = hints->ai_flags;
    family = hints->ai_family;
    socktype = hints->ai_socktype;
    protocol = hints->ai_protocol;
  }
  if ((flags & ~(AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_NUMERICSERV |
                 AI_ADDRCONFIG)) != 0) {
    return EAI_BADFLAGS;
  }
  if (family != AF_UNSPEC && family != AF_INET && family != AF_INET6) {
    return EAI_FAMILY;
  }
  if (socktype == 0 && protocol == IPPROTO_UDP) socktype = SOCK_DGRAM;
  if (socktype == 0 && protocol == IPPROTO_TCP) socktype = SOCK_STREAM;
  if (socktype == SOCK_STREAM && protocol == 0) protocol = IPPROTO_TCP;
  if (socktype == SOCK_DGRAM && protocol == 0) protocol = IPPROTO_UDP;
  if (socktype != 0 && socktype != SOCK_STREAM && socktype != SOCK_DGRAM) {
    return EAI_SOCKTYPE;
  }
  if ((socktype == SOCK_STREAM && protocol != IPPROTO_TCP) ||
      (socktype == SOCK_DGRAM && protocol != IPPROTO_UDP)) {
    return EAI_SOCKTYPE;
  }
  numeric_host = (flags & AI_NUMERICHOST) != 0;
  numeric_serv = (flags & AI_NUMERICSERV) != 0;
  prc = ParseService(service, numeric_serv, &port);
  if (prc != 0) return prc;
  want6 = family == AF_UNSPEC || family == AF_INET6;
  want4 = family == AF_UNSPEC || family == AF_INET;
  if (node == NULL || node[0] == '\0') {
    if ((flags & AI_PASSIVE) != 0) {
      have6 = want6;
      have4 = want4;
      addr6 = NULL;
      addr4 = NULL;
    } else {
      have6 = want6;
      have4 = want4;
      addr6 = kLoop6;
      addr4 = kLoop4;
    }
  } else if (strcmp(node, "localhost") == 0 && !numeric_host) {
    have6 = want6;
    have4 = want4;
    addr6 = kLoop6;
    addr4 = kLoop4;
  } else {
    if (want6 && inet_pton(AF_INET6, node, v6) == 1) {
      have6 = 1;
      addr6 = v6;
    } else if (want4 && inet_pton(AF_INET, node, v4) == 1) {
      have4 = 1;
      addr4 = v4;
    } else if (numeric_host) {
      return EAI_NONAME;
#if defined(__DAVECC_DAVEOS__)
    } else {
      int found = HostsLookup(node, want4, want6, v4, v6, &have4, &have6);
      if (!found) {
        int dns = DnsLookup(node, want4, want6, v4, v6, &have4, &have6);
        if (dns < 0) return EAI_AGAIN;
        if (dns == 0 && !have4 && !have6) return EAI_NONAME;
      }
      if (have6) addr6 = v6;
      if (have4) addr4 = v4;
#endif
    }
  }
  if (!have6 && !have4) return EAI_NONAME;
  if (have6) {
    if (AiPush(&head, &tail, AF_INET6, socktype, protocol, port, addr6, 16) ==
        NULL) {
      freeaddrinfo(head != NULL ? &head->ai : NULL);
      return EAI_MEMORY;
    }
  }
  if (have4) {
    if (AiPush(&head, &tail, AF_INET, socktype, protocol, port, addr4, 4) ==
        NULL) {
      freeaddrinfo(head != NULL ? &head->ai : NULL);
      return EAI_MEMORY;
    }
  }
  if ((flags & AI_CANONNAME) != 0 && node != NULL && head != NULL) {
    size_t nlen = strlen(node);
    if (nlen >= sizeof(head->canon)) {
      freeaddrinfo(&head->ai);
      return EAI_OVERFLOW;
    }
    memcpy(head->canon, node, nlen + 1);
    head->ai.ai_canonname = head->canon;
  }
  *result = &head->ai;
  return 0;
}

void freeaddrinfo(struct addrinfo* result) {
  while (result != NULL) {
    struct AiStorage* node = (struct AiStorage*)result;
    struct addrinfo* next = result->ai_next;
    free(node);
    result = next;
  }
}

const char* gai_strerror(int error) {
  switch (error) {
    case 0:
      return "success";
    case EAI_BADFLAGS:
      return "invalid flags";
    case EAI_NONAME:
      return "name does not resolve";
    case EAI_AGAIN:
      return "name resolution temporarily failed";
    case EAI_FAIL:
      return "name resolution failed";
    case EAI_FAMILY:
      return "address family not supported";
    case EAI_SOCKTYPE:
      return "socket type not supported";
    case EAI_SERVICE:
      return "service not supported";
    case EAI_MEMORY:
      return "out of memory";
    case EAI_OVERFLOW:
      return "argument buffer overflow";
    default:
      return "unknown name resolution error";
  }
}

int getnameinfo(const struct sockaddr* addr, socklen_t addrlen, char* host,
                socklen_t hostlen, char* serv, socklen_t servlen, int flags) {
  char tmp[64];
  uint16_t port = 0;
  (void)flags;
  if (addr == NULL) {
    return EAI_FAMILY;
  }
  if (addr->sa_family == AF_INET) {
    const struct sockaddr_in* in;
    if (addrlen < (socklen_t)sizeof(struct sockaddr_in)) {
      return EAI_FAMILY;
    }
    in = (const struct sockaddr_in*)addr;
    if (host != NULL && hostlen > 0) {
      if (inet_ntop(AF_INET, &in->sin_addr, tmp, sizeof(tmp)) == NULL) {
        return EAI_SYSTEM;
      }
      if (strlen(tmp) >= (size_t)hostlen) {
        return EAI_OVERFLOW;
      }
      memcpy(host, tmp, strlen(tmp) + 1);
    }
    port = ntohs(in->sin_port);
  } else if (addr->sa_family == AF_INET6) {
    const struct sockaddr_in6* in6;
    if (addrlen < (socklen_t)sizeof(struct sockaddr_in6)) {
      return EAI_FAMILY;
    }
    in6 = (const struct sockaddr_in6*)addr;
    if (host != NULL && hostlen > 0) {
      if (inet_ntop(AF_INET6, &in6->sin6_addr, tmp, sizeof(tmp)) == NULL) {
        return EAI_SYSTEM;
      }
      if (strlen(tmp) >= (size_t)hostlen) {
        return EAI_OVERFLOW;
      }
      memcpy(host, tmp, strlen(tmp) + 1);
    }
    port = ntohs(in6->sin6_port);
  } else {
    return EAI_FAMILY;
  }
  if (serv != NULL && servlen > 0) {
    int n = snprintf(tmp, sizeof(tmp), "%u", (unsigned)port);
    if (n < 0 || (size_t)n >= (size_t)servlen) {
      return EAI_OVERFLOW;
    }
    memcpy(serv, tmp, (size_t)n + 1);
  }
  return 0;
}

#endif
