/*
 * Dynamic loading for DaveOS.  These live in libdl.so.
 */

#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <syscall.h>
#include <link.h>

#if defined(__DAVECC_DAVEOS__)
#include <davecc_daveos_syscalls.h>

static char dl_error_buf[64];
static int dl_error_set;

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

/* DAVEOS_ENOENT is 1, so a NotFound result arrives as -1. Other failures
 * are a negated errno (EIO is -11). */
static int dl_guest_errno(long result) {
  if (result == -1) return ENOENT;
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

void* dlsym(void* handle, const char* symbol) {
  long addr;
  dl_clear();
  if (symbol == NULL) {
    errno = EINVAL;
    dl_set("invalid argument");
    return NULL;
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

int dlclose(void* handle) {
  struct daveos_dlclose_info info;
  long r;
  dl_clear();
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


int dl_iterate_phdr(int (*callback)(struct dl_phdr_info* info, size_t size,
                                    void* data),
                    void* data) {
  (void)callback;
  (void)data;
  return 0;
}
#endif
