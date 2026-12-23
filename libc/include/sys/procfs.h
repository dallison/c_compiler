#ifndef sys_procfs_h
#define sys_procfs_h

#include <sys/types.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PRARGSZ 80

typedef struct timespec timestruc_t;

typedef struct prpsinfo {
  char pr_state;
  char pr_sname;
  char pr_zomb;
  char pr_nice;
  unsigned long pr_flag;
  uid_t pr_uid;
  gid_t pr_gid;
  pid_t pr_pid;
  pid_t pr_ppid;
  pid_t pr_pgrp;
  pid_t pr_sid;
  char pr_fname[16];
  char pr_psargs[PRARGSZ];
} prpsinfo_t;

typedef struct psinfo {
  int pr_flag;
  int pr_nlwp;
  pid_t pr_pid;
  pid_t pr_ppid;
  pid_t pr_pgid;
  pid_t pr_sid;
  uid_t pr_uid;
  gid_t pr_gid;
  char pr_fname[16];
  char pr_psargs[PRARGSZ];
  timestruc_t pr_start;
  timestruc_t pr_time;
} psinfo_t;

#ifdef __cplusplus
}
#endif

#endif
