#ifndef sys_resource_h
#define sys_resource_h

#include <sys/time.h>

// Enough of POSIX <sys/resource.h> for getrlimit(RLIMIT_NOFILE).

typedef unsigned long rlim_t;

struct rlimit {
  rlim_t rlim_cur;
  rlim_t rlim_max;
};

typedef rlim_t rlim64_t;

struct rlimit64 {
  rlim64_t rlim_cur;
  rlim64_t rlim_max;
};

#define RLIMIT_CPU 0
#define RLIMIT_FSIZE 1
#define RLIMIT_DATA 2
#define RLIMIT_STACK 3
#define RLIMIT_CORE 4
#define RLIMIT_AS 5
#define RLIMIT_RSS 5
#define RLIMIT_NOFILE 8
#define RLIMIT_SIGPENDING 9
#define RLIM_INFINITY ((rlim_t)-1)
#define RLIM_SAVED_MAX RLIM_INFINITY
#define RLIM_SAVED_CUR RLIM_INFINITY
#define RLIMIT_MEMLOCK 6
#define RLIMIT_NPROC 7
#define RLIM_NLIMITS 16

#if defined(__DAVECC_NATIVE_DARWIN__)
/* Flavors for libSystem's proc_pid_rusage(), which <libproc.h> declares. */
#define RUSAGE_INFO_V0 0
#define RUSAGE_INFO_V1 1
#define RUSAGE_INFO_V2 2
#define RUSAGE_INFO_V3 3
#define RUSAGE_INFO_V4 4
#define RUSAGE_INFO_V5 5
#define RUSAGE_INFO_V6 6
#define RUSAGE_INFO_CURRENT RUSAGE_INFO_V6

typedef void* rusage_info_t;
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__DAVECC_NATIVE_DARWIN__)
struct rusage {
  struct timeval ru_utime;
  struct timeval ru_stime;
  long ru_maxrss;
  long ru_ixrss;
  long ru_idrss;
  long ru_isrss;
  long ru_minflt;
  long ru_majflt;
  long ru_nswap;
  long ru_inblock;
  long ru_oublock;
  long ru_msgsnd;
  long ru_msgrcv;
  long ru_nsignals;
  long ru_nvcsw;
  long ru_nivcsw;
};

#define RUSAGE_SELF 0
#define RUSAGE_CHILDREN (-1)
#define RUSAGE_THREAD 1
#endif

int getrlimit(int resource, struct rlimit* limit);
int setrlimit(int resource, const struct rlimit* limit);
#if !defined(__DAVECC_NATIVE_DARWIN__)
int getrusage(int who, struct rusage* usage);
#endif
#if defined(__DAVECC_DAVEOS__)
#include <sys/types.h>
int prlimit(pid_t pid, int resource, const struct rlimit* new_limit,
            struct rlimit* old_limit);
int getrlimit64(int resource, struct rlimit64* limit);
int setrlimit64(int resource, const struct rlimit64* limit);
int prlimit64(pid_t pid, int resource, const struct rlimit64* new_limit,
              struct rlimit64* old_limit);

/* Nice values. DaveOS implements PRIO_PROCESS only. */
#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2
#define PRIO_MIN (-20)
#define PRIO_MAX 20
typedef unsigned id_t; /* same type as <sys/wait.h> */
int getpriority(int which, id_t who);
int setpriority(int which, id_t who, int prio);
#endif

#ifdef __cplusplus
}
#endif

#endif
