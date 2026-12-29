//
//  signal.h
//  c_compiler
//

#ifndef __davecc_signal_h__
#define __davecc_signal_h__

#if defined(__DAVECC_NATIVE_DARWIN__)
// libSystem implements the signal API; its siginfo_t, stack_t, and sigaction
// layouts are Darwin's own.
#include_next <signal.h>
#else

typedef int sig_atomic_t;

#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)
#define SIG_ERR ((void (*)(int))-1)

#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGABRT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGURG 23
#define SIGXCPU 24
#define SIGXFSZ 25
#define SIGVTALRM 26
#define SIGPROF 27
#define SIGWINCH 28
#define SIGIO 29
#define SIGPOLL SIGIO
#define SIGPWR 30
#define SIGSYS 31
/* DaveOS uses SIGRTMAX-1 and SIGRTMAX for MQ and timer SIGEV_THREAD. */
#define SIGRTMIN 32
#define SIGRTMAX 64
#else
#define SIGABRT 1
#define SIGFPE 2
#define SIGILL 3
#define SIGINT 4
#define SIGSEGV 5
#define SIGTERM 6
#define SIGTRAP 7
#define SIGBUS 8
#define SIGALRM 9
#define SIGHUP 10
#define SIGQUIT 11
#define SIGKILL 12
#define SIGPIPE 13
#define SIGUSR1 14
#define SIGUSR2 15
#define SIGCHLD 16
#define SIGCONT 17
#define SIGSTOP 18
#define SIGTSTP 19
#define SIGPROF 27
#endif

#define SIGSTKSZ 8192
#define MINSIGSTKSZ 2048

#ifndef _NSIG
#define _NSIG 65
#endif
#ifndef NSIG
#define NSIG _NSIG
#endif

#if defined(__DAVECC_DAVEOS__)
/* glibc AArch64 sigset_t is 1024 bits. Kernel masks still use the first word. */
typedef struct {
  unsigned long __bits[16];
} sigset_t;
#elif defined(__DAVECC_NATIVE_LINUX__)
typedef unsigned long sigset_t;
#else
typedef unsigned sigset_t;
#endif

typedef struct {
  void* ss_sp;
  int ss_flags;
  unsigned long ss_size;
} stack_t;

#if defined(__DAVECC_DAVEOS__) || defined(__DAVECC_NATIVE_LINUX__)
#define SA_NOCLDSTOP 0x00000001
#define SA_NOCLDWAIT 0x00000002
#define SA_SIGINFO 0x00000004
#define SA_ONSTACK 0x08000000
#define SA_RESTART 0x10000000
#define SA_NODEFER 0x40000000
#define SA_RESETHAND 0x80000000
#define SS_ONSTACK 0x0001
#define SS_DISABLE 0x0002
#define SS_AUTODISARM 0x80000000u
#else
#define SA_ONSTACK 0x0001
#define SA_RESETHAND 0x0004
#define SA_NODEFER 0x0010
#define SA_SIGINFO 0x0040
#define SA_NOCLDSTOP 0x0008
#endif

union sigval {
  int sival_int;
  void* sival_ptr;
};

#if defined(__DAVECC_DAVEOS__)
/* Linux AArch64 glibc siginfo_t: 128 bytes, si_pid at offset 16. */
typedef struct {
  int si_signo;
  int si_errno;
  int si_code;
  int __si_pad0;
  union {
    struct {
      int si_pid;
      unsigned si_uid;
      union {
        int si_status;
        long si_value;
      };
    } _kill;
    struct {
      void* si_addr;
    } _sigfault;
    struct {
      long si_band;
      int si_fd;
    } _sigpoll;
    struct {
      void* si_call_addr;
      int si_syscall;
      unsigned si_arch;
    } _sigsys;
    char __pad[128 - 16];
  } _sifields;
} siginfo_t;
#define si_pid _sifields._kill.si_pid
#define si_uid _sifields._kill.si_uid
#define si_status _sifields._kill.si_status
#define si_value _sifields._kill.si_value
#define si_addr _sifields._sigfault.si_addr
#define si_band _sifields._sigpoll.si_band
#define si_fd _sifields._sigpoll.si_fd
#define si_call_addr _sifields._sigsys.si_call_addr
#define si_syscall _sifields._sigsys.si_syscall
#define si_arch _sifields._sigsys.si_arch
#else
typedef struct {
  int si_signo;
  int si_errno;
  int si_code;
  void* si_addr;
} siginfo_t;
#endif

#if defined(__DAVECC_DAVEOS__)
#define CLD_EXITED 1
#define CLD_KILLED 2
#define CLD_DUMPED 3
#define CLD_TRAPPED 4
#define CLD_STOPPED 5
#define CLD_CONTINUED 6
#define ILL_ILLOPC 1
#define ILL_ILLOPN 2
#define ILL_ILLADR 3
#define ILL_ILLTRP 4
#define ILL_PRVOPC 5
#define ILL_PRVREG 6
#define ILL_COPROC 7
#define ILL_BADSTK 8
#define FPE_INTDIV 1
#define FPE_INTOVF 2
#define FPE_FLTDIV 3
#define FPE_FLTOVF 4
#define FPE_FLTUND 5
#define FPE_FLTRES 6
#define FPE_FLTINV 7
#define FPE_FLTSUB 8
#define SEGV_MAPERR 1
#define SEGV_ACCERR 2
#define SEGV_BNDERR 3
#define BUS_ADRALN 1
#define BUS_ADRERR 2
#define BUS_OBJERR 3
#define TRAP_BRKPT 1
#define TRAP_TRACE 2
#define SYS_SECCOMP 1
#define POLL_IN 1
#define POLL_OUT 2
#define POLL_MSG 3
#define POLL_ERR 4
#define POLL_PRI 5
#define POLL_HUP 6
#endif

struct sigaction {
  union {
    void (*sa_handler)(int);
    void (*sa_sigaction)(int, siginfo_t*, void*);
  };
  sigset_t sa_mask;
  int sa_flags;
#if defined(__DAVECC_DAVEOS__)
  void (*sa_restorer)(void);
#endif
};

#if defined(__DAVECC_DAVEOS__)
typedef char daveos_sigset_is_128[sizeof(sigset_t) == 128 ? 1 : -1];
typedef char daveos_siginfo_is_128[sizeof(siginfo_t) == 128 ? 1 : -1];
typedef char daveos_sigaction_flags_at_136
    [((unsigned long)&((struct sigaction*)0)->sa_flags) == 136 ? 1 : -1];
#endif

#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#else
#define SIG_BLOCK 1
#define SIG_UNBLOCK 2
#define SIG_SETMASK 3
#endif

#define SIGEV_SIGNAL 0
#define SIGEV_NONE 1
#define SIGEV_THREAD 2

struct sigevent {
  union sigval sigev_value;
  int sigev_signo;
  int sigev_notify;
  /* Used when sigev_notify is SIGEV_THREAD. The kernel reads the prefix
   * above; the function runs in this process. */
  void (*sigev_notify_function)(union sigval);
  void* sigev_notify_attributes;
};

#ifdef __cplusplus
extern "C" {
#endif

void (*signal(int signal_number, void (*handler)(int)))(int);
int raise(int signal_number);
int sigemptyset(sigset_t* set);
int sigfillset(sigset_t* set);
int sigaddset(sigset_t* set, int signal_number);
int sigdelset(sigset_t* set, int signal_number);
int sigismember(const sigset_t* set, int signal_number);
int pthread_sigmask(int how, const sigset_t* set, sigset_t* oldset);
int sigprocmask(int how, const sigset_t* set, sigset_t* oldset);
int sigaction(int signal_number, const struct sigaction* action,
              struct sigaction* old_action);
int siginterrupt(int signal_number, int flag);
int sigaltstack(const stack_t* stack, stack_t* old_stack);
unsigned alarm(unsigned seconds);
#if defined(__DAVECC_DAVEOS__)
#define SI_USER 0
#define SI_QUEUE 2
#define SI_TIMER 3
#define SI_MESGQ -3
#define SI_ASYNCIO -4
#define SI_TKILL -6
#define SI_KERNEL 0x80
int pause(void);
int sigsuspend(const sigset_t* mask);
int sigpending(sigset_t* set);
int sigwait(const sigset_t* set, int* sig);
struct timespec;
int sigtimedwait(const sigset_t* set, siginfo_t* info,
                 const struct timespec* timeout);
int sigqueue(int pid, int sig, const union sigval value);
#endif

#ifdef __cplusplus
}
#endif

#endif /* __DAVECC_NATIVE_DARWIN__ */

#endif /* __davecc_signal_h__ */
