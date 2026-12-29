#ifndef davecc_rtld_h
#define davecc_rtld_h

/*
 * Interface between the DaveOS userspace loader (/lib/ld-daveos.so) and libc.
 *
 * The loader stores the address of its table in __davecc_rtld before any
 * constructor runs.  The pointer stays NULL in a statically linked program,
 * where the dl* functions fall back to the kernel's loader.
 */

#include <dlfcn.h>
#include <link.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Finalize the atexit entries owned by the image at [start, end). */
typedef void (*DaveRtldFinalize)(uintptr_t start, uintptr_t end);
/* Count or run the calling thread's pending TLS destructors for |owner|. */
typedef size_t (*DaveRtldTlsCallbacks)(void* owner, int run);

struct DaveRtld {
  /* |caller| is the return address of the dlopen or dlsym call.  On failure
   * these write a message of at most |error_size| bytes to |error|. */
  void* (*open)(const char* path, int mode, const void* caller,
                DaveRtldFinalize finalize, char* error, size_t error_size);
  void* (*sym)(void* handle, const char* name, const void* caller, char* error,
               size_t error_size);
  int (*close)(void* handle, DaveRtldFinalize finalize, char* error,
               size_t error_size);
  int (*iterate)(int (*callback)(struct dl_phdr_info*, size_t, void*),
                 void* data);
  int (*address)(const void* address, Dl_info* info);
  /* The link map of |handle|, or NULL when it is not a live handle. */
  struct link_map* (*link_map)(void* handle);
  /* The .eh_frame range of the object holding |pc|; 0 when there is none. */
  int (*find_eh)(uintptr_t pc, uintptr_t* start, uintptr_t* end);
  /* Frees the calling thread's TLS blocks of dlopen'd objects. */
  void (*thread_exit)(void);
  /* No unloading while process-exit callbacks may be executing. */
  void (*begin_exit)(void);
  /* Destructors of every object, in reverse constructor order. */
  void (*run_fini)(void);
  /* Hold the loader's locks across fork so the child's copy is consistent. */
  void (*fork_prepare)(void);
  void (*fork_done)(int child);
  /* Returns zero for startup objects (initialized by libc on thread start).
   * For dlopen objects the loader runs init on first access to the module. */
  int (*tls_register)(void (*init)(void));
  /* A pending TLS destructor holds its code and dependencies mapped until
   * it has returned. Startup objects need no hold and return NULL. */
  void* (*tls_pin)(uintptr_t code, DaveRtldTlsCallbacks callbacks);
  void (*tls_unpin)(void* owner, DaveRtldFinalize finalize);
};

extern const struct DaveRtld* __davecc_rtld;

/* Published separately so an older loader/libc pair can still use the
 * original table. Linux ELF programs create threads with clone(SETTLS). */
struct DaveLinuxStartup {
  const void* tls_image; /* initial bytes at TP + 16, never live thread data */
  size_t tls_size;
  uintptr_t stack_base;
  size_t stack_size;
};
extern const struct DaveLinuxStartup* __davecc_linux_startup;

#ifdef __cplusplus
}
#endif

#endif
