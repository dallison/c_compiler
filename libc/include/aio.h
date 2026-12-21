#ifndef _AIO_H
#define _AIO_H

#include <signal.h>
#include <stddef.h>
#include <sys/types.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AIO_CANCELED 0
#define AIO_NOTCANCELED 1
#define AIO_ALLDONE 2

#define LIO_READ 0
#define LIO_WRITE 1
#define LIO_NOP 2

#define LIO_WAIT 0
#define LIO_NOWAIT 1

struct aiocb {
  int aio_fildes;
  int aio_lio_opcode;
  int aio_reqprio;
  volatile void* aio_buf;
  size_t aio_nbytes;
  struct sigevent aio_sigevent;
  off_t aio_offset;
  volatile int __error;
  volatile long __result;
  volatile int __state;
};

int aio_read(struct aiocb* cb);
int aio_write(struct aiocb* cb);
int aio_error(const struct aiocb* cb);
ssize_t aio_return(struct aiocb* cb);
int aio_cancel(int fd, struct aiocb* cb);
int aio_suspend(const struct aiocb* const list[], int nent,
                const struct timespec* timeout);
int aio_fsync(int op, struct aiocb* cb);
int lio_listio(int mode, struct aiocb* const list[], int nent,
               struct sigevent* sevp);

#ifdef __cplusplus
}
#endif

#endif
