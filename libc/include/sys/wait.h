#ifndef sys_wait_h
#define sys_wait_h

#if defined(__DAVECC_DAVEOS__)
#include <signal.h>
#endif

#ifndef __pid_t
#define __pid_t
typedef int pid_t;
#endif

#if defined(__DAVECC_DAVEOS__)
#ifndef __id_t
#define __id_t
typedef unsigned id_t;
#endif
#endif

#define WNOHANG 1
#define WUNTRACED 2
#define __WNOTHREAD 0x20000000
#define __WALL 0x40000000
#define __WCLONE 0x80000000
#if defined(__APPLE__)
#define WCONTINUED 0x10
#else
#define WCONTINUED 8
#endif
#if defined(__DAVECC_DAVEOS__)
#define WEXITED 4
#define WNOWAIT 0x01000000
#endif

#define WEXITSTATUS(status) (((status) & 0xff00) >> 8)
#define WTERMSIG(status) ((status) & 0x7f)
#define WSTOPSIG(status) WEXITSTATUS(status)
#define WIFEXITED(status) (WTERMSIG(status) == 0)
#define WIFSIGNALED(status) \
  (((signed char)(((status) & 0x7f) + 1) >> 1) > 0)
#if defined(__APPLE__)
// Darwin reports a continued child as stopped by SIGCONT.
#define WIFSTOPPED(status) (((status) & 0x7f) == 0x7f && WSTOPSIG(status) != 0x13)
#define WIFCONTINUED(status) \
  (((status) & 0x7f) == 0x7f && WSTOPSIG(status) == 0x13)
#else
#define WIFSTOPPED(status) (((status) & 0xff) == 0x7f)
#define WIFCONTINUED(status) ((status) == 0xffff)
#endif

#if defined(__DAVECC_DAVEOS__)
typedef enum {
  P_ALL = 0,
  P_PID = 1,
  P_PGID = 2,
  P_PIDFD = 3
} idtype_t;
#endif

#ifdef __cplusplus
extern "C" {
#endif

pid_t waitpid(pid_t pid, int* status, int options);
pid_t wait(int* status);
struct rusage;
pid_t wait3(int* status, int options, struct rusage* rusage);
pid_t wait4(pid_t pid, int* status, int options, struct rusage* rusage);
#if defined(__DAVECC_DAVEOS__)
int waitid(idtype_t idtype, id_t id, siginfo_t* infop, int options);
#endif

#ifdef __cplusplus
}
#endif

#endif
