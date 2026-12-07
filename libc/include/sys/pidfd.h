#ifndef _SYS_PIDFD_H
#define _SYS_PIDFD_H

#ifdef __cplusplus
extern "C" {
#endif

int pidfd_open(int pid, unsigned int flags);
int pidfd_send_signal(int pidfd, int sig, void* info, unsigned int flags);
int pidfd_getfd(int pidfd, int targetfd, unsigned int flags);
/* |fds[0..count)| are target descriptors on entry and local close-on-exec
 * dups on success. Unchanged on failure. Returns 0, or -1 with errno set. */
int pidfd_getfds(int pidfd, int* fds, unsigned long count, unsigned int flags);

#ifdef __cplusplus
}
#endif

#endif /* _SYS_PIDFD_H */
