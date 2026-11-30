#ifndef davecc_sched_h
#define davecc_sched_h

struct sched_param {
  int sched_priority;
};

#define SCHED_OTHER 0
#define SCHED_FIFO 1
#define SCHED_RR 2
#define SCHED_BATCH 3
#define SCHED_IDLE 5
#define SCHED_RESET_ON_FORK 0x40000000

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

#ifdef __cplusplus
extern "C" {
#endif

int sched_getcpu(void);
int sched_yield(void);
int sched_setscheduler(int pid, int policy, const struct sched_param* param);
int sched_setaffinity(int pid, unsigned long cpusetsize, const cpu_set_t* mask);
int sched_getaffinity(int pid, unsigned long cpusetsize, cpu_set_t* mask);

#ifdef __cplusplus
}
#endif

#endif
