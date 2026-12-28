#ifndef davecc_sched_h
#define davecc_sched_h

#include <time.h>

struct sched_param {
  int sched_priority;
};

#ifndef SCHED_OTHER
#define SCHED_OTHER 0
#define SCHED_FIFO 1
#define SCHED_RR 2
#define SCHED_BATCH 3
#define SCHED_IDLE 5
#define SCHED_RESET_ON_FORK 0x40000000
#endif

#define CPU_SETSIZE 1024
typedef struct {
  unsigned long bits[(CPU_SETSIZE + (8 * sizeof(unsigned long) - 1)) /
                     (8 * sizeof(unsigned long))];
} cpu_set_t;

#define CPU_ZERO(set)                                                         \
  do {                                                                        \
    unsigned long* _bits = (set)->bits;                                       \
    for (unsigned _i = 0;                                                     \
         _i < sizeof((set)->bits) / sizeof((set)->bits[0]); _i++) {           \
      _bits[_i] = 0;                                                          \
    }                                                                         \
  } while (0)
#define CPU_SET(cpu, set)                                                     \
  ((set)->bits[(cpu) / (8 * sizeof(unsigned long))] |=                        \
   (1UL << ((cpu) % (8 * sizeof(unsigned long)))))
#define CPU_ISSET(cpu, set)                                                   \
  (((set)->bits[(cpu) / (8 * sizeof(unsigned long))] &                        \
    (1UL << ((cpu) % (8 * sizeof(unsigned long))))) != 0)

#define CLONE_VM 0x00000100
#define CLONE_FS 0x00000200
#define CLONE_FILES 0x00000400
#define CLONE_SIGHAND 0x00000800
#ifndef CLONE_PIDFD
#define CLONE_PIDFD 0x00001000
#endif
#define CLONE_PTRACE 0x00002000
#define CLONE_VFORK 0x00004000
#define CLONE_PARENT 0x00008000
#define CLONE_THREAD 0x00010000
#define CLONE_NEWNS 0x00020000
#define CLONE_SYSVSEM 0x00040000
#define CLONE_SETTLS 0x00080000
#define CLONE_PARENT_SETTID 0x00100000
#define CLONE_CHILD_CLEARTID 0x00200000
#define CLONE_DETACHED 0x00400000
#define CLONE_UNTRACED 0x00800000
#define CLONE_CHILD_SETTID 0x01000000
#define CLONE_NEWCGROUP 0x02000000
#define CLONE_NEWUTS 0x04000000
#define CLONE_NEWIPC 0x08000000
#define CLONE_NEWUSER 0x10000000
#define CLONE_NEWPID 0x20000000
#define CLONE_NEWNET 0x40000000
#define CLONE_IO 0x80000000
#define CLONE_NEWTIME 0x00000080

#ifdef __cplusplus
extern "C" {
#endif

int sched_getcpu(void);
int sched_yield(void);
int sched_setscheduler(int pid, int policy, const struct sched_param* param);
int sched_getscheduler(int pid);
int sched_getparam(int pid, struct sched_param* param);
int sched_setparam(int pid, const struct sched_param* param);
int sched_get_priority_min(int policy);
int sched_get_priority_max(int policy);
int sched_rr_get_interval(int pid, struct timespec* interval);
int sched_setaffinity(int pid, unsigned long cpusetsize, const cpu_set_t* mask);
int sched_getaffinity(int pid, unsigned long cpusetsize, cpu_set_t* mask);
int unshare(int flags);
int setns(int fd, int nstype);

#ifdef __cplusplus
}
#endif

#endif
