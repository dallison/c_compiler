#ifndef _SYS_PIDFD_H
#define _SYS_PIDFD_H

#ifdef __cplusplus
extern "C" {
#endif

int pidfd_open(int pid, unsigned int flags);
int pidfd_send_signal(int pidfd, int sig, void* info, unsigned int flags);
int pidfd_getfd(int pidfd, int targetfd, unsigned int flags);

#ifdef __cplusplus
}
#endif

#endif /* _SYS_PIDFD_H */
