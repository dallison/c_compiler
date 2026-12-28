/*
 * Dynamic loading for DaveOS.  These live in libdl.so.
 */

#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <syscall.h>
#include <link.h>

#if defined(__DAVECC_DAVEOS__)
#include <davecc_daveos_syscalls.h>
#include <davecc_rtld.h>

void __davecc_finalize_range(uintptr_t start, uintptr_t end);

/* POSIX allows dlerror state per thread, and one thread's failure must not
 * overwrite the message another is about to read. */
static __thread char dl_error_buf[256];
static __thread int dl_error_set;

static void dl_clear(void) { dl_error_set = 0; }

static void dl_set(const char* msg) {
  size_t i = 0;
  if (msg == NULL) {
    msg = "dynamic loading failed";
  }
  while (msg[i] != '\0' && i + 1 < sizeof(dl_error_buf)) {
    dl_error_buf[i] = msg[i];
    i++;
  }
  dl_error_buf[i] = '\0';
  dl_error_set = 1;
}

/* Kernel failures arrive as a negated Linux errno. */
static int dl_guest_errno(long result) {
  return (int)-result;
}

static int dl_fail(long result, const char* msg) {
  errno = dl_guest_errno(result);
  dl_set(msg);
  return -1;
}

static const char* dl_open_msg(int err) {
  if (err == ENOENT) return "file not found";
  if (err == EINVAL) return "invalid argument";
  if (err == ENOMEM) return "out of memory";
  if (err == EFAULT) return "bad address";
  return "dynamic loading failed";
}

static void dl_run_fini(const struct daveos_dlclose_info* info) {
  typedef void (*dl_fini_fn)(void);
  unsigned long long n;
  dl_fini_fn* fns;
  if (info->fini_array != 0 && info->fini_count != 0) {
    fns = (dl_fini_fn*)(uintptr_t)info->fini_array;
    n = info->fini_count;
    if (n > 64) n = 64;
    while (n > 0) {
      n--;
      if (fns[n] != NULL) fns[n]();
    }
  }
  if (info->fini != 0) {
    ((dl_fini_fn)(uintptr_t)info->fini)();
  }
}

void* dlopen(const char* path, int mode) {
  long h;
  dl_clear();
  if (__davecc_rtld != NULL) {
    /* A constructor, TLS initializer or finalizer may itself call dl*. */
    char error[sizeof(dl_error_buf)] = {0};
    void* handle = __davecc_rtld->open(
        path, mode, __builtin_return_address(0), __davecc_finalize_range,
        error, sizeof(error));
    dl_clear();
    if (handle == NULL) dl_set(error);
    return handle;
  }
  if (path == NULL) {
    errno = EINVAL;
    dl_set("invalid argument");
    return NULL;
  }
  h = syscall(DAVEOS_SYS_DLOPEN, path, mode);
  if (h < 0) {
    (void)dl_fail(h, dl_open_msg(dl_guest_errno(h)));
    return NULL;
  }
  return (void*)(uintptr_t)h;
}

static void* dl_lookup(void* handle, const char* symbol, const void* caller) {
  long addr;
  dl_clear();
  if (symbol == NULL) {
    errno = EINVAL;
    dl_set("invalid argument");
    return NULL;
  }
  if (__davecc_rtld != NULL) {
    char error[sizeof(dl_error_buf)] = {0};
    void* found = __davecc_rtld->sym(handle, symbol, caller, error, sizeof(error));
    /* A symbol may legitimately have the value 0; only a message is failure. */
    dl_clear();
    if (error[0] != '\0') dl_set(error);
    return found;
  }
  addr = syscall(DAVEOS_SYS_DLSYM, handle, symbol);
  if (addr < 0) {
    int err = dl_guest_errno(addr);
    if (err == ENOENT) {
      (void)dl_fail(addr, "symbol not found");
    } else {
      (void)dl_fail(addr, dl_open_msg(err));
    }
    return NULL;
  }
  return (void*)(uintptr_t)addr;
}

void* dlsym(void* handle, const char* symbol) {
  return dl_lookup(handle, symbol, __builtin_return_address(0));
}

int dlclose(void* handle) {
  struct daveos_dlclose_info info;
  long r;
  dl_clear();
  if (__davecc_rtld != NULL) {
    char error[sizeof(dl_error_buf)] = {0};
    int status = __davecc_rtld->close(handle, __davecc_finalize_range,
                                      error, sizeof(error));
    dl_clear();
    if (status != 0) dl_set(error);
    return status;
  }
  if (handle == NULL) {
    errno = EINVAL;
    dl_set("invalid argument");
    return -1;
  }
  memset(&info, 0, sizeof(info));
  r = syscall(DAVEOS_SYS_DLCLOSE, handle, &info);
  if (r < 0) {
    return dl_fail(r, "bad handle");
  }
  if (r == 1) {
    dl_run_fini(&info);
    r = syscall(DAVEOS_SYS_DLCLOSE, handle, 0);
    if (r < 0) {
      return dl_fail(r, "bad handle");
    }
  }
  return 0;
}

char* dlerror(void) {
  if (!dl_error_set) return NULL;
  dl_error_set = 0;
  return dl_error_buf;
}


/* Link-map names must outlive the syscall buffer: callers keep dli_fname
 * and dlpi_name after the lookup returns. */
struct DlName {
  char text[64];
  struct DlName* next;
};

static struct DlName* dl_names;

static const char* dl_intern_name(const char* name) {
  for (struct DlName* node = dl_names; node != NULL; node = node->next) {
    if (strcmp(node->text, name) == 0) {
      return node->text;
    }
  }
  struct DlName* node = malloc(sizeof(*node));
  if (node == NULL) {
    return name;
  }
  size_t i = 0;
  while (name[i] != '\0' && i + 1 < sizeof(node->text)) {
    node->text[i] = name[i];
    i++;
  }
  node->text[i] = '\0';
  node->next = dl_names;
  dl_names = node;
  return node->text;
}

static int dl_object_headers(const struct DaveOsDlPhdr* object,
                             const ElfW(Ehdr)** ehdr_out,
                             const ElfW(Phdr)** phdr_out) {
  const uintptr_t candidates[2] = {(uintptr_t)object->map_start,
                                   (uintptr_t)object->load_bias};
  for (int i = 0; i < 2; i++) {
    uintptr_t base = candidates[i];
    if (base == 0) {
      continue;
    }
    const ElfW(Ehdr)* ehdr = (const ElfW(Ehdr)*)base;
    if (ehdr->e_ident[0] != 0x7f || ehdr->e_ident[1] != 'E' ||
        ehdr->e_ident[2] != 'L' || ehdr->e_ident[3] != 'F') {
      continue;
    }
    *ehdr_out = ehdr;
    *phdr_out = (const ElfW(Phdr)*)(base + (uintptr_t)ehdr->e_phoff);
    return 0;
  }
  return -1;
}

int dl_iterate_phdr(int (*callback)(struct dl_phdr_info* info, size_t size,
                                    void* data),
                    void* data) {
  if (callback == NULL) {
    return 0;
  }
  if (__davecc_rtld != NULL) {
    return __davecc_rtld->iterate(callback, data);
  }
  for (int64_t index = 0;; index++) {
    struct DaveOsDlPhdr object;
    long rc = syscall(DAVEOS_SYS_DL_ITERATE, index, &object);
    if (rc < 0) {
      errno = (int)-rc;
      return -1;
    }
    if (rc == 0) {
      return 0;
    }
    const ElfW(Ehdr)* ehdr = NULL;
    const ElfW(Phdr)* phdr = NULL;
    if (dl_object_headers(&object, &ehdr, &phdr) != 0) {
      continue;
    }
    struct dl_phdr_info out;
    out.dlpi_addr = (ElfW(Addr))object.load_bias;
    out.dlpi_name = dl_intern_name(object.name);
    out.dlpi_phdr = phdr;
    out.dlpi_phnum = ehdr->e_phnum;
    int stop = callback(&out, sizeof(out), data);
    if (stop != 0) {
      return stop;
    }
  }
}

int dladdr(const void* address, Dl_info* info) {
  if (address == NULL || info == NULL) {
    return 0;
  }
  if (__davecc_rtld != NULL) {
    return __davecc_rtld->address(address, info);
  }
  uintptr_t addr = (uintptr_t)address;
  for (int64_t index = 0;; index++) {
    struct DaveOsDlPhdr object;
    long rc = syscall(DAVEOS_SYS_DL_ITERATE, index, &object);
    if (rc <= 0) {
      return 0;
    }
    if (addr < (uintptr_t)object.map_start ||
        addr >= (uintptr_t)object.map_end) {
      continue;
    }
    info->dli_fname = dl_intern_name(object.name);
    info->dli_fbase = (void*)(uintptr_t)(object.load_bias != 0
                                             ? object.load_bias
                                             : object.map_start);
    info->dli_sname = NULL;
    info->dli_saddr = NULL;
    return 1;
  }
}

int dladdr1(const void* address, Dl_info* info, void** extra, int flags) {
  (void)extra;
  (void)flags;
  return dladdr(address, info);
}

void* dlvsym(void* handle, const char* symbol, const char* version) {
  (void)version;
  return dl_lookup(handle, symbol, __builtin_return_address(0));
}

int dlinfo(void* handle, int request, void* info) {
  if (request != RTLD_DI_LINKMAP || info == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (__davecc_rtld != NULL) {
    struct link_map* map = __davecc_rtld->link_map(handle);
    if (map == NULL) {
      errno = EINVAL;
      dl_set("bad handle");
      return -1;
    }
    *(struct link_map**)info = map;
    return 0;
  }
  uintptr_t want = (uintptr_t)handle;
  for (int64_t index = 0;; index++) {
    struct DaveOsDlPhdr object;
    long rc = syscall(DAVEOS_SYS_DL_ITERATE, index, &object);
    if (rc <= 0) {
      errno = EINVAL;
      return -1;
    }
    uintptr_t bias = (uintptr_t)(object.load_bias != 0 ? object.load_bias
                                                       : object.map_start);
    if (want != 0 && want != bias && want != (uintptr_t)object.map_start) {
      continue;
    }
    struct link_map* map = malloc(sizeof(*map));
    if (map == NULL) {
      errno = ENOMEM;
      return -1;
    }
    map->l_addr = (ElfW(Addr))bias;
    map->l_name = (char*)dl_intern_name(object.name);
    map->l_ld = NULL;
    map->l_next = NULL;
    map->l_prev = NULL;
    *(struct link_map**)info = map;
    return 0;
  }
}
#endif
