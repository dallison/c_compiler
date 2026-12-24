/*
 * DaveOS libc wrappers: real svc calls for fork/eventfd/epoll/… .
 * Built only when compiling with -target aarch64-unknown-daveos-davecc.
 */

#include <davecc_rtld.h>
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
#include <sys/statfs.h>
#include <sys/sendfile.h>
#include <sys/statvfs.h>
#include <sys/xattr.h>
#include <sys/timerfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <syscall.h>
#include <termios.h>
#include <sys/times.h>
#include <sys/sysinfo.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <time.h>
#include <unistd.h>
#include <utmpx.h>
#include <fcntl.h>
#include <langinfo.h>
#include <limits.h>
#include <pwd.h>
#include <sys/random.h>
#include <sys/uio.h>

#if defined(__DAVECC_DAVEOS__)

#include <davecc_daveos_syscalls.h>
#include <pthread.h>
#include <sys/pidfd.h>
#include <vdso_daveos.h>

void __davecc_cancel_fork_child(void);

/* Negative errno in x0. DAVEOS_ENOENT is 1, so -1 is ENOENT. */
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

/* Calls that return -errno (DAVEOS_E*) in x0. -1 is ENOENT. */
static long FailErrno(long result) {
  if (result >= 0) return result;
  errno = (int)-result;
  return -1;
}

/*
 * glibc sigset_t is 128 bytes; the kernel mask is the first 64-bit word.
 * Bit (sig-1) represents signal sig (signals 1..64).
 */
static unsigned long long SigsetToDave(const sigset_t* set) {
  return set != NULL ? (unsigned long long)set->__bits[0] : 0;
}

static void DaveToSigset(sigset_t* set, unsigned long long mask) {
  memset(set, 0, sizeof(*set));
  set->__bits[0] = (unsigned long)mask;
}

void __davecc_exit_fork_prepare(void);
void __davecc_exit_fork_done(void);

pid_t fork(void) {
  const struct DaveRtld* rtld = __davecc_rtld;
  if (rtld != NULL) {
    rtld->fork_prepare();
  }
  __davecc_exit_fork_prepare();
  long result = syscall(SYS_clone, (long)SIGCHLD, 0, 0, 0, 0);
  __davecc_exit_fork_done();
  if (rtld != NULL) {
    rtld->fork_done(result == 0);
  }
  if (result == 0) {
    __davecc_cancel_fork_child();
  }
  return (pid_t)FailErrno(result);
}

void __davecc_cancel_fork_child(void);

#if defined(__DAVECC_DAVEOS__)
/* glibc-style clone: the child calls |fn|(|arg|) on |child_stack| and exits.
 * DaveCC puts asm inputs in x0, x1, ... and the output in x9. The movs put
 * the Linux clone arguments in x0–x4 and the number in x8 before the svc. */
int clone(int (*fn)(void*), void* child_stack, int flags, void* arg, ...) {
  unsigned long ptid = 0;
  unsigned long tls = 0;
  unsigned long ctid = 0;
  unsigned long* slot;
  uintptr_t top;
  long result;
  va_list ap;

  if (fn == NULL || child_stack == NULL) {
    errno = EINVAL;
    return -1;
  }
  va_start(ap, arg);
  if ((flags & (CLONE_PARENT_SETTID | CLONE_PIDFD)) != 0) {
    ptid = (unsigned long)va_arg(ap, void*);
  }
  if ((flags & CLONE_SETTLS) != 0) {
    tls = (unsigned long)va_arg(ap, void*);
  }
  if ((flags & (CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID)) != 0) {
    ctid = (unsigned long)va_arg(ap, void*);
  }
  va_end(ap);

  top = (uintptr_t)child_stack;
  if (top < 16 || (top & 15u) != 0) {
    errno = EINVAL;
    return -1;
  }
  top -= 16;
  slot = (unsigned long*)top;
  slot[0] = (unsigned long)fn;
  slot[1] = (unsigned long)arg;

  __asm__ volatile(
      "mov x11, %1\n"
      "mov x8, %6\n"
      "mov x0, %1\n"
      "mov x1, %2\n"
      "mov x2, %3\n"
      "mov x3, %4\n"
      "mov x4, %5\n"
      "svc #0\n"
      "cbnz x0, 1f\n"
      "tbz x11, #16, 2f\n"
      "b 3f\n"
      "2:\n"
      "bl __davecc_cancel_fork_child\n"
      "3:\n"
      "ldr x9, [sp]\n"
      "ldr x0, [sp, #8]\n"
      "add sp, sp, #16\n"
      "blr x9\n"
      "mov x8, %7\n"
      "svc #0\n"
      "1:\n"
      "mov %0, x0\n"
      : "=r"(result)
      : "r"((long)flags), "r"((long)top), "r"((long)ptid), "r"((long)tls),
        "r"((long)ctid), "r"((long)SYS_clone), "r"((long)SYS_exit)
      : "x8", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18",
        "x30", "memory", "cc");
  return (int)FailErrno(result);
}
#endif

pid_t vfork(void) {
  int pipes[2];
  pid_t pid;
  char byte;
  if (pipe2(pipes, O_CLOEXEC) != 0) {
    return -1;
  }
  pid = fork();
  if (pid < 0) {
    int saved = errno;
    close(pipes[0]);
    close(pipes[1]);
    errno = saved;
    return -1;
  }
  if (pid == 0) {
    close(pipes[0]);
    /* The write end is CLOEXEC, so exec or _exit unblocks the parent. */
    return 0;
  }
  close(pipes[1]);
  for (;;) {
    ssize_t n = read(pipes[0], &byte, 1);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    break;
  }
  close(pipes[0]);
  return pid;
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

int pidfd_getfd(int pidfd, int targetfd, unsigned int flags) {
  return Fail(syscall(SYS_pidfd_getfd, (long)pidfd, (long)targetfd,
                      (long)flags));
}

int pidfd_getfds(int pidfd, int* fds, unsigned long count, unsigned int flags) {
  if (count > 0 && fds == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_PIDFD_GETFDS, (long)pidfd, fds, (long)count,
                      (long)flags));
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

pid_t getppid(void) { return (pid_t)syscall(SYS_getppid); }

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
  /* The kernel stores a PEEK* word through the data argument and returns a
   * status. The word is the return value here, and any bit pattern is a
   * valid word: a caller that must tell -1 from a failure clears errno
   * first and checks it afterwards. */
  if (request == PTRACE_PEEKTEXT || request == PTRACE_PEEKDATA) {
    long word = 0;
    long status =
        syscall(SYS_ptrace, (long)request, (long)pid, (long)(uintptr_t)addr,
                (long)(uintptr_t)&word);
    if (status < 0) {
      errno = (int)-status;
      return -1;
    }
    return word;
  }
  long result =
      syscall(SYS_ptrace, (long)request, (long)pid, (long)(uintptr_t)addr,
              (long)(uintptr_t)data);
  return FailLong(result);
}

int sigaction(int signal_number, const struct sigaction* action,
              struct sigaction* old_action) {
  /* DaveOS supports signals 1..64 (DAVEOS_NSIG=65), including the realtime
   * range SIGRTMIN..SIGRTMAX. Map out-of-range / uncatchable signals to EINVAL
   * so the child does not _exit(1) before the startup-pipe write (seen as
   * "Process … failed to start"). */
  if (signal_number < 1 || signal_number >= 65 || signal_number == SIGKILL ||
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
    memcpy(neu.sa_mask, action->sa_mask.__bits, sizeof(neu.sa_mask));
    neu.sa_flags = action->sa_flags;
    neu.sa_restorer = action->sa_restorer;
  }
  long result = syscall(SYS_rt_sigaction, signal_number,
                        action != NULL ? &neu : (void*)0,
                        old_action != NULL ? &old : (void*)0);
  if (result < 0) {
    return Fail(result);
  }
  if (old_action != NULL) {
    memset(old_action, 0, sizeof(*old_action));
    old_action->sa_handler = (void (*)(int))(uintptr_t)old.sa_handler;
    memcpy(old_action->sa_mask.__bits, old.sa_mask, sizeof(old.sa_mask));
    old_action->sa_flags = old.sa_flags;
    old_action->sa_restorer = old.sa_restorer;
  }
  return 0;
}

int pthread_sigmask(int how, const sigset_t* set, sigset_t* oldset) {
  unsigned long long neu = SigsetToDave(set);
  unsigned long long old = 0;
  long result = syscall(SYS_rt_sigprocmask, how,
                        set != NULL ? &neu : (void*)0,
                        oldset != NULL ? &old : (void*)0);
  if (result < 0) {
    return Fail(result);
  }
  if (oldset != NULL) {
    DaveToSigset(oldset, old);
  }
  return 0;
}

int sigprocmask(int how, const sigset_t* set, sigset_t* oldset) {
  return pthread_sigmask(how, set, oldset);
}

int sigaltstack(const stack_t* stack, stack_t* old_stack) {
  return Fail(syscall(SYS_sigaltstack, stack, old_stack));
}

int pause(void) {
  sigset_t set;
  if (sigprocmask(SIG_SETMASK, NULL, &set) != 0) {
    return -1;
  }
  return sigsuspend(&set);
}

int sigsuspend(const sigset_t* mask) {
  if (mask == NULL) {
    errno = EFAULT;
    return -1;
  }
  unsigned long long neu = SigsetToDave(mask);
  return Fail(syscall(SYS_rt_sigsuspend, &neu, sizeof(neu)));
}

int sigpending(sigset_t* set) {
  if (set == NULL) {
    errno = EFAULT;
    return -1;
  }
  unsigned long long pend = 0;
  long result = syscall(SYS_rt_sigpending, &pend, sizeof(pend));
  if (result < 0) {
    return Fail(result);
  }
  DaveToSigset(set, pend);
  return 0;
}

int sigtimedwait(const sigset_t* set, siginfo_t* info,
                 const struct timespec* timeout) {
  if (set == NULL) {
    errno = EFAULT;
    return -1;
  }
  unsigned long long watch = SigsetToDave(set);
  return Fail(syscall(SYS_rt_sigtimedwait, &watch, info, timeout, sizeof(watch)));
}

int sigwait(const sigset_t* set, int* sig) {
  siginfo_t info;
  int rc = sigtimedwait(set, &info, NULL);
  if (rc < 0) {
    return errno;
  }
  if (sig != NULL) {
    *sig = rc;
  }
  return 0;
}

int sigqueue(pid_t pid, int sig, const union sigval value) {
  siginfo_t info;
  memset(&info, 0, sizeof(info));
  info.si_signo = sig;
  info.si_code = SI_QUEUE;
  info.si_value = value.sival_int;
  return Fail(syscall(SYS_rt_sigqueueinfo, (long)pid, sig, &info));
}

unsigned alarm(unsigned seconds) {
  struct itimerval neu;
  struct itimerval old;
  memset(&neu, 0, sizeof(neu));
  memset(&old, 0, sizeof(old));
  neu.it_value.tv_sec = (time_t)seconds;
  if (setitimer(ITIMER_REAL, &neu, &old) != 0) {
    return 0;
  }
  if (old.it_value.tv_usec > 0) {
    old.it_value.tv_sec++;
  }
  if (old.it_value.tv_sec < 0) {
    return 0;
  }
  return (unsigned)old.it_value.tv_sec;
}

int getitimer(int which, struct itimerval* value) {
  return Fail(syscall(SYS_getitimer, which, value));
}

int setitimer(int which, const struct itimerval* neu, struct itimerval* old) {
  return Fail(syscall(SYS_setitimer, which, neu, old));
}

int eventfd(unsigned int initval, int flags) {
  return Fail(syscall(SYS_eventfd2, (long)initval, flags));
}

int pmem_create(size_t size, unsigned flags) {
  return Fail(syscall(DAVEOS_SYS_PMEM_CREATE, (long)size, (long)flags));
}

int pmem_info(int fd, struct DaveOsPmemInfo* info) {
  return Fail(syscall(DAVEOS_SYS_PMEM_INFO, (long)fd, (long)(uintptr_t)info));
}

int pmem_sync(int fd, int op, size_t offset, size_t length) {
  return Fail(syscall(DAVEOS_SYS_PMEM_SYNC, (long)fd, (long)op, (long)offset,
                      (long)length));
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
  if (tz != NULL) {
    // The kernel keeps UTC only.
    memset(tz, 0, sizeof(struct timezone));
  }
  if (tv == NULL) {
    return 0;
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

int settimeofday(const struct timeval* tv, const void* tz) {
  if (tv != NULL && (tv->tv_usec < 0 || tv->tv_usec >= 1000000L)) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(SYS_settimeofday, tv, tz));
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
    errno = (int)-result;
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

int daveos_wlan_join(const char* ssid, const char* psk) {
  if (ssid == NULL || psk == NULL) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_WLAN_JOIN, ssid, psk));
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

int pipe_chan(int fd, char* buf, unsigned long cap) {
  if (buf == NULL || cap == 0) {
    errno = EINVAL;
    return -1;
  }
  return Fail(syscall(DAVEOS_SYS_PIPE_CHAN, fd, buf, cap));
}

int pipe_reader(int fd) {
  return Fail(syscall(DAVEOS_SYS_PIPE_READER, fd));
}

void* pipe_buf(int fd, unsigned long size, unsigned long* cap) {
  long r = syscall(DAVEOS_SYS_PIPE_BUF, fd, (long)size, cap);
  if (r < 0) {
    errno = (int)(-r);
    return NULL;
  }
  return (void*)r;
}

long pipe_msg(int fd, struct pipe_msg* msg) {
  if (msg == NULL) {
    errno = EINVAL;
    return -1;
  }
  return FailLong(syscall(DAVEOS_SYS_PIPE_MSG, fd, msg));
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

int statfs(const char* path, struct statfs* buf) {
  struct daveos_statfs raw;
  if (path == NULL || buf == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (daveos_statfs(path, &raw) != 0) {
    return -1;
  }
  buf->f_type = 0;
  buf->f_bsize = (unsigned long)raw.bsize;
  buf->f_blocks = (unsigned long)raw.blocks;
  buf->f_bfree = (unsigned long)raw.bfree;
  buf->f_bavail = (unsigned long)raw.bavail;
  buf->f_files = (unsigned long)raw.files;
  buf->f_ffree = (unsigned long)raw.ffree;
  buf->f_fsid = 0;
  buf->f_namelen = 255;
  buf->f_frsize = (unsigned long)raw.bsize;
  buf->f_flags = 0;
  return 0;
}

int fstatfs(int fd, struct statfs* buf) {
  char link[64];
  char path[PATH_MAX];
  if (fd < 0 || buf == NULL) {
    errno = EINVAL;
    return -1;
  }
  snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
  ssize_t n = readlink(link, path, sizeof(path) - 1);
  if (n < 0) {
    return -1;
  }
  path[n] = '\0';
  return statfs(path, buf);
}

static void CopyStatvfs(struct statvfs* buf, const struct statfs* fs) {
  memset(buf, 0, sizeof(*buf));
  buf->f_bsize = fs->f_bsize;
  buf->f_frsize = fs->f_frsize != 0 ? fs->f_frsize : fs->f_bsize;
  buf->f_blocks = fs->f_blocks;
  buf->f_bfree = fs->f_bfree;
  buf->f_bavail = fs->f_bavail;
  buf->f_files = fs->f_files;
  buf->f_ffree = fs->f_ffree;
  buf->f_favail = fs->f_ffree;
  buf->f_fsid = fs->f_fsid;
  buf->f_flag = fs->f_flags;
  buf->f_namemax = fs->f_namelen;
}

int statvfs(const char* path, struct statvfs* buf) {
  struct statfs fs;
  if (buf == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (statfs(path, &fs) != 0) {
    return -1;
  }
  CopyStatvfs(buf, &fs);
  return 0;
}

int fstatvfs(int fd, struct statvfs* buf) {
  struct statfs fs;
  if (buf == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (fstatfs(fd, &fs) != 0) {
    return -1;
  }
  CopyStatvfs(buf, &fs);
  return 0;
}

int statvfs64(const char* path, struct statvfs64* buf) {
  return statvfs(path, (struct statvfs*)buf);
}

int fstatvfs64(int fd, struct statvfs64* buf) {
  return fstatvfs(fd, (struct statvfs*)buf);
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

int umount(const char* target) {
  return umount2(target, 0);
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

int swapon(const char* path, int swapflags) {
  (void)path;
  (void)swapflags;
  errno = ENOSYS;
  return -1;
}

int swapoff(const char* path) {
  (void)path;
  errno = ENOSYS;
  return -1;
}

void* sbrk(long increment) {
  long cur = syscall(SYS_brk, 0);
  if (cur < 0) {
    errno = (int)-cur;
    return (void*)-1;
  }
  if (increment == 0) {
    return (void*)(uintptr_t)cur;
  }
  long neu =
      syscall(SYS_brk, (long)((uintptr_t)cur + (uintptr_t)increment));
  if (neu < 0) {
    errno = (int)-neu;
    return (void*)-1;
  }
  return (void*)(uintptr_t)cur;
}

/* Register ABI: x0..x5 = addr,len,prot,flags,fd,offset (matches DaveOS svc). */
int memfd_create(const char* name, unsigned int flags) {
  return Fail(syscall(SYS_memfd_create, name, (long)flags));
}

int memfd_secret(unsigned int flags) {
  return Fail(syscall(SYS_memfd_secret, (long)flags));
}

int execveat(int dirfd, const char* path, char** argv, char** envp, int flags) {
  return Fail(syscall(SYS_execveat, (long)dirfd, path, argv, envp, (long)flags));
}

void* mmap(void* address, size_t length, int protection, int flags, int fd,
           off_t offset) {
  long result = syscall(SYS_MMAP, address, length, protection, flags, fd,
                        (long)offset);
  if (result < 0) {
    /* Kernel: -DAVEOS_E*. -1 is ENOENT because DAVEOS_ENOENT is 1. */
    errno = (int)-result;
    return MAP_FAILED;
  }
  return (void*)(uintptr_t)result;
}

void* mmap64(void* address, size_t length, int protection, int flags, int fd,
             off_t offset) {
  return mmap(address, length, protection, flags, fd, offset);
}

int munmap(void* address, size_t length) {
  return Fail(syscall(SYS_MUNMAP, address, length));
}

int mprotect(const void* address, size_t length, int protection) {
  return Fail(syscall(SYS_MPROTECT, address, length, protection));
}

int msync(const void* address, size_t length, int flags) {
  return Fail(syscall(SYS_msync, address, length, flags));
}

int madvise(const void* address, size_t length, int advice) {
  return Fail(syscall(SYS_madvise, address, length, advice));
}

int mincore(void* address, size_t length, unsigned char* vec) {
  return Fail(syscall(SYS_mincore, address, length, vec));
}

int posix_madvise(void* address, size_t length, int advice) {
  return madvise(address, length, advice);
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
    return Fail(result);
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
  long mem = syscall(DAVEOS_SYS_GETMEMINFO, &info);
  if (mem < 0) {
    errno = (int)-mem;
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
      return 2097152; /* 2 MiB; matches kernel exec argv+env budget */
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
    case _SC_TIMEOUTS:
    case _SC_BARRIERS:
    case _SC_SPIN_LOCKS:
      return 1;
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
      return SIGRTMAX - SIGRTMIN + 1;
    case _SC_AIO_MAX:
    case _SC_AIO_LISTIO_MAX:
      return 16;
    case _SC_AIO_PRIO_DELTA_MAX:
      return 20;
    case _SC_DELAYTIMER_MAX:
      return 32767;
    case _SC_SIGQUEUE_MAX: {
      struct rlimit lim;
      if (getrlimit(RLIMIT_SIGPENDING, &lim) == 0 &&
          lim.rlim_cur != RLIM_INFINITY) {
        return (long)lim.rlim_cur;
      }
      return 2048;
    }
    case _SC_TIMER_MAX:
      return 32767;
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

size_t confstr(int name, char* buf, size_t len) {
  const char* value = NULL;
  switch (name) {
    case _CS_PATH:
      value = "/bin:/usr/bin";
      break;
    case _CS_GNU_LIBC_VERSION:
      value = "glibc 2.38";
      break;
    case _CS_GNU_LIBPTHREAD_VERSION:
      value = "NPTL 2.38";
      break;
    default:
      errno = EINVAL;
      return 0;
  }
  size_t n = strlen(value) + 1;
  if (buf != NULL && len > 0) {
    size_t copy = n < len ? n : len;
    memcpy(buf, value, copy);
    buf[copy - 1] = '\0';
  }
  return n;
}

int getloadavg(double loadavg[], int nelem) {
  if (nelem <= 0) {
    return 0;
  }
  if (loadavg == NULL) {
    errno = EFAULT;
    return -1;
  }
  int fd = open("/proc/loadavg", O_RDONLY);
  if (fd < 0) {
    return -1;
  }
  char buf[128];
  ssize_t n = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (n <= 0) {
    errno = EIO;
    return -1;
  }
  buf[n] = '\0';
  int got = 0;
  const char* p = buf;
  while (got < nelem && got < 3 && *p != '\0') {
    while (*p == ' ') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    char* end = NULL;
    loadavg[got] = strtod(p, &end);
    if (end == p) {
      break;
    }
    got++;
    p = end;
  }
  return got;
}

int isatty(int fd) {
  struct {
    uint16_t rows;
    uint16_t columns;
    uint16_t xpixel;
    uint16_t ypixel;
  } window;
  long rc = syscall(SYS_ioctl, (long)fd, (long)DAVEOS_TIOCGWINSZ, &window);
  if (rc == 0) {
    return 1;
  }
  errno = rc < 0 ? (int)-rc : ENOTTY;
  return 0;
}

int ttyname_r(int fd, char* buf, size_t buflen) {
  if (!isatty(fd)) {
    return errno ? errno : ENOTTY;
  }
  struct stat st;
  const char* path = "/dev/tty";
  char tmp[32];
  if (fstat(fd, &st) == 0) {
    if (st.st_rdev == 1) {
      path = "/dev/console";
    } else if (st.st_rdev == 3) {
      path = "/dev/tty";
    } else if (st.st_rdev == 6) {
      path = "/dev/ptmx";
    } else if (st.st_rdev >= 256) {
      snprintf(tmp, sizeof(tmp), "/dev/pts/%u", (unsigned)(st.st_rdev - 256));
      path = tmp;
    }
  }
  size_t len = strlen(path);
  if (len + 1 > buflen) {
    errno = ERANGE;
    return ERANGE;
  }
  memcpy(buf, path, len + 1);
  return 0;
}

char* ttyname(int fd) {
  static char name[32];
  if (ttyname_r(fd, name, sizeof(name)) != 0) {
    return NULL;
  }
  return name;
}

ssize_t pread(int fd, void* buffer, size_t size, off_t offset) {
  return (ssize_t)FailErrno(syscall(SYS_pread64, (long)fd, buffer, (long)size,
                                    (long)offset));
}

ssize_t pwrite(int fd, const void* buffer, size_t size, off_t offset) {
  return (ssize_t)FailErrno(syscall(SYS_pwrite64, (long)fd, buffer, (long)size,
                                    (long)offset));
}

ssize_t pread64(int fd, void* buffer, size_t size, off_t offset) {
  return pread(fd, buffer, size, offset);
}

ssize_t pwrite64(int fd, const void* buffer, size_t size, off_t offset) {
  return pwrite(fd, buffer, size, offset);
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
    pthread_testcancel();
    if (syscall(SYS_ppoll, (void*)0, 0L, &ts, 0, 8) < 0) {
      pthread_testcancel();
      return seconds;
    }
    pthread_testcancel();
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

/* popen children, keyed by the FILE that owns the pipe. */
struct PopenChild {
  FILE* stream;
  pid_t pid;
  struct PopenChild* next;
};

static struct PopenChild* popen_children;

FILE* popen(const char* command, const char* mode) {
  if (command == NULL || mode == NULL || mode[0] == '\0') {
    errno = EINVAL;
    return NULL;
  }
  int writing;
  if (mode[0] == 'r') {
    writing = 0;
  } else if (mode[0] == 'w') {
    writing = 1;
  } else {
    errno = EINVAL;
    return NULL;
  }
  if (mode[1] != '\0' && !(mode[1] == 'e' && mode[2] == '\0')) {
    errno = EINVAL;
    return NULL;
  }

  int fds[2];
  if (pipe(fds) != 0) {
    return NULL;
  }
  if (mode[1] == 'e') {
    int parent_fd = writing ? fds[1] : fds[0];
    int flags = fcntl(parent_fd, F_GETFD);
    if (flags >= 0) {
      (void)fcntl(parent_fd, F_SETFD, flags | FD_CLOEXEC);
    }
  }

  pid_t pid = fork();
  if (pid < 0) {
    int saved = errno;
    close(fds[0]);
    close(fds[1]);
    errno = saved;
    return NULL;
  }
  if (pid == 0) {
    if (writing) {
      close(fds[1]);
      if (fds[0] != STDIN_FILENO) {
        dup2(fds[0], STDIN_FILENO);
        close(fds[0]);
      }
    } else {
      close(fds[0]);
      if (fds[1] != STDOUT_FILENO) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[1]);
      }
    }
    char* argv[4];
    argv[0] = (char*)"/bin/sh";
    argv[1] = (char*)"-c";
    argv[2] = (char*)command;
    argv[3] = NULL;
    execve("/bin/sh", argv, environ);
    _exit(127);
  }

  int parent_fd = writing ? fds[1] : fds[0];
  close(writing ? fds[0] : fds[1]);
  FILE* stream = fdopen(parent_fd, writing ? "w" : "r");
  if (stream == NULL) {
    int saved = errno;
    close(parent_fd);
    (void)waitpid(pid, NULL, 0);
    errno = saved;
    return NULL;
  }
  struct PopenChild* child = malloc(sizeof(*child));
  if (child == NULL) {
    fclose(stream);
    (void)waitpid(pid, NULL, 0);
    errno = ENOMEM;
    return NULL;
  }
  child->stream = stream;
  child->pid = pid;
  child->next = popen_children;
  popen_children = child;
  return stream;
}

int pclose(FILE* stream) {
  if (stream == NULL) {
    errno = EINVAL;
    return -1;
  }
  struct PopenChild** link = &popen_children;
  while (*link != NULL && (*link)->stream != stream) {
    link = &(*link)->next;
  }
  if (*link == NULL) {
    errno = EINVAL;
    return -1;
  }
  struct PopenChild* child = *link;
  *link = child->next;
  pid_t pid = child->pid;
  free(child);

  int close_rc = fclose(stream);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      return -1;
    }
  }
  if (close_rc != 0) {
    return -1;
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
  long rc = syscall(SYS_ioctl, (long)fd, (long)request, arg);
  if (rc < 0) {
    errno = (int)-rc;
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

int prctl(int option, ...) {
  va_list ap;
  va_start(ap, option);
  unsigned long arg2 = va_arg(ap, unsigned long);
  unsigned long arg3 = va_arg(ap, unsigned long);
  unsigned long arg4 = va_arg(ap, unsigned long);
  unsigned long arg5 = va_arg(ap, unsigned long);
  va_end(ap);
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

int sched_getparam(int pid, struct sched_param* param) {
  if (param == NULL) {
    errno = EINVAL;
    return -1;
  }
  return (int)FailErrno(syscall(SYS_sched_getparam, (long)pid, param));
}

int sched_setparam(int pid, const struct sched_param* param) {
  if (param == NULL) {
    errno = EINVAL;
    return -1;
  }
  return (int)FailErrno(syscall(SYS_sched_setparam, (long)pid, param));
}

int sched_get_priority_min(int policy) {
  return (int)FailErrno(syscall(SYS_sched_get_priority_min, (long)policy));
}

int sched_get_priority_max(int policy) {
  return (int)FailErrno(syscall(SYS_sched_get_priority_max, (long)policy));
}

int sched_rr_get_interval(int pid, struct timespec* interval) {
  if (interval == NULL) {
    errno = EINVAL;
    return -1;
  }
  return (int)FailErrno(syscall(SYS_sched_rr_get_interval, (long)pid, interval));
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

static char log_ident[64];
static int log_opt;
static int log_fac = LOG_USER;
static int log_mask = 0xff;
static int log_fd = -1;

static void log_copy_ident(const char* ident) {
  size_t i = 0;
  if (ident == NULL) return;
  while (ident[i] != '\0' && i + 1 < sizeof(log_ident)) {
    log_ident[i] = ident[i];
    i++;
  }
  log_ident[i] = '\0';
}

static const char log_path[] = "/dev/log";

static void log_ensure(void) {
  int fd;
  if (log_fd >= 0) return;
  fd = socket(AF_UNIX, SOCK_DGRAM, 0);
  if (fd < 0) return;
  log_fd = fd;
}

/* Copy a hostname or app-name. Spaces and controls become '_'. Empty is a
 * failure so the caller can substitute the RFC 5424 NILVALUE "-". */
static int log_token(char* dst, size_t cap, const char* src, size_t limit) {
  size_t i = 0;
  size_t o = 0;
  if (dst == NULL || cap < 2) return 0;
  dst[0] = '\0';
  if (src == NULL || src[0] == '\0') return 0;
  if (limit > cap - 1) limit = cap - 1;
  while (src[i] != '\0' && o < limit) {
    unsigned char c = (unsigned char)src[i];
    i++;
    if (c <= 32 || c >= 127) c = '_';
    dst[o++] = (char)c;
  }
  dst[o] = '\0';
  return o > 0;
}

static void log_stamp(char* dst, size_t cap) {
  struct timespec ts;
  struct tm tm;
  if (dst == NULL || cap == 0) return;
  dst[0] = '\0';
  if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return;
  if (gmtime_r(&ts.tv_sec, &tm) == NULL) return;
  (void)snprintf(dst, cap, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
                 tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                 tm.tm_min, tm.tm_sec, (long)(ts.tv_nsec / 1000000L));
}

static int log_send(const char* line, int len) {
  struct sockaddr_un addr;
  if (line == NULL || len <= 0) return -1;
  log_ensure();
  if (log_fd < 0) return -1;
  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_UNIX;
  memcpy(addr.sun_path, log_path, sizeof(log_path));
  if (sendto(log_fd, line, (size_t)len, 0, (struct sockaddr*)&addr,
             sizeof(addr)) < 0) {
    (void)close(log_fd);
    log_fd = -1;
    return -1;
  }
  return 0;
}

static void log_fallback(const char* line, int len) {
  int fd;
  fd = open("/dev/kmsg", O_WRONLY);
  if (fd >= 0) {
    (void)write(fd, line, (size_t)len);
    (void)close(fd);
    return;
  }
  if ((log_opt & LOG_CONS) == 0) return;
  fd = open("/dev/console", O_WRONLY);
  if (fd < 0) return;
  (void)write(fd, line, (size_t)len);
  (void)write(fd, "\n", 1);
  (void)close(fd);
}

static void log_emit(const char* line, int len) {
  if (line == NULL || len <= 0) return;
  if (log_send(line, len) != 0 && log_send(line, len) != 0) {
    log_fallback(line, len);
  }
  if ((log_opt & LOG_PERROR) != 0) {
    (void)write(2, line, (size_t)len);
    (void)write(2, "\n", 1);
  }
}

void openlog(const char* ident, int option, int facility) {
  log_copy_ident(ident);
  log_opt = option;
  /* Facility 0 leaves the previous default (LOG_USER until set). */
  if ((facility & LOG_FACMASK) != 0) log_fac = facility & LOG_FACMASK;
  if ((option & LOG_NDELAY) != 0) log_ensure();
}

void closelog(void) {
  if (log_fd >= 0) {
    (void)close(log_fd);
    log_fd = -1;
  }
  log_ident[0] = '\0';
  log_opt = 0;
  log_fac = LOG_USER;
}

int setlogmask(int maskpri) {
  int previous = log_mask;
  if (maskpri != 0) log_mask = maskpri;
  return previous;
}

void vsyslog(int priority, const char* format, va_list ap) {
  char body[256];
  char line[512];
  char stamp[32];
  char host[65];
  char app[49];
  char proc[16];
  char raw_host[64];
  const char* stamp_f;
  const char* host_f;
  const char* app_f;
  const char* proc_f;
  int level;
  int n;
  int len;
  if (format == NULL) return;
  level = priority & LOG_PRIMASK;
  if ((log_mask & (1 << level)) == 0) return;
  if ((priority & LOG_FACMASK) == 0) priority |= log_fac;
  priority &= LOG_PRIMASK | LOG_FACMASK;
  if (priority > 191) priority = 191;
  n = vsnprintf(body, sizeof(body), format, ap);
  if (n < 0) return;
  if (n >= (int)sizeof(body)) n = (int)sizeof(body) - 1;
  while (n > 0 && body[n - 1] == '\n') {
    n--;
    body[n] = '\0';
  }
  log_stamp(stamp, sizeof(stamp));
  raw_host[0] = '\0';
  if (gethostname(raw_host, sizeof(raw_host)) != 0) raw_host[0] = '\0';
  raw_host[sizeof(raw_host) - 1] = '\0';
  if (!log_token(host, sizeof(host), raw_host, 64)) host[0] = '\0';
  if (!log_token(app, sizeof(app), log_ident, 48)) app[0] = '\0';
  proc[0] = '\0';
  if ((log_opt & LOG_PID) != 0) {
    (void)snprintf(proc, sizeof(proc), "%d", (int)getpid());
  }
  stamp_f = stamp[0] != '\0' ? stamp : "-";
  host_f = host[0] != '\0' ? host : "-";
  app_f = app[0] != '\0' ? app : "-";
  proc_f = proc[0] != '\0' ? proc : "-";
  /* RFC 5424: PRI VERSION TIMESTAMP HOST APP PROCID MSGID SD MSG.
   * MSG is UTF-8, so it starts with the byte-order mark. */
  len = snprintf(line, sizeof(line), "<%d>1 %s %s %s %s - - \xef\xbb\xbf%s",
                 priority, stamp_f, host_f, app_f, proc_f, body);
  if (len < 0) return;
  if (len >= (int)sizeof(line)) len = (int)sizeof(line) - 1;
  log_emit(line, len);
}

void syslog(int priority, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  vsyslog(priority, format, ap);
  va_end(ap);
}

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
speed_t cfgetispeed(const struct termios* termios_p) {
  if (termios_p == NULL) {
    return 0;
  }
  return termios_p->c_ispeed;
}

speed_t cfgetospeed(const struct termios* termios_p) {
  if (termios_p == NULL) {
    return 0;
  }
  return termios_p->c_ospeed;
}

int cfsetispeed(struct termios* termios_p, speed_t speed) {
  if (termios_p == NULL) {
    errno = EINVAL;
    return -1;
  }
  termios_p->c_ispeed = speed;
  return 0;
}

int cfsetospeed(struct termios* termios_p, speed_t speed) {
  if (termios_p == NULL) {
    errno = EINVAL;
    return -1;
  }
  termios_p->c_ospeed = speed;
  return 0;
}

int cfsetspeed(struct termios* termios_p, speed_t speed) {
  if (cfsetispeed(termios_p, speed) != 0) {
    return -1;
  }
  return cfsetospeed(termios_p, speed);
}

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

int tcdrain(int fd) {
  return DaveosIoctl(fd, DAVEOS_TCSBRK, (void*)1);
}

int tcsendbreak(int fd, int duration) {
  (void)duration;
  return DaveosIoctl(fd, DAVEOS_TCSBRK, (void*)0);
}

int tcflow(int fd, int action) {
  if (action < TCOOFF || action > TCION) {
    errno = EINVAL;
    return -1;
  }
  return DaveosIoctl(fd, DAVEOS_TCXONC, (void*)(uintptr_t)action);
}

int tcflush(int fd, int queue) {
  if (queue != TCIFLUSH && queue != TCOFLUSH && queue != TCIOFLUSH) {
    errno = EINVAL;
    return -1;
  }
  return DaveosIoctl(fd, DAVEOS_TCFLSH, (void*)(uintptr_t)queue);
}

int fsync(int fd) { return Fail(syscall(SYS_fsync, fd)); }

int fdatasync(int fd) { return Fail(syscall(SYS_fdatasync, fd)); }

void sync(void) { (void)syscall(SYS_sync); }

int truncate(const char* path, off_t length) {
  return Fail(syscall(SYS_truncate, path, (long)length));
}

int truncate64(const char* path, off_t length) {
  return truncate(path, length);
}

int posix_fadvise(int fd, off_t offset, off_t len, int advice) {
  long r = syscall(SYS_fadvise64, fd, (long)offset, (long)len, advice);
  if (r < 0) return (int)(-r);
  return 0;
}

int posix_fadvise64(int fd, off_t offset, off_t len, int advice) {
  return posix_fadvise(fd, offset, len, advice);
}

int posix_fallocate(int fd, off_t offset, off_t len) {
  long r = syscall(SYS_fallocate, fd, 0, (long)offset, (long)len);
  if (r < 0) return (int)(-r);
  return 0;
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

char* getpass(const char* prompt) {
  static char buf[128];
  int fd = open("/dev/tty", O_RDWR);
  int close_fd = 1;
  if (fd < 0) {
    fd = STDIN_FILENO;
    close_fd = 0;
  }
  if (prompt != NULL && prompt[0] != '\0') {
    (void)write(close_fd ? fd : STDERR_FILENO, prompt, strlen(prompt));
  }
  struct termios oldt, newt;
  int have_termios = (tcgetattr(fd, &oldt) == 0);
  if (have_termios) {
    newt = oldt;
    newt.c_lflag &= ~(ECHO | ECHONL);
    (void)tcsetattr(fd, TCSANOW, &newt);
  }
  size_t n = 0;
  char ch = 0;
  while (read(fd, &ch, 1) == 1) {
    if (ch == '\n' || ch == '\r') {
      break;
    }
    if (n + 1 < sizeof(buf)) {
      buf[n++] = ch;
    }
  }
  buf[n] = '\0';
  if (have_termios) {
    (void)tcsetattr(fd, TCSANOW, &oldt);
    (void)write(close_fd ? fd : STDERR_FILENO, "\n", 1);
  }
  if (close_fd) {
    close(fd);
  }
  return buf;
}

int dup3(int oldfd, int newfd, int flags) {
  return Fail(syscall(SYS_dup3, (long)oldfd, (long)newfd, (long)flags));
}

pid_t wait(int* status) { return waitpid(-1, status, 0); }

pid_t wait4(pid_t pid, int* status, int options, struct rusage* rusage) {
  long result =
      syscall(SYS_wait4, (long)pid, status, (long)options, rusage);
  return (pid_t)FailLong(result);
}

pid_t wait3(int* status, int options, struct rusage* rusage) {
  return wait4(-1, status, options, rusage);
}

pid_t getsid(pid_t pid) {
  return (pid_t)FailErrno(syscall(SYS_getsid, (long)pid));
}

int getrusage(int who, struct rusage* usage) {
  return Fail(syscall(SYS_getrusage, (long)who, usage));
}

ssize_t getrandom(void* buf, size_t buflen, unsigned int flags) {
  return (ssize_t)FailLong(syscall(SYS_getrandom, buf, buflen, flags));
}

int getentropy(void* buf, size_t buflen) {
  if (buflen > 256) {
    errno = EIO;
    return -1;
  }
  ssize_t n = getrandom(buf, buflen, 0);
  if (n < 0) return -1;
  if ((size_t)n != buflen) {
    errno = EIO;
    return -1;
  }
  return 0;
}

int getresuid(uid_t* ruid, uid_t* euid, uid_t* suid) {
  return Fail(syscall(SYS_getresuid, ruid, euid, suid));
}

int getresgid(gid_t* rgid, gid_t* egid, gid_t* sgid) {
  return Fail(syscall(SYS_getresgid, rgid, egid, sgid));
}

int sethostname(const char* name, size_t len) {
  return Fail(syscall(SYS_sethostname, name, len));
}

int killpg(pid_t pgrp, int sig) {
  if (pgrp < 0) {
    errno = EINVAL;
    return -1;
  }
  return kill(pgrp == 0 ? 0 : -pgrp, sig);
}

int nice(int incr) {
  int cur = getpriority(PRIO_PROCESS, 0);
  if (cur == -1 && errno != 0) {
    /* getpriority can return -1 as a valid nice value. */
  }
  errno = 0;
  cur = getpriority(PRIO_PROCESS, 0);
  if (setpriority(PRIO_PROCESS, 0, cur + incr) != 0) {
    return -1;
  }
  return getpriority(PRIO_PROCESS, 0);
}

char* getlogin(void) {
  static char name[32];
  if (getlogin_r(name, sizeof(name)) != 0) {
    return NULL;
  }
  return name;
}

int getlogin_r(char* buf, size_t bufsize) {
  struct passwd* pw = getpwuid(getuid());
  if (pw == NULL || pw->pw_name == NULL) {
    errno = ENOENT;
    return -1;
  }
  size_t n = strlen(pw->pw_name);
  if (n + 1 > bufsize) {
    errno = ERANGE;
    return -1;
  }
  memcpy(buf, pw->pw_name, n + 1);
  return 0;
}

char* ctermid(char* s) {
  static char buf[L_ctermid];
  if (s == NULL) s = buf;
  strcpy(s, "/dev/tty");
  return s;
}

long pathconf(const char* path, int name) {
  if (path == NULL) {
    errno = EINVAL;
    return -1;
  }
  struct stat st;
  if (stat(path, &st) != 0) return -1;
  return fpathconf(-1, name);
}

long fpathconf(int fd, int name) {
  (void)fd;
  switch (name) {
    case _PC_LINK_MAX:
      return 127;
    case _PC_MAX_CANON:
      return 255;
    case _PC_MAX_INPUT:
      return 255;
    case _PC_NAME_MAX:
      return NAME_MAX;
    case _PC_PATH_MAX:
      return PATH_MAX;
    case _PC_PIPE_BUF:
      return 4096;
    case _PC_CHOWN_RESTRICTED:
      return 1;
    case _PC_NO_TRUNC:
      return 1;
    case _PC_VDISABLE:
      return 0;
    case _PC_SYNC_IO:
    case _PC_ASYNC_IO:
    case _PC_PRIO_IO:
      return -1;
    case _PC_FILESIZEBITS:
      return 64;
    default:
      errno = EINVAL;
      return -1;
  }
}

int lockf(int fd, int cmd, off_t len) {
  struct flock fl;
  memset(&fl, 0, sizeof(fl));
  fl.l_whence = SEEK_CUR;
  fl.l_start = 0;
  fl.l_len = len;
  switch (cmd) {
    case F_ULOCK:
      fl.l_type = F_UNLCK;
      return fcntl(fd, F_SETLK, &fl);
    case F_LOCK:
      fl.l_type = F_WRLCK;
      return fcntl(fd, F_SETLKW, &fl);
    case F_TLOCK:
      fl.l_type = F_WRLCK;
      return fcntl(fd, F_SETLK, &fl);
    case F_TEST: {
      fl.l_type = F_WRLCK;
      if (fcntl(fd, F_GETLK, &fl) != 0) return -1;
      if (fl.l_type == F_UNLCK) return 0;
      errno = EAGAIN;
      return -1;
    }
    default:
      errno = EINVAL;
      return -1;
  }
}

ssize_t preadv(int fd, const struct iovec* iov, int iovcnt, off_t offset) {
  return (ssize_t)FailLong(
      syscall(SYS_preadv, (long)fd, iov, (long)iovcnt, (long)offset));
}

ssize_t pwritev(int fd, const struct iovec* iov, int iovcnt, off_t offset) {
  return (ssize_t)FailLong(
      syscall(SYS_pwritev, (long)fd, iov, (long)iovcnt, (long)offset));
}

int siginterrupt(int signal_number, int flag) {
  struct sigaction sa;
  if (sigaction(signal_number, NULL, &sa) != 0) return -1;
  if (flag) {
    sa.sa_flags &= ~SA_RESTART;
  } else {
    sa.sa_flags |= SA_RESTART;
  }
  return sigaction(signal_number, &sa, NULL);
}

char* nl_langinfo(nl_item item) {
  switch (item) {
    case CODESET:
      return (char*)"UTF-8";
    case RADIXCHAR:
      return (char*)".";
    case THOUSEP:
      return (char*)"";
    case YESEXPR:
      return (char*)"^[yY]";
    case NOEXPR:
      return (char*)"^[nN]";
    case D_T_FMT:
      return (char*)"%a %b %e %H:%M:%S %Y";
    case D_FMT:
      return (char*)"%m/%d/%y";
    case T_FMT:
      return (char*)"%H:%M:%S";
    case T_FMT_AMPM:
      return (char*)"%I:%M:%S %p";
    case AM_STR:
      return (char*)"AM";
    case PM_STR:
      return (char*)"PM";
    case DAY_1:
      return (char*)"Sunday";
    case DAY_2:
      return (char*)"Monday";
    case DAY_3:
      return (char*)"Tuesday";
    case DAY_4:
      return (char*)"Wednesday";
    case DAY_5:
      return (char*)"Thursday";
    case DAY_6:
      return (char*)"Friday";
    case DAY_7:
      return (char*)"Saturday";
    case ABDAY_1:
      return (char*)"Sun";
    case ABDAY_2:
      return (char*)"Mon";
    case ABDAY_3:
      return (char*)"Tue";
    case ABDAY_4:
      return (char*)"Wed";
    case ABDAY_5:
      return (char*)"Thu";
    case ABDAY_6:
      return (char*)"Fri";
    case ABDAY_7:
      return (char*)"Sat";
    case MON_1:
      return (char*)"January";
    case MON_2:
      return (char*)"February";
    case MON_3:
      return (char*)"March";
    case MON_4:
      return (char*)"April";
    case MON_5:
      return (char*)"May";
    case MON_6:
      return (char*)"June";
    case MON_7:
      return (char*)"July";
    case MON_8:
      return (char*)"August";
    case MON_9:
      return (char*)"September";
    case MON_10:
      return (char*)"October";
    case MON_11:
      return (char*)"November";
    case MON_12:
      return (char*)"December";
    case ABMON_1:
      return (char*)"Jan";
    case ABMON_2:
      return (char*)"Feb";
    case ABMON_3:
      return (char*)"Mar";
    case ABMON_4:
      return (char*)"Apr";
    case ABMON_5:
      return (char*)"May";
    case ABMON_6:
      return (char*)"Jun";
    case ABMON_7:
      return (char*)"Jul";
    case ABMON_8:
      return (char*)"Aug";
    case ABMON_9:
      return (char*)"Sep";
    case ABMON_10:
      return (char*)"Oct";
    case ABMON_11:
      return (char*)"Nov";
    case ABMON_12:
      return (char*)"Dec";
    case CRNCYSTR:
      return (char*)"";
    default:
      return (char*)"";
  }
}

clock_t times(struct tms* buf) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
    return (clock_t)-1;
  }
  clock_t ticks = (clock_t)(ts.tv_sec * CLOCKS_PER_SEC +
                            ts.tv_nsec / (1000000000 / CLOCKS_PER_SEC));
  if (buf != NULL) {
    buf->tms_utime = ticks;
    buf->tms_stime = 0;
    buf->tms_cutime = 0;
    buf->tms_cstime = 0;
  }
  return ticks;
}

int sysinfo(struct sysinfo* info) {
  if (info == NULL) {
    errno = EFAULT;
    return -1;
  }
  struct daveos_meminfo mem;
  long rc = syscall(DAVEOS_SYS_GETMEMINFO, &mem);
  if (rc < 0) {
    errno = (int)-rc;
    return -1;
  }
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
    return -1;
  }
  memset(info, 0, sizeof(*info));
  info->uptime = (long)ts.tv_sec;
  info->totalram = (unsigned long)mem.total_pages;
  info->freeram = (unsigned long)mem.free_pages;
  info->mem_unit = (unsigned int)mem.page_size;
  long ncpu = syscall(DAVEOS_SYS_HARDWARE_CONCURRENCY);
  info->procs = ncpu > 0 ? (unsigned short)ncpu : 1;
  return 0;
}

int get_nprocs_conf(void) {
  long ncpu = syscall(DAVEOS_SYS_HARDWARE_CONCURRENCY);
  return ncpu > 0 ? (int)ncpu : 1;
}

int get_nprocs(void) {
  return get_nprocs_conf();
}

long get_phys_pages(void) {
  return sysconf(_SC_PHYS_PAGES);
}

long get_avphys_pages(void) {
  return sysconf(_SC_AVPHYS_PAGES);
}

void setutxent(void) {}

void endutxent(void) {}

struct utmpx* getutxent(void) {
  return NULL;
}

enum { kSysvShmMax = 64 };

struct SysvShmSeg {
  int used;
  int id;
  key_t key;
  size_t size;
  void* addr;
  int nattch;
  int removed;
  struct ipc_perm perm;
};

static struct SysvShmSeg sysv_shm[kSysvShmMax];
static unsigned int sysv_shm_lock;
static int sysv_shm_next_id = 1;

static void SysvShmLock(void) {
  for (;;) {
    unsigned int expected = 0;
    if (__atomic_compare_exchange_n(&sysv_shm_lock, &expected, 1, 0, 2, 0)) {
      return;
    }
  }
}

static void SysvShmUnlock(void) {
  __atomic_store_n(&sysv_shm_lock, 0, 3);
}

static struct SysvShmSeg* SysvShmFindId(int id) {
  for (int i = 0; i < kSysvShmMax; i++) {
    if (sysv_shm[i].used && sysv_shm[i].id == id) return &sysv_shm[i];
  }
  return NULL;
}

static struct SysvShmSeg* SysvShmFindKey(key_t key) {
  for (int i = 0; i < kSysvShmMax; i++) {
    if (sysv_shm[i].used && sysv_shm[i].key == key) return &sysv_shm[i];
  }
  return NULL;
}

key_t ftok(const char* path, int id) {
  struct stat st;
  if (path == NULL || stat(path, &st) != 0) return (key_t)-1;
  return (key_t)(((id & 0xff) << 24) | ((st.st_dev & 0xff) << 16) |
                 (st.st_ino & 0xffff));
}

int shmget(key_t key, size_t size, int shmflg) {
  if (size == 0) {
    errno = EINVAL;
    return -1;
  }
  if ((shmflg & SHM_HUGETLB) != 0) {
    errno = EINVAL;
    return -1;
  }
  SysvShmLock();
  if (key != IPC_PRIVATE) {
    struct SysvShmSeg* existing = SysvShmFindKey(key);
    if (existing != NULL) {
      if ((shmflg & IPC_CREAT) != 0 && (shmflg & IPC_EXCL) != 0) {
        SysvShmUnlock();
        errno = EEXIST;
        return -1;
      }
      if (size > existing->size) {
        SysvShmUnlock();
        errno = EINVAL;
        return -1;
      }
      int id = existing->id;
      SysvShmUnlock();
      return id;
    }
    if ((shmflg & IPC_CREAT) == 0) {
      SysvShmUnlock();
      errno = ENOENT;
      return -1;
    }
  }
  struct SysvShmSeg* slot = NULL;
  for (int i = 0; i < kSysvShmMax; i++) {
    if (!sysv_shm[i].used) {
      slot = &sysv_shm[i];
      break;
    }
  }
  if (slot == NULL) {
    SysvShmUnlock();
    errno = ENOSPC;
    return -1;
  }
  size_t pagesz = 4096;
  size_t map_size = (size + pagesz - 1) & ~(pagesz - 1);
  void* addr = mmap(NULL, map_size, PROT_READ | PROT_WRITE,
                    MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (addr == MAP_FAILED) {
    SysvShmUnlock();
    return -1;
  }
  slot->used = 1;
  slot->id = sysv_shm_next_id++;
  slot->key = key;
  slot->size = map_size;
  slot->addr = addr;
  slot->nattch = 0;
  slot->removed = 0;
  slot->perm.key = key;
  slot->perm.uid = geteuid();
  slot->perm.gid = getegid();
  slot->perm.cuid = slot->perm.uid;
  slot->perm.cgid = slot->perm.gid;
  slot->perm.mode = (unsigned short)(shmflg & 0777);
  slot->perm.seq = 0;
  int id = slot->id;
  SysvShmUnlock();
  return id;
}

void* shmat(int shmid, const void* shmaddr, int shmflg) {
  SysvShmLock();
  struct SysvShmSeg* seg = SysvShmFindId(shmid);
  if (seg == NULL || seg->removed) {
    SysvShmUnlock();
    errno = EINVAL;
    return (void*)-1;
  }
  void* addr = seg->addr;
  if (shmaddr != NULL) {
    uintptr_t want = (uintptr_t)shmaddr;
    if ((shmflg & SHM_RND) != 0) want &= ~(uintptr_t)(4095);
    if ((shmflg & SHM_REMAP) != 0 || want != (uintptr_t)seg->addr) {
      void* mapped = mmap((void*)want, seg->size, PROT_READ | PROT_WRITE,
                          MAP_SHARED | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
      if (mapped == MAP_FAILED) {
        SysvShmUnlock();
        return (void*)-1;
      }
      memcpy(mapped, seg->addr, seg->size);
      if (seg->nattch == 0) munmap(seg->addr, seg->size);
      seg->addr = mapped;
      addr = mapped;
    }
  }
  if ((shmflg & SHM_RDONLY) != 0) {
    mprotect(addr, seg->size, PROT_READ);
  }
  seg->nattch++;
  SysvShmUnlock();
  return addr;
}

int shmdt(const void* shmaddr) {
  if (shmaddr == NULL) {
    errno = EINVAL;
    return -1;
  }
  SysvShmLock();
  for (int i = 0; i < kSysvShmMax; i++) {
    if (sysv_shm[i].used && sysv_shm[i].addr == shmaddr) {
      if (sysv_shm[i].nattch > 0) sysv_shm[i].nattch--;
      if (sysv_shm[i].removed && sysv_shm[i].nattch == 0) {
        munmap(sysv_shm[i].addr, sysv_shm[i].size);
        sysv_shm[i].used = 0;
      }
      SysvShmUnlock();
      return 0;
    }
  }
  SysvShmUnlock();
  errno = EINVAL;
  return -1;
}

int shmctl(int shmid, int cmd, struct shmid_ds* buf) {
  SysvShmLock();
  struct SysvShmSeg* seg = SysvShmFindId(shmid);
  if (seg == NULL) {
    SysvShmUnlock();
    errno = EINVAL;
    return -1;
  }
  if (cmd == IPC_STAT) {
    if (buf == NULL) {
      SysvShmUnlock();
      errno = EFAULT;
      return -1;
    }
    memset(buf, 0, sizeof(*buf));
    buf->shm_perm = seg->perm;
    buf->shm_segsz = seg->size;
    buf->shm_nattch = (shmatt_t)seg->nattch;
    buf->shm_cpid = getpid();
    SysvShmUnlock();
    return 0;
  }
  if (cmd == IPC_SET) {
    if (buf == NULL) {
      SysvShmUnlock();
      errno = EFAULT;
      return -1;
    }
    seg->perm.uid = buf->shm_perm.uid;
    seg->perm.gid = buf->shm_perm.gid;
    seg->perm.mode = buf->shm_perm.mode;
    SysvShmUnlock();
    return 0;
  }
  if (cmd == IPC_RMID) {
    seg->removed = 1;
    if (seg->nattch == 0) {
      munmap(seg->addr, seg->size);
      seg->used = 0;
    }
    SysvShmUnlock();
    return 0;
  }
  SysvShmUnlock();
  errno = EINVAL;
  return -1;
}

ssize_t sendfile(int out_fd, int in_fd, off_t* offset, size_t count) {
  char buf[8192];
  size_t done = 0;
  if (out_fd < 0 || in_fd < 0) {
    errno = EBADF;
    return -1;
  }
  while (done < count) {
    size_t chunk = count - done;
    if (chunk > sizeof(buf)) {
      chunk = sizeof(buf);
    }
    ssize_t nread;
    if (offset != NULL) {
      nread = pread(in_fd, buf, chunk, *offset);
    } else {
      nread = read(in_fd, buf, chunk);
    }
    if (nread < 0) {
      return done > 0 ? (ssize_t)done : -1;
    }
    if (nread == 0) {
      break;
    }
    ssize_t nwritten = write(out_fd, buf, (size_t)nread);
    if (nwritten < 0) {
      return done > 0 ? (ssize_t)done : -1;
    }
    if (offset != NULL) {
      *offset += nwritten;
    }
    done += (size_t)nwritten;
    if (nwritten < nread) {
      break;
    }
  }
  return (ssize_t)done;
}

ssize_t sendfile64(int out_fd, int in_fd, off_t* offset, size_t count) {
  return sendfile(out_fd, in_fd, offset, count);
}

ssize_t getxattr(const char* path, const char* name, void* value, size_t size) {
  (void)path;
  (void)name;
  (void)value;
  (void)size;
  return Unsupported();
}

ssize_t lgetxattr(const char* path, const char* name, void* value, size_t size) {
  return getxattr(path, name, value, size);
}

ssize_t fgetxattr(int fd, const char* name, void* value, size_t size) {
  (void)fd;
  (void)name;
  (void)value;
  (void)size;
  return Unsupported();
}

int setxattr(const char* path, const char* name, const void* value, size_t size,
             int flags) {
  (void)path;
  (void)name;
  (void)value;
  (void)size;
  (void)flags;
  return Unsupported();
}

int lsetxattr(const char* path, const char* name, const void* value, size_t size,
              int flags) {
  return setxattr(path, name, value, size, flags);
}

int fsetxattr(int fd, const char* name, const void* value, size_t size,
              int flags) {
  (void)fd;
  (void)name;
  (void)value;
  (void)size;
  (void)flags;
  return Unsupported();
}

ssize_t listxattr(const char* path, char* list, size_t size) {
  (void)path;
  (void)list;
  (void)size;
  return Unsupported();
}

ssize_t llistxattr(const char* path, char* list, size_t size) {
  return listxattr(path, list, size);
}

ssize_t flistxattr(int fd, char* list, size_t size) {
  (void)fd;
  (void)list;
  (void)size;
  return Unsupported();
}

int removexattr(const char* path, const char* name) {
  (void)path;
  (void)name;
  return Unsupported();
}

int lremovexattr(const char* path, const char* name) {
  return removexattr(path, name);
}

int fremovexattr(int fd, const char* name) {
  (void)fd;
  (void)name;
  return Unsupported();
}

#endif /* __DAVECC_DAVEOS__ */
