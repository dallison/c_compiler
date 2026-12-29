//
//  guest_heap.c
//  libc
//
//  Thread-safe wrappers around the shared free-list allocator.
//

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <syscall.h>

#include <davecc/malloc_internal.h>

#if defined(__DAVECC_HAS_HEAP_LOCK__)

#if defined(__DAVECC_NATIVE_LINUX__)
static unsigned int native_heap_lock;

static void HeapLock(void) {
  for (;;) {
    unsigned int expected = 0;
    if (__atomic_compare_exchange_n(&native_heap_lock, &expected, 1, 0, 2, 0)) {
      return;
    }
    syscall(SYS_futex, &native_heap_lock, 0, 1, 0, 0, 0);
  }
}

static void HeapUnlock(void) {
  __atomic_store_n(&native_heap_lock, 0, 3);
  syscall(SYS_futex, &native_heap_lock, 1, 1, 0, 0, 0);
}
#elif defined(__DAVECC_DAVEOS__)
#include <linux/futex.h>
/*
 * HEAP_LOCK/UNLOCK are full syscalls that only toggle SPSR.I. DaveCC does
 * hundreds of thousands of mallocs while compiling; keep the uncontended
 * path in userspace and only use private futexes when threads contend.
 * States: 0 free, 1 locked, 2 locked + waiters.
 */
static unsigned int daveos_heap_lock;

static void HeapLock(void) {
  unsigned int expected = 0;
  if (__atomic_compare_exchange_n(&daveos_heap_lock, &expected, 1, 0,
                                  __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    return;
  }
  // Preserve the contended bit when a woken thread acquires the lock:
  // another waiter may still need a wakeup on the following unlock.
  while (__atomic_exchange_n(&daveos_heap_lock, 2, __ATOMIC_ACQUIRE) != 0) {
    (void)syscall(SYS_futex, &daveos_heap_lock, FUTEX_WAIT_PRIVATE, 2, 0, 0, 0);
  }
}

static void HeapUnlock(void) {
  unsigned int prev =
      __atomic_exchange_n(&daveos_heap_lock, 0, __ATOMIC_RELEASE);
  if (prev == 2) {
    (void)syscall(SYS_futex, &daveos_heap_lock, FUTEX_WAKE_PRIVATE, 1, 0, 0, 0);
  }
}
#else
static void HeapLock(void) { syscall(SYS_HEAP_LOCK); }
static void HeapUnlock(void) { syscall(SYS_HEAP_UNLOCK); }
#endif

extern void* Malloc(size_t n);
extern void Free(void* p);
extern void* Realloc(void* p, size_t n);

enum {
  DAVE_HEAP_CACHE_ALIGNMENT = 16,
  DAVE_HEAP_CACHE_MAX_SIZE = 1024,
  DAVE_HEAP_CACHE_CLASSES =
      DAVE_HEAP_CACHE_MAX_SIZE / DAVE_HEAP_CACHE_ALIGNMENT,
  DAVE_HEAP_CACHE_DEPTH = 2,
};

typedef struct DaveHeapThreadCache {
  void* entries[DAVE_HEAP_CACHE_CLASSES][DAVE_HEAP_CACHE_DEPTH];
  unsigned char counts[DAVE_HEAP_CACHE_CLASSES];
} DaveHeapThreadCache;

static __thread DaveHeapThreadCache thread_cache;

static int FlushThreadCacheLocked(void) {
  int released = 0;
  for (int cache_class = 0; cache_class < DAVE_HEAP_CACHE_CLASSES;
       ++cache_class) {
    unsigned char count = thread_cache.counts[cache_class];
    while (count != 0) {
      Free(thread_cache.entries[cache_class][--count]);
      released = 1;
    }
    thread_cache.counts[cache_class] = 0;
  }
  return released;
}

static int CacheClassForRequest(size_t size) {
  if (size > DAVE_HEAP_CACHE_MAX_SIZE) {
    return -1;
  }
  size_t rounded =
      (size + DAVE_HEAP_CACHE_ALIGNMENT - 1) &
      ~(size_t)(DAVE_HEAP_CACHE_ALIGNMENT - 1);
  if (rounded == 0) {
    rounded = DAVE_HEAP_CACHE_ALIGNMENT;
  }
  return (int)(rounded / DAVE_HEAP_CACHE_ALIGNMENT) - 1;
}

void* malloc(size_t n) {
  int cache_class = CacheClassForRequest(n);
  if (cache_class >= 0 && thread_cache.counts[cache_class] != 0) {
    unsigned char count = --thread_cache.counts[cache_class];
    return thread_cache.entries[cache_class][count];
  }
  HeapLock();
  void* p = Malloc(n);
  if (p == NULL && FlushThreadCacheLocked()) {
    p = Malloc(n);
  }
  HeapUnlock();
  return p;
}

void free(void* p) {
  if (p == NULL) {
    return;
  }
  size_t capacity = __davecc_malloc_cache_class(p);
  if (capacity != 0) {
    int cache_class =
        (int)(capacity / DAVE_HEAP_CACHE_ALIGNMENT) - 1;
    unsigned char count = thread_cache.counts[cache_class];
    if (count < DAVE_HEAP_CACHE_DEPTH) {
      thread_cache.entries[cache_class][count] = p;
      thread_cache.counts[cache_class] = count + 1;
      return;
    }
  }
  HeapLock();
  Free(p);
  HeapUnlock();
}

void* realloc(void* p, size_t n) {
  HeapLock();
  void* result = Realloc(p, n);
  HeapUnlock();
  return result;
}

__attribute__((visibility("hidden"), noinline)) void* __libc_malloc(size_t n) {
  return malloc(n);
}

__attribute__((visibility("hidden"), noinline)) void* __libc_calloc(size_t n,
                                                                  size_t m) {
  if (m != 0 && n > (size_t)-1 / m) {
    return NULL;
  }
  size_t size = n * m;
  void* p = __libc_malloc(size);
  if (p == NULL) {
    return NULL;
  }
  memset(p, 0, size);
  return p;
}

__attribute__((visibility("hidden"), noinline)) void __libc_free(void* p) {
  free(p);
}

void __davecc_heap_thread_cleanup(void) {
  int has_entries = 0;
  for (int cache_class = 0; cache_class < DAVE_HEAP_CACHE_CLASSES;
       ++cache_class) {
    if (thread_cache.counts[cache_class] != 0) {
      has_entries = 1;
      break;
    }
  }
  if (!has_entries) {
    return;
  }

  HeapLock();
  FlushThreadCacheLocked();
  HeapUnlock();
}

#endif
