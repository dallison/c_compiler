#ifndef davecc_sys_poll_h
#define davecc_sys_poll_h

#ifdef __cplusplus
extern "C" {
#endif

#define POLLIN     0x0001
#define POLLPRI    0x0002
#define POLLOUT    0x0004
#define POLLERR    0x0008
#define POLLHUP    0x0010
#define POLLNVAL   0x0020
#define POLLRDNORM 0x0040
#define POLLWRNORM POLLOUT
#define POLLRDBAND 0x0080
#define POLLWRBAND 0x0100

struct pollfd {
  int fd;
  short events;
  short revents;
};

typedef unsigned int nfds_t;

int poll(struct pollfd* fds, nfds_t nfds, int timeout);
struct timespec;
struct __sigset_t;
int ppoll(struct pollfd* fds, nfds_t nfds, const struct timespec* timeout,
          const void* sigmask);

#ifdef __cplusplus
}
#endif

#endif
