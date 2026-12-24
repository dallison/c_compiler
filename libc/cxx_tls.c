//
//  cxx_tls.c
//  libc
//
//  Each C++ translation unit registers a local initializer at startup.
//  Namespace and block destructors share a per-thread LIFO stack.
//

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <syscall.h>

void __davecc_thread_exit_callbacks(void);
#if defined(__DAVECC_DAVEOS__)
#include <davecc_rtld.h>
extern unsigned char __davecc_process_exiting;
void __davecc_finalize_range(uintptr_t start, uintptr_t end);
#endif
void __davecc_tss_thread_init(void);
#if defined(__DAVECC_HAS_HEAP_LOCK__)
void __davecc_heap_thread_cleanup(void);
#endif

typedef void (*TlsFn)(void);
typedef void (*BlockFn)(void*);
typedef struct TlsDtor {
  TlsFn fini;
  BlockFn block;
  void* obj;
  void* owner;
  struct TlsDtor* next;
} TlsDtor;

#if defined(__DAVECC_HAS_GUEST_THREADS__) || \
    defined(__DAVECC_HAS_NATIVE_THREADS__)
#define TLS_STORAGE __thread
/* Each startup image publishes all its callbacks at init priority 0.
 * Priority 1 runs them on the registering thread; a worker created even
 * by the first TLS constructor can already see the complete image. */
typedef struct TlsInit {
  TlsFn init;
  struct TlsInit* next;
} TlsInit;
static TlsInit* startup;
static TlsInit** startup_tail = &startup;
static TLS_STORAGE TlsInit* pending;
#else
#define TLS_STORAGE
#endif
static TLS_STORAGE int lifetime_state;
static TLS_STORAGE TlsDtor* dtors;

/* A dlclose can run this thread's own callbacks, but must defer unloading
 * while other threads have callbacks, or a callback is on the stack. Pop
 * before calling user code and keep the loader hold until it returns. */
static size_t TlsCallbacks(void* owner, int run) {
  size_t count = 0;
  TlsDtor** link = &dtors;
  while (*link != NULL) {
    TlsDtor* entry = *link;
    if (owner == NULL || entry->owner == owner) {
      count++;
      if (run) {
        *link = entry->next;
        if (entry->fini != NULL) {
          entry->fini();
        } else {
          entry->block(entry->obj);
        }
#if defined(__DAVECC_DAVEOS__)
        if (entry->owner != NULL) {
          __davecc_rtld->tls_unpin(
              entry->owner, __davecc_process_exiting ? NULL
                                                      : __davecc_finalize_range);
        }
#endif
        free(entry);
        link = &dtors;
        continue;
      }
    }
    link = &entry->next;
  }
  return count;
}

static void RegisterDtor(TlsFn fini, BlockFn block, void* obj) {
  TlsDtor* entry = malloc(sizeof(*entry));
  if (entry == NULL) {
    abort();
  }
  entry->fini = fini;
  entry->block = block;
  entry->obj = obj;
  entry->owner = NULL;
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_rtld != NULL) {
    uintptr_t code = fini != NULL ? (uintptr_t)fini : (uintptr_t)block;
    entry->owner = __davecc_rtld->tls_pin(code, TlsCallbacks);
  }
#endif
  entry->next = dtors;
  dtors = entry;
}

void __davecc_tls_register_block_dtor(void* fn, void* obj) {
  if (fn != NULL) {
    RegisterDtor(NULL, (BlockFn)fn, obj);
  }
}

void __davecc_tls_register_fini(TlsFn fini) {
  RegisterDtor(fini, NULL, NULL);
}

void __davecc_tls_register(TlsFn init) {
  /* The registering thread is already running. Don't replay earlier TUs
   * or clear its thread-specific keys, even if this is its first TLS TU. */
  if (lifetime_state == 0) {
    lifetime_state = 1;
  }
#if defined(__DAVECC_DAVEOS__)
  if (__davecc_rtld != NULL && __davecc_rtld->tls_register(init)) {
    return;
  }
#endif
#if defined(__DAVECC_HAS_GUEST_THREADS__) || \
    defined(__DAVECC_HAS_NATIVE_THREADS__)
  TlsInit* entry = malloc(sizeof(*entry));
  if (entry == NULL) {
    abort();
  }
  entry->init = init;
  entry->next = NULL;
  __atomic_store_n(startup_tail, entry, __ATOMIC_RELEASE);
  startup_tail = &entry->next;
  if (pending == NULL) {
    pending = entry;
  }
#else
  init();
#endif
}

void __davecc_tls_thread_init(void) {
#if defined(__DAVECC_HAS_GUEST_THREADS__) || \
    defined(__DAVECC_HAS_NATIVE_THREADS__)
  TlsInit* entry = pending;
  if (lifetime_state == 0) {
    lifetime_state = 1;
    __davecc_tss_thread_init();
    entry = __atomic_load_n(&startup, __ATOMIC_ACQUIRE);
  }
  /* Claim this batch before calling user code. Other TU entries and
   * reentrant dlopen calls must not replay the same constructors. */
  pending = NULL;
  for (; entry != NULL; entry = __atomic_load_n(&entry->next, __ATOMIC_ACQUIRE)) {
    entry->init();
  }
#else
  if (lifetime_state == 0) {
    lifetime_state = 1;
  }
#endif
}

void __davecc_tls_thread_fini(void) {
  if (lifetime_state == 2) {
    return;
  }
  lifetime_state = 2;
  TlsCallbacks(NULL, 1);
#if defined(__DAVECC_HAS_GUEST_THREADS__) || \
    defined(__DAVECC_HAS_NATIVE_THREADS__)
  __davecc_thread_exit_callbacks();
  /* A thread-specific destructor can be the first user of a module. */
  TlsCallbacks(NULL, 1);
#endif
#if defined(__DAVECC_HAS_HEAP_LOCK__)
  __davecc_heap_thread_cleanup();
#endif
#if defined(__DAVECC_DAVEOS__)
  /* Last: the destructors above may still use a dlopen'd object's TLS. */
  if (__davecc_rtld != NULL && !__davecc_process_exiting) {
    __davecc_rtld->thread_exit();
  }
#endif
}
