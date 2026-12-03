/*
 * DaveOS libc wrappers: real svc calls for fork/eventfd/epoll/… .
 * Built only when compiling with -target aarch64-unknown-daveos-davecc.
 */

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/epoll.h>
#include <pty.h>
#include <sched.h>
#include <sys/prctl.h>
#include <syslog.h>
#include <sys/inotify.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/time.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <syscall.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#if defined(__DAVECC_DAVEOS__)

#include <davecc_daveos_syscalls.h>
#include <vdso_daveos.h>

/* Negative errno (-DAVEOS_E*, e.g. -EINTR) in x0; bare -1 means EIO. */
static int Fail(long result) {
  if (result >= 0) return (int)result;
  errno = result == -1 ? EIO : (int)-result;
  return -1;
}

static long FailLong(long result) {
  if (result >= 0) return result;
  errno = result == -1 ? EIO : (int)-result;
  return -1;
}

/* Calls that return -errno (DAVEOS_E*) in x0; -1 alone means EIO. */
static long FailErrno(long result) {
  if (result >= 0) return result;
  errno = result == -1 ? EIO : (int)-result;
  return -1;
}

/* POSIX sigset bit (sig-1) <-> DaveOS mask bit (sig). */
static unsigned SigsetToDave(sigset_t set) {
  unsigned mask = 0;
  for (int sig = 1; sig < 32; sig++) {
    if ((set & ((sigset_t)1 << (sig - 1))) != 0) {
      mask |= 1u << sig;
    }
  }
  return mask;
}

static sigset_t DaveToSigset(unsigned mask) {
  sigset_t set = 0;
  for (int sig = 1; sig < 32; sig++) {
    if ((mask & (1u << sig)) != 0) {
      set |= (sigset_t)1 << (sig - 1);
    }
  }
  return set;
}

pid_t fork(void) {
  return (pid_t)FailErrno(syscall(SYS_clone, (long)SIGCHLD, 0, 0, 0, 0));
}

long daveos_clone(unsigned long flags, void* child_stack, int* parent_tid,
                  void* tls, int* child_tid) {
  return FailErrno(syscall(SYS_clone, (long)flags, child_stack,
                           parent_tid, tls, child_tid));
}

int pidfd_open(int pid, unsigned int flags) {
  return Fail(syscall(SYS_pidfd_open, (long)pid, (long)flags));
}

int pidfd_send_signal(int pidfd, int sig, void* info, unsigned int flags) {
  return Fail(syscall(SYS_pidfd_send_signal, (long)pidfd, (long)sig,
                      info, (long)flags));
}

/* Descriptions of the signals this target defines (glibc wording).  Signals
 * whose macros are absent from this target's signal.h are not described. */
char* strsignal(int sig) {
  switch (sig) {
    case SIGHUP: return "Hangup";
    case SIGINT: return "Interrupt";
    case SIGQUIT: return "Quit";
    case SIGILL: return "Illegal instruction";
    case SIGTRAP: return "Trace/breakpoint trap";
    case SIGABRT: return "Aborted";
    case SIGBUS: return "Bus error";
    case SIGFPE: return "Floating point exception";
    case SIGKILL: return "Killed";
    case SIGUSR1: return "User defined signal 1";
    case SIGSEGV: return "Segmentation fault";
    case SIGUSR2: return "User defined signal 2";
    case SIGPIPE: return "Broken pipe";
    case SIGALRM: return "Alarm clock";
    case SIGTERM: return "Terminated";
    case SIGCHLD: return "Child exited";
    case SIGCONT: return "Continued";
    case SIGSTOP: return "Stopped (signal)";
    case SIGTSTP: return "Stopped";
    case SIGWINCH: return "Window changed";
    default: return "Unknown signal";
  }
}

pid_t setsid(void) {
  return (pid_t)FailLong(syscall(SYS_setsid));
}

int setpgid(pid_t pid, pid_t pgid) {
  return (int)FailErrno(syscall(SYS_setpgid, (long)pid, (long)pgid));
}

pid_t getpgid(pid_t pid) {
  return (pid_t)FailErrno(syscall(SYS_getpgid, (long)pid));
}

pid_t getpgrp(void) { return getpgid(0); }

pid_t tcgetpgrp(int fd) {
  pid_t pg = 0;
  if (ioctl(fd, TIOCGPGRP, &pg) < 0) {
    return (pid_t)-1;
  }
  return pg;
}

int tcsetpgrp(int fd, pid_t pgrp) {
  return ioctl(fd, TIOCSPGRP, &pgrp);
}

pid_t waitpid(pid_t pid, int* status, int options) {
  long result = syscall(SYS_wait4, (long)pid, status, (long)options, 0);
  /* WNOHANG may return 0; treat as success. */
  return (pid_t)FailLong(result);
}

int waitid(idtype_t idtype, id_t id, siginfo_t* infop, int options) {
  return Fail(syscall(SYS_waitid, (long)idtype, (long)id, infop,
                      (long)options));
}

int kill(pid_t pid, int signal_number) {
  return Fail(syscall(SYS_kill, (long)pid, signal_number));
}

long ptrace(int request, pid_t pid, void* addr, void* data) {
  long result =
      syscall(SYS_ptrace, (long)request, (long)pid, (long)(uintptr_t)addr,
              (long)(uintptr_t)data);
  /* PEEK* returns a memory word; any bit pattern is valid. */
  if (request == PTRACE_PEEKTEXT || request == PTRACE_PEEKDATA) {
    return result;
  }
  return FailLong(result);
}

int sigaction(int signal_number, const struct sigaction* action,
              struct sigaction* old_action) {
  /* DaveOS supports signals 1..31 (DAVEOS_NSIG=32). Libc NSIG is 65 to match
   * Linux headers; StageZero resets 1..NSIG-1 and ignores EINVAL. Map
   * out-of-range / uncatchable signals to EINVAL so the child does not
   * _exit(1) before the startup-pipe write (seen as "Process … failed to
   * start"). */
  if (signal_number < 1 || signal_number >= 32 || signal_number == SIGKILL ||
      signal_number == SIGSTOP) {
    errno = EINVAL;
    return -1;
  }
  struct daveos_sigaction neu;
  struct daveos_sigaction old;
  memset(&neu, 0, sizeof(neu));
  memset(&old, 0, sizeof(old));
  if (action != NULL) {
    neu.sa_handler = (unsigned long long)(uintptr_t)action->sa_handler;
    neu.sa_mask = SigsetToDave(action->sa_mask);
    neu.sa_flags = (unsigned)action->sa_flags;
  }
  long result = syscall(SYS_rt_sigaction, signal_number,
                        action != NULL ? &neu : (void*)0,
                        old_action != NULL ? &old : (void*)0);
  if (result < 0) {
    errno = EIO;
    return -1;
  }
  if (old_action != NULL) {
    memset(old_action, 0, sizeof(*old_action));
    old_action->sa_handler = (void (*)(int))(uintptr_t)old.sa_handler;
    old_action->sa_mask = DaveToSigset(old.sa_mask);
    old_action->sa_flags = (int)old.sa_flags;
  }
  return 0;
}

int pthread_sigmask(int how, const sigset_t* set, sigset_t* oldset) {
  unsigned neu = set != NULL ? SigsetToDave(*set) : 0;
  unsigned old = 0;
  long result = syscall(SYS_rt_sigprocmask, how,
                        set != NULL ? &neu : (void*)0,
                        oldset != NULL ? &old : (void*)0);
  if (result < 0) {
    errno = EIO;
    return -1;
  }
  if (oldset != NULL) {
    *oldset = DaveToSigset(old);
  }
  return 0;
}

int sigprocmask(int how, const sigset_t* set, sigset_t* oldset) {
  return pthread_sigmask(how, set, oldset);
}

int sigaltstack(const stack_t* stack, stack_t* old_stack) {
  return Fail(syscall(SYS_sigaltstack, stack, old_stack));
}

int eventfd(unsigned int initval, int flags) {
  return Fail(syscall(SYS_eventfd2, (long)initval, flags));
}

int timerfd_create(int clockid, int flags) {
  return Fail(syscall(SYS_timerfd_create, clockid, flags));
}

int timerfd_settime(int fd, int flags, const struct itimerspec* new_value,
                    struct itimerspec* old_value) {
  return Fail(syscall(SYS_timerfd_settime, fd, flags, new_value,
                      old_value));
}

int timerfd_gettime(int fd, struct itimerspec* curr_value) {
  return Fail(syscall(SYS_timerfd_gettime, fd, curr_value));
}

int gettimeofday(struct timeval* tv, void* tz) {
  if (tv == NULL) {
    errno = EFAULT;
    return -1;
  }
  {
    int host_rc = __daveos_host_gettimeofday(tv, tz);
    if (host_rc <= 0) {
      if (host_rc < 0) {
        errno = -host_rc;
        return -1;
      }
      return 0;
    }
  }
  {
    int vdso_rc = __daveos_vdso_gettimeofday(tv, tz);
    if (vdso_rc <= 0) {
      if (vdso_rc < 0) {
        errno = -vdso_rc;
        return -1;
      }
      return 0;
    }
  }
  return Fail(syscall(SYS_gettimeofday, tv, tz));
}

int epoll_create(int size) {
  (void)size;
  return epoll_create1(0);
}

int epoll_create1(int flags) {
  return Fail(syscall(SYS_epoll_create1, flags));
}

int epoll_ctl(int epfd, int op, int fd, struct epoll_event* event) {
  return Fail(syscall(SYS_epoll_ctl, epfd, op, fd, event));
}

int epoll_wait(int epfd, struct epoll_event* events, int maxevents,
               int timeout) {
  return Fail(syscall(SYS_epoll_pwait, epfd, events, maxevents, timeout, 0, 0));
}

int select(int nfds, fd_set* readfds, fd_set* writefds, fd_set* exceptfds,
           struct timeval* timeout) {
  if (nfds < 0 || nfds > DAVEOS_FD_SETSIZE) {
    errno = EINVAL;
    return -1;
  }
  struct daveos_fd_set r, w, e;
  memset(&r, 0, sizeof(r));
  memset(&w, 0, sizeof(w));
  memset(&e, 0, sizeof(e));
  if (readfds != NULL) {
    memcpy(r.bits, readfds->fds_bits, sizeof(r.bits));
  }
  if (writefds != NULL) {
    memcpy(w.bits, writefds->fds_bits, sizeof(w.bits));
  }
  if (exceptfds != NULL) {
    memcpy(e.bits, exceptfds->fds_bits, sizeof(e.bits));
  }
  long result =
      syscall(DAVEOS_SYS_SELECT, nfds, readfds != NULL ? &r : (void*)0,
              writefds != NULL ? &w : (void*)0,
              exceptfds != NULL ? &e : (void*)0, timeout);
  if (result < 0) {
    errno = result == -1 ? EIO : (int)-result;
    return -1;
  }
  if (readfds != NULL) {
    FD_ZERO(readfds);
    memcpy(readfds->fds_bits, r.bits, sizeof(r.bits));
  }
  if (writefds != NULL) {
    FD_ZERO(writefds);
    memcpy(writefds->fds_bits, w.bits, sizeof(w.bits));
  }
  if (exceptfds != NULL) {
    FD_ZERO(exceptfds);
    memcpy(exceptfds->fds_bits, e.bits, sizeof(e.bits));
  }
  return (int)result;
}

int execve(const char* path, char** argv, char** envp) {
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_execve, path, argv, envp));
}

int execv(const char* path, char** argv) {
  return execve(path, argv, environ);
}

int daveos_exec(const char* path) {
  char* argv[2];
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  argv[0] = (char*)path;
  argv[1] = NULL;
  return execve(path, argv, environ);
}

int execl(const char* path, ...) {
  char* argv[64];
  va_list ap;
  size_t n = 0;
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  va_start(ap, path);
  while (n < 63) {
    char* a = va_arg(ap, char*);
    argv[n++] = a;
    if (a == NULL) {
      break;
    }
  }
  va_end(ap);
  if (n == 63 && argv[62] != NULL) {
    errno = E2BIG;
    return -1;
  }
  return execve(path, argv, environ);
}

int execle(const char* path, ...) {
  char* argv[64];
  char** envp;
  va_list ap;
  size_t n = 0;
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  va_start(ap, path);
  while (n < 63) {
    char* a = va_arg(ap, char*);
    argv[n++] = a;
    if (a == NULL) {
      break;
    }
  }
  envp = va_arg(ap, char**);
  va_end(ap);
  if (n == 63 && argv[62] != NULL) {
    errno = E2BIG;
    return -1;
  }
  return execve(path, argv, envp);
}

int execvp(const char* file, char** argv) {
  char scratch[512];
  const char* path;
  if (file == NULL || argv == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (strchr(file, '/') != NULL) {
    return execve(file, argv, environ);
  }
  path = getenv("PATH");
  if (path == NULL || path[0] == '\0') {
    path = "/";
  }
  while (*path) {
    const char* colon = strchr(path, ':');
    size_t len = colon ? (size_t)(colon - path) : strlen(path);
    size_t flen = strlen(file);
    if (len + 1 + flen + 1 > sizeof(scratch)) {
      errno = ENAMETOOLONG;
      return -1;
    }
    if (len == 0) {
      /* empty PATH component => cwd */
      memcpy(scratch, file, flen + 1);
    } else {
      memcpy(scratch, path, len);
      scratch[len] = '/';
      memcpy(scratch + len + 1, file, flen + 1);
    }
    execve(scratch, argv, environ);
    /* DaveOS maps most failures to EIO; keep searching PATH. */
    if (colon == NULL) {
      break;
    }
    path = colon + 1;
  }
  errno = ENOENT;
  return -1;
}

int execlp(const char* file, ...) {
  char* argv[64];
  va_list ap;
  size_t n = 0;
  if (file == NULL) {
    errno = EINVAL;
    return -1;
  }
  va_start(ap, file);
  while (n < 63) {
    char* a = va_arg(ap, char*);
    argv[n++] = a;
    if (a == NULL) {
      break;
    }
  }
  va_end(ap);
  if (n == 63 && argv[62] != NULL) {
    errno = E2BIG;
    return -1;
  }
  return execvp(file, argv);
}

int init_module(const char* path) {
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_init_module, path));
}

int delete_module(const char* name) {
  if (name == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_delete_module, name));
}

int daveos_netif(int op, struct daveos_netif* nif) {
  if (nif == NULL || (op != DAVEOS_NETIF_GET && op != DAVEOS_NETIF_SET)) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_NETIF, op, nif));
}

int daveos_ping(unsigned addr, unsigned timeout_ms) {
  return Fail(syscall(DAVEOS_SYS_PING, (long)addr, (long)timeout_ms));
}

int daveos_netif6(int op, struct daveos_netif6* nif) {
  if (nif == NULL || (op != DAVEOS_NETIF_GET && op != DAVEOS_NETIF_SET)) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_NETIF6, op, nif));
}

int daveos_ping6(const unsigned char addr[16], unsigned timeout_ms) {
  if (addr == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_PING6, addr, (long)timeout_ms));
}

int daveos_netstat(struct daveos_sockinfo* buf, int max) {
  return Fail(syscall(DAVEOS_SYS_NETSTAT, buf, (long)max));
}

int sendfd(int pipe_fd, int fd) {
  return Fail(syscall(DAVEOS_SYS_SENDFD, pipe_fd, fd));
}

int recvfd(int pipe_fd) {
  return Fail(syscall(DAVEOS_SYS_RECVFD, pipe_fd));
}

int daveos_getprocs(struct daveos_proc_info* buf, int max) {
  if (buf == NULL || max <= 0) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_GETPROCS, buf, max));
}

int daveos_getmounts(struct daveos_mount_info* buf, int max) {
  if (buf == NULL || max <= 0) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_GETMOUNTS, buf, max));
}

int daveos_statfs(const char* path, struct daveos_statfs* buf) {
  if (path == NULL || buf == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_STATFS, path, buf));
}

int mount(const char* source, const char* target, const char* filesystemtype,
          unsigned long mountflags, const void* data) {
  if (source == NULL || target == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_mount, source, target, filesystemtype,
                      mountflags, data));
}

int umount2(const char* target, int flags) {
  if (target == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_umount2, target, flags));
}

int reboot(int magic1, int magic2, int cmd) {
  return Fail(syscall(SYS_reboot, magic1, magic2, cmd));
}

void* sbrk(long increment) {
  long cur = syscall(SYS_brk, 0);
  if (cur < 0) {
    errno = ENOMEM;
    return (void*)-1;
  }
  if (increment == 0) {
    return (void*)(uintptr_t)cur;
  }
  long neu =
      syscall(SYS_brk, (long)((uintptr_t)cur + (uintptr_t)increment));
  if (neu < 0) {
    errno = ENOMEM;
    return (void*)-1;
  }
  return (void*)(uintptr_t)cur;
}

/* Register ABI: x0..x5 = addr,len,prot,flags,fd,offset (matches DaveOS svc). */
void* mmap(void* address, size_t length, int protection, int flags, int fd,
           off_t offset) {
  long result = syscall(SYS_MMAP, address, length, protection, flags, fd,
                        (long)offset);
  if (result < 0) {
    /* Kernel: -DAVEOS_E* (e.g. EEXIST for MAP_FIXED_NOREPLACE); bare -1 is EIO. */
    errno = result == -1 ? EIO : (int)-result;
    return MAP_FAILED;
  }
  return (void*)(uintptr_t)result;
}

int munmap(void* address, size_t length) {
  return Fail(syscall(SYS_MUNMAP, address, length));
}

int mprotect(const void* address, size_t length, int protection) {
  return Fail(syscall(SYS_MPROTECT, address, length, protection));
}

int mlock(const void* addr, size_t len) {
  return Fail(syscall(SYS_mlock, addr, len));
}

int munlock(const void* addr, size_t len) {
  return Fail(syscall(SYS_munlock, addr, len));
}

int mlockall(int flags) {
  return Fail(syscall(SYS_mlockall, flags));
}

int munlockall(void) {
  return Fail(syscall(SYS_munlockall));
}

int prlimit(pid_t pid, int resource, const struct rlimit* new_limit,
            struct rlimit* old_limit) {
  struct daveos_rlimit neu;
  struct daveos_rlimit old;
  if (new_limit != NULL) {
    neu.soft = (unsigned long long)new_limit->rlim_cur;
    neu.hard = (unsigned long long)new_limit->rlim_max;
  }
  long result =
      syscall(SYS_prlimit64, (long)pid, resource,
              new_limit != NULL ? &neu : (void*)0,
              old_limit != NULL ? &old : (void*)0);
  if (result < 0) {
    errno = EINVAL;
    return -1;
  }
  if (old_limit != NULL) {
    old_limit->rlim_cur = (rlim_t)old.soft;
    old_limit->rlim_max = (rlim_t)old.hard;
  }
  return 0;
}

/* Kernel returns 20 - nice on success (Linux raw ABI); the POSIX wrapper
 * hands back the nice value. */
int getpriority(int which, id_t who) {
  long raw = FailErrno(syscall(SYS_getpriority, (long)which, (long)who));
  if (raw < 0) {
    return -1;
  }
  return 20 - (int)raw;
}

int setpriority(int which, id_t who, int prio) {
  return (int)FailErrno(syscall(SYS_setpriority, (long)which, (long)who,
                                (long)prio));
}

int getrlimit(int resource, struct rlimit* limit) {
  if (limit == NULL) {
    errno = EFAULT;
    return -1;
  }
  return prlimit(0, resource, NULL, limit);
}

int setrlimit(int resource, const struct rlimit* limit) {
  if (limit == NULL) {
    errno = EFAULT;
    return -1;
  }
  return prlimit(0, resource, limit, NULL);
}

int daveos_syslimit(int which, unsigned long long* new_limit,
                    unsigned long long* old_limit) {
  return Fail(syscall(DAVEOS_SYS_SYSLIMIT, which, new_limit, old_limit));
}

static char dl_error_buf[64];
static int dl_error_set;

static void dl_clear(void) { dl_error_set = 0; }

static void dl_set(const char* msg) {
  size_t i = 0;
  if (msg == NULL) {
    msg = "dynamic loading failed";
  }
  while (msg[i] != '\0' && i + 1 < sizeof(dl_error_buf)) {
    dl_error_buf[i] = msg[i];
    i++;
  }
  dl_error_buf[i] = '\0';
  dl_error_set = 1;
}

/* DAVEOS_ENOENT is 1, so a NotFound result arrives as -1. Other failures
 * are a negated errno (EIO is -11). */
static int dl_guest_errno(long result) {
  if (result == -1) return ENOENT;
  return (int)-result;
}

static int dl_fail(long result, const char* msg) {
  errno = dl_guest_errno(result);
  dl_set(msg);
  return -1;
}

static const char* dl_open_msg(int err) {
  if (err == ENOENT) return "file not found";
  if (err == EINVAL) return "invalid argument";
  if (err == ENOMEM) return "out of memory";
  if (err == EFAULT) return "bad address";
  return "dynamic loading failed";
}

static void dl_run_fini(const struct daveos_dlclose_info* info) {
  typedef void (*dl_fini_fn)(void);
  unsigned long long n;
  dl_fini_fn* fns;
  if (info->fini_array != 0 && info->fini_count != 0) {
    fns = (dl_fini_fn*)(uintptr_t)info->fini_array;
    n = info->fini_count;
    if (n > 64) n = 64;
    while (n > 0) {
      n--;
      if (fns[n] != NULL) fns[n]();
    }
  }
  if (info->fini != 0) {
    ((dl_fini_fn)(uintptr_t)info->fini)();
  }
}

void* dlopen(const char* path, int mode) {
  long h;
  dl_clear();
  if (path == NULL) {
    errno = EINVAL;
    dl_set("invalid argument");
    return NULL;
  }
  h = syscall(DAVEOS_SYS_DLOPEN, path, mode);
  if (h < 0) {
    (void)dl_fail(h, dl_open_msg(dl_guest_errno(h)));
    return NULL;
  }
  return (void*)(uintptr_t)h;
}

void* dlsym(void* handle, const char* symbol) {
  long addr;
  dl_clear();
  if (symbol == NULL) {
    errno = EINVAL;
    dl_set("invalid argument");
    return NULL;
  }
  addr = syscall(DAVEOS_SYS_DLSYM, handle, symbol);
  if (addr < 0) {
    int err = dl_guest_errno(addr);
    if (err == ENOENT) {
      (void)dl_fail(addr, "symbol not found");
    } else {
      (void)dl_fail(addr, dl_open_msg(err));
    }
    return NULL;
  }
  return (void*)(uintptr_t)addr;
}

int dlclose(void* handle) {
  struct daveos_dlclose_info info;
  long r;
  dl_clear();
  if (handle == NULL) {
    errno = EINVAL;
    dl_set("invalid argument");
    return -1;
  }
  memset(&info, 0, sizeof(info));
  r = syscall(DAVEOS_SYS_DLCLOSE, handle, &info);
  if (r < 0) {
    return dl_fail(r, "bad handle");
  }
  if (r == 1) {
    dl_run_fini(&info);
    r = syscall(DAVEOS_SYS_DLCLOSE, handle, 0);
    if (r < 0) {
      return dl_fail(r, "bad handle");
    }
  }
  return 0;
}

char* dlerror(void) {
  if (!dl_error_set) return NULL;
  dl_error_set = 0;
  return dl_error_buf;
}

static long sysconf_rlimit_soft(int resource, long fallback) {
  struct rlimit lim;
  if (getrlimit(resource, &lim) != 0) {
    return fallback;
  }
  if (lim.rlim_cur == RLIM_INFINITY) {
    return fallback;
  }
  return (long)lim.rlim_cur;
}

static long sysconf_meminfo(int which) {
  struct daveos_meminfo info;
  if (syscall(DAVEOS_SYS_GETMEMINFO, &info) < 0) {
    errno = EIO;
    return -1;
  }
  if (which == 0) {
    return (long)info.total_pages;
  }
  return (long)info.free_pages;
}

/*
 * DaveOS sysconf. Option names return 1 when supported, -1 with errno
 * unchanged when not. Invalid names return -1 with errno=EINVAL.
 * PAGE_SIZE / CLK_TCK / OPEN_MAX / CHILD_MAX / PHYS_PAGES match the kernel.
 */
long sysconf(int name) {
  switch (name) {
    case _SC_ARG_MAX:
      return 131072; /* 128 KiB; matches exec string budget in practice */
    case _SC_CHILD_MAX:
      return sysconf_rlimit_soft(RLIMIT_NPROC, DAVEOS_PID_MAX_DEFAULT);
    case _SC_CLK_TCK:
      return 100; /* 10 ms scheduler tick */
    case _SC_NGROUPS_MAX:
      return 0;
    case _SC_OPEN_MAX:
      return sysconf_rlimit_soft(RLIMIT_NOFILE, DAVEOS_NOFILE_SOFT_DEFAULT);
    case _SC_STREAM_MAX:
      return sysconf_rlimit_soft(RLIMIT_NOFILE, DAVEOS_NOFILE_SOFT_DEFAULT);
    case _SC_TZNAME_MAX:
      return 6;
    case _SC_JOB_CONTROL:
    case _SC_SAVED_IDS:
    case _SC_REALTIME_SIGNALS:
    case _SC_ASYNCHRONOUS_IO:
    case _SC_PRIORITIZED_IO:
    case _SC_SYNCHRONIZED_IO:
    case _SC_FSYNC:
    case _SC_MEMLOCK:
    case _SC_MEMLOCK_RANGE:
    case _SC_MESSAGE_PASSING:
    case _SC_SEMAPHORES:
    case _SC_SPAWN:
      return -1; /* not supported; errno unchanged */
    case _SC_THREADS:
      return 1;
    case _SC_PRIORITY_SCHEDULING:
    case _SC_TIMERS:
    case _SC_MAPPED_FILES:
    case _SC_MEMORY_PROTECTION:
    case _SC_SHARED_MEMORY_OBJECTS:
    case _SC_POLL:
    case _SC_SELECT:
    case _SC_MONOTONIC_CLOCK:
    case _SC_SHELL:
    case _SC_REGEXP:
    case _SC_XOPEN_SHM:
      return 1;
    case _SC_VERSION:
    case _SC_2_VERSION:
      return 200809L;
    case _SC_PAGESIZE:
      return 4096;
    case _SC_RTSIG_MAX:
      return 0;
    case _SC_SIGQUEUE_MAX:
      return 0;
    case _SC_TIMER_MAX:
      return 64;
    case _SC_BC_BASE_MAX:
      return 99;
    case _SC_BC_DIM_MAX:
      return 2048;
    case _SC_BC_SCALE_MAX:
      return 99;
    case _SC_BC_STRING_MAX:
      return 1000;
    case _SC_COLL_WEIGHTS_MAX:
      return 2;
    case _SC_EXPR_NEST_MAX:
      return 32;
    case _SC_LINE_MAX:
      return 2048;
    case _SC_RE_DUP_MAX:
      return 255;
    case _SC_IOV_MAX:
      return 1024;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
      return 1;
    case _SC_PHYS_PAGES:
      return sysconf_meminfo(0);
    case _SC_AVPHYS_PAGES:
      return sysconf_meminfo(1);
    case _SC_ATEXIT_MAX:
      return 32;
    case _SC_GETPW_R_SIZE_MAX:
    case _SC_GETGR_R_SIZE_MAX:
      return -1; /* indeterminate */
    case _SC_LOGIN_NAME_MAX:
      return 256;
    case _SC_TTY_NAME_MAX:
      return 32;
    case _SC_HOST_NAME_MAX:
      return 64;
    case _SC_THREAD_THREADS_MAX:
      return 4096; /* DAVEOS_THREADS_CAP */
    case _SC_XOPEN_VERSION:
      return 700;
    case _SC_XOPEN_UNIX:
      return 1;
    default:
      errno = EINVAL;
      return -1;
  }
}

int isatty(int fd) {
  struct {
    uint16_t rows;
    uint16_t columns;
    uint16_t xpixel;
    uint16_t ypixel;
  } window;
  if (syscall(SYS_ioctl, (long)fd, (long)DAVEOS_TIOCGWINSZ, &window) ==
      0) {
    return 1;
  }
  errno = ENOTTY;
  return 0;
}

ssize_t pread(int fd, void* buffer, size_t size, off_t offset) {
  return (ssize_t)FailErrno(syscall(SYS_pread64, (long)fd, buffer, (long)size,
                                    (long)offset));
}

ssize_t pwrite(int fd, const void* buffer, size_t size, off_t offset) {
  return (ssize_t)FailErrno(syscall(SYS_pwrite64, (long)fd, buffer, (long)size,
                                    (long)offset));
}

unsigned sleep(unsigned seconds) {
  while (seconds > 0) {
    unsigned chunk = seconds > 1000000u ? 1000000u : seconds;
    struct {
      long long tv_sec;
      long long tv_nsec;
    } ts;
    ts.tv_sec = (long long)chunk;
    ts.tv_nsec = 0;
    if (syscall(SYS_ppoll, (void*)0, 0L, &ts, 0, 8) < 0) {
      return seconds;
    }
    seconds -= chunk;
  }
  return 0;
}

int system(const char* command) {
  if (command == NULL) {
    struct stat st;
    return stat("/bin/sh", &st) == 0 ? 1 : 0;
  }
  pid_t pid = fork();
  if (pid < 0) {
    return -1;
  }
  if (pid == 0) {
    char* argv[4];
    argv[0] = (char*)"/bin/sh";
    argv[1] = (char*)"-c";
    argv[2] = (char*)command;
    argv[3] = NULL;
    execve("/bin/sh", argv, environ);
    _exit(127);
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      return -1;
    }
  }
  return status;
}

static int Unsupported(void) {
  errno = ENOTSUP;
  return -1;
}

/* Pseudo terminals. The kernel gives each master a slave index (TIOCGPTN);
 * the slave is /dev/pts/<index>. */
static int DaveosIoctl(int fd, unsigned long request, void* arg) {
  if (syscall(SYS_ioctl, (long)fd, (long)request, arg) < 0) {
    errno = ENOTTY;
    return -1;
  }
  return 0;
}

int posix_openpt(int flags) { return open("/dev/ptmx", flags); }

int grantpt(int fd) {
  unsigned int index = 0;
  return DaveosIoctl(fd, DAVEOS_TIOCGPTN, &index);
}

int unlockpt(int fd) {
  int zero = 0;
  return DaveosIoctl(fd, DAVEOS_TIOCSPTLCK, &zero);
}

int ptsname_r(int fd, char* buf, size_t buflen) {
  unsigned int index = 0;
  if (DaveosIoctl(fd, DAVEOS_TIOCGPTN, &index) < 0) {
    return errno;
  }
  int n = snprintf(buf, buflen, "/dev/pts/%u", index);
  if (n < 0 || (size_t)n >= buflen) {
    return ERANGE;
  }
  return 0;
}

char* ptsname(int fd) {
  static char name[32];
  int rc = ptsname_r(fd, name, sizeof(name));
  if (rc != 0) {
    errno = rc;
    return NULL;
  }
  return name;
}

int openpty(int* amaster, int* aslave, char* name,
            const struct termios* termp, const struct winsize* winp) {
  int master = posix_openpt(O_RDWR | O_NOCTTY);
  if (master < 0) {
    return -1;
  }
  char path[32];
  if (grantpt(master) < 0 || unlockpt(master) < 0 ||
      ptsname_r(master, path, sizeof(path)) != 0) {
    int saved = errno;
    close(master);
    errno = saved;
    return -1;
  }
  int slave = open(path, O_RDWR | O_NOCTTY);
  if (slave < 0) {
    int saved = errno;
    close(master);
    errno = saved;
    return -1;
  }
  if ((termp != NULL && DaveosIoctl(slave, DAVEOS_TCSETS, (void*)termp) < 0) ||
      (winp != NULL && DaveosIoctl(slave, DAVEOS_TIOCSWINSZ, (void*)winp) < 0)) {
    int saved = errno;
    close(master);
    close(slave);
    errno = saved;
    return -1;
  }
  if (name != NULL) {
    strcpy(name, path);
  }
  *amaster = master;
  *aslave = slave;
  return 0;
}

int prctl(int option, unsigned long arg2, unsigned long arg3,
          unsigned long arg4, unsigned long arg5) {
  return (int)FailErrno(syscall(SYS_prctl, (long)option, (long)arg2,
                                (long)arg3, (long)arg4, (long)arg5));
}

int sched_setscheduler(int pid, int policy, const struct sched_param* param) {
  if (param == NULL) {
    errno = EINVAL;
    return -1;
  }
  return (int)FailErrno(syscall(SYS_sched_setscheduler, (long)pid, (long)policy,
                                param));
}

int sched_getscheduler(int pid) {
  return (int)FailErrno(syscall(SYS_sched_getscheduler, (long)pid));
}

int sched_setaffinity(int pid, unsigned long cpusetsize, const cpu_set_t* mask) {
  return (int)FailErrno(syscall(SYS_sched_setaffinity, (long)pid,
                                (long)cpusetsize, (long)mask));
}

int sched_getaffinity(int pid, unsigned long cpusetsize, cpu_set_t* mask) {
  /* The kernel returns the mask size; the POSIX result is 0. */
  return FailErrno(syscall(SYS_sched_getaffinity, (long)pid,
                           (long)cpusetsize, (long)mask)) < 0
             ? -1
             : 0;
}

void openlog(const char* ident, int option, int facility) {
  (void)ident;
  (void)option;
  (void)facility;
}

void syslog(int priority, const char* format, ...) {
  va_list ap;
  (void)priority;
  va_start(ap, format);
  vfprintf(stderr, format, ap);
  va_end(ap);
  fputc('\n', stderr);
}

void closelog(void) {}

int inotify_init(void) { return Unsupported(); }

int inotify_init1(int flags) {
  (void)flags;
  return Unsupported();
}

int inotify_add_watch(int fd, const char* pathname, unsigned int mask) {
  (void)fd;
  (void)pathname;
  (void)mask;
  return Unsupported();
}

int inotify_rm_watch(int fd, int wd) {
  (void)fd;
  (void)wd;
  return Unsupported();
}

/* Terminal attributes live in the kernel: the console keeps a stored
 * (advisory) copy, and pty slaves run the line discipline. */
int tcgetattr(int fd, struct termios* termios_p) {
  if (termios_p == NULL) {
    errno = EINVAL;
    return -1;
  }
  return DaveosIoctl(fd, DAVEOS_TCGETS, termios_p);
}

int tcsetattr(int fd, int actions, const struct termios* termios_p) {
  unsigned long request = 0;
  if (termios_p == NULL) {
    errno = EINVAL;
    return -1;
  }
  switch (actions) {
    case TCSANOW:
      request = DAVEOS_TCSETS;
      break;
    case TCSADRAIN:
      request = DAVEOS_TCSETSW;
      break;
    case TCSAFLUSH:
      request = DAVEOS_TCSETSF;
      break;
    default:
      errno = EINVAL;
      return -1;
  }
  return DaveosIoctl(fd, request, (void*)termios_p);
}

void cfmakeraw(struct termios* t) {
  t->c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL |
                  IXON);
  t->c_oflag &= ~OPOST;
  t->c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
  t->c_cflag &= ~(CSIZE | PARENB);
  t->c_cflag |= CS8;
  t->c_cc[VMIN] = 1;
  t->c_cc[VTIME] = 0;
}

#endif /* __DAVECC_DAVEOS__ */
