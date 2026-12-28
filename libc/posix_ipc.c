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
#include <net/if_arp.h>
#include <netdb.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/poll.h>
#include <sys/select.h>
#include <unistd.h>

#if !defined(__DAVECC_NATIVE_LINUX__) && !defined(__DAVECC_NATIVE_DARWIN__)

#include <arpa/inet.h>
#include <arpa/nameser.h>
#include <netinet/in.h>
#include <resolv.h>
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

#if !defined(__DAVECC_DAVEOS__)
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
#endif

int ftruncate(int fd, off_t length) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_FTRUNCATE, fd, (long)length));
#else
  int64_t wide = (int64_t)length;
  return Fail(syscall(SYS_FTRUNCATE, fd, &wide));
#endif
}

int ftruncate64(int fd, off_t length) {
  return ftruncate(fd, length);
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

int accept4(int sockfd, struct sockaddr* addr, socklen_t* addrlen, int flags) {
#if defined(__DAVECC_DAVEOS__)
  return Fail(syscall(SYS_accept4, sockfd, addr, addrlen, flags));
#else
  (void)flags;
  return accept(sockfd, addr, addrlen);
#endif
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

/* glibc aarch64 exports fcntl64 as the same 64-bit fcntl. */
int fcntl64(int fd, int cmd, ...) {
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
  if (oldfd == newfd) {
    /* On aarch64 Linux/DaveOS there is no SYS_dup2, only SYS_dup3 which
     * returns EINVAL when oldfd == newfd. POSIX dup2(fd, fd) validates that
     * oldfd is an open descriptor (returning EBADF if not) and returns newfd. */
    if (fcntl(oldfd, F_GETFD) < 0) {
      errno = EBADF;
      return -1;
    }
    return newfd;
  }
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

static int FindIf(const char* name, struct daveos_iflist* out) {
  struct daveos_iflist info[32];
  int n;
  int i;
  if (name == NULL || name[0] == '\0' || out == NULL) {
    errno = EINVAL;
    return -1;
  }
  n = IfList(info, 32);
  if (n < 0) return -1;
  if (n > 32) n = 32;
  for (i = 0; i < n; i++) {
    if (strcmp(info[i].name, name) == 0) {
      *out = info[i];
      return 0;
    }
  }
  errno = ENODEV;
  return -1;
}

static void FillV4(struct sockaddr* sa, unsigned host_addr) {
  struct sockaddr_in* v4 = (struct sockaddr_in*)sa;
  memset(sa, 0, sizeof(*sa));
  v4->sin_family = AF_INET;
  v4->sin_addr.s_addr = htonl(host_addr);
}

static int NetIoctl(unsigned long request, void* arg) {
  if (arg == NULL) {
    errno = EFAULT;
    return -1;
  }
  if (request == SIOCGIFCONF) {
    struct ifconf* ifc = (struct ifconf*)arg;
    struct daveos_iflist info[32];
    int n = IfList(info, 32);
    int i;
    int stored = 0;
    if (n < 0) return -1;
    if (n > 32) n = 32;
    if (ifc->ifc_buf == NULL) {
      ifc->ifc_len = n * (int)sizeof(struct ifreq);
      return 0;
    }
    if (ifc->ifc_len < 0) {
      errno = EINVAL;
      return -1;
    }
    for (i = 0; i < n; i++) {
      struct ifreq req;
      if ((stored + 1) * (int)sizeof(struct ifreq) > ifc->ifc_len) {
        break;
      }
      memset(&req, 0, sizeof(req));
      memcpy(req.ifr_name, info[i].name, IFNAMSIZ);
      req.ifr_name[IFNAMSIZ - 1] = '\0';
      FillV4(&req.ifr_addr, info[i].addr);
      memcpy(ifc->ifc_req + stored, &req, sizeof(req));
      stored++;
    }
    ifc->ifc_len = stored * (int)sizeof(struct ifreq);
    return 0;
  }

  {
    struct ifreq* ifr = (struct ifreq*)arg;
    struct daveos_iflist info;
    ifr->ifr_name[IFNAMSIZ - 1] = '\0';
    if (FindIf(ifr->ifr_name, &info) != 0) {
      return -1;
    }
    if (request == SIOCGIFFLAGS) {
      ifr->ifr_flags = (short)info.flags;
      return 0;
    }
    if (request == SIOCGIFADDR) {
      FillV4(&ifr->ifr_addr, info.addr);
      return 0;
    }
    if (request == SIOCGIFNETMASK) {
      FillV4(&ifr->ifr_netmask, info.netmask);
      return 0;
    }
    if (request == SIOCGIFBRDADDR) {
      unsigned bcast = info.addr | ~info.netmask;
      FillV4(&ifr->ifr_broadaddr, bcast);
      return 0;
    }
    if (request == SIOCGIFINDEX) {
      ifr->ifr_ifindex = info.index;
      return 0;
    }
    if (request == SIOCGIFMTU) {
      ifr->ifr_mtu = (info.flags & IFF_LOOPBACK) != 0 ? 65536 : 1500;
      return 0;
    }
    if (request == SIOCGIFHWADDR) {
      memset(&ifr->ifr_hwaddr, 0, sizeof(ifr->ifr_hwaddr));
      ifr->ifr_hwaddr.sa_family = ARPHRD_ETHER;
      return 0;
    }
  }
  errno = ENOTTY;
  return -1;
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
  if (request == SIOCGIFCONF || request == SIOCGIFFLAGS ||
      request == SIOCGIFADDR || request == SIOCGIFBRDADDR ||
      request == SIOCGIFNETMASK || request == SIOCGIFMTU ||
      request == SIOCGIFHWADDR || request == SIOCGIFINDEX) {
    va_list ap;
    va_start(ap, request);
    void* arg = va_arg(ap, void*);
    va_end(ap);
    return NetIoctl(request, arg);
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

const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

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

int inet_aton(const char* text, struct in_addr* addr) {
  if (addr == NULL) {
    return 0;
  }
  return inet_pton(AF_INET, text, addr) == 1 ? 1 : 0;
}

char* inet_ntoa(struct in_addr addr) {
  static char text[INET_ADDRSTRLEN];
  if (inet_ntop(AF_INET, &addr, text, sizeof(text)) == NULL) {
    return NULL;
  }
  return text;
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

int h_errno;
#if defined(__DAVECC_HAS_TLS_THREAD_ERRNO__)
__thread int __h_errno;
#else
int __h_errno;
#endif

static void SetHErrno(int value) {
  h_errno = value;
  __h_errno = value;
}

const char* hstrerror(int err) {
  switch (err) {
    case 1:
      return "Unknown host";
    case 2:
      return "Host name lookup failure";
    case 3:
      return "Unknown server error";
    case 4:
      return "No address associated with name";
    default:
      return "Resolver error";
  }
}

struct servent* getservbyname(const char* name, const char* proto) {
  static struct servent se;
  static char* aliases[1];
  if (name == NULL) {
    return NULL;
  }
  int port = 0;
  const char* p = proto != NULL ? proto : "tcp";
  if (strcmp(name, "http") == 0) {
    port = 80;
  } else if (strcmp(name, "https") == 0) {
    port = 443;
  } else if (strcmp(name, "ssh") == 0) {
    port = 22;
  } else if (strcmp(name, "ftp") == 0) {
    port = 21;
  } else if (strcmp(name, "domain") == 0) {
    port = 53;
  } else if (strcmp(name, "smtp") == 0) {
    port = 25;
  } else {
    return NULL;
  }
  aliases[0] = NULL;
  se.s_name = (char*)name;
  se.s_aliases = aliases;
  se.s_port = htons((uint16_t)port);
  se.s_proto = (char*)p;
  return &se;
}

struct servent* getservbyport(int port, const char* proto) {
  int host_port = ntohs((uint16_t)port);
  if (host_port == 80) return getservbyname("http", proto);
  if (host_port == 443) return getservbyname("https", proto);
  if (host_port == 22) return getservbyname("ssh", proto);
  if (host_port == 21) return getservbyname("ftp", proto);
  if (host_port == 53) return getservbyname("domain", proto);
  if (host_port == 25) return getservbyname("smtp", proto);
  return NULL;
}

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
  directory->entry.d_off = 0;
  directory->entry.d_reclen = 0;
  directory->entry.d_type = DT_UNKNOWN;
  directory->entry.d_name[0] = '\0';
  return directory;
}

DIR* fdopendir(int fd) {
  if (fd < 0) {
    errno = EBADF;
    return NULL;
  }
  DIR* directory = (DIR*)malloc(sizeof(*directory));
  if (directory == NULL) {
    errno = ENOMEM;
    return NULL;
  }
  directory->handle = fd;
  directory->entry.d_ino = 0;
  directory->entry.d_off = 0;
  directory->entry.d_reclen = 0;
  directory->entry.d_type = DT_UNKNOWN;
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
  directory->entry.d_off += 1;
  directory->entry.d_type = (unsigned char)entry.type;
  directory->entry.d_reclen = (unsigned short)(19 + length + 1);
  return &directory->entry;
}

struct dirent64* readdir64(DIR* directory) {
  return (struct dirent64*)readdir(directory);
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

void rewinddir(DIR* directory) {
  if (directory == NULL) {
    return;
  }
  (void)lseek(directory->handle, 0, SEEK_SET);
}

void seekdir(DIR* directory, long loc) {
  if (directory == NULL) {
    return;
  }
  (void)lseek(directory->handle, (off_t)loc, SEEK_SET);
}

long telldir(DIR* directory) {
  if (directory == NULL) {
    errno = EBADF;
    return -1;
  }
  return (long)lseek(directory->handle, 0, SEEK_CUR);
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

#if !defined(__DAVECC_DAVEOS__)
int dl_iterate_phdr(int (*callback)(struct dl_phdr_info* info, size_t size,
                                    void* data),
                    void* data) {
  (void)callback;
  (void)data;
  return 0;
}
#endif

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
                 AI_ADDRCONFIG | AI_V4MAPPED | AI_ALL)) != 0) {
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
  want4 = family == AF_UNSPEC || family == AF_INET ||
          (family == AF_INET6 && (flags & AI_V4MAPPED) != 0);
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
  if (family == AF_INET6 && (flags & AI_V4MAPPED) != 0) {
    unsigned char mapped[16];
    if (have6) {
      if (AiPush(&head, &tail, AF_INET6, socktype, protocol, port, addr6, 16) ==
          NULL) {
        freeaddrinfo(head != NULL ? &head->ai : NULL);
        return EAI_MEMORY;
      }
    }
    if (have4 && (!have6 || (flags & AI_ALL) != 0)) {
      memset(mapped, 0, sizeof mapped);
      mapped[10] = 0xff;
      mapped[11] = 0xff;
      if (addr4 != NULL) {
        memcpy(mapped + 12, addr4, 4);
      }
      if (AiPush(&head, &tail, AF_INET6, socktype, protocol, port, mapped, 16) ==
          NULL) {
        freeaddrinfo(head != NULL ? &head->ai : NULL);
        return EAI_MEMORY;
      }
    }
  } else {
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

int alphasort(const struct dirent** a, const struct dirent** b) {
  return strcmp((*a)->d_name, (*b)->d_name);
}

int versionsort(const struct dirent** a, const struct dirent** b) {
  return strverscmp((*a)->d_name, (*b)->d_name);
}

int scandir(const char* dir, struct dirent*** namelist,
            int (*filter)(const struct dirent*),
            int (*compar)(const struct dirent**, const struct dirent**)) {
  if (dir == NULL || namelist == NULL) {
    errno = EINVAL;
    return -1;
  }
  DIR* directory = opendir(dir);
  if (directory == NULL) {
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

int alphasort64(const struct dirent64** a, const struct dirent64** b) {
  return strcmp((*a)->d_name, (*b)->d_name);
}

int versionsort64(const struct dirent64** a, const struct dirent64** b) {
  return strverscmp((*a)->d_name, (*b)->d_name);
}

// struct dirent and struct dirent64 have the same layout.
int scandir64(const char* dir, struct dirent64*** namelist,
              int (*filter)(const struct dirent64*),
              int (*compar)(const struct dirent64**,
                            const struct dirent64**)) {
  return scandir(
      dir, (struct dirent***)namelist, (int (*)(const struct dirent*))filter,
      (int (*)(const struct dirent**, const struct dirent**))compar);
}

struct __res_state _res;

static void ResolverCopyName(char* dst, size_t cap, const char* src) {
  size_t n = 0;
  while (src[n] != '\0' && n + 1 < cap) {
    dst[n] = src[n];
    n++;
  }
  dst[n] = '\0';
}

int res_init(void) {
  FILE* fp;
  char line[256];
  memset(&_res, 0, sizeof(_res));
  _res.retrans = RES_TIMEOUT;
  _res.retry = RES_DFLRETRY;
  _res.options = RES_DEFAULT;
  _res.ndots = 1;
  _res.id = 1;
  fp = fopen(_PATH_RESCONF, "r");
  if (fp != NULL) {
    while (fgets(line, (int)sizeof(line), fp) != NULL) {
      char* p = line;
      while (*p == ' ' || *p == '\t') p++;
      if (strncmp(p, "nameserver", 10) == 0 && _res.nscount < MAXNS) {
        struct in_addr addr;
        p += 10;
        while (*p == ' ' || *p == '\t') p++;
        char* end = p;
        while (*end != '\0' && *end != ' ' && *end != '\t' && *end != '\n' &&
               *end != '\r') {
          end++;
        }
        *end = '\0';
        if (inet_pton(AF_INET, p, &addr) == 1) {
          struct sockaddr_in* ns = &_res.nsaddr_list[_res.nscount++];
          memset(ns, 0, sizeof(*ns));
          ns->sin_family = AF_INET;
          ns->sin_port = htons(NS_DEFAULTPORT);
          ns->sin_addr = addr;
        }
      } else if ((strncmp(p, "domain", 6) == 0 || strncmp(p, "search", 6) == 0) &&
                 _res.defdname[0] == '\0') {
        p += 6;
        while (*p == ' ' || *p == '\t') p++;
        char* end = p;
        while (*end != '\0' && *end != ' ' && *end != '\t' && *end != '\n' &&
               *end != '\r') {
          end++;
        }
        *end = '\0';
        ResolverCopyName(_res.defdname, sizeof(_res.defdname), p);
        _res.dnsrch[0] = _res.defdname;
        _res.dnsrch[1] = NULL;
      }
    }
    fclose(fp);
  }
  _res.options |= RES_INIT;
  return 0;
}

int dn_skipname(const unsigned char* ptr, const unsigned char* eom) {
  const unsigned char* p = ptr;
  int guard = 0;
  if (ptr == NULL || eom == NULL || ptr >= eom) return -1;
  while (p < eom && guard < 128) {
    unsigned n = *p;
    if (n == 0) return (int)(p - ptr + 1);
    if ((n & NS_CMPRSFLGS) == NS_CMPRSFLGS) {
      if (p + 1 >= eom) return -1;
      return (int)(p - ptr + 2);
    }
    if ((n & NS_CMPRSFLGS) != 0) return -1;
    p += 1 + n;
    guard++;
  }
  return -1;
}

int dn_expand(const unsigned char* msg, const unsigned char* eomorig,
              const unsigned char* comp_dn, char* exp_dn, int length) {
  const unsigned char* p = comp_dn;
  int nwritten = 0;
  int jumped = 0;
  int consumed = 0;
  int guard = 0;
  if (msg == NULL || eomorig == NULL || comp_dn == NULL || exp_dn == NULL ||
      length <= 0) {
    errno = EINVAL;
    return -1;
  }
  while (p < eomorig && guard < 128) {
    unsigned n = *p;
    if (n == 0) {
      if (!jumped) consumed = (int)(p - comp_dn + 1);
      if (nwritten == 0) {
        exp_dn[0] = '\0';
        return consumed > 0 ? consumed : 1;
      }
      exp_dn[nwritten - 1] = '\0';
      return jumped ? consumed : (int)(p - comp_dn + 1);
    }
    if ((n & NS_CMPRSFLGS) == NS_CMPRSFLGS) {
      int off;
      if (p + 1 >= eomorig) break;
      if (!jumped) consumed = (int)(p - comp_dn + 2);
      off = (int)(((n & ~NS_CMPRSFLGS) << 8) | p[1]);
      if (off < 0 || msg + off >= eomorig) break;
      p = msg + off;
      jumped = 1;
      guard++;
      continue;
    }
    if ((n & NS_CMPRSFLGS) != 0 || p + 1 + n > eomorig) break;
    if (nwritten + (int)n + 1 > length) {
      errno = EMSGSIZE;
      return -1;
    }
    memcpy(exp_dn + nwritten, p + 1, n);
    nwritten += (int)n;
    exp_dn[nwritten++] = '.';
    p += 1 + n;
    guard++;
  }
  errno = EMSGSIZE;
  return -1;
}

int dn_comp(const char* exp_dn, unsigned char* comp_dn, int length,
            unsigned char** dnptrs, unsigned char** lastdnptr) {
  const char* p = exp_dn;
  int off = 0;
  (void)dnptrs;
  (void)lastdnptr;
  if (exp_dn == NULL || comp_dn == NULL || length <= 0) {
    errno = EINVAL;
    return -1;
  }
  if (exp_dn[0] == '\0' || (exp_dn[0] == '.' && exp_dn[1] == '\0')) {
    if (length < 1) return -1;
    comp_dn[0] = 0;
    return 1;
  }
  while (*p != '\0') {
    const char* dot = p;
    int lab;
    while (*dot != '\0' && *dot != '.') dot++;
    lab = (int)(dot - p);
    if (lab <= 0 || lab > NS_MAXLABEL || off + 1 + lab >= length) {
      errno = EMSGSIZE;
      return -1;
    }
    comp_dn[off++] = (unsigned char)lab;
    memcpy(comp_dn + off, p, (size_t)lab);
    off += lab;
    p = *dot == '.' ? dot + 1 : dot;
  }
  if (off + 1 > length) {
    errno = EMSGSIZE;
    return -1;
  }
  comp_dn[off++] = 0;
  return off;
}

int res_mkquery(int op, const char* dname, int class_, int type,
                const unsigned char* data, int datalen,
                const unsigned char* newrr, unsigned char* buf, int buflen) {
  int n;
  (void)data;
  (void)datalen;
  (void)newrr;
  if (dname == NULL || buf == NULL || buflen < NS_HFIXEDSZ + NS_QFIXEDSZ) {
    errno = EINVAL;
    return -1;
  }
  if ((_res.options & RES_INIT) == 0) res_init();
  memset(buf, 0, (size_t)buflen);
  _res.id++;
  buf[0] = (unsigned char)(_res.id >> 8);
  buf[1] = (unsigned char)_res.id;
  buf[2] = (unsigned char)((op & 0x0f) << 3);
  if ((_res.options & RES_RECURSE) != 0) buf[2] |= 0x01;
  buf[5] = 1;
  n = dn_comp(dname, buf + NS_HFIXEDSZ, buflen - NS_HFIXEDSZ - NS_QFIXEDSZ,
              NULL, NULL);
  if (n < 0) return -1;
  buf[NS_HFIXEDSZ + n] = (unsigned char)(type >> 8);
  buf[NS_HFIXEDSZ + n + 1] = (unsigned char)type;
  buf[NS_HFIXEDSZ + n + 2] = (unsigned char)(class_ >> 8);
  buf[NS_HFIXEDSZ + n + 3] = (unsigned char)class_;
  return NS_HFIXEDSZ + n + NS_QFIXEDSZ;
}

int res_send(const unsigned char* msg, int msglen, unsigned char* answer,
             int anslen) {
  int i;
  if (msg == NULL || answer == NULL || msglen <= 0 || anslen <= 0) {
    errno = EINVAL;
    return -1;
  }
  if ((_res.options & RES_INIT) == 0) res_init();
  for (i = 0; i < _res.nscount; i++) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct pollfd pfd;
    int n;
    int attempt;
    if (fd < 0) return -1;
    for (attempt = 0; attempt < _res.retry; attempt++) {
      if (sendto(fd, msg, (size_t)msglen, 0,
                 (struct sockaddr*)&_res.nsaddr_list[i],
                 sizeof(_res.nsaddr_list[i])) != msglen) {
        continue;
      }
      pfd.fd = fd;
      pfd.events = POLLIN;
      pfd.revents = 0;
      if (poll(&pfd, 1, _res.retrans * 1000) <= 0) continue;
      n = (int)recvfrom(fd, answer, (size_t)anslen, 0, NULL, NULL);
      if (n > 0) {
        close(fd);
        return n;
      }
    }
    close(fd);
  }
  errno = ETIMEDOUT;
  return -1;
}

int res_query(const char* dname, int class_, int type, unsigned char* answer,
              int anslen) {
  unsigned char query[NS_PACKETSZ];
  int qlen = res_mkquery(0, dname, class_, type, NULL, 0, NULL, query,
                         (int)sizeof(query));
  int n;
  if (qlen < 0) return -1;
  n = res_send(query, qlen, answer, anslen);
  if (n < 0) {
    SetHErrno(TRY_AGAIN);
    return -1;
  }
  if (n < NS_HFIXEDSZ) {
    SetHErrno(NO_RECOVERY);
    return -1;
  }
  if ((answer[3] & 0x0f) == 3) {
    SetHErrno(HOST_NOT_FOUND);
    return -1;
  }
  if ((answer[3] & 0x0f) != 0) {
    SetHErrno(NO_RECOVERY);
    return -1;
  }
  return n;
}

int res_search(const char* dname, int class_, int type, unsigned char* answer,
               int anslen) {
  int n = res_query(dname, class_, type, answer, anslen);
  int i;
  if (n >= 0) return n;
  if (dname == NULL || strchr(dname, '.') != NULL) return n;
  if ((_res.options & RES_INIT) == 0) res_init();
  for (i = 0; i < MAXDNSRCH && _res.dnsrch[i] != NULL; i++) {
    char full[NS_MAXDNAME];
    size_t a = strlen(dname);
    size_t b = strlen(_res.dnsrch[i]);
    if (a + 1 + b + 1 > sizeof(full)) continue;
    memcpy(full, dname, a);
    full[a] = '.';
    memcpy(full + a + 1, _res.dnsrch[i], b + 1);
    n = res_query(full, class_, type, answer, anslen);
    if (n >= 0) return n;
  }
  return -1;
}

void res_close(void) {
  _res._vcsock = -1;
}

#endif
