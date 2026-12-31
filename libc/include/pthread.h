//
//  pthread.h
//  libc
//
//  Minimal POSIX threads declarations so C++ headers that include <pthread.h>
//  (Abseil's thread identity and waiter) can be parsed.  These are declarations
//  only; guest programs that call them still need a target implementation.
//

#ifndef pthread_h
#define pthread_h

#include <sched.h>
#include <stddef.h>
#include <time.h>

#if !defined(__DAVECC_NATIVE_DARWIN__) && !defined(_POSIX_THREADS)
#define _POSIX_THREADS 200809L
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__DAVECC_NATIVE_DARWIN__)
// These calls reach libSystem, and SDK headers (<sys/signal.h> via
// <sys/vsock.h>) declare the same names, so use the SDK's exact types.
#include <sys/_pthread/_pthread_types.h>
#include <sys/_pthread/_pthread_attr_t.h>
#include <sys/_pthread/_pthread_cond_t.h>
#include <sys/_pthread/_pthread_condattr_t.h>
#include <sys/_pthread/_pthread_key_t.h>
#include <sys/_pthread/_pthread_mutex_t.h>
#include <sys/_pthread/_pthread_mutexattr_t.h>
#include <sys/_pthread/_pthread_once_t.h>
#include <sys/_pthread/_pthread_rwlock_t.h>
#include <sys/_pthread/_pthread_rwlockattr_t.h>
#include <sys/_pthread/_pthread_t.h>

#define PTHREAD_MUTEX_INITIALIZER {0x32AAABA7, {0}}
#define PTHREAD_COND_INITIALIZER {0x3CB0B1BB, {0}}
#define PTHREAD_ONCE_INIT {0x30B1BCBA, {0}}
#else
typedef unsigned long pthread_t;
typedef unsigned int pthread_key_t;

typedef struct pthread_mutex {
  unsigned int state;
  pthread_t owner;
  unsigned int recursion;
  int type;
  struct pthread_mutex* __robust_next;
} pthread_mutex_t;

typedef struct {
  unsigned int generation;
  int clock;
} pthread_cond_t;

typedef struct {
  int robust;
  int type;
} pthread_mutexattr_t;

typedef struct {
  int clock;
} pthread_condattr_t;

typedef struct {
  unsigned int magic;
  int detachstate;
  size_t stacksize;
  void* stackaddr;
  size_t guardsize;
  int stack_set;
  int scope;
} pthread_attr_t;

#define PTHREAD_SCOPE_SYSTEM 0
#define PTHREAD_SCOPE_PROCESS 1

#define PTHREAD_MUTEX_INITIALIZER {0, 0, 0, 0}
#define PTHREAD_COND_INITIALIZER {0}
#define PTHREAD_ONCE_INIT 0

typedef int pthread_once_t;
#endif

#if !defined(__DAVECC_NATIVE_DARWIN__)
typedef struct {
  unsigned int state;
  int readers;
  pthread_t writer;
} pthread_rwlock_t;

#define PTHREAD_RWLOCK_INITIALIZER {0, 0, 0}

typedef struct {
  int dummy;
} pthread_rwlockattr_t;

#define PTHREAD_BARRIER_SERIAL_THREAD (-1)

typedef struct {
  pthread_mutex_t __mutex;
  pthread_cond_t __cond;
  unsigned __count;
  unsigned __waiting;
  unsigned __cycle;
} pthread_barrier_t;

typedef struct {
  int __dummy;
} pthread_barrierattr_t;

#ifndef PTHREAD_PROCESS_PRIVATE
#define PTHREAD_PROCESS_PRIVATE 0
#endif
#ifndef PTHREAD_PROCESS_SHARED
#define PTHREAD_PROCESS_SHARED 1
#endif

typedef struct {
  int __lock;
} pthread_spinlock_t;

int pthread_barrier_init(pthread_barrier_t*, const pthread_barrierattr_t*,
                         unsigned);
int pthread_barrier_destroy(pthread_barrier_t*);
int pthread_barrier_wait(pthread_barrier_t*);
int pthread_spin_init(pthread_spinlock_t*, int);
int pthread_spin_destroy(pthread_spinlock_t*);
int pthread_spin_lock(pthread_spinlock_t*);
int pthread_spin_trylock(pthread_spinlock_t*);
int pthread_spin_unlock(pthread_spinlock_t*);
#endif

int pthread_mutex_init(pthread_mutex_t*, const pthread_mutexattr_t*);
int pthread_mutex_destroy(pthread_mutex_t*);
int pthread_mutex_lock(pthread_mutex_t*);
int pthread_mutex_unlock(pthread_mutex_t*);
int pthread_mutex_trylock(pthread_mutex_t*);

int pthread_rwlock_init(pthread_rwlock_t*, const pthread_rwlockattr_t*);
int pthread_rwlock_destroy(pthread_rwlock_t*);
int pthread_rwlock_rdlock(pthread_rwlock_t*);
int pthread_rwlock_wrlock(pthread_rwlock_t*);
int pthread_rwlock_unlock(pthread_rwlock_t*);
int pthread_rwlock_tryrdlock(pthread_rwlock_t*);
int pthread_rwlock_trywrlock(pthread_rwlock_t*);

int pthread_cond_init(pthread_cond_t*, const pthread_condattr_t*);
int pthread_cond_destroy(pthread_cond_t*);
int pthread_cond_wait(pthread_cond_t*, pthread_mutex_t*);
int pthread_cond_signal(pthread_cond_t*);
int pthread_cond_broadcast(pthread_cond_t*);
int pthread_cond_timedwait(pthread_cond_t*, pthread_mutex_t*,
                           const struct timespec*);
int pthread_cond_clockwait(pthread_cond_t*, pthread_mutex_t*, clockid_t,
                           const struct timespec*);
int pthread_setname_np(pthread_t, const char*);
int pthread_getname_np(pthread_t, char*, size_t);
#if defined(__APPLE__) || defined(__DAVECC_NATIVE_DARWIN__)
int pthread_cond_timedwait_relative_np(pthread_cond_t*, pthread_mutex_t*,
                                       const struct timespec*);
#endif

struct sched_param;
int pthread_getschedparam(pthread_t, int*, struct sched_param*);
int pthread_setschedparam(pthread_t, int, const struct sched_param*);

int pthread_key_create(pthread_key_t*, void (*)(void*));
int pthread_key_delete(pthread_key_t);
void* pthread_getspecific(pthread_key_t);
int pthread_setspecific(pthread_key_t, const void*);

int pthread_once(pthread_once_t*, void (*)(void));
// Apple's pthread_t is a pointer; NULL names the calling thread.
int pthread_threadid_np(const void* thread, unsigned long long* thread_id);
pthread_t pthread_self(void);
int pthread_equal(pthread_t, pthread_t);
#if defined(__DAVECC_NATIVE_DARWIN__)
#define PTHREAD_CREATE_JOINABLE 1
#define PTHREAD_CREATE_DETACHED 2
#else
#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1
/* DaveOS and DaveCC's own pthread. Linux aarch64 uses the same floor. */
#define PTHREAD_STACK_MIN 16384
#endif
int pthread_attr_init(pthread_attr_t*);
int pthread_attr_destroy(pthread_attr_t*);
int pthread_attr_getdetachstate(const pthread_attr_t*, int*);
int pthread_attr_setdetachstate(pthread_attr_t*, int);
int pthread_attr_getstacksize(const pthread_attr_t*, size_t*);
int pthread_attr_setstacksize(pthread_attr_t*, size_t);
int pthread_attr_getstack(const pthread_attr_t*, void**, size_t*);
int pthread_attr_setstack(pthread_attr_t*, void*, size_t);
int pthread_attr_getguardsize(const pthread_attr_t*, size_t*);
int pthread_attr_setguardsize(pthread_attr_t*, size_t);
int pthread_attr_setscope(pthread_attr_t*, int);
int pthread_attr_getscope(const pthread_attr_t*, int*);
#if !defined(__DAVECC_NATIVE_DARWIN__)
int pthread_getattr_np(pthread_t, pthread_attr_t*);
int pthread_getaffinity_np(pthread_t, size_t, cpu_set_t*);
#endif
int pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
int pthread_join(pthread_t, void**);
int pthread_detach(pthread_t);
#if !defined(__DAVECC_NATIVE_DARWIN__)
int pthread_kill(pthread_t, int);
int pthread_mutex_timedlock(pthread_mutex_t*, const struct timespec*);
#endif
#ifdef __cplusplus
[[noreturn]] void pthread_exit(void*);
#else
void __attribute__((noreturn)) pthread_exit(void*);
#endif

#if !defined(__DAVECC_NATIVE_DARWIN__)
#define PTHREAD_CANCELED ((void*)-1)
#define PTHREAD_CANCEL_ENABLE 0
#define PTHREAD_CANCEL_DISABLE 1
#define PTHREAD_CANCEL_DEFERRED 0
#define PTHREAD_CANCEL_ASYNCHRONOUS 1
#define PTHREAD_MUTEX_STALLED 0
#define PTHREAD_MUTEX_ROBUST 1
#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_MUTEX_ERRORCHECK 2
#define PTHREAD_MUTEX_DEFAULT PTHREAD_MUTEX_NORMAL
int pthread_setcancelstate(int, int*);
int pthread_setcanceltype(int, int*);
int pthread_cancel(pthread_t);
void pthread_testcancel(void);

/* Stack frame for one pthread_cleanup_push. The push/pop macros keep it in
 * the caller's frame and require the pair to share a lexical block. */
struct __ptcb {
  void (*__f)(void*);
  void* __x;
  struct __ptcb* __next;
};
void _pthread_cleanup_push(struct __ptcb*, void (*)(void*), void*);
void _pthread_cleanup_pop(struct __ptcb*, int);
#define pthread_cleanup_push(routine, arg) \
  do { \
    struct __ptcb __cb; \
    _pthread_cleanup_push(&__cb, (routine), (arg));
#define pthread_cleanup_pop(execute) \
    _pthread_cleanup_pop(&__cb, (execute)); \
  } while (0)
int pthread_mutexattr_init(pthread_mutexattr_t*);
int pthread_mutexattr_destroy(pthread_mutexattr_t*);
int pthread_mutexattr_getrobust(const pthread_mutexattr_t*, int*);
int pthread_mutexattr_setrobust(pthread_mutexattr_t*, int);
int pthread_mutexattr_gettype(const pthread_mutexattr_t*, int*);
int pthread_mutexattr_settype(pthread_mutexattr_t*, int);
int pthread_mutex_consistent(pthread_mutex_t*);
int pthread_condattr_init(pthread_condattr_t*);
int pthread_condattr_destroy(pthread_condattr_t*);
int pthread_condattr_getclock(const pthread_condattr_t*, clockid_t*);
int pthread_condattr_setclock(pthread_condattr_t*, clockid_t);
#endif

#ifdef __cplusplus
}
#endif

#endif /* pthread_h */
