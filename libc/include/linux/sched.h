#ifndef _LINUX_SCHED_H
#define _LINUX_SCHED_H

#include <sched.h>

/* Argument block for clone3(2), as in the Linux UAPI. */
struct clone_args {
  unsigned long long flags;
  unsigned long long pidfd;
  unsigned long long child_tid;
  unsigned long long parent_tid;
  unsigned long long exit_signal;
  unsigned long long stack;
  unsigned long long stack_size;
  unsigned long long tls;
  unsigned long long set_tid;
  unsigned long long set_tid_size;
  unsigned long long cgroup;
};

#endif
