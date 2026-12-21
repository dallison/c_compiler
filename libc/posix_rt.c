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

/* One process-wide SIGEV_THREAD target. Signal 31 stays blocked so the
 * default action cannot kill the process; a helper sigwaits and starts
 * the notify function. timer_create uses the same pattern on signal 64. */
#define MQ_NOTE_SIG 31

struct MqNoteJob {
  void (*fn)(union sigval);
  union sigval value;
};

static struct MqNoteJob mq_note;
static int mq_note_started;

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
    *job = mq_note;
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
  sigset_t block;
  pthread_t thread;
  if (notification == NULL || notification->sigev_notify != SIGEV_THREAD) {
    return Fail(syscall(SYS_mq_notify, mqdes, notification));
  }
  if (notification->sigev_notify_function == NULL) {
    errno = EINVAL;
    return -1;
  }
  sigemptyset(&block);
  sigaddset(&block, MQ_NOTE_SIG);
  if (pthread_sigmask(SIG_BLOCK, &block, NULL) != 0) return -1;
  mq_note.fn = notification->sigev_notify_function;
  mq_note.value = notification->sigev_value;
  if (!mq_note_started) {
    if (pthread_create(&thread, NULL, MqNoteWaiter, NULL) != 0) {
      errno = EAGAIN;
      return -1;
    }
    pthread_detach(thread);
    mq_note_started = 1;
  }
  memset(&sev, 0, sizeof(sev));
  sev.sigev_notify = SIGEV_SIGNAL;
  sev.sigev_signo = MQ_NOTE_SIG;
  sev.sigev_value = notification->sigev_value;
  return Fail(syscall(SYS_mq_notify, mqdes, &sev));
}

#define AIO_LIVE 16

static struct aiocb* aio_live[AIO_LIVE];
static int aio_live_lock;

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
    if (aio_live[i] == NULL && slot < 0) slot = i;
  }
  if (slot >= 0) aio_live[slot] = cb;
  AioUnlock();
  return slot >= 0 ? 0 : -1;
}

static void AioUntrack(struct aiocb* cb) {
  int i;
  AioLock();
  for (i = 0; i < AIO_LIVE; i++) {
    if (aio_live[i] == cb) aio_live[i] = NULL;
  }
  AioUnlock();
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

static int AioSubmit(struct aiocb* cb, int opcode) {
  pthread_t thread;
  if (cb == NULL || (cb->aio_nbytes != 0 && cb->aio_buf == NULL) ||
      cb->aio_fildes < 0) {
    errno = EINVAL;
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
    req.writing = opcode == LIO_WRITE;
    req.buf = (unsigned long long)(uintptr_t)cb->aio_buf;
    req.len = (unsigned long long)cb->aio_nbytes;
    req.off = (unsigned long long)cb->aio_offset;
    req.state = (unsigned long long)(uintptr_t)&cb->__state;
    req.error = (unsigned long long)(uintptr_t)&cb->__error;
    req.result = (unsigned long long)(uintptr_t)&cb->__result;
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

int aio_read(struct aiocb* cb) { return AioSubmit(cb, LIO_READ); }

int aio_write(struct aiocb* cb) { return AioSubmit(cb, LIO_WRITE); }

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
  __atomic_store_n(&cb->__state, 0, __ATOMIC_RELEASE);
  AioUntrack(cb);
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
    struct aiocb* live = aio_live[i];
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
  (void)sevp;
  if ((mode != LIO_WAIT && mode != LIO_NOWAIT) || nent < 0 ||
      (nent > 0 && list == NULL)) {
    errno = EINVAL;
    return -1;
  }
  for (i = 0; i < nent; i++) {
    int rc;
    if (list[i] == NULL || list[i]->aio_lio_opcode == LIO_NOP) continue;
    if (list[i]->aio_lio_opcode == LIO_READ) rc = aio_read(list[i]);
    else if (list[i]->aio_lio_opcode == LIO_WRITE) rc = aio_write(list[i]);
    else {
      errno = EINVAL;
      return -1;
    }
    if (rc != 0) return -1;
  }
  if (mode == LIO_WAIT) {
    return aio_suspend((const struct aiocb* const*)list, nent, NULL);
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
#define TIMER_NOTE_SIG 64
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
  sigset_t block;
  pthread_t thread;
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
  if (pthread_sigmask(SIG_BLOCK, &block, NULL) != 0) {
    TimerNoteLock();
    timer_notes[idx].used = 0;
    TimerNoteUnlock();
    return -1;
  }
  if (!timer_note_started) {
    if (pthread_create(&thread, NULL, TimerNoteWaiter, NULL) != 0) {
      TimerNoteLock();
      timer_notes[idx].used = 0;
      TimerNoteUnlock();
      errno = EAGAIN;
      return -1;
    }
    pthread_detach(thread);
    timer_note_started = 1;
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
