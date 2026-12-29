/*
 * POSIX realtime: shm, message queues, async I/O, and POSIX timers.
 * DaveOS ships these in librt.so rather than libcdaveos.so.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <syscall.h>
#include <unistd.h>
#include <aio.h>
#include <mqueue.h>
#include <pthread.h>
#include <signal.h>
#include <sys/time.h>
#include <threads.h>
#include <time.h>

#if defined(__DAVECC_DAVEOS__)
#include <davecc_daveos_syscalls.h>

static int Fail(long result) {
  if (result >= 0) return (int)result;
  errno = (int)-result;
  return -1;
}

int shm_open(const char* name, int oflag, ...) {
  va_list ap;
  va_start(ap, oflag);
  int mode = 0;
  if ((oflag & O_CREAT) != 0) mode = va_arg(ap, int);
  va_end(ap);
  return Fail(syscall(SYS_SHM_OPEN, name, oflag, mode));
}

int shm_unlink(const char* name) {
  return Fail(syscall(SYS_SHM_UNLINK, name));
}


mqd_t mq_open(const char* name, int oflag, ...) {
  int mode = 0;
  struct mq_attr* attr = NULL;
  if ((oflag & O_CREAT) != 0) {
    va_list ap;
    va_start(ap, oflag);
    mode = va_arg(ap, int);
    attr = va_arg(ap, struct mq_attr*);
    va_end(ap);
  }
  return (mqd_t)Fail(syscall(SYS_mq_open, name, oflag, mode, attr));
}

int mq_close(mqd_t mqdes) { return close(mqdes); }

int mq_unlink(const char* name) {
  return Fail(syscall(SYS_mq_unlink, name));
}

int mq_timedsend(mqd_t mqdes, const char* msg_ptr, size_t msg_len,
                 unsigned int msg_prio, const struct timespec* abs_timeout) {
  return Fail(syscall(SYS_mq_timedsend, mqdes, msg_ptr, msg_len, msg_prio,
                      abs_timeout));
}

ssize_t mq_timedreceive(mqd_t mqdes, char* msg_ptr, size_t msg_len,
                        unsigned int* msg_prio,
                        const struct timespec* abs_timeout) {
  return (ssize_t)Fail(syscall(SYS_mq_timedreceive, mqdes, msg_ptr, msg_len,
                               msg_prio, abs_timeout));
}

int mq_send(mqd_t mqdes, const char* msg_ptr, size_t msg_len,
            unsigned int msg_prio) {
  return mq_timedsend(mqdes, msg_ptr, msg_len, msg_prio, NULL);
}

ssize_t mq_receive(mqd_t mqdes, char* msg_ptr, size_t msg_len,
                   unsigned int* msg_prio) {
  return mq_timedreceive(mqdes, msg_ptr, msg_len, msg_prio, NULL);
}

int mq_getattr(mqd_t mqdes, struct mq_attr* attr) {
  return Fail(syscall(SYS_mq_getsetattr, mqdes, 0, attr));
}

int mq_setattr(mqd_t mqdes, const struct mq_attr* newattr,
               struct mq_attr* oldattr) {
  return Fail(syscall(SYS_mq_getsetattr, mqdes, newattr, oldattr));
}

/* Keep both private notifications away from SIGSYS. Block them before
 * creating each librt waiter: otherwise a helper started first can take
 * the other helper's signal with its default (fatal) disposition. */
#define MQ_NOTE_SIG (SIGRTMAX - 1)
#define TIMER_NOTE_SIG SIGRTMAX

static int StartNoteWaiter(void* (*waiter)(void*)) {
  pthread_t thread;
  sigset_t block, old;
  sigemptyset(&block);
  sigaddset(&block, MQ_NOTE_SIG);
  sigaddset(&block, TIMER_NOTE_SIG);
  if (pthread_sigmask(SIG_BLOCK, &block, &old) != 0) return -1;
  int rc = pthread_create(&thread, NULL, waiter, NULL);
  pthread_sigmask(SIG_SETMASK, &old, NULL);
  if (rc != 0) {
    errno = rc;
    return -1;
  }
  pthread_detach(thread);
  return 0;
}

/* Serialize first use without holding an AIO or timer spinlock across
 * pthread_create. A failed start must allow the next caller to retry. */
static int EnsureNoteWaiter(int* started, void* (*waiter)(void*)) {
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&lock);
  int rc = *started ? 0 : StartNoteWaiter(waiter);
  if (rc == 0) *started = 1;
  pthread_mutex_unlock(&lock);
  return rc;
}

/* One process-wide SIGEV_THREAD target. */
struct MqNoteJob {
  void (*fn)(union sigval);
  union sigval value;
};

static struct MqNoteJob mq_note;
static int mq_note_started;
static pthread_mutex_t mq_note_lock = PTHREAD_MUTEX_INITIALIZER;

static void* MqNoteRun(void* arg) {
  struct MqNoteJob* job = (struct MqNoteJob*)arg;
  job->fn(job->value);
  free(job);
  return NULL;
}

static void* MqNoteWaiter(void* unused) {
  sigset_t set;
  (void)unused;
  sigemptyset(&set);
  sigaddset(&set, MQ_NOTE_SIG);
  for (;;) {
    int sig = 0;
    struct MqNoteJob* job;
    pthread_t thread;
    if (sigwait(&set, &sig) != 0) continue;
    job = (struct MqNoteJob*)malloc(sizeof(*job));
    if (job == NULL) continue;
    pthread_mutex_lock(&mq_note_lock);
    *job = mq_note;
    pthread_mutex_unlock(&mq_note_lock);
    if (job->fn == NULL || pthread_create(&thread, NULL, MqNoteRun, job) != 0) {
      free(job);
      continue;
    }
    pthread_detach(thread);
  }
  return NULL;
}

int mq_notify(mqd_t mqdes, const struct sigevent* notification) {
  struct sigevent sev;
  sigset_t block, old;
  if (notification == NULL || notification->sigev_notify != SIGEV_THREAD) {
    return Fail(syscall(SYS_mq_notify, mqdes, notification));
  }
  if (notification->sigev_notify_function == NULL) {
    errno = EINVAL;
    return -1;
  }
  sigemptyset(&block);
  sigaddset(&block, MQ_NOTE_SIG);
  if (pthread_sigmask(SIG_BLOCK, &block, &old) != 0) return -1;
  /* Another CPU may send as soon as the kernel accepts the registration.
   * Publish the callback and its value together, only on success. */
  pthread_mutex_lock(&mq_note_lock);
  if (!mq_note_started) {
    if (StartNoteWaiter(MqNoteWaiter) != 0) {
      pthread_mutex_unlock(&mq_note_lock);
      pthread_sigmask(SIG_SETMASK, &old, NULL);
      return -1;
    }
    mq_note_started = 1;
  }
  memset(&sev, 0, sizeof(sev));
  sev.sigev_notify = SIGEV_SIGNAL;
  sev.sigev_signo = MQ_NOTE_SIG;
  sev.sigev_value = notification->sigev_value;
  long rc = syscall(SYS_mq_notify, mqdes, &sev);
  if (rc == 0) {
    mq_note.fn = notification->sigev_notify_function;
    mq_note.value = notification->sigev_value;
  }
  pthread_mutex_unlock(&mq_note_lock);
  if (rc < 0) pthread_sigmask(SIG_SETMASK, &old, NULL);
  return Fail(rc);
}

#define AIO_LIVE 16
#define AIO_OP_READ 0
#define AIO_OP_WRITE 1
#define AIO_OP_FSYNC 2
#define AIO_OP_FDATASYNC 3
#define LIO_LIVE 4

struct AioLive {
  struct aiocb* cb;
  int notified;
  struct sigevent sev;
};

struct LioWait {
  struct aiocb* const* list;
  int nent;
  struct sigevent sev;
  int used;
  unsigned done;
};

static struct AioLive aio_live[AIO_LIVE];
static struct LioWait lio_live[LIO_LIVE];
static int aio_live_lock;
static int aio_note_started;

static void AioLock(void) {
  int expected = 0;
  while (!__atomic_compare_exchange_n(&aio_live_lock, &expected, 1, 0,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
  }
}

static void AioUnlock(void) {
  __atomic_store_n(&aio_live_lock, 0, __ATOMIC_RELEASE);
}

static int AioTrack(struct aiocb* cb) {
  int i;
  int slot = -1;
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    if (aio_live[i].cb == NULL && slot < 0) slot = i;
  }
  if (slot >= 0) {
    aio_live[slot].cb = cb;
    aio_live[slot].notified = 0;
    aio_live[slot].sev = cb->aio_sigevent;
  }
  AioUnlock();
  return slot >= 0 ? 0 : -1;
}

static int AioNotifyWanted(const struct sigevent* sev);
static void AioDeliver(const struct sigevent* sev);

static void AioMarkLioCb(struct aiocb* cb) {
  int i;
  int j;
  for (i = 0; i < LIO_LIVE; i++) {
    if (!lio_live[i].used || lio_live[i].list == NULL) continue;
    for (j = 0; j < lio_live[i].nent && j < 32; j++) {
      if (lio_live[i].list[j] == cb) {
        lio_live[i].done |= 1u << j;
      }
    }
  }
}

static int AioLioDone(struct LioWait* wait);

static void AioUntrack(struct aiocb* cb) {
  int i;
  int deliver = 0;
  int nlio = 0;
  int state;
  struct sigevent sev;
  struct sigevent lio_sev[LIO_LIVE];
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    if (aio_live[i].cb == cb) {
      /* aio_return can untrack before the waiter thread notices completion. */
      state = __atomic_load_n(&cb->__state, __ATOMIC_ACQUIRE);
      if (state == 3 || state == 4) {
        AioMarkLioCb(cb);
      }
      if (!aio_live[i].notified && (state == 3 || state == 4) &&
          AioNotifyWanted(&aio_live[i].sev)) {
        aio_live[i].notified = 1;
        sev = aio_live[i].sev;
        deliver = 1;
      }
      aio_live[i].cb = NULL;
      aio_live[i].notified = 0;
    }
  }
  for (i = 0; i < LIO_LIVE; i++) {
    if (!lio_live[i].used) continue;
    if (!AioLioDone(&lio_live[i])) continue;
    lio_sev[nlio++] = lio_live[i].sev;
    lio_live[i].used = 0;
  }
  AioUnlock();
  if (deliver) AioDeliver(&sev);
  for (i = 0; i < nlio; i++) {
    AioDeliver(&lio_sev[i]);
  }
}

#if !defined(__DAVECC_DAVEOS__)
static void* AioWorker(void* arg) {
  struct aiocb* cb = (struct aiocb*)arg;
  int state = 1;
  ssize_t n;
  if (!__atomic_compare_exchange_n(&cb->__state, &state, 2, 0, __ATOMIC_ACQ_REL,
                                   __ATOMIC_ACQUIRE)) {
    cb->__error = ECANCELED;
    cb->__result = -1;
  } else if (cb->aio_lio_opcode == LIO_WRITE) {
    n = pwrite(cb->aio_fildes, (const void*)cb->aio_buf, cb->aio_nbytes,
               cb->aio_offset);
    if (n < 0) {
      cb->__error = errno;
      cb->__result = -1;
    } else {
      cb->__error = 0;
      cb->__result = (long)n;
    }
  } else {
    n = pread(cb->aio_fildes, (void*)cb->aio_buf, cb->aio_nbytes,
              cb->aio_offset);
    if (n < 0) {
      cb->__error = errno;
      cb->__result = -1;
    } else {
      cb->__error = 0;
      cb->__result = (long)n;
    }
  }
  __atomic_store_n(&cb->__state, 3, __ATOMIC_RELEASE);
  (void)__davecc_addr_wake(&cb->__state, 1);
  return NULL;
}
#endif

struct AioNoteJob {
  void (*fn)(union sigval);
  union sigval value;
};

static void* AioNoteRun(void* arg) {
  struct AioNoteJob* job = (struct AioNoteJob*)arg;
  job->fn(job->value);
  free(job);
  return NULL;
}

static int AioNotifyWanted(const struct sigevent* sev) {
  if (sev == NULL) return 0;
  return sev->sigev_notify == SIGEV_SIGNAL ||
         sev->sigev_notify == SIGEV_THREAD;
}

static void AioDeliver(const struct sigevent* sev) {
  if (sev == NULL || sev->sigev_notify == SIGEV_NONE) return;
  if (sev->sigev_notify == SIGEV_SIGNAL) {
    (void)sigqueue(getpid(), sev->sigev_signo, sev->sigev_value);
    return;
  }
  if (sev->sigev_notify == SIGEV_THREAD &&
      sev->sigev_notify_function != NULL) {
    struct AioNoteJob* job = (struct AioNoteJob*)malloc(sizeof(*job));
    pthread_t thread;
    if (job == NULL) {
      sev->sigev_notify_function(sev->sigev_value);
      return;
    }
    job->fn = sev->sigev_notify_function;
    job->value = sev->sigev_value;
    if (pthread_create(&thread, NULL, AioNoteRun, job) != 0) {
      free(job);
      sev->sigev_notify_function(sev->sigev_value);
      return;
    }
    pthread_detach(thread);
  }
}

static int AioLioDone(struct LioWait* wait) {
  int i;
  for (i = 0; i < wait->nent; i++) {
    int state;
    if (wait->list[i] == NULL || wait->list[i]->aio_lio_opcode == LIO_NOP) {
      continue;
    }
    if (i < 32 && (wait->done & (1u << i)) != 0) {
      continue;
    }
    state = __atomic_load_n(&wait->list[i]->__state, __ATOMIC_ACQUIRE);
    if (state != 3 && state != 4) return 0;
    if (i < 32) wait->done |= 1u << i;
  }
  return 1;
}

static void AioScanNotify(void) {
  int i;
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    struct aiocb* cb = aio_live[i].cb;
    int state;
    struct sigevent sev;
    if (cb == NULL || aio_live[i].notified) continue;
    state = __atomic_load_n(&cb->__state, __ATOMIC_ACQUIRE);
    if (state != 3 && state != 4) continue;
    aio_live[i].notified = 1;
    sev = aio_live[i].sev;
    AioUnlock();
    AioDeliver(&sev);
    AioLock();
  }
  for (i = 0; i < LIO_LIVE; i++) {
    struct LioWait wait;
    if (!lio_live[i].used) continue;
    if (!AioLioDone(&lio_live[i])) continue;
    wait = lio_live[i];
    lio_live[i].used = 0;
    AioUnlock();
    AioDeliver(&wait.sev);
    AioLock();
  }
  AioUnlock();
}

static void* AioNoteWaiter(void* unused) {
  (void)unused;
  for (;;) {
    struct timespec slice;
    AioScanNotify();
    slice.tv_sec = 0;
    slice.tv_nsec = 10000000L;
    (void)nanosleep(&slice, NULL);
  }
  return NULL;
}

static int AioEnsureWaiter(void) {
  return EnsureNoteWaiter(&aio_note_started, AioNoteWaiter);
}

static int AioSubmitOp(struct aiocb* cb, int opcode, int kern_op) {
  pthread_t thread;
  if (cb == NULL || cb->aio_fildes < 0 ||
      ((kern_op == AIO_OP_READ || kern_op == AIO_OP_WRITE) &&
       cb->aio_nbytes != 0 && cb->aio_buf == NULL)) {
    errno = EINVAL;
    return -1;
  }
  if (AioNotifyWanted(&cb->aio_sigevent) && AioEnsureWaiter() != 0) {
    return -1;
  }
  if (AioTrack(cb) != 0) {
    errno = EAGAIN;
    return -1;
  }
  cb->aio_lio_opcode = opcode;
  cb->__error = EINPROGRESS;
  cb->__result = 0;
  __atomic_store_n(&cb->__state, 1, __ATOMIC_RELEASE);
#if defined(__DAVECC_DAVEOS__)
  {
    struct daveos_aio_req req;
    memset(&req, 0, sizeof(req));
    req.fd = cb->aio_fildes;
    req.writing = kern_op;
    req.buf = (unsigned long long)(uintptr_t)cb->aio_buf;
    req.len = (unsigned long long)cb->aio_nbytes;
    req.off = (unsigned long long)cb->aio_offset;
    req.state = (unsigned long long)(uintptr_t)&cb->__state;
    req.error = (unsigned long long)(uintptr_t)&cb->__error;
    req.result = (unsigned long long)(uintptr_t)&cb->__result;
    req.reqprio = cb->aio_reqprio;
    if (Fail(syscall(DAVEOS_SYS_AIO, &req)) < 0) {
      __atomic_store_n(&cb->__state, 0, __ATOMIC_RELEASE);
      AioUntrack(cb);
      return -1;
    }
  }
  (void)thread;
  return 0;
#else
  if (pthread_create(&thread, NULL, AioWorker, cb) != 0) {
    __atomic_store_n(&cb->__state, 0, __ATOMIC_RELEASE);
    AioUntrack(cb);
    errno = EAGAIN;
    return -1;
  }
  pthread_detach(thread);
  return 0;
#endif
}

static int AioSubmit(struct aiocb* cb, int opcode) {
  return AioSubmitOp(cb, opcode, opcode == LIO_WRITE ? AIO_OP_WRITE
                                                    : AIO_OP_READ);
}

int aio_read(struct aiocb* cb) { return AioSubmit(cb, LIO_READ); }

int aio_write(struct aiocb* cb) { return AioSubmit(cb, LIO_WRITE); }

int aio_fsync(int op, struct aiocb* cb) {
  int kern_op;
  if (op == O_SYNC || op == O_RSYNC) {
    kern_op = AIO_OP_FSYNC;
  } else if (op == O_DSYNC) {
    kern_op = AIO_OP_FDATASYNC;
  } else {
    errno = EINVAL;
    return -1;
  }
  return AioSubmitOp(cb, LIO_NOP, kern_op);
}

int aio_error(const struct aiocb* cb) {
  int state;
  if (cb == NULL) {
    errno = EINVAL;
    return -1;
  }
  state = __atomic_load_n(&cb->__state, __ATOMIC_ACQUIRE);
  if (state == 0) {
    errno = EINVAL;
    return -1;
  }
  if (state == 4) return ECANCELED;
  if (state != 3) return EINPROGRESS;
  return cb->__error;
}

ssize_t aio_return(struct aiocb* cb) {
  int state;
  int err;
  if (cb == NULL) {
    errno = EINVAL;
    return -1;
  }
  state = __atomic_load_n(&cb->__state, __ATOMIC_ACQUIRE);
  if (state != 3 && state != 4) {
    errno = EINVAL;
    return -1;
  }
  err = state == 4 ? ECANCELED : cb->__error;
  /* Deliver notification before the control block is marked idle. */
  AioUntrack(cb);
  __atomic_store_n(&cb->__state, 0, __ATOMIC_RELEASE);
  if (err != 0) {
    errno = err;
    return -1;
  }
  return (ssize_t)cb->__result;
}

int aio_cancel(int fd, struct aiocb* cb) {
  int i;
  int canceled = 0;
  int pending = 0;
  if (cb != NULL) {
    int state = 1;
    if (cb->aio_fildes != fd) {
      errno = EINVAL;
      return -1;
    }
    if (__atomic_compare_exchange_n(&cb->__state, &state, 4, 0, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
      return AIO_CANCELED;
    }
    if (state == 3 || state == 4 || state == 0) return AIO_ALLDONE;
    return AIO_NOTCANCELED;
  }
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    struct aiocb* live = aio_live[i].cb;
    int state;
    if (live == NULL || live->aio_fildes != fd) continue;
    state = 1;
    if (__atomic_compare_exchange_n(&live->__state, &state, 4, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      canceled++;
    } else if (state != 3 && state != 0 && state != 4) {
      pending++;
    }
  }
  AioUnlock();
  if (pending != 0) return AIO_NOTCANCELED;
  if (canceled != 0) return AIO_CANCELED;
  return AIO_ALLDONE;
}

static long long AioMonotonicUs(void) {
  struct timespec now;
  if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
  return (long long)now.tv_sec * 1000000LL + now.tv_nsec / 1000LL;
}

int aio_suspend(const struct aiocb* const list[], int nent,
                const struct timespec* timeout) {
  long long remain = -1;
  long long start;
  if (nent < 0 || (nent > 0 && list == NULL)) {
    errno = EINVAL;
    return -1;
  }
  if (timeout != NULL) {
    if (timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000L) {
      errno = EINVAL;
      return -1;
    }
    remain = (long long)timeout->tv_sec * 1000000LL + timeout->tv_nsec / 1000LL;
    if (remain < 0) remain = 0;
  }
  start = AioMonotonicUs();
  for (;;) {
    int i;
    const struct aiocb* wait = NULL;
    int any = 0;
    for (i = 0; i < nent; i++) {
      int state;
      if (list[i] == NULL) continue;
      any = 1;
      state = __atomic_load_n(&list[i]->__state, __ATOMIC_ACQUIRE);
      if (state == 3 || state == 4) return 0;
      if (state != 0) wait = list[i];
    }
    if (!any || wait == NULL) return 0;
    if (remain == 0) {
      errno = EAGAIN;
      return -1;
    }
    {
      int expected = __atomic_load_n(&wait->__state, __ATOMIC_ACQUIRE);
      long long slice = remain;
      int waited;
      if (expected == 3 || expected == 4) return 0;
      if (remain >= 0) {
        long long used = AioMonotonicUs() - start;
        if (used >= remain) {
          errno = EAGAIN;
          return -1;
        }
        slice = remain - used;
      }
      waited = __davecc_addr_wait(&wait->__state, &expected, sizeof(expected),
                                  slice);
      if (waited == thrd_timedout) {
        errno = EAGAIN;
        return -1;
      }
    }
  }
}

int lio_listio(int mode, struct aiocb* const list[], int nent,
               struct sigevent* sevp) {
  int i;
  int slot = -1;
  if ((mode != LIO_WAIT && mode != LIO_NOWAIT) || nent < 0 ||
      (nent > 0 && list == NULL)) {
    errno = EINVAL;
    return -1;
  }
  if (mode == LIO_NOWAIT && AioNotifyWanted(sevp)) {
    if (AioEnsureWaiter() != 0) return -1;
    AioLock();
    for (i = 0; i < LIO_LIVE; i++) {
      if (!lio_live[i].used) {
        slot = i;
        break;
      }
    }
    if (slot < 0) {
      AioUnlock();
      errno = EAGAIN;
      return -1;
    }
    lio_live[slot].list = list;
    lio_live[slot].nent = nent;
    lio_live[slot].sev = *sevp;
    lio_live[slot].used = 1;
    lio_live[slot].done = 0;
    AioUnlock();
  }
  for (i = 0; i < nent; i++) {
    int rc;
    if (list[i] == NULL || list[i]->aio_lio_opcode == LIO_NOP) continue;
    if (list[i]->aio_lio_opcode == LIO_READ) rc = aio_read(list[i]);
    else if (list[i]->aio_lio_opcode == LIO_WRITE) rc = aio_write(list[i]);
    else {
      errno = EINVAL;
      if (slot >= 0) {
        AioLock();
        lio_live[slot].used = 0;
        AioUnlock();
      }
      return -1;
    }
    if (rc != 0) {
      if (slot >= 0) {
        AioLock();
        lio_live[slot].used = 0;
        AioUnlock();
      }
      return -1;
    }
  }
  if (mode == LIO_WAIT) {
    return aio_suspend((const struct aiocb* const*)list, nent, NULL);
  }
  if (slot >= 0 && AioLioDone(&lio_live[slot])) {
    AioScanNotify();
  }
  return 0;
}

/*
 * timer_create(SIGEV_THREAD) is implemented in libc, mirroring mq_notify.
 * Signal 64 (TIMER_NOTE_SIG, the top realtime signal) stays blocked so its
 * default action cannot kill the process; a single detached helper sigwaits on
 * it and starts the notify function on its own detached thread for each
 * delivery. The kernel only ever sees SIGEV_SIGNAL, so it can keep rejecting
 * raw SIGEV_THREAD. si_value carries the slot index back to the waiter.
 */
#define TIMER_NOTE_MAX 4

struct TimerNote {
  void (*fn)(union sigval);
  union sigval value;
  timer_t id;
  int used;
};

static struct TimerNote timer_notes[TIMER_NOTE_MAX];
static int timer_notes_lock;
static int timer_note_started;

static void TimerNoteLock(void) {
  int expected = 0;
  while (!__atomic_compare_exchange_n(&timer_notes_lock, &expected, 1, 0,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
  }
}

static void TimerNoteUnlock(void) {
  __atomic_store_n(&timer_notes_lock, 0, __ATOMIC_RELEASE);
}

struct TimerNoteJob {
  void (*fn)(union sigval);
  union sigval value;
};

static void* TimerNoteRun(void* arg) {
  struct TimerNoteJob* job = (struct TimerNoteJob*)arg;
  job->fn(job->value);
  free(job);
  return NULL;
}

static void* TimerNoteWaiter(void* unused) {
  sigset_t set;
  (void)unused;
  sigemptyset(&set);
  sigaddset(&set, TIMER_NOTE_SIG);
  for (;;) {
    siginfo_t info;
    struct TimerNoteJob* job;
    pthread_t thread;
    int idx;
    memset(&info, 0, sizeof(info));
    /* Block forever on the note signal; si_value carries the slot index. */
    if (sigtimedwait(&set, &info, NULL) != TIMER_NOTE_SIG) continue;
    idx = (int)info.si_value;
    if (idx < 0 || idx >= TIMER_NOTE_MAX) continue;
    job = (struct TimerNoteJob*)malloc(sizeof(*job));
    if (job == NULL) continue;
    TimerNoteLock();
    if (!timer_notes[idx].used || timer_notes[idx].fn == NULL) {
      TimerNoteUnlock();
      free(job);
      continue;
    }
    job->fn = timer_notes[idx].fn;
    job->value = timer_notes[idx].value;
    TimerNoteUnlock();
    if (pthread_create(&thread, NULL, TimerNoteRun, job) != 0) {
      free(job);
      continue;
    }
    pthread_detach(thread);
  }
  return NULL;
}

int timer_create(clockid_t clockid, struct sigevent* sevp, timer_t* timerid) {
  struct sigevent sev;
  sigset_t block, old;
  int idx = -1;
  int i;
  int rc;

  if (sevp == NULL || sevp->sigev_notify != SIGEV_THREAD) {
    return Fail(syscall(SYS_timer_create, clockid, sevp, timerid));
  }
  if (sevp->sigev_notify_function == NULL || timerid == NULL) {
    errno = EINVAL;
    return -1;
  }

  TimerNoteLock();
  for (i = 0; i < TIMER_NOTE_MAX; i++) {
    if (!timer_notes[i].used) {
      idx = i;
      timer_notes[i].used = 1;
      timer_notes[i].fn = sevp->sigev_notify_function;
      timer_notes[i].value = sevp->sigev_value;
      timer_notes[i].id = -1;
      break;
    }
  }
  TimerNoteUnlock();
  if (idx < 0) {
    errno = EAGAIN;
    return -1;
  }

  sigemptyset(&block);
  sigaddset(&block, TIMER_NOTE_SIG);
  if (pthread_sigmask(SIG_BLOCK, &block, &old) != 0) {
    TimerNoteLock();
    timer_notes[idx].used = 0;
    TimerNoteUnlock();
    return -1;
  }
  if (EnsureNoteWaiter(&timer_note_started, TimerNoteWaiter) != 0) {
    TimerNoteLock();
    timer_notes[idx].used = 0;
    TimerNoteUnlock();
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return -1;
  }

  /* The kernel delivers SIGEV_SIGNAL signal 64 with si_value = slot index. */
  memset(&sev, 0, sizeof(sev));
  sev.sigev_notify = SIGEV_SIGNAL;
  sev.sigev_signo = TIMER_NOTE_SIG;
  sev.sigev_value.sival_int = idx;
  rc = Fail(syscall(SYS_timer_create, clockid, &sev, timerid));
  if (rc != 0) {
    TimerNoteLock();
    timer_notes[idx].used = 0;
    TimerNoteUnlock();
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return rc;
  }
  TimerNoteLock();
  timer_notes[idx].id = *timerid;
  TimerNoteUnlock();
  return 0;
}

int timer_settime(timer_t timerid, int flags, const struct itimerspec* neu,
                  struct itimerspec* old) {
  return Fail(syscall(SYS_timer_settime, timerid, flags, neu, old));
}

int timer_gettime(timer_t timerid, struct itimerspec* curr) {
  return Fail(syscall(SYS_timer_gettime, timerid, curr));
}

int timer_getoverrun(timer_t timerid) {
  return Fail(syscall(SYS_timer_getoverrun, timerid));
}

int timer_delete(timer_t timerid) {
  int rc = Fail(syscall(SYS_timer_delete, timerid));
  int i;
  /* Release a SIGEV_THREAD notify slot that referenced this timer. */
  TimerNoteLock();
  for (i = 0; i < TIMER_NOTE_MAX; i++) {
    if (timer_notes[i].used && timer_notes[i].id == timerid) {
      timer_notes[i].used = 0;
      timer_notes[i].fn = NULL;
    }
  }
  TimerNoteUnlock();
  return rc;
}

#endif
