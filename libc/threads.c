//
//  threads.c
//  libc
//
//  Host-backed guest threads via DaveCC syscalls.
//

#include <threads.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <syscall.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__DAVECC_DAVEOS__)
#include <davecc_rtld.h>
#include <linux/futex.h>
#endif
#if !defined(__DAVECC_NATIVE_DARWIN__)
#include <pthread.h>
#include <sched.h>
#endif

#if defined(__DAVECC_HAS_NATIVE_THREADS__)
#include <pthread.h>
#include <sched.h>
#define __DAVECC_HAS_GUEST_THREADS__ 1
#endif

#if defined(__DAVECC_NATIVE_DARWIN__)
#include <pthread.h>
#define __DAVECC_HAS_DARWIN_THREADS__ 1
#define __DAVECC_HAS_GUEST_THREADS__ 1
#endif

#define DAVECC_TSS_KEYS_MAX 64

typedef struct DaveCCTssKey {
  tss_dtor_t destructor;
  unsigned int generation;
  int active;
} DaveCCTssKey;

static DaveCCTssKey tss_keys[DAVECC_TSS_KEYS_MAX];
static unsigned int tss_registry_lock;
#if defined(__DAVECC_HAS_GUEST_THREADS__)
static __thread void* tss_values[DAVECC_TSS_KEYS_MAX];
static __thread unsigned int tss_generations[DAVECC_TSS_KEYS_MAX];

typedef struct DaveCCThreadExitJob {
  void (*fn)(void*);
  void* arg;
  struct DaveCCThreadExitJob* next;
} DaveCCThreadExitJob;

static __thread DaveCCThreadExitJob* thread_exit_jobs;
#else
static void* tss_values[DAVECC_TSS_KEYS_MAX];
static unsigned int tss_generations[DAVECC_TSS_KEYS_MAX];
#endif

#if defined(__DAVECC_HAS_NATIVE_THREADS__)
void __davecc_tls_thread_init(void);
void __davecc_tls_thread_fini(void);
long __davecc_linux_clone(void* stack_top, unsigned long flags, void* argument,
                          int (*entry)(void*), void* tls, int* tid);
void __davecc_linux_tls_copy(void* thread_pointer);
#if defined(__arm__)
#define DAVE_THREAD_MMAP SYS_mmap2
#else
#define DAVE_THREAD_MMAP SYS_mmap
#endif

typedef struct DaveCCConditionAtExit {
  cnd_t* condition;
  mtx_t* mutex;
  struct DaveCCConditionAtExit* next;
} DaveCCConditionAtExit;

static __thread DaveCCConditionAtExit* condition_at_exit;

typedef struct LinuxThread {
  volatile int tid;
  int result;
  int detached;
  struct LinuxThread* next_detached;
  thrd_start_t function;
  void* argument;
  void* stack;
  size_t stack_size;
  int owns_stack;
  void* tls;
  size_t tls_size;
} LinuxThread;

__thread LinuxThread* __davecc_linux_current_thread;
static LinuxThread* detached_threads;
static unsigned int detached_threads_lock;

static void LockDetachedThreads(void) {
  for (;;) {
    unsigned int expected = 0;
    if (__atomic_compare_exchange_n(&detached_threads_lock, &expected, 1, 0, 2,
                                    0)) {
      return;
    }
    syscall(SYS_futex, &detached_threads_lock, 0, 1, 0, 0, 0);
  }
}

static void UnlockDetachedThreads(void) {
  __atomic_store_n(&detached_threads_lock, 0, 3);
  syscall(SYS_futex, &detached_threads_lock, 1, 1, 0, 0, 0);
}

static void ReapDetachedThreads(void) {
  LinuxThread* ready = NULL;
  LockDetachedThreads();
  LinuxThread** link = &detached_threads;
  while (*link != NULL) {
    LinuxThread* thread = *link;
    if (__atomic_load_n(&thread->tid, 2) == 0) {
      *link = thread->next_detached;
      thread->next_detached = ready;
      ready = thread;
    } else {
      link = &thread->next_detached;
    }
  }
  UnlockDetachedThreads();

  while (ready != NULL) {
    LinuxThread* thread = ready;
    ready = thread->next_detached;
    if (thread->owns_stack) {
      syscall(SYS_munmap, thread->stack, thread->stack_size);
    }
    syscall(SYS_munmap, thread->tls, thread->tls_size);
    free(thread);
  }
}

int __davecc_linux_thread_entry(void* value) {
  LinuxThread* thread = (LinuxThread*)value;
  __davecc_linux_current_thread = thread;
  __davecc_tls_thread_init();
  int result = thread->function(thread->argument);
  thread->result = result;
  ReapDetachedThreads();
  __davecc_tls_thread_fini();
  return result;
}

static size_t LinuxPageUp(size_t n) {
  const size_t page = 4096;
  return (n + page - 1u) & ~(page - 1u);
}

/* stack_addr == NULL allocates stack_size plus an optional guard below it.
 * A caller-owned stack is not unmapped when the thread is reaped. */
static int LinuxThreadSpawn(thrd_t* thr, thrd_start_t func, void* arg,
                            void* stack_addr, size_t stack_size, size_t guard) {
  if (thr == NULL || func == NULL) return thrd_error;
  if (stack_size < 16384) return thrd_error;
  ReapDetachedThreads();
  LinuxThread* thread = (LinuxThread*)calloc(1, sizeof(LinuxThread));
  if (thread == NULL) return thrd_nomem;
  thread->tls_size = 64 * 1024;
  thread->tls =
      (void*)syscall(DAVE_THREAD_MMAP, 0, thread->tls_size, 3, 0x22, -1, 0);
  if (stack_addr != NULL) {
    thread->stack = stack_addr;
    thread->stack_size = stack_size;
    thread->owns_stack = 0;
  } else {
    size_t guard_bytes = guard == 0 ? 0 : LinuxPageUp(guard);
    size_t usable = LinuxPageUp(stack_size);
    thread->stack_size = guard_bytes + usable;
    thread->owns_stack = 1;
    thread->stack = (void*)syscall(DAVE_THREAD_MMAP, 0, thread->stack_size, 3,
                                   0x22, -1, 0);
    if (thread->stack != (void*)-1 && guard_bytes != 0) {
      long protect = syscall(SYS_mprotect, thread->stack, guard_bytes, 0);
      if (protect < 0) {
        syscall(SYS_munmap, thread->stack, thread->stack_size);
        thread->stack = (void*)-1;
      }
    }
  }
  if (thread->stack == (void*)-1 || thread->tls == (void*)-1) {
    if (thread->owns_stack && thread->stack != (void*)-1)
      syscall(SYS_munmap, thread->stack, thread->stack_size);
    if (thread->tls != (void*)-1)
      syscall(SYS_munmap, thread->tls, thread->tls_size);
    free(thread);
    return thrd_nomem;
  }
  thread->function = func;
  thread->argument = arg;
  __davecc_linux_tls_copy(thread->tls);
  unsigned long flags = 0x3d0f00;
  long child = __davecc_linux_clone(
      (char*)thread->stack + thread->stack_size, flags, thread,
      __davecc_linux_thread_entry, thread->tls, (int*)&thread->tid);
  if (child < 0) {
    if (thread->owns_stack)
      syscall(SYS_munmap, thread->stack, thread->stack_size);
    syscall(SYS_munmap, thread->tls, thread->tls_size);
    free(thread);
    return child == -ENOMEM || child == -EAGAIN ? thrd_nomem : thrd_error;
  }
  *thr = (thrd_t)(uintptr_t)thread;
  return thrd_success;
}

int thrd_create(thrd_t* thr, thrd_start_t func, void* arg) {
  return LinuxThreadSpawn(thr, func, arg, NULL, 1024 * 1024, 0);
}

int thrd_detach(thrd_t thr) {
  LinuxThread* thread = (LinuxThread*)(uintptr_t)thr;
  if (thread == NULL) return thrd_error;
  LockDetachedThreads();
  if (thread->detached) {
    UnlockDetachedThreads();
    return thrd_error;
  }
  thread->detached = 1;
  thread->next_detached = detached_threads;
  detached_threads = thread;
  UnlockDetachedThreads();
  ReapDetachedThreads();
  return thrd_success;
}

int thrd_join(thrd_t thr, int* res) {
  LinuxThread* thread = (LinuxThread*)(uintptr_t)thr;
  if (thread == NULL || thread->detached) return thrd_error;
  while (__atomic_load_n(&thread->tid, 2) != 0) {
    int expected = __atomic_load_n(&thread->tid, 0);
    if (expected != 0)
      syscall(SYS_futex, &thread->tid, 0, expected, 0, 0, 0);
  }
  if (res != NULL) *res = thread->result;
  if (thread->owns_stack)
    syscall(SYS_munmap, thread->stack, thread->stack_size);
  syscall(SYS_munmap, thread->tls, thread->tls_size);
  free(thread);
  ReapDetachedThreads();
  return thrd_success;
}

int thrd_sleep(const struct timespec* duration, struct timespec* remaining) {
  if (duration == NULL || duration->tv_sec < 0 || duration->tv_nsec < 0 ||
      duration->tv_nsec >= 1000000000)
    return -1;
#if defined(__risc_v__) && defined(__ILP32__)
  long long native_duration[2] = {duration->tv_sec, duration->tv_nsec};
  long long native_remaining[2];
  long result = syscall(SYS_clock_nanosleep_time64, 0, 0, native_duration,
                        remaining != NULL ? native_remaining : NULL, 0, 0);
  if (result < 0 && remaining != NULL) {
    remaining->tv_sec = (time_t)native_remaining[0];
    remaining->tv_nsec = (long)native_remaining[1];
  }
#else
  long result = syscall(SYS_nanosleep, duration, remaining);
#endif
  return result == 0 ? 0 : (errno == EINTR ? -2 : -1);
}

thrd_t thrd_current(void) {
  if (__davecc_linux_current_thread != NULL) {
    return (thrd_t)(uintptr_t)__davecc_linux_current_thread;
  }
  return (thrd_t)syscall(SYS_gettid);
}

int thrd_equal(thrd_t a, thrd_t b) {
  return a == b;
}

void thrd_exit(int res) {
  if (__davecc_linux_current_thread != NULL) {
    __davecc_linux_current_thread->result = res;
    ReapDetachedThreads();
    __davecc_tls_thread_fini();
  }
  syscall(SYS_exit, res);
  for (;;) {}
}

#elif defined(__DAVECC_HAS_DARWIN_THREADS__)
typedef struct DaveCCConditionAtExit {
  cnd_t* condition;
  mtx_t* mutex;
  struct DaveCCConditionAtExit* next;
} DaveCCConditionAtExit;

static __thread DaveCCConditionAtExit* condition_at_exit;

int sched_yield(void);
void __davecc_thread_exit_callbacks(void);

typedef struct DarwinThreadStart {
  thrd_start_t function;
  void* argument;
} DarwinThreadStart;

static void* DarwinThreadEntry(void* value) {
  DarwinThreadStart start = *(DarwinThreadStart*)value;
  free(value);
  int result = start.function(start.argument);
  __davecc_thread_exit_callbacks();
  return (void*)(intptr_t)result;
}

int thrd_create(thrd_t* thr, thrd_start_t func, void* arg) {
  if (thr == NULL || func == NULL) return thrd_error;
  DarwinThreadStart* start = malloc(sizeof(*start));
  if (start == NULL) return thrd_nomem;
  start->function = func;
  start->argument = arg;
  pthread_t thread;
  int result = pthread_create(&thread, NULL, DarwinThreadEntry, start);
  if (result != 0) {
    free(start);
    return result == EAGAIN || result == ENOMEM ? thrd_nomem : thrd_error;
  }
  *thr = (thrd_t)thread;
  return thrd_success;
}

int thrd_detach(thrd_t thr) {
  return pthread_detach((pthread_t)thr) == 0 ? thrd_success : thrd_error;
}

int thrd_join(thrd_t thr, int* res) {
  void* value = NULL;
  if (pthread_join((pthread_t)thr, &value) != 0) return thrd_error;
  if (res != NULL) *res = (int)(intptr_t)value;
  return thrd_success;
}

int thrd_sleep(const struct timespec* duration, struct timespec* remaining) {
  if (duration == NULL || duration->tv_sec < 0 || duration->tv_nsec < 0 ||
      duration->tv_nsec >= 1000000000)
    return -1;
  if (nanosleep(duration, remaining) == 0) return 0;
  return errno == EINTR ? -2 : -1;
}

thrd_t thrd_current(void) {
  return (thrd_t)pthread_self();
}

int thrd_equal(thrd_t a, thrd_t b) {
  return a == b;
}

void thrd_exit(int res) {
  __davecc_thread_exit_callbacks();
  pthread_exit((void*)(intptr_t)res);
}

// libSystem's public futex-style API (macOS 14.4+).
enum { kDarwinClockMachAbsoluteTime = 32 };
int os_sync_wait_on_address(void* address, uint64_t value, size_t size,
                            uint32_t flags);
int os_sync_wait_on_address_with_timeout(void* address, uint64_t value,
                                         size_t size, uint32_t flags,
                                         uint32_t clock, uint64_t timeout_ns);
int os_sync_wake_by_address_any(void* address, size_t size, uint32_t flags);
int os_sync_wake_by_address_all(void* address, size_t size, uint32_t flags);
int sysctlbyname(const char* name, void* old_value, size_t* old_size,
                 void* new_value, size_t new_size);

#elif defined(__DAVECC_HAS_GUEST_THREADS__)
void __davecc_tls_thread_init(void);
void __davecc_tls_thread_fini(void);

typedef struct DaveCCConditionAtExit {
  cnd_t* condition;
  mtx_t* mutex;
  struct DaveCCConditionAtExit* next;
} DaveCCConditionAtExit;

static __thread DaveCCConditionAtExit* condition_at_exit;

#if defined(__DAVECC_DAVEOS__)
/* Linux executables use the Linux thread ABI, including when their seccomp
 * policy only permits pthread-style clone. Keep the numeric pthread_t used
 * by the DaveOS signal and scheduling APIs. The kernel clears live_tid on
 * exit; the stable tid remains the join handle until we reap the record. */
const struct DaveLinuxStartup* __davecc_linux_startup;
extern int clone(int (*)(void*), void*, int, void*, ...);
static void GuestWordLock(unsigned int*);
static void GuestWordUnlock(unsigned int*);
static int CancelArmed(pthread_t);
static void CancelAct(void);

typedef struct CloneThread {
  struct CloneThread* next;
  int live_tid;
  thrd_t tid;
  int detached;
  int joining;
  int result;
  thrd_start_t fn;
  void* arg;
  void* mapping;
  size_t length;
  void* stack;
  size_t stack_size;
  size_t guard;
  void* pthread_result;
} CloneThread;

static CloneThread* clone_threads;
static unsigned int clone_lock;
static __thread CloneThread* clone_self;
static struct daveos_thread_create fork_main_stack;

static CloneThread* CloneFind(thrd_t tid) {
  for (CloneThread* t = clone_threads; t != NULL; t = t->next)
    if (t->tid == tid) return t;
  return NULL;
}

/* Under clone_lock. Only reclaim stacks after the kernel's clear_tid. */
static void CloneReap(void) {
  CloneThread** link = &clone_threads;
  while (*link != NULL) {
    CloneThread* t = *link;
    if (t->detached && __atomic_load_n(&t->live_tid, __ATOMIC_ACQUIRE) == 0) {
      *link = t->next;
      syscall(SYS_munmap, t->mapping, t->length);
      free(t);
    } else {
      link = &t->next;
    }
  }
}

/* Reclaim before even allocating the start wrapper: the old stacks may
 * be the reason a new allocation would fail. */
static void CloneReapBeforeSpawn(void) {
  GuestWordLock(&clone_lock);
  CloneReap();
  GuestWordUnlock(&clone_lock);
}

static int CloneEntry(void* data) {
  CloneThread* t = data;
  clone_self = t;
  __davecc_tls_thread_init();
  int result = t->fn(t->arg);
  thrd_exit(result);
  return result;
}

static int CloneSpawn(thrd_t* out, thrd_start_t fn, void* arg, void* stack,
                      size_t size, size_t guard, int detached) {
  const struct DaveLinuxStartup* startup = __davecc_linux_startup;
  if (size < 16384 || size > SIZE_MAX - 4095 || guard > SIZE_MAX - 4095 ||
      startup->tls_size > SIZE_MAX - 4111) return EINVAL;
  size_t tls = (startup->tls_size + 16 + 4095) & ~(size_t)4095;
  size_t usable = stack ? 0 : (size + 4095) & ~(size_t)4095;
  guard = stack ? 0 : (guard + 4095) & ~(size_t)4095;
  if (usable > SIZE_MAX - tls || guard > SIZE_MAX - tls - usable ||
      (stack && (uintptr_t)stack > UINTPTR_MAX - size)) return EINVAL;
  CloneThread* t = calloc(1, sizeof(*t));
  if (!t) return EAGAIN;
  t->length = guard + usable + tls;
  long base = syscall(SYS_mmap, 0, t->length, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (base < 0 || (guard && syscall(SYS_mprotect, base, guard, PROT_NONE) < 0)) {
    if (base >= 0) syscall(SYS_munmap, base, t->length);
    free(t);
    return EAGAIN;
  }
  t->mapping = (void*)base;
  t->stack = stack ? stack : (void*)(base + guard);
  t->stack_size = stack ? size : usable;
  t->guard = guard;
  t->detached = detached;
  t->fn = fn;
  t->arg = arg;
  char* tp = (char*)base + guard + usable;
  memcpy(tp + 16, startup->tls_image, startup->tls_size);
  uintptr_t top = ((uintptr_t)t->stack + t->stack_size) & ~(uintptr_t)15;
  int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
              CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS |
              CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
  GuestWordLock(&clone_lock);
  int tid = clone(CloneEntry, (void*)top, flags, t, &t->live_tid, tp, &t->live_tid);
  if (tid < 0) {
    int error = errno;
    GuestWordUnlock(&clone_lock);
    syscall(SYS_munmap, base, t->length);
    free(t);
    return error;
  }
  t->tid = (thrd_t)tid;
  t->next = clone_threads;
  clone_threads = t;
  *out = t->tid;
  GuestWordUnlock(&clone_lock);
  return 0;
}

static int CloneJoin(thrd_t tid, int* result, void** value, int detach) {
  if (!detach && tid == thrd_current()) return EDEADLK;
  GuestWordLock(&clone_lock);
  CloneThread* t = CloneFind(tid);
  if (!t || t->detached || t->joining) {
    GuestWordUnlock(&clone_lock);
    return t ? EINVAL : ESRCH;
  }
  if (!detach) {
    t->joining = 1;
    GuestWordUnlock(&clone_lock);
    int live;
    while ((live = __atomic_load_n(&t->live_tid, __ATOMIC_ACQUIRE)) != 0) {
      long rc = syscall(SYS_futex, &t->live_tid, FUTEX_WAIT, live, 0, 0, 0);
      if (rc == -EINTR && !CancelArmed(pthread_self())) continue;
      if (rc < 0 && rc != -EAGAIN) {
        GuestWordLock(&clone_lock);
        t->joining = 0;
        GuestWordUnlock(&clone_lock);
        CancelAct();
        return (int)-rc;
      }
    }
    GuestWordLock(&clone_lock);
    if (result) *result = t->result;
    if (value) *value = t->pthread_result;
  }
  t->detached = 1;
  CloneReap();
  GuestWordUnlock(&clone_lock);
  return 0;
}
#endif

int thrd_create(thrd_t* thr, thrd_start_t func, void* arg) {
  if (thr == NULL || func == NULL) {
    return thrd_error;
  }
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_linux_startup) {
    CloneReapBeforeSpawn();
    return CloneSpawn(thr, func, arg, NULL, 256 * 1024, 0, 0) == 0
               ? thrd_success : thrd_error;
  }
#endif
  long tid = syscall(SYS_THREAD_CREATE, func, arg, __davecc_tls_thread_init,
                     __davecc_tls_thread_fini, 0);
  if (tid <= 0) {
    return tid == -ENOMEM || tid == -EAGAIN ? thrd_nomem : thrd_error;
  }
  *thr = (thrd_t)tid;
  return thrd_success;
}

int thrd_detach(thrd_t thr) {
  if (thr == 0) {
    return thrd_error;
  }
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_linux_startup)
    return CloneJoin(thr, NULL, NULL, 1) == 0 ? thrd_success : thrd_error;
#endif
  return syscall(SYS_THREAD_DETACH, thr) == 0 ? thrd_success : thrd_error;
}

int thrd_join(thrd_t thr, int* res) {
  if (thr == 0) {
    return thrd_error;
  }
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_linux_startup)
    return CloneJoin(thr, res, NULL, 0) == 0 ? thrd_success : thrd_error;
#endif
  long rc = syscall(SYS_THREAD_JOIN, thr, res);
  if (rc != 0) {
    return thrd_error;
  }
  return thrd_success;
}

int thrd_sleep(const struct timespec* duration, struct timespec* remaining) {
  if (duration == NULL || duration->tv_sec < 0 || duration->tv_nsec < 0 ||
      duration->tv_nsec >= 1000000000) {
    return -1;
  }
#if defined(__DAVECC_DAVEOS__)
  long result = syscall(SYS_nanosleep, duration, remaining);
#else
  long result = syscall(SYS_THREAD_SLEEP, duration, remaining);
#endif
  return result == 0 ? 0 : (result == -EINTR ? -2 : -1);
}

thrd_t thrd_current(void) {
#if defined(__DAVECC_DAVEOS__)
  return (thrd_t)syscall(SYS_gettid);
#else
  return (thrd_t)syscall(SYS_THREAD_SELF);
#endif
}

int thrd_equal(thrd_t a, thrd_t b) {
  return a == b;
}

void thrd_exit(int res) {
  /* pthread_exit reaches this syscall directly, so it never returns to the
   * trampoline that would otherwise run tls_fini. A second call is a no-op. */
  __davecc_tls_thread_fini();
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_linux_startup) {
    if (clone_self) clone_self->result = res;
    syscall(SYS_exit, res);
    __builtin_unreachable();
  }
#endif
  syscall(SYS_THREAD_EXIT, res);
}
#else
int thrd_create(thrd_t* thr, thrd_start_t func, void* arg) {
  (void)thr;
  (void)func;
  (void)arg;
  return thrd_error;
}

int thrd_detach(thrd_t thr) {
  (void)thr;
  return thrd_error;
}

int thrd_join(thrd_t thr, int* res) {
  (void)thr;
  (void)res;
  return thrd_error;
}

thrd_t thrd_current(void) {
  return 0;
}

int thrd_equal(thrd_t a, thrd_t b) {
  return a == b;
}

void thrd_exit(int res) {
  exit(res);
}

int thrd_sleep(const struct timespec* duration, struct timespec* remaining) {
  (void)duration;
  (void)remaining;
  return -1;
}
#endif

int __davecc_addr_wait(const volatile void* address, const void* expected,
                       size_t size, long long timeout_us) {
#if defined(__DAVECC_HAS_NATIVE_THREADS__)
  if (size != sizeof(unsigned int)) return thrd_error;
  unsigned int expected_value = *(const unsigned int*)expected;
  struct timespec timeout;
  void* timeout_pointer = NULL;
#if defined(__risc_v__) && defined(__ILP32__)
  long long native_timeout[2];
#endif
  if (timeout_us >= 0) {
    timeout.tv_sec = timeout_us / 1000000;
    timeout.tv_nsec = (timeout_us % 1000000) * 1000;
#if defined(__risc_v__) && defined(__ILP32__)
    native_timeout[0] = timeout.tv_sec;
    native_timeout[1] = timeout.tv_nsec;
    timeout_pointer = native_timeout;
#else
    timeout_pointer = &timeout;
#endif
  }
  long result =
      syscall(SYS_futex, address, 0, expected_value, timeout_pointer, 0, 0);
  if (result == 0 || errno == EAGAIN) return thrd_success;
  return errno == ETIMEDOUT ? thrd_timedout : thrd_error;
#elif defined(__DAVECC_HAS_DARWIN_THREADS__)
  if (size != sizeof(unsigned int)) return thrd_error;
  uint64_t expected_value = *(const unsigned int*)expected;
  if (timeout_us < 0) {
    (void)os_sync_wait_on_address((void*)address, expected_value, size, 0);
    return thrd_success;
  }
  if (timeout_us > LLONG_MAX / 1000) timeout_us = LLONG_MAX / 1000;
  if (os_sync_wait_on_address_with_timeout(
          (void*)address, expected_value, size, 0,
          kDarwinClockMachAbsoluteTime, (uint64_t)timeout_us * 1000) >= 0) {
    return thrd_success;
  }
  return errno == ETIMEDOUT ? thrd_timedout : thrd_success;
#elif defined(__DAVECC_HAS_GUEST_THREADS__)
#if defined(__DAVECC_DAVEOS__)
  // Keep the shared key for process-shared locks and for byte waits,
  // whose wake API does not carry a size.
  if (size == sizeof(unsigned int) && ((uintptr_t)address & 3) == 0) {
    struct timespec timeout;
    if (timeout_us >= 0) {
      timeout.tv_sec = timeout_us / 1000000;
      timeout.tv_nsec = (timeout_us % 1000000) * 1000;
    }
    unsigned int value;
    memcpy(&value, expected, sizeof(value));
    long rc = syscall(SYS_futex, address, FUTEX_WAIT, value,
                      timeout_us < 0 ? NULL : &timeout, 0, 0);
    // Match SYS_ADDR_WAIT: callers recheck the predicate after a signal.
    if (rc == 0 || rc == -EAGAIN || rc == -EINTR) return thrd_success;
    return rc == -ETIMEDOUT ? thrd_timedout : thrd_error;
  }
#endif
  long result = syscall(SYS_ADDR_WAIT, address, expected, size, timeout_us);
  if (result == 0) {
    return thrd_success;
  }
  return result == 1 ? thrd_timedout : thrd_error;
#else
  (void)address;
  (void)expected;
  (void)size;
  (void)timeout_us;
  return thrd_error;
#endif
}

int __davecc_addr_wake(const volatile void* address, int wake_all) {
#if defined(__DAVECC_HAS_NATIVE_THREADS__)
  return syscall(SYS_futex, address, 1, wake_all ? INT_MAX : 1, 0, 0, 0) >= 0
             ? thrd_success
             : thrd_error;
#elif defined(__DAVECC_HAS_DARWIN_THREADS__)
  // Every waiter goes through __davecc_addr_wait, which only accepts 4 bytes.
  // Waking with no waiters fails with ENOENT, which is not an error here.
  if (wake_all) {
    (void)os_sync_wake_by_address_all((void*)address, sizeof(unsigned int), 0);
  } else {
    (void)os_sync_wake_by_address_any((void*)address, sizeof(unsigned int), 0);
  }
  return thrd_success;
#elif defined(__DAVECC_HAS_GUEST_THREADS__)
#if defined(__DAVECC_DAVEOS__)
  if (((uintptr_t)address & 3) == 0) {
    long rc = syscall(SYS_futex, address, FUTEX_WAKE, wake_all ? INT_MAX : 1,
                      0, 0, 0);
    return rc >= 0 ? thrd_success : thrd_error;
  }
#endif
  return syscall(SYS_ADDR_WAKE, address, wake_all) >= 0 ? thrd_success
                                                        : thrd_error;
#else
  (void)address;
  (void)wake_all;
  return thrd_error;
#endif
}

unsigned int __davecc_hardware_concurrency(void) {
#if defined(__DAVECC_HAS_NATIVE_THREADS__) || defined(__DAVECC_DAVEOS__)
  unsigned long mask[16] = {0};
  long bytes = syscall(SYS_sched_getaffinity, 0, sizeof(mask), mask);
  if (bytes < 0) return 0;
  unsigned int count = 0;
  for (size_t i = 0; i < sizeof(mask) / sizeof(mask[0]); ++i) {
    unsigned long value = mask[i];
    while (value != 0) {
      value &= value - 1;
      ++count;
    }
  }
  return count;
#elif defined(__DAVECC_HAS_DARWIN_THREADS__)
  int count = 0;
  size_t count_size = sizeof(count);
  if (sysctlbyname("hw.logicalcpu", &count, &count_size, NULL, 0) != 0) {
    return 0;
  }
  return count > 0 ? (unsigned int)count : 0;
#elif defined(__DAVECC_HAS_GUEST_THREADS__)
  long result = syscall(SYS_HARDWARE_CONCURRENCY);
  return result > 0 ? (unsigned int)result : 0;
#else
  return 0;
#endif
}

// darwin_support.c supplies the clocks on Darwin.
#if !defined(__DAVECC_HAS_DARWIN_THREADS__)
long long __davecc_monotonic_time_us(void) {
#if defined(__DAVECC_HAS_NATIVE_THREADS__) || defined(__DAVECC_DAVEOS__)
#if defined(__risc_v__) && defined(__ILP32__)
  long long value[2];
  if (syscall(SYS_clock_gettime64, 1, value) == 0)
    return value[0] * 1000000 + value[1] / 1000;
#else
  struct timespec value;
  if (syscall(SYS_clock_gettime, 1, &value) == 0)
    return (long long)value.tv_sec * 1000000 + value.tv_nsec / 1000;
#endif
  return (long long)clock();
#elif defined(__DAVECC_HAS_HOST_CLOCK__)
  long long result = 0;
  if (syscall(SYS_MONOTONIC_TIME, &result) == 0) {
    return result;
  }
  return (long long)clock();
#else
  static long long deterministic_time;
  return deterministic_time++;
#endif
}

long long __davecc_realtime_time_us(void) {
#if defined(__DAVECC_HAS_NATIVE_THREADS__) || defined(__DAVECC_DAVEOS__)
#if defined(__risc_v__) && defined(__ILP32__)
  long long value[2];
  if (syscall(SYS_clock_gettime64, 0, value) == 0)
    return value[0] * 1000000 + value[1] / 1000;
#else
  struct timespec value;
  if (syscall(SYS_clock_gettime, 0, &value) == 0)
    return (long long)value.tv_sec * 1000000 + value.tv_nsec / 1000;
#endif
#elif defined(__DAVECC_HAS_HOST_CLOCK__)
  long long result = 0;
  if (syscall(SYS_REALTIME_TIME, &result) == 0) {
    return result;
  }
#endif
  return (long long)time(NULL) * 1000000;
}
#endif

void thrd_yield(void) {
#if defined(__DAVECC_HAS_NATIVE_THREADS__) || defined(__DAVECC_DAVEOS__)
  (void)syscall(SYS_sched_yield);
#elif defined(__DAVECC_HAS_DARWIN_THREADS__)
  (void)sched_yield();
#elif defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)syscall(SYS_THREAD_YIELD);
#endif
}

#if defined(__DAVECC_HAS_GUEST_THREADS__)
/* 3-state futex word lock: 0 = unlocked, 1 = locked uncontended,
 * 2 = locked with waiters. Uncontended lock/unlock make zero syscalls;
 * contended waiters block instead of yield-spinning so FIFO threads
 * cannot starve a lower-priority holder on the same CPU. */
static void GuestWordLock(unsigned int* word) {
  unsigned int expected = 0;
  if (__atomic_compare_exchange_n(word, &expected, 1, 0, 2, 0)) {
    return;
  }
  while (__atomic_exchange_n(word, 2, 2) != 0) {
    unsigned int wait_val = 2;
    (void)__davecc_addr_wait(word, &wait_val, sizeof(wait_val), -1);
  }
}

static void GuestWordUnlock(unsigned int* word) {
  if (__atomic_exchange_n(word, 0, 3) == 2) {
    (void)__davecc_addr_wake(word, 1);
  }
}
#endif

static void TssRegistryLock(void) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  GuestWordLock(&tss_registry_lock);
#endif
}

static void TssRegistryUnlock(void) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  GuestWordUnlock(&tss_registry_lock);
#endif
}

void __davecc_tss_thread_init(void) {
  for (tss_t key = 0; key < DAVECC_TSS_KEYS_MAX; ++key) {
    tss_values[key] = NULL;
    tss_generations[key] = 0;
  }
}

int tss_create(tss_t* key, tss_dtor_t destructor) {
  if (key == NULL) return thrd_error;
  TssRegistryLock();
  for (tss_t i = 0; i < DAVECC_TSS_KEYS_MAX; ++i) {
    if (!tss_keys[i].active) {
      unsigned int generation = tss_keys[i].generation + 1;
      if (generation == 0) generation = 1;
      tss_keys[i].generation = generation;
      tss_keys[i].destructor = destructor;
      tss_keys[i].active = 1;
      *key = i;
      TssRegistryUnlock();
      return thrd_success;
    }
  }
  TssRegistryUnlock();
  return thrd_error;
}

void tss_delete(tss_t key) {
  if (key >= DAVECC_TSS_KEYS_MAX) return;
  TssRegistryLock();
  tss_keys[key].active = 0;
  tss_keys[key].destructor = NULL;
  TssRegistryUnlock();
}

void* tss_get(tss_t key) {
  if (key >= DAVECC_TSS_KEYS_MAX) return NULL;
  TssRegistryLock();
  int valid = tss_keys[key].active &&
              tss_generations[key] == tss_keys[key].generation;
  void* value = valid ? tss_values[key] : NULL;
  TssRegistryUnlock();
  return value;
}

int tss_set(tss_t key, void* value) {
  if (key >= DAVECC_TSS_KEYS_MAX) return thrd_error;
  TssRegistryLock();
  if (!tss_keys[key].active) {
    TssRegistryUnlock();
    return thrd_error;
  }
  tss_values[key] = value;
  tss_generations[key] = tss_keys[key].generation;
  TssRegistryUnlock();
  return thrd_success;
}

static void RunTssDestructors(void) {
  for (int pass = 0; pass < TSS_DTOR_ITERATIONS; ++pass) {
    int called_destructor = 0;
    for (tss_t key = 0; key < DAVECC_TSS_KEYS_MAX; ++key) {
      TssRegistryLock();
      int valid = tss_keys[key].active &&
                  tss_generations[key] == tss_keys[key].generation;
      void* value = valid ? tss_values[key] : NULL;
      tss_dtor_t destructor = valid ? tss_keys[key].destructor : NULL;
      tss_values[key] = NULL;
      TssRegistryUnlock();
      if (value != NULL && destructor != NULL) {
        called_destructor = 1;
        destructor(value);
      }
    }
    if (!called_destructor) return;
  }
}

static thrd_t MutexOwnerToken(void) {
  thrd_t owner = thrd_current();
  return owner == 0 ? 1 : owner;
}

static unsigned int MutexLoad(const unsigned int* value) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  return __atomic_load_n(value, 2);
#else
  return *value;
#endif
}

static void MutexStore(unsigned int* value, unsigned int desired) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  __atomic_store_n(value, desired, 3);
#else
  *value = desired;
#endif
}

static int MutexCompareExchange(unsigned int* value, unsigned int* expected,
                                unsigned int desired) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  return __atomic_compare_exchange_n(value, expected, desired, 0, 2, 0);
#else
  if (*value != *expected) {
    *expected = *value;
    return 0;
  }
  *value = desired;
  return 1;
#endif
}

static thrd_t MutexOwnerLoad(const mtx_t* mutex) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  return __atomic_load_n(&mutex->owner, 2);
#else
  return mutex->owner;
#endif
}

static void MutexOwnerStore(mtx_t* mutex, thrd_t owner) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  __atomic_store_n(&mutex->owner, owner, 3);
#else
  mutex->owner = owner;
#endif
}

int mtx_init(mtx_t* mutex, int type) {
  if (mutex == NULL ||
      (type & ~(mtx_recursive | mtx_timed)) != 0) {
    return thrd_error;
  }
  mutex->state = 0;
  mutex->owner = 0;
  mutex->recursion = 0;
  mutex->type = type;
  return thrd_success;
}

void mtx_destroy(mtx_t* mutex) {
  if (mutex != NULL) {
    mutex->state = 0;
    mutex->owner = 0;
    mutex->recursion = 0;
  }
}

int mtx_trylock(mtx_t* mutex) {
  if (mutex == NULL) {
    return thrd_error;
  }
  thrd_t self = MutexOwnerToken();
  if ((mutex->type & mtx_recursive) != 0 && MutexLoad(&mutex->state) != 0 &&
      MutexOwnerLoad(mutex) == self) {
    ++mutex->recursion;
    return thrd_success;
  }
  unsigned int expected = 0;
  if (!MutexCompareExchange(&mutex->state, &expected, 1)) {
    return thrd_busy;
  }
  MutexOwnerStore(mutex, self);
  mutex->recursion = 1;
  return thrd_success;
}

int mtx_lock(mtx_t* mutex) {
  for (;;) {
    int result = mtx_trylock(mutex);
    if (result == thrd_success || result == thrd_error) {
      return result;
    }
    unsigned int locked = 1;
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    if (__davecc_addr_wait(&mutex->state, &locked, sizeof(locked), -1) ==
        thrd_error) {
      return thrd_error;
    }
#else
    (void)locked;
    thrd_yield();
#endif
  }
}

int __davecc_mtx_timedlock_for(mtx_t* mutex, long long timeout_us) {
#if !defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)timeout_us;
  int result = mtx_trylock(mutex);
  return result == thrd_busy ? thrd_timedout : result;
#else
  if (timeout_us < 0) {
    timeout_us = 0;
  }
  long long start = __davecc_monotonic_time_us();
  long long deadline =
      timeout_us > 0x7fffffffffffffffLL - start
          ? 0x7fffffffffffffffLL
          : start + timeout_us;
  for (;;) {
    int result = mtx_trylock(mutex);
    if (result == thrd_success || result == thrd_error) {
      return result;
    }
    if (__davecc_monotonic_time_us() >= deadline) {
      return thrd_timedout;
    }
    long long remaining = deadline - __davecc_monotonic_time_us();
    unsigned int locked = 1;
    int wait_result = __davecc_addr_wait(
        &mutex->state, &locked, sizeof(locked), remaining > 0 ? remaining : 0);
    if (wait_result == thrd_error) {
      return thrd_error;
    }
  }
#endif
}

static long long TimespecToMicroseconds(const struct timespec* time_point) {
  if ((long long)time_point->tv_sec > LLONG_MAX / 1000000) {
    return LLONG_MAX;
  }
  return (long long)time_point->tv_sec * 1000000 +
         time_point->tv_nsec / 1000;
}

int mtx_timedlock(mtx_t* mutex, const struct timespec* time_point) {
  if (time_point == NULL || time_point->tv_sec < 0 ||
      time_point->tv_nsec < 0 || time_point->tv_nsec >= 1000000000) {
    return thrd_error;
  }
  long long now = __davecc_realtime_time_us();
  long long deadline = TimespecToMicroseconds(time_point);
  return __davecc_mtx_timedlock_for(mutex, deadline - now);
}

int mtx_unlock(mtx_t* mutex) {
  if (mutex == NULL || MutexLoad(&mutex->state) == 0 ||
      MutexOwnerLoad(mutex) != MutexOwnerToken()) {
    return thrd_error;
  }
  if ((mutex->type & mtx_recursive) != 0 && mutex->recursion > 1) {
    --mutex->recursion;
    return thrd_success;
  }
  mutex->recursion = 0;
  MutexOwnerStore(mutex, 0);
  MutexStore(&mutex->state, 0);
  (void)__davecc_addr_wake(&mutex->state, 0);
  return thrd_success;
}

static unsigned int ConditionLoad(const cnd_t* condition) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  return __atomic_load_n(&condition->generation, 2);
#else
  return condition->generation;
#endif
}

static void ConditionAdvance(cnd_t* condition) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)__atomic_fetch_add(&condition->generation, 1, 3);
#else
  condition->generation++;
#endif
}

int cnd_init(cnd_t* condition) {
  if (condition == NULL) {
    return thrd_error;
  }
  condition->generation = 0;
  return thrd_success;
}

void cnd_destroy(cnd_t* condition) {
  if (condition != NULL) {
    condition->generation = 0;
  }
}

int cnd_signal(cnd_t* condition) {
  if (condition == NULL) {
    return thrd_error;
  }
  ConditionAdvance(condition);
  return __davecc_addr_wake(&condition->generation, 0);
}

int cnd_broadcast(cnd_t* condition) {
  if (condition == NULL) {
    return thrd_error;
  }
  ConditionAdvance(condition);
  return __davecc_addr_wake(&condition->generation, 1);
}

static int ConditionWaitFor(cnd_t* condition, mtx_t* mutex,
                            long long timeout_us) {
  if (condition == NULL || mutex == NULL) {
    return thrd_error;
  }
  unsigned int generation = ConditionLoad(condition);
  int unlock_result = mtx_unlock(mutex);
  if (unlock_result != thrd_success) {
    return unlock_result;
  }
  int wait_result = __davecc_addr_wait(
      &condition->generation, &generation, sizeof(generation), timeout_us);
  int lock_result = mtx_lock(mutex);
  return lock_result == thrd_success ? wait_result : lock_result;
}

int cnd_wait(cnd_t* condition, mtx_t* mutex) {
  return ConditionWaitFor(condition, mutex, -1);
}

int __davecc_cnd_timedwait_for(cnd_t* condition, mtx_t* mutex,
                               long long timeout_us) {
  return ConditionWaitFor(condition, mutex, timeout_us > 0 ? timeout_us : 0);
}

int __davecc_cnd_notify_all_at_thread_exit(cnd_t* condition, mtx_t* mutex) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  if (condition == NULL || mutex == NULL) {
    return thrd_error;
  }
  DaveCCConditionAtExit* entry = malloc(sizeof(*entry));
  if (entry == NULL) {
    return thrd_nomem;
  }
  entry->condition = condition;
  entry->mutex = mutex;
  entry->next = condition_at_exit;
  condition_at_exit = entry;
  return thrd_success;
#else
  (void)condition;
  (void)mutex;
  return thrd_error;
#endif
}

#if !defined(__DAVECC_NATIVE_DARWIN__)
/* The call record is copied off the caller's frame. Return from the start
 * routine is pthread_exit, and that call reuses the frame the macro's
 * __ptcb occupied. The caller's __ptcb is only the identity pop matches. */
struct CleanupNode {
  void (*fn)(void*);
  void* arg;
  struct __ptcb* frame;
  struct CleanupNode* next;
};

static struct CleanupNode** cleanup_head_slot(void);

static void CleanupChainFree(struct CleanupNode* node) {
  while (node != NULL) {
    struct CleanupNode* next = node->next;
    free(node);
    node = next;
  }
}

void _pthread_cleanup_push(struct __ptcb* cb, void (*fn)(void*), void* arg) {
  struct CleanupNode** head = cleanup_head_slot();
  struct CleanupNode* node;
  if (cb == NULL || head == NULL) return;
  node = (struct CleanupNode*)malloc(sizeof(*node));
  if (node == NULL) return;
  cb->__f = fn;
  cb->__x = arg;
  cb->__next = NULL;
  node->fn = fn;
  node->arg = arg;
  node->frame = cb;
  node->next = *head;
  *head = node;
}

void _pthread_cleanup_pop(struct __ptcb* cb, int execute) {
  struct CleanupNode** head = cleanup_head_slot();
  struct CleanupNode* node = NULL;
  void (*call)(void*) = NULL;
  void* call_arg = NULL;
  if (cb != NULL && head != NULL) {
    struct CleanupNode** link = head;
    while (*link != NULL) {
      if ((*link)->frame == cb) {
        node = *link;
        *link = node->next;
        break;
      }
      link = &(*link)->next;
    }
  }
  if (node != NULL) {
    call = node->fn;
    call_arg = node->arg;
    free(node);
  }
  if (execute && call != NULL) {
    call(call_arg);
  }
}

void __davecc_pthread_run_cleanups(void) {
  for (;;) {
    struct CleanupNode** head = cleanup_head_slot();
    struct CleanupNode* node;
    void (*call)(void*);
    void* call_arg;
    if (head == NULL || *head == NULL) return;
    node = *head;
    *head = node->next;
    call = node->fn;
    call_arg = node->arg;
    free(node);
    if (call != NULL) {
      call(call_arg);
    }
  }
}
#endif

void __davecc_thread_exit_callbacks(void) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
#if !defined(__DAVECC_NATIVE_DARWIN__)
  /* Cancellation handlers run before thread-specific destructors. */
  __davecc_pthread_run_cleanups();
#endif
  RunTssDestructors();
  while (thread_exit_jobs != NULL) {
    DaveCCThreadExitJob* job = thread_exit_jobs;
    thread_exit_jobs = job->next;
    void (*fn)(void*) = job->fn;
    void* arg = job->arg;
    free(job);
    if (fn != NULL) {
      fn(arg);
    }
  }
  while (condition_at_exit != NULL) {
    DaveCCConditionAtExit* entry = condition_at_exit;
    condition_at_exit = entry->next;
    (void)mtx_unlock(entry->mutex);
    (void)cnd_broadcast(entry->condition);
    free(entry);
  }
#endif
}

int __davecc_register_thread_exit(void (*fn)(void*), void* arg) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  if (fn == NULL) {
    return thrd_error;
  }
  DaveCCThreadExitJob* job = malloc(sizeof(*job));
  if (job == NULL) {
    return thrd_nomem;
  }
  job->fn = fn;
  job->arg = arg;
  job->next = thread_exit_jobs;
  thread_exit_jobs = job;
  return thrd_success;
#else
  (void)fn;
  (void)arg;
  return thrd_error;
#endif
}

int cnd_timedwait(cnd_t* condition, mtx_t* mutex,
                  const struct timespec* time_point) {
  if (time_point == NULL || time_point->tv_sec < 0 ||
      time_point->tv_nsec < 0 ||
      time_point->tv_nsec >= 1000000000) {
    return thrd_error;
  }
  long long deadline = TimespecToMicroseconds(time_point);
  long long now = __davecc_realtime_time_us();
  return ConditionWaitFor(condition, mutex,
                          deadline > now ? deadline - now : 0);
}

int __davecc_once_begin(dave_once_flag_t* flag) {
  if (flag == NULL) {
    return 0;
  }
  for (;;) {
    unsigned int state = MutexLoad(&flag->state);
    if (state == 2) {
      return 0;
    }
    if (state == 0) {
      unsigned int expected = 0;
      if (MutexCompareExchange(&flag->state, &expected, 1)) {
        return 1;
      }
    }
    unsigned int initializing = 1;
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    if (__davecc_addr_wait(&flag->state, &initializing,
                           sizeof(initializing), -1) == thrd_error) {
      return 0;
    }
#else
    (void)initializing;
    thrd_yield();
#endif
  }
}

void __davecc_once_complete(dave_once_flag_t* flag) {
  if (flag != NULL) {
    MutexStore(&flag->state, 2);
    (void)__davecc_addr_wake(&flag->state, 1);
  }
}

void __davecc_once_abort(dave_once_flag_t* flag) {
  if (flag != NULL) {
    MutexStore(&flag->state, 0);
    (void)__davecc_addr_wake(&flag->state, 1);
  }
}

void call_once(dave_once_flag_t* flag, void (*func)(void)) {
  if (func != NULL && __davecc_once_begin(flag)) {
    func();
    __davecc_once_complete(flag);
  }
}

#if defined(__DAVECC_HAS_NATIVE_THREADS__) || \
    (defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__))
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
// POSIX compatibility wrappers share DaveCC's C11 thread-local key registry.
// This is sufficient for libraries such as Abseil, which use pthread keys for
// per-thread bookkeeping even when their actual waiting primitive is a futex.
pthread_t pthread_self(void) {
  return (pthread_t)thrd_current();
}

int pthread_equal(pthread_t left, pthread_t right) {
  return thrd_equal((thrd_t)left, (thrd_t)right);
}

int pthread_key_create(pthread_key_t* key, void (*destructor)(void*)) {
  if (key == NULL) {
    return EINVAL;
  }
  return tss_create((tss_t*)key, destructor) == thrd_success ? 0 : EAGAIN;
}

int pthread_key_delete(pthread_key_t key) {
  tss_delete((tss_t)key);
  return 0;
}

void* pthread_getspecific(pthread_key_t key) {
  return tss_get((tss_t)key);
}

int pthread_setspecific(pthread_key_t key, const void* value) {
  return tss_set((tss_t)key, (void*)value) == thrd_success ? 0 : EINVAL;
}

int pthread_getschedparam(pthread_t thread, int* policy,
                          struct sched_param* parameter) {
  if (policy == NULL || parameter == NULL) {
    return EINVAL;
  }
#if !defined(__DAVECC_DAVEOS__)
  (void)thread;
  *policy = 0;
  parameter->sched_priority = 0;
  return 0;
#else
  int pol = sched_getscheduler((int)thread);
  if (pol < 0) {
    return errno != 0 ? errno : ESRCH;
  }
  if (sched_getparam((int)thread, parameter) != 0) {
    return errno != 0 ? errno : ESRCH;
  }
  *policy = pol;
  return 0;
#endif
}

int pthread_setschedparam(pthread_t thread, int policy,
                          const struct sched_param* parameter) {
#if !defined(__DAVECC_DAVEOS__)
  (void)thread;
  (void)policy;
  (void)parameter;
  return ENOTSUP;
#else
  if (parameter == NULL) {
    return EINVAL;
  }
  if (sched_setscheduler((int)thread, policy, parameter) != 0) {
    return errno != 0 ? errno : EINVAL;
  }
  return 0;
#endif
}

#if !defined(__DAVECC_NATIVE_DARWIN__)
int pthread_barrier_init(pthread_barrier_t* barrier,
                         const pthread_barrierattr_t* attr, unsigned count) {
  int err;
  (void)attr;
  if (barrier == NULL || count == 0) {
    return EINVAL;
  }
  err = pthread_mutex_init(&barrier->__mutex, NULL);
  if (err != 0) {
    return err;
  }
  err = pthread_cond_init(&barrier->__cond, NULL);
  if (err != 0) {
    pthread_mutex_destroy(&barrier->__mutex);
    return err;
  }
  barrier->__count = count;
  barrier->__waiting = 0;
  barrier->__cycle = 0;
  return 0;
}

int pthread_barrier_destroy(pthread_barrier_t* barrier) {
  int err;
  if (barrier == NULL) {
    return EINVAL;
  }
  err = pthread_mutex_lock(&barrier->__mutex);
  if (err != 0) {
    return err;
  }
  if (barrier->__waiting != 0) {
    pthread_mutex_unlock(&barrier->__mutex);
    return EBUSY;
  }
  pthread_mutex_unlock(&barrier->__mutex);
  pthread_cond_destroy(&barrier->__cond);
  pthread_mutex_destroy(&barrier->__mutex);
  barrier->__count = 0;
  return 0;
}

int pthread_barrier_wait(pthread_barrier_t* barrier) {
  unsigned cycle;
  int err;
  if (barrier == NULL || barrier->__count == 0) {
    return EINVAL;
  }
  err = pthread_mutex_lock(&barrier->__mutex);
  if (err != 0) {
    return err;
  }
  cycle = barrier->__cycle;
  barrier->__waiting++;
  if (barrier->__waiting >= barrier->__count) {
    barrier->__waiting = 0;
    barrier->__cycle++;
    pthread_cond_broadcast(&barrier->__cond);
    pthread_mutex_unlock(&barrier->__mutex);
    return PTHREAD_BARRIER_SERIAL_THREAD;
  }
  while (cycle == barrier->__cycle) {
    err = pthread_cond_wait(&barrier->__cond, &barrier->__mutex);
    if (err != 0) {
      barrier->__waiting--;
      pthread_mutex_unlock(&barrier->__mutex);
      return err;
    }
  }
  pthread_mutex_unlock(&barrier->__mutex);
  return 0;
}

int pthread_spin_init(pthread_spinlock_t* lock, int pshared) {
  if (lock == NULL ||
      (pshared != PTHREAD_PROCESS_PRIVATE && pshared != PTHREAD_PROCESS_SHARED)) {
    return EINVAL;
  }
  lock->__lock = 0;
  return 0;
}

int pthread_spin_destroy(pthread_spinlock_t* lock) {
  if (lock == NULL) {
    return EINVAL;
  }
  if (__atomic_load_n(&lock->__lock, 2) != 0) {
    return EBUSY;
  }
  return 0;
}

int pthread_spin_lock(pthread_spinlock_t* lock) {
  if (lock == NULL) {
    return EINVAL;
  }
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  int expected = 0;
  if (__atomic_compare_exchange_n(&lock->__lock, &expected, 1, 0, 2, 0)) {
    return 0;
  }
  while (__atomic_exchange_n(&lock->__lock, 2, 2) != 0) {
    int wait_val = 2;
    (void)__davecc_addr_wait(&lock->__lock, &wait_val, sizeof(wait_val), -1);
  }
#else
  while (__atomic_exchange_n(&lock->__lock, 1, 2) != 0) {
    sched_yield();
  }
#endif
  return 0;
}

int pthread_spin_trylock(pthread_spinlock_t* lock) {
  if (lock == NULL) {
    return EINVAL;
  }
  int expected = 0;
  if (!__atomic_compare_exchange_n(&lock->__lock, &expected, 1, 0, 2, 0)) {
    return EBUSY;
  }
  return 0;
}

int pthread_spin_unlock(pthread_spinlock_t* lock) {
  if (lock == NULL) {
    return EINVAL;
  }
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  if (__atomic_exchange_n(&lock->__lock, 0, 3) == 2) {
    (void)__davecc_addr_wake(&lock->__lock, 1);
  }
#else
  __atomic_store_n(&lock->__lock, 0, 3);
#endif
  return 0;
}
#endif

int sched_yield(void) {
#if defined(__DAVECC_HAS_NATIVE_THREADS__) || defined(__DAVECC_DAVEOS__)
  long result = syscall(SYS_sched_yield);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
#else
  (void)syscall(SYS_THREAD_YIELD);
#endif
  return 0;
}

enum {
  kPthreadAttrMagic = 0x70746131u,
  kPthreadStackLimit = 8u * 1024u * 1024u
};

static int PthreadAttrLive(const pthread_attr_t* attr) {
  return attr != NULL && attr->magic == kPthreadAttrMagic;
}

int pthread_attr_init(pthread_attr_t* attr) {
  if (attr == NULL) return EINVAL;
  attr->magic = kPthreadAttrMagic;
  attr->detachstate = PTHREAD_CREATE_JOINABLE;
#if defined(__DAVECC_DAVEOS__)
  attr->stacksize = 256u * 1024u;
  attr->guardsize = 4096u;
#else
  attr->stacksize = 1024u * 1024u;
  attr->guardsize = 0;
#endif
  attr->stackaddr = NULL;
  attr->stack_set = 0;
  attr->scope = PTHREAD_SCOPE_SYSTEM;
  return 0;
}

int pthread_attr_destroy(pthread_attr_t* attr) {
  if (!PthreadAttrLive(attr)) return EINVAL;
  attr->magic = 0;
  return 0;
}

int pthread_attr_getdetachstate(const pthread_attr_t* attr, int* state) {
  if (!PthreadAttrLive(attr) || state == NULL) return EINVAL;
  *state = attr->detachstate;
  return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t* attr, int state) {
  if (!PthreadAttrLive(attr)) return EINVAL;
  if (state != PTHREAD_CREATE_JOINABLE && state != PTHREAD_CREATE_DETACHED) {
    return EINVAL;
  }
  attr->detachstate = state;
  return 0;
}

int pthread_attr_getstacksize(const pthread_attr_t* attr, size_t* stacksize) {
  if (!PthreadAttrLive(attr) || stacksize == NULL) return EINVAL;
  *stacksize = attr->stacksize;
  return 0;
}

int pthread_attr_setstacksize(pthread_attr_t* attr, size_t stacksize) {
  if (!PthreadAttrLive(attr) || stacksize < PTHREAD_STACK_MIN ||
      stacksize > kPthreadStackLimit) {
    return EINVAL;
  }
  attr->stacksize = stacksize;
  return 0;
}

int pthread_attr_getstack(const pthread_attr_t* attr, void** stackaddr,
                          size_t* stacksize) {
  if (!PthreadAttrLive(attr) || stackaddr == NULL || stacksize == NULL) {
    return EINVAL;
  }
  *stackaddr = attr->stack_set ? attr->stackaddr : NULL;
  *stacksize = attr->stacksize;
  return 0;
}

int pthread_attr_setstack(pthread_attr_t* attr, void* stackaddr,
                          size_t stacksize) {
  if (!PthreadAttrLive(attr) || stackaddr == NULL ||
      stacksize < PTHREAD_STACK_MIN || stacksize > kPthreadStackLimit) {
    return EINVAL;
  }
  attr->stackaddr = stackaddr;
  attr->stacksize = stacksize;
  attr->stack_set = 1;
  return 0;
}

int pthread_attr_getguardsize(const pthread_attr_t* attr, size_t* guardsize) {
  if (!PthreadAttrLive(attr) || guardsize == NULL) return EINVAL;
  *guardsize = attr->guardsize;
  return 0;
}

int pthread_attr_setguardsize(pthread_attr_t* attr, size_t guardsize) {
  if (!PthreadAttrLive(attr) || guardsize > kPthreadStackLimit) return EINVAL;
  attr->guardsize = guardsize;
  return 0;
}

int pthread_attr_setscope(pthread_attr_t* attr, int scope) {
  if (!PthreadAttrLive(attr)) return EINVAL;
  if (scope != PTHREAD_SCOPE_SYSTEM && scope != PTHREAD_SCOPE_PROCESS) {
    return EINVAL;
  }
  if (scope == PTHREAD_SCOPE_PROCESS) return ENOTSUP;
  attr->scope = scope;
  return 0;
}

int pthread_attr_setinheritsched(pthread_attr_t* attr, int inheritsched) {
  if (!PthreadAttrLive(attr)) return EINVAL;
  if (inheritsched != 0 && inheritsched != 1) return EINVAL;
  return 0;
}

int pthread_attr_setschedpolicy(pthread_attr_t* attr, int policy) {
  if (!PthreadAttrLive(attr)) return EINVAL;
  if (policy != SCHED_OTHER && policy != SCHED_FIFO && policy != SCHED_RR) {
    return EINVAL;
  }
  return 0;
}

int pthread_getaffinity_np(pthread_t thread, size_t cpusetsize,
                           cpu_set_t* mask) {
  (void)thread;
  if (mask == NULL || cpusetsize == 0) return EINVAL;
  if (sched_getaffinity(0, cpusetsize, mask) != 0) {
    return errno;
  }
  return 0;
}

int pthread_mutexattr_setprotocol(pthread_mutexattr_t* attr, int protocol) {
  if (attr == NULL) return EINVAL;
  if (protocol != 0 && protocol != 1 && protocol != 2) return EINVAL;
  return 0;
}

int pthread_rwlockattr_init(pthread_rwlockattr_t* attr) {
  if (attr == NULL) return EINVAL;
  attr->dummy = 0;
  return 0;
}

int pthread_rwlockattr_destroy(pthread_rwlockattr_t* attr) {
  if (attr == NULL) return EINVAL;
  return 0;
}

int pthread_rwlockattr_setkind_np(pthread_rwlockattr_t* attr, int pref) {
  if (attr == NULL) return EINVAL;
  attr->dummy = pref;
  return 0;
}

int pthread_attr_getscope(const pthread_attr_t* attr, int* scope) {
  if (!PthreadAttrLive(attr) || scope == NULL) return EINVAL;
  *scope = attr->scope;
  return 0;
}

#if !defined(__DAVECC_NATIVE_DARWIN__)
#if !defined(__DAVECC_DAVEOS__)
static int ParseMapsHex(const char** p, unsigned long long* out) {
  unsigned long long value = 0;
  int digits = 0;
  const char* s = *p;
  for (;;) {
    unsigned digit;
    if (*s >= '0' && *s <= '9') {
      digit = (unsigned)(*s - '0');
    } else if (*s >= 'a' && *s <= 'f') {
      digit = (unsigned)(*s - 'a' + 10);
    } else if (*s >= 'A' && *s <= 'F') {
      digit = (unsigned)(*s - 'A' + 10);
    } else {
      break;
    }
    value = (value << 4) | digit;
    digits++;
    s++;
  }
  if (digits == 0) return 0;
  *p = s;
  *out = value;
  return 1;
}

static int CurrentStackFromMaps(void** stackaddr, size_t* stacksize,
                                size_t* guardsize) {
  char marker;
  uintptr_t sp = (uintptr_t)&marker;
  int fd = open("/proc/self/maps", O_RDONLY);
  if (fd < 0) return -1;

  unsigned long long prev_start = 0;
  unsigned long long prev_end = 0;
  int prev_none = 0;
  char line[256];
  size_t used = 0;
  for (;;) {
    char ch;
    ssize_t n = read(fd, &ch, 1);
    if (n < 0) {
      close(fd);
      return -1;
    }
    if (n == 0 && used == 0) break;
    if (n > 0 && ch != '\n') {
      if (used + 1 < sizeof(line)) line[used++] = ch;
      continue;
    }
    line[used] = '\0';
    used = 0;
    const char* p = line;
    unsigned long long start = 0;
    unsigned long long end = 0;
    if (ParseMapsHex(&p, &start) && *p == '-') {
      p++;
      if (ParseMapsHex(&p, &end) && *p == ' ') {
        p++;
        int none = p[0] == '-' && p[1] == '-' && p[2] == '-';
        if (sp >= (uintptr_t)start && sp < (uintptr_t)end) {
          unsigned long long base = start;
          unsigned long long guard = 0;
          if (prev_none && prev_end == start) {
            base = prev_start;
            guard = start - prev_start;
          }
          *stackaddr = (void*)(uintptr_t)base;
          *stacksize = (size_t)(end - base);
          *guardsize = (size_t)guard;
          close(fd);
          return 0;
        }
        prev_start = start;
        prev_end = end;
        prev_none = none;
      }
    }
    if (n == 0) break;
  }
  close(fd);
  return -1;
}
#endif

int pthread_getattr_np(pthread_t thread, pthread_attr_t* attr) {
  if (attr == NULL) return EINVAL;
#if defined(__DAVECC_DAVEOS__)
  // /proc/self/maps can merge an unguarded stack with adjacent TLS or
  // other anonymous memory. Only the creator knows the allocation bounds.
  struct daveos_thread_create info;
  if (__davecc_linux_startup) {
    GuestWordLock(&clone_lock);
    CloneThread* t = CloneFind(thread);
    if (t) {
      info.stack_base = (uintptr_t)t->stack;
      info.stack_size = t->stack_size;
      info.guard_size = t->guard;
      info.flags = t->detached ? DAVEOS_THREAD_DETACHED : 0;
    } else if (thread == (pthread_t)syscall(SYS_getpid)) {
      info = fork_main_stack;
      if (!info.stack_size) {
        info.stack_base = __davecc_linux_startup->stack_base;
        info.stack_size = __davecc_linux_startup->stack_size;
      }
    } else {
      GuestWordUnlock(&clone_lock);
      return ESRCH;
    }
    GuestWordUnlock(&clone_lock);
  } else {
    long result = syscall(SYS_THREAD_GETATTR, thread, &info);
    if (result < 0) return (int)-result;
  }
  int rc = pthread_attr_init(attr);
  if (rc != 0) return rc;
  attr->stackaddr = (void*)(uintptr_t)info.stack_base;
  attr->stacksize = (size_t)info.stack_size;
  attr->guardsize = (size_t)info.guard_size;
  attr->stack_set = 1;
  if (info.flags & DAVEOS_THREAD_DETACHED) {
    attr->detachstate = PTHREAD_CREATE_DETACHED;
  }
  return 0;
#else
  if (thread != pthread_self()) return ESRCH;
  int rc = pthread_attr_init(attr);
  if (rc != 0) return rc;

#if defined(__DAVECC_HAS_NATIVE_THREADS__)
  if (__davecc_linux_current_thread != NULL &&
      __davecc_linux_current_thread->stack != NULL) {
    attr->stackaddr = __davecc_linux_current_thread->stack;
    attr->stacksize = __davecc_linux_current_thread->stack_size;
    attr->stack_set = 1;
    return 0;
  }
#endif

  void* stackaddr = NULL;
  size_t stacksize = 0;
  size_t guardsize = 0;
  if (CurrentStackFromMaps(&stackaddr, &stacksize, &guardsize) != 0) {
    return EINVAL;
  }
  attr->stackaddr = stackaddr;
  attr->stacksize = stacksize;
  attr->guardsize = guardsize;
  attr->stack_set = 1;
  return 0;
#endif
}
#endif

#if defined(__DAVECC_HAS_GUEST_THREADS__)
typedef struct PthreadStart {
  void* (*fn)(void*);
  void* arg;
  int detached;
} PthreadStart;

typedef struct PthreadResult {
  thrd_t tid;
  void* value;
  struct PthreadResult* next;
} PthreadResult;

typedef struct PthreadDetached {
  thrd_t tid;
  struct PthreadDetached* next;
} PthreadDetached;

static PthreadResult* pthread_results;
static PthreadDetached* pthread_detached;
static unsigned int pthread_results_lock;

static void PthreadResultsLock(void) {
  GuestWordLock(&pthread_results_lock);
}

static void PthreadResultsUnlock(void) {
  GuestWordUnlock(&pthread_results_lock);
}

static int PthreadDetachedHas(thrd_t tid) {
  for (PthreadDetached* entry = pthread_detached; entry != NULL;
       entry = entry->next) {
    if (entry->tid == tid) return 1;
  }
  return 0;
}

static PthreadDetached* PthreadDetachedNew(thrd_t tid) {
  PthreadDetached* entry = (PthreadDetached*)malloc(sizeof(PthreadDetached));
  if (entry == NULL) return NULL;
  entry->tid = tid;
  entry->next = NULL;
  return entry;
}

/* Lock is held. Frees |entry| when this tid is already marked. */
static void PthreadDetachedPush(PthreadDetached* entry) {
  if (entry == NULL) return;
  if (PthreadDetachedHas(entry->tid)) {
    free(entry);
    return;
  }
  entry->next = pthread_detached;
  pthread_detached = entry;
}

static void PthreadDetachedDel(thrd_t tid) {
  PthreadDetached** link = &pthread_detached;
  while (*link != NULL) {
    if ((*link)->tid == tid) {
      PthreadDetached* entry = *link;
      *link = entry->next;
      free(entry);
      return;
    }
    link = &(*link)->next;
  }
}

static void PthreadResultFreeLocked(thrd_t tid) {
  PthreadResult** link = &pthread_results;
  while (*link != NULL) {
    if ((*link)->tid == tid) {
      PthreadResult* entry = *link;
      *link = entry->next;
      free(entry);
      return;
    }
    link = &(*link)->next;
  }
}

static void* PthreadResultTake(thrd_t tid) {
  PthreadResultsLock();
  PthreadResult** link = &pthread_results;
  void* value = NULL;
  while (*link != NULL) {
    if ((*link)->tid == tid) {
      PthreadResult* entry = *link;
      *link = entry->next;
      value = entry->value;
      free(entry);
      break;
    }
    link = &(*link)->next;
  }
  PthreadResultsUnlock();
  return value;
}

#if !defined(__DAVECC_NATIVE_DARWIN__)
enum {
  kCancelSlots = 64,
  kMutexRobust = 1,
  kMutexInconsistent = 2,
  kMutexDead = 2,
  kMutexBroken = 3,
  kMutexRecursive = 4,
  kMutexErrorCheck = 8
};

struct CancelSlot {
  pthread_t tid;
  int state;
  int pending;
  int used;
  pthread_mutex_t* robust;
  struct CleanupNode* cleanups;
};

static struct CancelSlot cancel_slots[kCancelSlots];
static unsigned int cancel_slots_lock;
static unsigned int cancel_pending_count;

static void CancelSlotsLock(void) {
  GuestWordLock(&cancel_slots_lock);
}

static void CancelSlotsUnlock(void) {
  GuestWordUnlock(&cancel_slots_lock);
}

/*
 * After fork only the calling thread survives. Drop a lock a sibling may have
 * held in the parent, and discard cancel slots for dead threads.
 */
static void CancelSlotsAtforkChild(void) {
  pthread_t self = (pthread_t)thrd_current();
  unsigned int remaining = 0;
  int i;
  __atomic_store_n(&cancel_slots_lock, 0, 3);
  for (i = 0; i < kCancelSlots; i++) {
    if (cancel_slots[i].used && cancel_slots[i].tid != self) {
      CleanupChainFree(cancel_slots[i].cleanups);
      cancel_slots[i].used = 0;
      cancel_slots[i].pending = 0;
      cancel_slots[i].robust = NULL;
      cancel_slots[i].cleanups = NULL;
    } else if (cancel_slots[i].used && cancel_slots[i].pending) {
      remaining++;
    }
  }
  __atomic_store_n(&cancel_pending_count, remaining, 3);
}

void __davecc_cancel_fork_child(void) {
#if defined(__DAVECC_DAVEOS__)
  /* A worker becomes the child's main thread on its existing stack.
   * A later fork from that main thread keeps the same bounds. */
  if (__davecc_linux_startup && clone_self) {
    fork_main_stack.stack_base = (uintptr_t)clone_self->stack;
    fork_main_stack.stack_size = clone_self->stack_size;
    fork_main_stack.guard_size = clone_self->guard;
  }
  clone_lock = 0;
  clone_threads = NULL;
  clone_self = NULL;
#endif
  CancelSlotsAtforkChild();
}

static struct CancelSlot* CancelSlotFind(pthread_t tid) {
  int i;
  for (i = 0; i < kCancelSlots; i++) {
    if (cancel_slots[i].used && cancel_slots[i].tid == tid) {
      return &cancel_slots[i];
    }
  }
  return NULL;
}

static struct CancelSlot* CancelSlotGet(pthread_t tid) {
  struct CancelSlot* found = CancelSlotFind(tid);
  int i;
  if (found != NULL) {
    return found;
  }
  for (i = 0; i < kCancelSlots; i++) {
    if (!cancel_slots[i].used) {
      cancel_slots[i].used = 1;
      cancel_slots[i].tid = tid;
      cancel_slots[i].state = PTHREAD_CANCEL_ENABLE;
      cancel_slots[i].pending = 0;
      cancel_slots[i].robust = NULL;
      cancel_slots[i].cleanups = NULL;
      return &cancel_slots[i];
    }
  }
  return NULL;
}

static struct CleanupNode** cleanup_head_slot(void) {
  struct CancelSlot* slot;
  CancelSlotsLock();
  slot = CancelSlotGet((pthread_t)thrd_current());
  CancelSlotsUnlock();
  if (slot == NULL) return NULL;
  return &slot->cleanups;
}

static int CancelArmed(pthread_t tid) {
  struct CancelSlot* slot;
  int armed;
  CancelSlotsLock();
  slot = CancelSlotFind(tid);
  armed = slot != NULL && slot->pending && slot->state == PTHREAD_CANCEL_ENABLE;
  CancelSlotsUnlock();
  return armed;
}

static void CancelAct(void) {
  if (__atomic_load_n(&cancel_pending_count, 2) == 0) {
    return;
  }
  if (CancelArmed((pthread_t)thrd_current())) {
    pthread_exit(PTHREAD_CANCELED);
  }
}

static void RobustPush(pthread_mutex_t* mutex) {
  struct CancelSlot* slot;
  CancelSlotsLock();
  slot = CancelSlotGet((pthread_t)thrd_current());
  if (slot != NULL) {
    mutex->__robust_next = slot->robust;
    slot->robust = mutex;
  }
  CancelSlotsUnlock();
}

static void RobustUnlink(pthread_mutex_t* mutex) {
  struct CancelSlot* slot;
  pthread_mutex_t** link;
  CancelSlotsLock();
  slot = CancelSlotFind((pthread_t)thrd_current());
  if (slot != NULL) {
    link = &slot->robust;
    while (*link != NULL) {
      if (*link == mutex) {
        *link = mutex->__robust_next;
        break;
      }
      link = &(*link)->__robust_next;
    }
  }
  CancelSlotsUnlock();
  mutex->__robust_next = NULL;
}

static void RobustAbandon(pthread_t tid) {
  struct CancelSlot* slot;
  pthread_mutex_t* list = NULL;
  struct CleanupNode* dead = NULL;
  CancelSlotsLock();
  slot = CancelSlotFind(tid);
  if (slot != NULL) {
    list = slot->robust;
    slot->robust = NULL;
    dead = slot->cleanups;
    slot->cleanups = NULL;
    slot->used = 0;
    if (slot->pending) {
      slot->pending = 0;
      __atomic_fetch_sub(&cancel_pending_count, 1, 3);
    }
  }
  CancelSlotsUnlock();
  CleanupChainFree(dead);
  while (list != NULL) {
    pthread_mutex_t* held = list;
    list = held->__robust_next;
    held->__robust_next = NULL;
    held->owner = 0;
    held->type &= ~kMutexInconsistent;
    __atomic_store_n(&held->state, kMutexDead, 3);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    (void)__davecc_addr_wake(&held->state, 0);
#endif
  }
}
#endif

/* Drop the return value of a detached thread. Joinable threads keep it for
 * pthread_join. The detached set and the result list share one lock. */
static void PthreadFinish(thrd_t self, void* value) {
#if !defined(__DAVECC_NATIVE_DARWIN__)
  RobustAbandon((pthread_t)self);
#endif
  PthreadResult* entry = (PthreadResult*)malloc(sizeof(PthreadResult));
  PthreadResultsLock();
  if (PthreadDetachedHas(self)) {
    PthreadDetachedDel(self);
    PthreadResultsUnlock();
    free(entry);
    return;
  }
  if (entry != NULL) {
    PthreadResult* existing = pthread_results;
    while (existing != NULL && existing->tid != self) {
      existing = existing->next;
    }
    if (existing != NULL) {
      /* pthread_exit from a cleanup handler replaces the value in flight. */
      existing->value = value;
      PthreadResultsUnlock();
      free(entry);
      return;
    }
    entry->tid = self;
    entry->value = value;
    entry->next = pthread_results;
    pthread_results = entry;
  }
  PthreadResultsUnlock();
}

static int PthreadStartThunk(void* value) {
  PthreadStart* wrap = (PthreadStart*)value;
  void* (*fn)(void*) = wrap->fn;
  void* arg = wrap->arg;
  int detached = wrap->detached;
  free(wrap);
  thrd_t self = thrd_current();
  if (detached) {
    PthreadDetached* mark = PthreadDetachedNew(self);
    PthreadResultsLock();
    PthreadDetachedPush(mark);
    PthreadResultsUnlock();
  }
  void* result = fn(arg);
  /* Returning from the start routine is pthread_exit of that value, so
   * cleanup handlers run. pthread_exit does not return. */
  pthread_exit(result);
  return 0;
}

#endif

int pthread_create(pthread_t* thread, const pthread_attr_t* attr,
                   void* (*start)(void*), void* arg) {
  if (thread == NULL || start == NULL) {
    return EINVAL;
  }
  int detached = 0;
  size_t stack_size = 0;
  size_t guard_size = 0;
  void* stack_addr = NULL;
  int stack_set = 0;
  if (attr != NULL) {
    if (!PthreadAttrLive(attr)) return EINVAL;
    detached = attr->detachstate == PTHREAD_CREATE_DETACHED;
    stack_size = attr->stacksize;
    guard_size = attr->guardsize;
    stack_set = attr->stack_set;
    stack_addr = attr->stackaddr;
  }
#if defined(__DAVECC_DAVEOS__)
  if (attr == NULL) {
    stack_size = 256u * 1024u;
    guard_size = 4096u;
  }
  if (__davecc_linux_startup) CloneReapBeforeSpawn();
  PthreadStart* wrap = (PthreadStart*)malloc(sizeof(PthreadStart));
  if (wrap == NULL) return EAGAIN;
  wrap->fn = start;
  wrap->arg = arg;
  wrap->detached = detached;
  if (__davecc_linux_startup) {
    wrap->detached = 0; /* CloneThread owns the detach state and result. */
    thrd_t handle;
    int error = CloneSpawn(&handle, PthreadStartThunk, wrap,
                           stack_set ? stack_addr : NULL, stack_size,
                           guard_size, detached);
    if (error) free(wrap);
    else *thread = (pthread_t)handle;
    return error;
  }
  struct daveos_thread_create req;
  req.stack_base = stack_set ? (unsigned long long)(uintptr_t)stack_addr : 0;
  req.stack_size = stack_size;
  req.guard_size = stack_set ? 0 : guard_size;
  req.flags = detached ? DAVEOS_THREAD_DETACHED : 0;
  req.reserved = 0;
  long tid = syscall(SYS_THREAD_CREATE, PthreadStartThunk, wrap,
                     __davecc_tls_thread_init, __davecc_tls_thread_fini, &req);
  if (tid <= 0) {
    free(wrap);
    if (tid < 0) {
      int err = (int)(-tid);
      if (err == ENOMEM || err == EAGAIN || err == EINVAL || err == EFAULT) {
        return err;
      }
    }
    return EAGAIN;
  }
  *thread = (pthread_t)tid;
  return 0;
#elif defined(__DAVECC_HAS_NATIVE_THREADS__)
  if (attr == NULL) {
    stack_size = 1024u * 1024u;
    guard_size = 0;
  }
  PthreadStart* wrap = (PthreadStart*)malloc(sizeof(PthreadStart));
  if (wrap == NULL) return EAGAIN;
  wrap->fn = start;
  wrap->arg = arg;
  wrap->detached = detached;
  thrd_t tid = 0;
  int rc = LinuxThreadSpawn(&tid, PthreadStartThunk, wrap,
                            stack_set ? stack_addr : NULL, stack_size,
                            stack_set ? 0 : guard_size);
  if (rc != thrd_success) {
    free(wrap);
    return rc == thrd_nomem ? EAGAIN : EAGAIN;
  }
  *thread = (pthread_t)tid;
  if (detached && thrd_detach(tid) != thrd_success) {
    return EAGAIN;
  }
  return 0;
#elif defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)stack_size;
  (void)guard_size;
  (void)stack_addr;
  (void)stack_set;
  PthreadStart* wrap = (PthreadStart*)malloc(sizeof(PthreadStart));
  if (wrap == NULL) return EAGAIN;
  wrap->fn = start;
  wrap->arg = arg;
  wrap->detached = detached;
  thrd_t tid = 0;
  int rc = thrd_create(&tid, PthreadStartThunk, wrap);
  if (rc != thrd_success) {
    free(wrap);
    return EAGAIN;
  }
  *thread = (pthread_t)tid;
  if (detached && thrd_detach(tid) != thrd_success) {
    return EAGAIN;
  }
  return 0;
#else
  (void)arg;
  (void)detached;
  (void)stack_size;
  (void)guard_size;
  (void)stack_addr;
  (void)stack_set;
  return ENOTSUP;
#endif
}

int pthread_join(pthread_t thread, void** value_ptr) {
#if defined(__DAVECC_DAVEOS__)
  if (thread == 0) return EINVAL;
  if (__davecc_linux_startup) return CloneJoin(thread, NULL, value_ptr, 0);
  if (thread == pthread_self()) return EDEADLK;
  int code = 0;
  long rc = syscall(SYS_THREAD_JOIN, (long)thread,
                    value_ptr != NULL ? &code : 0);
  if (rc != 0) {
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
    CancelAct();
#endif
    return rc == -(long)EINVAL ? EINVAL : ESRCH;
  }
  if (value_ptr != NULL) {
    void* stored = PthreadResultTake((thrd_t)thread);
    *value_ptr = stored != NULL ? stored : (void*)(intptr_t)code;
  } else {
    (void)PthreadResultTake((thrd_t)thread);
  }
  return 0;
#elif defined(__DAVECC_HAS_GUEST_THREADS__)
  if (thread == 0) {
    return EINVAL;
  }
  if (thread == pthread_self()) return EDEADLK;
  int code = 0;
  if (thrd_join((thrd_t)thread, &code) != thrd_success) {
    return ESRCH;
  }
  if (value_ptr != NULL) {
    void* stored = PthreadResultTake((thrd_t)thread);
    *value_ptr = stored != NULL ? stored : (void*)(intptr_t)code;
  } else {
    (void)PthreadResultTake((thrd_t)thread);
  }
  return 0;
#else
  (void)thread;
  (void)value_ptr;
  return ENOTSUP;
#endif
}

int pthread_detach(pthread_t thread) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  if (thread == 0) return EINVAL;
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_linux_startup) return CloneJoin(thread, NULL, NULL, 1);
  long rc = syscall(SYS_THREAD_DETACH, (long)thread);
  if (rc != 0) {
    return rc == -(long)EINVAL ? EINVAL : ESRCH;
  }
#else
  if (thrd_detach((thrd_t)thread) != thrd_success) return ESRCH;
#endif
  PthreadDetached* mark = PthreadDetachedNew((thrd_t)thread);
  PthreadResultsLock();
  PthreadDetachedPush(mark);
  PthreadResultFreeLocked((thrd_t)thread);
  PthreadResultsUnlock();
  return 0;
#else
  (void)thread;
  return ENOTSUP;
#endif
}

void pthread_exit(void* value) {
#if defined(__DAVECC_HAS_GUEST_THREADS__)
#if !defined(__DAVECC_NATIVE_DARWIN__)
  /* A handler that calls pthread_exit drains the handlers still stacked. */
  __davecc_pthread_run_cleanups();
#endif
#if defined(__DAVECC_DAVEOS__)
  if (clone_self) {
    RobustAbandon(pthread_self());
    clone_self->pthread_result = value;
  } else {
    PthreadFinish(thrd_current(), value);
  }
#else
  PthreadFinish(thrd_current(), value);
#endif
  thrd_exit((int)(intptr_t)value);
#else
  exit((int)(intptr_t)value);
#endif
}

#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
int pthread_setcancelstate(int state, int* oldstate) {
  struct CancelSlot* slot;
  if (state != PTHREAD_CANCEL_ENABLE && state != PTHREAD_CANCEL_DISABLE) {
    return EINVAL;
  }
  CancelSlotsLock();
  slot = CancelSlotGet((pthread_t)thrd_current());
  if (slot == NULL) {
    CancelSlotsUnlock();
    return EAGAIN;
  }
  if (oldstate != NULL) *oldstate = slot->state;
  slot->state = state;
  CancelSlotsUnlock();
  return 0;
}

int pthread_setcanceltype(int type, int* oldtype) {
  if (type == PTHREAD_CANCEL_ASYNCHRONOUS) return ENOTSUP;
  if (type != PTHREAD_CANCEL_DEFERRED) return EINVAL;
  if (oldtype != NULL) *oldtype = PTHREAD_CANCEL_DEFERRED;
  return 0;
}

int pthread_cancel(pthread_t thread) {
  struct CancelSlot* slot;
  if (thread == 0) return ESRCH;
  CancelSlotsLock();
  slot = CancelSlotGet(thread);
  if (slot == NULL) {
    CancelSlotsUnlock();
    return EAGAIN;
  }
  if (!slot->pending) {
    slot->pending = 1;
    __atomic_fetch_add(&cancel_pending_count, 1, 2);
  }
  CancelSlotsUnlock();
#if defined(__DAVECC_DAVEOS__)
  long kicked = syscall(DAVEOS_SYS_THREAD_KICK, (long)thread);
  if (kicked == -(long)ESRCH && thread != (pthread_t)thrd_current()) {
    CancelSlotsLock();
    slot = CancelSlotFind(thread);
    if (slot != NULL) {
      slot->used = 0;
      if (slot->pending) {
        slot->pending = 0;
        __atomic_fetch_sub(&cancel_pending_count, 1, 3);
      }
    }
    CancelSlotsUnlock();
    return ESRCH;
  }
#else
  (void)thread;
#endif
  return 0;
}

void pthread_testcancel(void) {
  CancelAct();
}

int pthread_mutexattr_init(pthread_mutexattr_t* attr) {
  if (attr == NULL) return EINVAL;
  attr->robust = PTHREAD_MUTEX_STALLED;
  attr->type = PTHREAD_MUTEX_DEFAULT;
  return 0;
}

int pthread_mutexattr_destroy(pthread_mutexattr_t* attr) {
  if (attr == NULL) return EINVAL;
  return 0;
}

int pthread_mutexattr_getrobust(const pthread_mutexattr_t* attr, int* robust) {
  if (attr == NULL || robust == NULL) return EINVAL;
  *robust = attr->robust;
  return 0;
}

int pthread_mutexattr_setrobust(pthread_mutexattr_t* attr, int robust) {
  if (attr == NULL) return EINVAL;
  if (robust != PTHREAD_MUTEX_STALLED && robust != PTHREAD_MUTEX_ROBUST) {
    return EINVAL;
  }
  attr->robust = robust;
  return 0;
}

int pthread_mutexattr_gettype(const pthread_mutexattr_t* attr, int* type) {
  if (attr == NULL || type == NULL) return EINVAL;
  *type = attr->type;
  return 0;
}

int pthread_mutexattr_settype(pthread_mutexattr_t* attr, int type) {
  if (attr == NULL) return EINVAL;
  if (type != PTHREAD_MUTEX_NORMAL && type != PTHREAD_MUTEX_RECURSIVE &&
      type != PTHREAD_MUTEX_ERRORCHECK) {
    return EINVAL;
  }
  attr->type = type;
  return 0;
}

int pthread_condattr_init(pthread_condattr_t* attr) {
  if (attr == NULL) return EINVAL;
  attr->clock = CLOCK_REALTIME;
  return 0;
}

int pthread_condattr_destroy(pthread_condattr_t* attr) {
  if (attr == NULL) return EINVAL;
  return 0;
}

int pthread_condattr_getclock(const pthread_condattr_t* attr, clockid_t* clock) {
  if (attr == NULL || clock == NULL) return EINVAL;
  *clock = attr->clock;
  return 0;
}

int pthread_condattr_setclock(pthread_condattr_t* attr, clockid_t clock) {
  if (attr == NULL) return EINVAL;
  if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC) return EINVAL;
  attr->clock = clock;
  return 0;
}

int pthread_mutex_consistent(pthread_mutex_t* mutex) {
  if (mutex == NULL) return EINVAL;
  if ((mutex->type & kMutexRobust) == 0) return EINVAL;
  if (mutex->owner != (pthread_t)thrd_current()) return EPERM;
  if ((mutex->type & kMutexInconsistent) == 0) return EINVAL;
  mutex->type &= ~kMutexInconsistent;
  return 0;
}
#endif

int pthread_mutex_init(pthread_mutex_t* mutex, const pthread_mutexattr_t* attr) {
  if (mutex == NULL) return EINVAL;
  mutex->state = 0;
  mutex->owner = 0;
  mutex->recursion = 0;
  mutex->type = 0;
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
  mutex->__robust_next = NULL;
  if (attr != NULL) {
    if (attr->robust == PTHREAD_MUTEX_ROBUST) {
      mutex->type |= kMutexRobust;
    }
    if (attr->type == PTHREAD_MUTEX_RECURSIVE) {
      mutex->type |= kMutexRecursive;
    } else if (attr->type == PTHREAD_MUTEX_ERRORCHECK) {
      mutex->type |= kMutexErrorCheck;
    }
  }
#else
  (void)attr;
#endif
  return 0;
}

int pthread_mutex_destroy(pthread_mutex_t* mutex) {
  (void)mutex;
  return 0;
}

int pthread_mutex_lock(pthread_mutex_t* mutex) {
  if (mutex == NULL) return EINVAL;
  for (;;) {
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
    if (__atomic_load_n(&mutex->state, 2) == kMutexBroken) {
      return ENOTRECOVERABLE;
    }
    if (mutex->owner == (pthread_t)thrd_current() &&
        __atomic_load_n(&mutex->state, 2) == 1) {
      if ((mutex->type & kMutexRecursive) != 0) {
        ++mutex->recursion;
        return 0;
      }
      if ((mutex->type & kMutexErrorCheck) != 0) return EDEADLK;
    }
#endif
    unsigned int expected = 0;
    if (__atomic_compare_exchange_n(&mutex->state, &expected, 1, 0, 2, 0)) {
      mutex->owner = (pthread_t)thrd_current();
      mutex->recursion = 1;
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
      if ((mutex->type & kMutexRobust) != 0) RobustPush(mutex);
#endif
      return 0;
    }
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
    expected = kMutexDead;
    if (__atomic_compare_exchange_n(&mutex->state, &expected, 1, 0, 2, 0)) {
      mutex->owner = (pthread_t)thrd_current();
      mutex->type |= kMutexInconsistent;
      if ((mutex->type & kMutexRobust) != 0) RobustPush(mutex);
      return EOWNERDEAD;
    }
#endif
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    unsigned int locked = 1;
    if (__davecc_addr_wait(&mutex->state, &locked, sizeof(locked), -1) ==
        thrd_error) {
      return EINVAL;
    }
#else
    thrd_yield();
#endif
  }
}

int pthread_mutex_unlock(pthread_mutex_t* mutex) {
  if (mutex == NULL) return EINVAL;
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
  if (((mutex->type & (kMutexRecursive | kMutexErrorCheck)) != 0) &&
      mutex->owner != (pthread_t)thrd_current()) {
    return EPERM;
  }
  if ((mutex->type & kMutexRecursive) != 0 && mutex->recursion > 1) {
    --mutex->recursion;
    return 0;
  }
  if ((mutex->type & kMutexRobust) != 0) {
    if (mutex->owner != (pthread_t)thrd_current()) return EPERM;
    RobustUnlink(mutex);
    if ((mutex->type & kMutexInconsistent) != 0) {
      mutex->type &= ~kMutexInconsistent;
      mutex->owner = 0;
      __atomic_store_n(&mutex->state, kMutexBroken, 3);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
      (void)__davecc_addr_wake(&mutex->state, 0);
#endif
      return EINVAL;
    }
  }
#endif
  mutex->owner = 0;
  __atomic_store_n(&mutex->state, 0, 3);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)__davecc_addr_wake(&mutex->state, 0);
#endif
  return 0;
}

int pthread_mutex_trylock(pthread_mutex_t* mutex) {
  if (mutex == NULL) return EINVAL;
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
  if (__atomic_load_n(&mutex->state, 2) == kMutexBroken) return ENOTRECOVERABLE;
  if (mutex->owner == (pthread_t)thrd_current() &&
      __atomic_load_n(&mutex->state, 2) == 1) {
    if ((mutex->type & kMutexRecursive) != 0) {
      ++mutex->recursion;
      return 0;
    }
    if ((mutex->type & kMutexErrorCheck) != 0) return EDEADLK;
  }
#endif
  unsigned int expected = 0;
  if (__atomic_compare_exchange_n(&mutex->state, &expected, 1, 0, 2, 0)) {
    mutex->owner = (pthread_t)thrd_current();
    mutex->recursion = 1;
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
    if ((mutex->type & kMutexRobust) != 0) RobustPush(mutex);
#endif
    return 0;
  }
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
  expected = kMutexDead;
  if (__atomic_compare_exchange_n(&mutex->state, &expected, 1, 0, 2, 0)) {
    mutex->owner = (pthread_t)thrd_current();
    mutex->type |= kMutexInconsistent;
    if ((mutex->type & kMutexRobust) != 0) RobustPush(mutex);
    return EOWNERDEAD;
  }
#endif
  return EBUSY;
}

int pthread_cond_init(pthread_cond_t* cond, const pthread_condattr_t* attr) {
  if (cond == NULL) return EINVAL;
  cond->generation = 0;
  cond->clock = attr != NULL ? attr->clock : CLOCK_REALTIME;
  return 0;
}

int pthread_cond_destroy(pthread_cond_t* cond) {
  (void)cond;
  return 0;
}

int pthread_cond_signal(pthread_cond_t* cond) {
  if (cond == NULL) return EINVAL;
  __atomic_fetch_add(&cond->generation, 1, 3);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)__davecc_addr_wake(&cond->generation, 0);
#endif
  return 0;
}

int pthread_cond_broadcast(pthread_cond_t* cond) {
  if (cond == NULL) return EINVAL;
  __atomic_fetch_add(&cond->generation, 1, 3);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)__davecc_addr_wake(&cond->generation, 1);
#endif
  return 0;
}

int pthread_cond_wait(pthread_cond_t* cond, pthread_mutex_t* mutex) {
  if (cond == NULL || mutex == NULL) return EINVAL;
  unsigned int seen = __atomic_load_n(&cond->generation, 2);
  pthread_mutex_unlock(mutex);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  (void)__davecc_addr_wait(&cond->generation, &seen, sizeof(seen), -1);
#else
  while (__atomic_load_n(&cond->generation, 0) == seen) thrd_yield();
#endif
  int locked = pthread_mutex_lock(mutex);
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
  CancelAct();
#endif
  return locked;
}

int pthread_mutex_timedlock(pthread_mutex_t* mutex,
                            const struct timespec* deadline) {
  if (mutex == NULL || deadline == NULL || deadline->tv_nsec < 0 ||
      deadline->tv_nsec >= 1000000000) {
    return EINVAL;
  }
  long long abs_us = TimespecToMicroseconds(deadline);
  for (;;) {
    unsigned int expected = 0;
    if (__atomic_compare_exchange_n(&mutex->state, &expected, 1, 0, 2, 0)) {
      mutex->owner = (pthread_t)thrd_current();
      return 0;
    }
    long long now = __davecc_realtime_time_us();
    if (now >= abs_us) return ETIMEDOUT;
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    unsigned int locked = 1;
    int waited = __davecc_addr_wait(&mutex->state, &locked, sizeof(locked),
                                    abs_us - now);
    if (waited == thrd_error) return EINVAL;
    if (waited == thrd_timedout) return ETIMEDOUT;
#else
    thrd_yield();
#endif
  }
}

int pthread_cond_timedwait(pthread_cond_t* cond, pthread_mutex_t* mutex,
                           const struct timespec* deadline) {
  if (cond == NULL || mutex == NULL || deadline == NULL ||
      deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000) {
    return EINVAL;
  }
  unsigned int seen = __atomic_load_n(&cond->generation, 2);
  pthread_mutex_unlock(mutex);
  long long abs_us = TimespecToMicroseconds(deadline);
  long long now = cond->clock == CLOCK_MONOTONIC ? __davecc_monotonic_time_us()
                                                 : __davecc_realtime_time_us();
  long long wait_us = abs_us > now ? abs_us - now : 0;
#if defined(__DAVECC_HAS_GUEST_THREADS__)
  int waited =
      __davecc_addr_wait(&cond->generation, &seen, sizeof(seen), wait_us);
#else
  int waited = thrd_success;
  while (__atomic_load_n(&cond->generation, 0) == seen) {
    long long now_us = cond->clock == CLOCK_MONOTONIC
                           ? __davecc_monotonic_time_us()
                           : __davecc_realtime_time_us();
    if (now_us >= abs_us) {
      waited = thrd_timedout;
      break;
    }
    thrd_yield();
  }
#endif
  int locked = pthread_mutex_lock(mutex);
  if (locked != 0) return locked;
#if defined(__DAVECC_HAS_GUEST_THREADS__) && !defined(__DAVECC_NATIVE_DARWIN__)
  CancelAct();
#endif
  if (waited == thrd_timedout &&
      __atomic_load_n(&cond->generation, 2) == seen) {
    return ETIMEDOUT;
  }
  if (waited == thrd_error) return EINVAL;
  return 0;
}

int pthread_cond_clockwait(pthread_cond_t* cond, pthread_mutex_t* mutex,
                           clockid_t clock, const struct timespec* deadline) {
  if (cond == NULL) return EINVAL;
  int saved = cond->clock;
  cond->clock = clock;
  int rc = pthread_cond_timedwait(cond, mutex, deadline);
  cond->clock = saved;
  return rc;
}

int pthread_setname_np(pthread_t thread, const char* name) {
  if (name == NULL) return EINVAL;
  size_t n = 0;
  while (name[n] != '\0') n++;
  if (n > 15) return ERANGE;
#if defined(__DAVECC_DAVEOS__)
  if (thread == 0 || thread == pthread_self()) {
    long rc = syscall(SYS_prctl, 15, (long)name, 0, 0, 0);
    return rc < 0 ? (int)-rc : 0;
  }
  return 0;
#else
  (void)thread;
  return 0;
#endif
}

int pthread_getname_np(pthread_t thread, char* name, size_t len) {
  if (name == NULL || len < 16) return ERANGE;
#if defined(__DAVECC_DAVEOS__)
  if (thread == 0 || thread == pthread_self()) {
    long rc = syscall(SYS_prctl, 16, (long)name, 0, 0, 0);
    if (rc < 0) return (int)-rc;
    return 0;
  }
#endif
  (void)thread;
  name[0] = '\0';
  return 0;
}

int pthread_kill(pthread_t thread, int sig) {
#if defined(__DAVECC_DAVEOS__)
  if (thread == 0) return ESRCH;
  long rc = syscall(SYS_tgkill, syscall(SYS_getpid), (long)thread, sig);
  return rc < 0 ? (int)-rc : 0;
#elif defined(__DAVECC_HAS_NATIVE_THREADS__)
  if (thread == 0) return ESRCH;
  LinuxThread* thr = (LinuxThread*)(uintptr_t)thread;
  long rc = syscall(SYS_tgkill, syscall(SYS_getpid),
                    (long)__atomic_load_n(&thr->tid, 2), sig);
  return rc < 0 ? (int)-rc : 0;
#else
  (void)thread;
  (void)sig;
  return ENOTSUP;
#endif
}

int pthread_once(pthread_once_t* once, void (*init)(void)) {
  if (once == NULL || init == NULL) return EINVAL;
  for (;;) {
    unsigned int state = __atomic_load_n((unsigned int*)once, 2);
    if (state == 2) return 0;
    if (state == 0) {
      unsigned int expected = 0;
      if (__atomic_compare_exchange_n((unsigned int*)once, &expected, 1, 0, 2,
                                      0)) {
        init();
        __atomic_store_n((unsigned int*)once, 2, 3);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
        (void)__davecc_addr_wake(once, 1);
#endif
        return 0;
      }
      continue;
    }
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    unsigned int initializing = 1;
    if (__davecc_addr_wait(once, &initializing, sizeof(initializing), -1) ==
        thrd_error) {
      return EAGAIN;
    }
#else
    thrd_yield();
#endif
  }
}

/* state: bits 0..29 reader count, bit 30 writer-waiting, bit 31 writer. */
enum {
  kRwWriter = 0x80000000u,
  kRwWaiters = 0x40000000u,
  kRwReaders = 0x3fffffffu
};

static int RwAcquire(pthread_rwlock_t* lock, int write, int block) {
  if (lock == NULL) return EINVAL;
  pthread_t self = (pthread_t)thrd_current();
  if (lock->writer == self) return EDEADLK;
  for (;;) {
    unsigned int state = __atomic_load_n(&lock->state, 2);
    if (write) {
      if ((state & (kRwWriter | kRwReaders)) == 0) {
        unsigned int next = kRwWriter | (state & kRwWaiters);
        if (__atomic_compare_exchange_n(&lock->state, &state, next, 0, 2, 0)) {
          lock->writer = self;
          return 0;
        }
        continue;
      }
    } else if ((state & (kRwWriter | kRwWaiters)) == 0 &&
               (state & kRwReaders) < kRwReaders) {
      if (__atomic_compare_exchange_n(&lock->state, &state, state + 1, 0, 2,
                                      0)) {
        (void)__atomic_fetch_add(&lock->readers, 1, 0);
        return 0;
      }
      continue;
    }
    if (!block) return EBUSY;
    if (write && (state & kRwWaiters) == 0) {
      (void)__atomic_compare_exchange_n(&lock->state, &state,
                                        state | kRwWaiters, 0, 2, 0);
    }
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    unsigned int seen = __atomic_load_n(&lock->state, 2);
    if (__davecc_addr_wait(&lock->state, &seen, sizeof(seen), -1) ==
        thrd_error) {
      return EINVAL;
    }
#else
    thrd_yield();
#endif
  }
}

int pthread_rwlock_init(pthread_rwlock_t* lock,
                        const pthread_rwlockattr_t* attr) {
  (void)attr;
  if (lock == NULL) return EINVAL;
  lock->state = 0;
  lock->readers = 0;
  lock->writer = 0;
  return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t* lock) {
  if (lock == NULL) return EINVAL;
  unsigned int state = __atomic_load_n(&lock->state, 2);
  if ((state & (kRwWriter | kRwReaders)) != 0) return EBUSY;
  return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t* lock) {
  return RwAcquire(lock, 0, 1);
}

int pthread_rwlock_wrlock(pthread_rwlock_t* lock) {
  return RwAcquire(lock, 1, 1);
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t* lock) {
  return RwAcquire(lock, 0, 0);
}

int pthread_rwlock_trywrlock(pthread_rwlock_t* lock) {
  return RwAcquire(lock, 1, 0);
}

int pthread_rwlock_unlock(pthread_rwlock_t* lock) {
  if (lock == NULL) return EINVAL;
  pthread_t self = (pthread_t)thrd_current();
  unsigned int state = __atomic_load_n(&lock->state, 2);
  if ((state & kRwWriter) != 0) {
    if (lock->writer != self) return EPERM;
    lock->writer = 0;
    __atomic_store_n(&lock->state, 0, 3);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
    (void)__davecc_addr_wake(&lock->state, 1);
#endif
    return 0;
  }
  for (;;) {
    state = __atomic_load_n(&lock->state, 2);
    if ((state & kRwReaders) == 0 || (state & kRwWriter) != 0) return EPERM;
    if (__atomic_compare_exchange_n(&lock->state, &state, state - 1, 0, 2,
                                    0)) {
      (void)__atomic_fetch_sub(&lock->readers, 1, 0);
#if defined(__DAVECC_HAS_GUEST_THREADS__)
      if (((state - 1) & kRwReaders) == 0) {
        (void)__davecc_addr_wake(&lock->state, 1);
      }
#endif
      return 0;
    }
  }
}

struct SemRep {
  volatile int value;
  int magic;
  int pshared;
  volatile int state;
};

#define SEM_MAGIC 0x53454d31

static int SemFail(int err) {
  errno = err;
  return -1;
}

static struct SemRep* SemOf(sem_t* sem) { return (struct SemRep*)sem; }

static int SemCheck(sem_t* sem) {
  if (sem == NULL || SemOf(sem)->magic != SEM_MAGIC) return EINVAL;
  return 0;
}

#if defined(__DAVECC_DAVEOS__) || defined(__DAVECC_HAS_NATIVE_THREADS__)
#define SEM_HAS_ADDR_WAIT 1
#endif

static int SemBlock(struct SemRep* sem, long long timeout_us) {
#if defined(SEM_HAS_ADDR_WAIT)
  // SemDown only blocks on zero. A post between its check and this wait
  // must cause a mismatch, not become the new value to sleep on.
  int expected = 0;
  int waited = __davecc_addr_wait(&sem->value, &expected, sizeof(expected),
                                  timeout_us);
  if (waited == thrd_timedout) return ETIMEDOUT;
  if (waited == thrd_error) return EINVAL;
  return 0;
#else
  (void)sem;
  if (timeout_us == 0) return ETIMEDOUT;
  thrd_yield();
  return 0;
#endif
}

static int SemDown(sem_t* sem, long long abs_us, int timed) {
  int bad = SemCheck(sem);
  if (bad != 0) return SemFail(bad);
  struct SemRep* rep = SemOf(sem);
  for (;;) {
    int value = __atomic_load_n(&rep->value, __ATOMIC_ACQUIRE);
    while (value > 0) {
      if (__atomic_compare_exchange_n(&rep->value, &value, value - 1, 0,
                                      __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
        return 0;
      }
    }
    long long slice = -1;
    if (timed) {
      long long now = __davecc_realtime_time_us();
      if (now >= abs_us) return SemFail(ETIMEDOUT);
      slice = abs_us - now;
    }
    int blocked = SemBlock(rep, slice);
    if (blocked != 0) return SemFail(blocked);
  }
}

int sem_init(sem_t* sem, int shared, unsigned int value) {
  if (sem == NULL || (shared != 0 && shared != 1) || value > SEM_VALUE_MAX) {
    return SemFail(EINVAL);
  }
  memset(sem, 0, sizeof(*sem));
  struct SemRep* rep = SemOf(sem);
  rep->value = (int)value;
  rep->pshared = shared;
  rep->magic = SEM_MAGIC;
  rep->state = 1;
  return 0;
}

int sem_destroy(sem_t* sem) {
  int bad = SemCheck(sem);
  if (bad != 0) return SemFail(bad);
  SemOf(sem)->magic = 0;
  return 0;
}

int sem_post(sem_t* sem) {
  int bad = SemCheck(sem);
  if (bad != 0) return SemFail(bad);
  struct SemRep* rep = SemOf(sem);
  for (;;) {
    int value = __atomic_load_n(&rep->value, __ATOMIC_RELAXED);
    if (value >= SEM_VALUE_MAX) return SemFail(EOVERFLOW);
    if (__atomic_compare_exchange_n(&rep->value, &value, value + 1, 0,
                                    __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
#if defined(SEM_HAS_ADDR_WAIT)
      (void)__davecc_addr_wake(&rep->value, 0);
#endif
      return 0;
    }
  }
}

int sem_wait(sem_t* sem) { return SemDown(sem, 0, 0); }

int sem_trywait(sem_t* sem) {
  int bad = SemCheck(sem);
  if (bad != 0) return SemFail(bad);
  struct SemRep* rep = SemOf(sem);
  for (;;) {
    int value = __atomic_load_n(&rep->value, __ATOMIC_ACQUIRE);
    if (value <= 0) return SemFail(EAGAIN);
    if (__atomic_compare_exchange_n(&rep->value, &value, value - 1, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
      return 0;
    }
  }
}

int sem_timedwait(sem_t* sem, const struct timespec* deadline) {
  if (deadline == NULL || deadline->tv_nsec < 0 ||
      deadline->tv_nsec >= 1000000000) {
    return SemFail(EINVAL);
  }
  return SemDown(sem, TimespecToMicroseconds(deadline), 1);
}

int sem_getvalue(sem_t* sem, int* value) {
  int bad = SemCheck(sem);
  if (bad != 0 || value == NULL) return SemFail(bad != 0 ? bad : EINVAL);
  *value = __atomic_load_n(&SemOf(sem)->value, __ATOMIC_ACQUIRE);
  return 0;
}

#if defined(__DAVECC_DAVEOS__)
#define SEM_NAMED_MAX 16
#define SEM_MAP_BYTES 4096

static sem_t* sem_named[SEM_NAMED_MAX];
static int sem_named_lock;

static void SemNamedLock(void) {
  int expected = 0;
  while (!__atomic_compare_exchange_n(&sem_named_lock, &expected, 1, 0,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
  }
}

static void SemNamedUnlock(void) {
  __atomic_store_n(&sem_named_lock, 0, __ATOMIC_RELEASE);
}

static int SemShmName(const char* name, char* out, int out_len) {
  int n = 0;
  const char* prefix = "/sem.";
  const char* rest;
  if (name == NULL || name[0] != '/' || name[1] == '\0' ||
      strchr(name + 1, '/') != NULL) {
    return -1;
  }
  while (*prefix != '\0') {
    if (n >= out_len - 1) return -1;
    out[n++] = *prefix++;
  }
  rest = name + 1;
  while (*rest != '\0') {
    if (n >= out_len - 1) return -1;
    out[n++] = *rest++;
  }
  out[n] = '\0';
  return 0;
}

static int SemRemember(sem_t* sem) {
  int i;
  int slot = -1;
  SemNamedLock();
  for (i = 0; i < SEM_NAMED_MAX; i++) {
    if (sem_named[i] == NULL && slot < 0) slot = i;
  }
  if (slot >= 0) sem_named[slot] = sem;
  SemNamedUnlock();
  return slot >= 0 ? 0 : -1;
}

sem_t* sem_open(const char* name, int oflag, ...) {
  char shm_name[64];
  int fd;
  int created_empty = 0;
  unsigned int initial = 0;
  struct stat st;
  void* mapped;
  struct SemRep* rep;
  if (SemShmName(name, shm_name, (int)sizeof(shm_name)) != 0) {
    errno = EINVAL;
    return SEM_FAILED;
  }
  if ((oflag & O_CREAT) != 0) {
    va_list ap;
    int mode;
    va_start(ap, oflag);
    mode = va_arg(ap, int);
    initial = va_arg(ap, unsigned int);
    va_end(ap);
    if (initial > SEM_VALUE_MAX) {
      errno = EINVAL;
      return SEM_FAILED;
    }
    fd = shm_open(shm_name, (oflag & (O_CREAT | O_EXCL)) | O_RDWR, mode);
  } else {
    fd = shm_open(shm_name, O_RDWR, 0);
  }
  if (fd < 0) return SEM_FAILED;
  if (fstat(fd, &st) != 0) {
    close(fd);
    return SEM_FAILED;
  }
  created_empty = st.st_size == 0;
  if (created_empty) {
    if ((oflag & O_CREAT) == 0 || ftruncate(fd, SEM_MAP_BYTES) != 0) {
      if ((oflag & O_CREAT) == 0) errno = ENOENT;
      close(fd);
      return SEM_FAILED;
    }
  }
  mapped = mmap(NULL, SEM_MAP_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if (mapped == MAP_FAILED) return SEM_FAILED;
  rep = (struct SemRep*)mapped;
  if (created_empty) {
    int zero = 0;
    if (__atomic_compare_exchange_n(&rep->state, &zero, 2, 0, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
      rep->value = (int)initial;
      rep->pshared = 1;
      rep->magic = SEM_MAGIC;
      __atomic_store_n(&rep->state, 1, __ATOMIC_RELEASE);
    }
  }
  {
    int spins = 0;
    while (__atomic_load_n(&rep->state, __ATOMIC_ACQUIRE) != 1) {
      if (++spins > 1000000) {
        munmap(mapped, SEM_MAP_BYTES);
        errno = EINVAL;
        return SEM_FAILED;
      }
      thrd_yield();
    }
  }
  if (rep->magic != SEM_MAGIC) {
    munmap(mapped, SEM_MAP_BYTES);
    errno = EINVAL;
    return SEM_FAILED;
  }
  if (SemRemember((sem_t*)mapped) != 0) {
    munmap(mapped, SEM_MAP_BYTES);
    errno = EMFILE;
    return SEM_FAILED;
  }
  return (sem_t*)mapped;
}

int sem_close(sem_t* sem) {
  int i;
  int found = 0;
  if (sem == NULL) return SemFail(EINVAL);
  SemNamedLock();
  for (i = 0; i < SEM_NAMED_MAX; i++) {
    if (sem_named[i] == sem) {
      sem_named[i] = NULL;
      found = 1;
      break;
    }
  }
  SemNamedUnlock();
  if (!found) return SemFail(EINVAL);
  if (munmap(sem, SEM_MAP_BYTES) != 0) return -1;
  return 0;
}

int sem_unlink(const char* name) {
  char shm_name[64];
  if (SemShmName(name, shm_name, (int)sizeof(shm_name)) != 0) {
    return SemFail(EINVAL);
  }
  return shm_unlink(shm_name);
}
#endif
#endif

#if !defined(__XTENSA__) && !defined(__6502__)
static int davecc_atomic64_lock;

static void davecc_atomic64_take(void) {
  int expected = 0;
  while (!__atomic_compare_exchange_n(&davecc_atomic64_lock, &expected, 1, 0,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
  }
}

static void davecc_atomic64_give(void) {
  __atomic_store_n(&davecc_atomic64_lock, 0, __ATOMIC_RELEASE);
}

// Software 64-bit atomics for targets with no 8-byte atomic instruction.
// op: 1 load, 2 store, 3 fetch_add, 4 fetch_sub, 5 add_fetch, 6 sub_fetch,
// 7 compare_exchange bool, 8 compare_exchange value, 9 compare_exchange
// through an expected pointer (low word of *a), 10 exchange.  a and b are
// operand slots.
// out receives the previous value, the stored value, or 0/1.
void __davecc_atomic64(int op, uint64_t* addr, uint64_t* a, uint64_t* b,
                       uint64_t* out) {
  davecc_atomic64_take();
  uint64_t current = *addr;
  uint64_t result = current;
  if (op == 2) {
    *addr = *a;
    result = *a;
  } else if (op == 3) {
    *addr = current + *a;
  } else if (op == 4) {
    *addr = current - *a;
  } else if (op == 5) {
    *addr = current + *a;
    result = *addr;
  } else if (op == 6) {
    *addr = current - *a;
    result = *addr;
  } else if (op == 10) {
    *addr = *a;
  } else if (op == 7 || op == 8) {
    int same = current == *a;
    if (same) {
      *addr = *b;
    }
    if (op == 7) {
      result = (uint64_t)same;
    }
  } else if (op == 9) {
    uint64_t* expected = (uint64_t*)(uintptr_t) * (uint32_t*)a;
    int same = current == *expected;
    if (same) {
      *addr = *b;
    } else {
      *expected = current;
    }
    result = (uint64_t)same;
  }
  if (out != NULL) {
    *out = result;
  }
  davecc_atomic64_give();
}
#endif
