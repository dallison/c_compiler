//
//  signal.c
//  c_compiler
//

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <syscall.h>
#include <unistd.h>

#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
#define DAVECC_MAX_SIGNAL 64
#else
#define DAVECC_MAX_SIGNAL SIGTERM
#endif

static void (*handlers[DAVECC_MAX_SIGNAL + 1])(int);

static int valid_signal(int signal_number) {
  return signal_number > 0 && signal_number <= DAVECC_MAX_SIGNAL;
}

void (*signal(int signal_number, void (*handler)(int)))(int) {
  if (!valid_signal(signal_number) || handler == SIG_ERR) {
    return SIG_ERR;
  }
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
  /*
   * ISO C signal() must update the process disposition. Keeping only a
   * userspace table left DaveOS at SIG_DFL for SIGINT, so console ^C
   * killed the job-control shell despite signal(SIGINT, SIG_IGN).
   */
  struct sigaction act;
  struct sigaction old;
  memset(&act, 0, sizeof(act));
  memset(&old, 0, sizeof(old));
  act.sa_handler = handler;
  if (sigaction(signal_number, &act, &old) != 0) {
    return SIG_ERR;
  }
  handlers[signal_number] = handler;
  return old.sa_handler;
#else
  void (*previous)(int) = handlers[signal_number];
  handlers[signal_number] = handler;
  return previous;
#endif
}

int raise(int signal_number) {
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
  if (!valid_signal(signal_number)) {
    return 1;
  }
  return kill(getpid(), signal_number) == 0 ? 0 : 1;
#else
  void (*handler)(int);
  if (!valid_signal(signal_number)) {
    return 1;
  }
  handler = handlers[signal_number];
  if (handler == SIG_IGN) {
    return 0;
  }
  if (handler == SIG_DFL) {
    abort();
  }
  handler(signal_number);
  return 0;
#endif
}

int sigemptyset(sigset_t* set) {
  if (set == NULL) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_DAVEOS__)
  memset(set, 0, sizeof(*set));
#else
  *set = 0;
#endif
  return 0;
}

int sigfillset(sigset_t* set) {
  if (set == NULL) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_DAVEOS__)
  memset(set, 0xff, sizeof(*set));
#else
  *set = ~(sigset_t)0;
#endif
  return 0;
}

int sigaddset(sigset_t* set, int signal_number) {
  if (set == NULL || signal_number <= 0) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_DAVEOS__)
  if (signal_number > 64) {
    errno = EINVAL;
    return -1;
  }
  set->__bits[0] |= 1UL << (signal_number - 1);
#else
  if (signal_number > (int)(8 * sizeof(*set))) {
    errno = EINVAL;
    return -1;
  }
  *set |= (sigset_t)1 << (signal_number - 1);
#endif
  return 0;
}

int sigdelset(sigset_t* set, int signal_number) {
  if (set == NULL || signal_number <= 0) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_DAVEOS__)
  if (signal_number > 64) {
    errno = EINVAL;
    return -1;
  }
  set->__bits[0] &= ~(1UL << (signal_number - 1));
#else
  if (signal_number > (int)(8 * sizeof(*set))) {
    errno = EINVAL;
    return -1;
  }
  *set &= ~((sigset_t)1 << (signal_number - 1));
#endif
  return 0;
}

int sigismember(const sigset_t* set, int signal_number) {
  if (set == NULL || signal_number <= 0) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_DAVEOS__)
  if (signal_number > 64) {
    errno = EINVAL;
    return -1;
  }
  return (set->__bits[0] & (1UL << (signal_number - 1))) != 0;
#else
  if (signal_number > (int)(8 * sizeof(*set))) {
    errno = EINVAL;
    return -1;
  }
  return (*set & ((sigset_t)1 << (signal_number - 1))) != 0;
#endif
}

#if !defined(__DAVECC_DAVEOS__)
int pthread_sigmask(int how, const sigset_t* set, sigset_t* oldset) {
#if defined(__DAVECC_NATIVE_LINUX__)
  long result =
      syscall(SYS_rt_sigprocmask, how, set, oldset, sizeof(sigset_t));
  return result < 0 ? (int)-result : 0;
#else
  (void)how;
  (void)set;
  if (oldset != NULL) {
    *oldset = 0;
  }
  return 0;
#endif
}
#endif
