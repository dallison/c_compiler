#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <syscall.h>
#include <unistd.h>
#include <time.h>
#include <utime.h>

#include "posix_fs.h"

enum {
  kFsStatus = 1,
  kFsCreateDirectory = 5,
  kFsRemove = 6,
  kFsCurrentPath = 8,
  kFsSetCurrentPath = 9,
  kFsSetPermissions = 13,
  kFsCanonical = 18,
  kFsDescriptorStatus = 19,
};

#if defined(__DAVECC_DAVEOS__)
/* Linux programs can install a seccomp policy that knows nothing about
 * SYS_FS_CANONICAL. Resolve each component using the Linux ABI, without
 * requiring an open descriptor or /proc in the caller's namespace. */
static long CanonicalPath(const char* path, char* out) {
  if (!path) return -EINVAL;
  if (!*path) return -ENOENT;
  if (strnlen(path, PATH_MAX) == PATH_MAX) return -ENAMETOOLONG;
  if (*path == '/') {
    strcpy(out, "/");
  } else {
    long result = syscall(SYS_getcwd, out, PATH_MAX);
    if (result < 0) return result;
    if (*out != '/') return -ENOENT;
  }
  size_t used = strlen(out);
  unsigned links = 0;
  /* Keep both the link target and the unconsumed suffix off small stacks. */
  char* target = malloc(2 * PATH_MAX);
  if (!target) return -ENOMEM;
  char* pending = target + PATH_MAX;
  long result = 0;
  while (*path) {
    if (*path == '/') {
      ++path;
      continue;
    }
    const char* start = path;
    while (*path && *path != '/') ++path;
    size_t length = (size_t)(path - start);
    if (length == 1 && *start == '.') continue;
    if (length == 2 && start[0] == '.' && start[1] == '.') {
      while (used > 1 && out[used - 1] != '/') --used;
      if (used > 1) --used;
      out[used] = '\0';
      continue;
    }
    size_t parent = used;
    if (used + (used > 1) + length >= PATH_MAX) {
      result = -ENAMETOOLONG;
      break;
    }
    if (used > 1) out[used++] = '/';
    memcpy(out + used, start, length);
    used += length;
    out[used] = '\0';
    long n = syscall(SYS_readlinkat, AT_FDCWD, out, target, PATH_MAX);
    if (n == -EINVAL) {
      /* Not a symlink. A slash, even before '..', requires a directory. */
      if (*path) {
        struct stat st;
        result = syscall(SYS_newfstatat, AT_FDCWD, out, &st, AT_SYMLINK_NOFOLLOW);
        if (result < 0) break;
        if (!S_ISDIR(st.st_mode)) {
          result = -ENOTDIR;
          break;
        }
      }
      continue;
    }
    if (n <= 0) {
      result = n ? n : -ENOENT;
      break;
    }
    if (++links > 40) {
      result = -ELOOP;
      break;
    }
    size_t rest = strlen(path);
    if ((size_t)n + rest >= PATH_MAX) {
      result = -ENAMETOOLONG;
      break;
    }
    /* Expand before interpreting any '..' in the suffix. */
    memmove(pending + n, path, rest + 1);
    memcpy(pending, target, n);
    path = pending;
    used = target[0] == '/' ? 1 : parent;
    out[used] = '\0';
  }
  free(target);
  return result;
}
#endif

static long FsCall(int operation, intptr_t first, intptr_t second,
                   intptr_t third) {
#if defined(__DAVECC_NATIVE_LINUX__)
  return (long)__davecc_linux_fs_service(operation, first, second, third);
#elif defined(__DAVECC_DAVEOS__)
  switch (operation) {
    case kFsCreateDirectory:
      return syscall(SYS_mkdirat, AT_FDCWD, first, (unsigned)second);
    case kFsRemove:
      return syscall(SYS_unlinkat, AT_FDCWD, first, 0);
    case kFsCurrentPath:
      return syscall(SYS_getcwd, first, second);
    case kFsSetCurrentPath:
      return syscall(SYS_chdir, first);
    case kFsSetPermissions:
      return syscall(SYS_fchmodat, AT_FDCWD, first, (unsigned)second,
                     (int)third ? 0 : 0x100);
    case kFsCanonical:
      return CanonicalPath((const char*)first, (char*)second);
    default:
      return -ENOSYS;
  }
#else
  switch (operation) {
    case kFsStatus:
      return syscall(SYS_FS_STATUS, first, second, third);
    case kFsCreateDirectory:
      return syscall(SYS_FS_CREATE_DIRECTORY, first, (unsigned)second);
    case kFsRemove:
      return syscall(SYS_FS_REMOVE, first);
    case kFsCurrentPath:
      return syscall(SYS_FS_CURRENT_PATH, first, second);
    case kFsSetCurrentPath:
      return syscall(SYS_FS_SET_CURRENT_PATH, first);
    case kFsSetPermissions:
      return syscall(SYS_FS_SET_PERMISSIONS, first, (unsigned)second,
                     (int)third);
    case kFsCanonical:
      return syscall(SYS_FS_CANONICAL, first, second, third);
    case kFsDescriptorStatus:
      return syscall(SYS_FS_DESCRIPTOR_STATUS, first, second);
    default:
      return -ENOSYS;
  }
#endif
}

static int Failed(long result) {
  if (result >= 0) return 0;
  errno = (int)-result;
  return 1;
}

#if !defined(__DAVECC_DAVEOS__)
static void CopyStatus(struct stat* output, const DaveWireStatus* input) {
  memset(output, 0, sizeof(*output));
  output->st_dev = input->device;
  output->st_ino = input->inode;
  output->st_mode = input->mode;
  output->st_nlink = (uint32_t)input->hard_link_count;
  output->st_uid = input->uid;
  output->st_gid = input->gid;
  output->st_rdev = input->rdev;
  output->st_size = (int64_t)input->size;
  output->st_blksize = 4096;
  output->st_blocks = (int64_t)((input->size + 511) / 512);
  output->st_atim.tv_sec = (time_t)(input->access_time_ns / 1000000000LL);
  output->st_atim.tv_nsec = (long)(input->access_time_ns % 1000000000LL);
  output->st_mtim.tv_sec = (time_t)(input->modification_time_ns / 1000000000LL);
  output->st_mtim.tv_nsec =
      (long)(input->modification_time_ns % 1000000000LL);
  output->st_ctim.tv_sec =
      (time_t)(input->status_change_time_ns / 1000000000LL);
  output->st_ctim.tv_nsec =
      (long)(input->status_change_time_ns % 1000000000LL);
}
#endif

static int Status(const char* path, struct stat* output, int follow) {
#if defined(__DAVECC_DAVEOS__)
  return fstatat(AT_FDCWD, path, output, follow ? 0 : AT_SYMLINK_NOFOLLOW);
#else
  if (path == NULL || output == NULL) {
    errno = EINVAL;
    return -1;
  }
  DaveWireStatus wire;
  long result = FsCall(kFsStatus, (intptr_t)path, follow, (intptr_t)&wire);
  if (Failed(result)) return -1;
  CopyStatus(output, &wire);
  return 0;
#endif
}

int stat(const char* path, struct stat* output) {
  return Status(path, output, 1);
}

int lstat(const char* path, struct stat* output) {
  return Status(path, output, 0);
}

int fstat(int fd, struct stat* output) {
  if (output == NULL) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_DAVEOS__)
  return Failed(syscall(SYS_fstat, fd, output)) ? -1 : 0;
#else
  DaveWireStatus wire;
  long result =
      FsCall(kFsDescriptorStatus, (intptr_t)fd, (intptr_t)&wire, 0);
  if (Failed(result)) return -1;
  CopyStatus(output, &wire);
  return 0;
#endif
}

int stat64(const char* path, struct stat64* output) {
  return stat(path, (struct stat*)output);
}

int lstat64(const char* path, struct stat64* output) {
  return lstat(path, (struct stat*)output);
}

int fstat64(int fd, struct stat64* output) {
  return fstat(fd, (struct stat*)output);
}

char* getcwd(char* buffer, size_t size) {
  if (buffer == NULL || size == 0) {
    errno = EINVAL;
    return NULL;
  }
  long result = FsCall(kFsCurrentPath, (intptr_t)buffer, (intptr_t)size, 0);
  return Failed(result) ? NULL : buffer;
}

int chdir(const char* path) {
  long result = FsCall(kFsSetCurrentPath, (intptr_t)path, 0, 0);
  return Failed(result) ? -1 : 0;
}

int access(const char* path, int mode) {
  if ((mode & ~(R_OK | W_OK | X_OK)) != 0) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_NATIVE_LINUX__)
  return (int)syscall(SYS_faccessat, -100, path, mode, 0, 0, 0);
#else
  struct stat value;
  if (stat(path, &value) != 0) return -1;
  if (mode == F_OK) return 0;
  uint32_t allowed =
      ((value.st_mode >> 6) | (value.st_mode >> 3) | value.st_mode) & 7;
  if ((mode & R_OK) && !(allowed & 4)) goto denied;
  if ((mode & W_OK) && !(allowed & 2)) goto denied;
  if ((mode & X_OK) && !(allowed & 1)) goto denied;
  return 0;
denied:
  errno = EACCES;
  return -1;
#endif
}

char* realpath(const char* restrict path, char* restrict resolved) {
  int allocated = 0;
  if (resolved == NULL) {
    resolved = malloc(PATH_MAX);
    if (resolved == NULL) return NULL;
    allocated = 1;
  }
  long result =
      FsCall(kFsCanonical, (intptr_t)path, (intptr_t)resolved, PATH_MAX);
  if (Failed(result)) {
    if (allocated) free(resolved);
    return NULL;
  }
  return resolved;
}

int remove(const char* path) {
  long result = FsCall(kFsRemove, (intptr_t)path, 0, 0);
  return Failed(result) ? -1 : 0;
}

int chmod(const char* path, mode_t mode) {
  /* POSIX chmod follows a final symlink. */
  long result =
      FsCall(kFsSetPermissions, (intptr_t)path, (intptr_t)mode, 1);
  return Failed(result) ? -1 : 0;
}

/* Non-standard but useful for chmod -h: operate on the symlink itself. */
int lchmod(const char* path, mode_t mode) {
  long result =
      FsCall(kFsSetPermissions, (intptr_t)path, (intptr_t)mode, 0);
  return Failed(result) ? -1 : 0;
}

int mkdir(const char* path, unsigned short mode) {
  long result = FsCall(kFsCreateDirectory, (intptr_t)path, mode, 0);
  return Failed(result) ? -1 : 0;
}

int mkfifo(const char* path, mode_t mode) {
#if defined(__DAVECC_DAVEOS__)
  /* S_IFIFO is 0010000. The kernel applies the process umask. */
  long result = syscall(SYS_mknodat, AT_FDCWD, path,
                        (unsigned)(mode | 0010000), 0);
  return Failed(result) ? -1 : 0;
#else
  (void)path;
  (void)mode;
  errno = ENOSYS;
  return -1;
#endif
}

int mknod(const char* path, mode_t mode, dev_t dev) {
#if defined(__DAVECC_DAVEOS__)
  /* |mode| carries the file type (S_IFIFO, S_IFCHR, or S_IFBLK). The kernel
   * applies the process umask to the permission bits. */
  long result = syscall(SYS_mknodat, AT_FDCWD, path, (unsigned)mode,
                        (unsigned long)dev);
  return Failed(result) ? -1 : 0;
#else
  (void)path;
  (void)mode;
  (void)dev;
  errno = ENOSYS;
  return -1;
#endif
}

int rmdir(const char* path) {
#if defined(__DAVECC_DAVEOS__)
  long result = syscall(SYS_unlinkat, AT_FDCWD, path, AT_REMOVEDIR);
  return Failed(result) ? -1 : 0;
#else
  struct stat status;
  if (stat(path, &status) != 0) return -1;
  if (!S_ISDIR(status.st_mode)) {
    errno = ENOTDIR;
    return -1;
  }
  return remove(path);
#endif
}

#if defined(__DAVECC_DAVEOS__)
int fstatat(int dirfd, const char* path, struct stat* output, int flags) {
  if (path == NULL || output == NULL) {
    errno = EINVAL;
    return -1;
  }
  if ((flags & ~(AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)) != 0) {
    errno = EINVAL;
    return -1;
  }
  long result = syscall(SYS_newfstatat, dirfd, path, output, flags);
  if (Failed(result)) return -1;
  return 0;
}

int fstatat64(int dirfd, const char* path, struct stat64* output, int flags) {
  return fstatat(dirfd, path, (struct stat*)output, flags);
}

int faccessat(int dirfd, const char* path, int mode, int flags) {
  long result = syscall(SYS_faccessat, dirfd, path, mode, flags);
  return Failed(result) ? -1 : 0;
}

int fchmod(int fd, mode_t mode) {
  long result = syscall(SYS_fchmod, fd, (unsigned)mode);
  return Failed(result) ? -1 : 0;
}

int fchmodat(int dirfd, const char* path, mode_t mode, int flags) {
  long result =
      syscall(SYS_fchmodat, dirfd, path, (unsigned)mode, flags);
  return Failed(result) ? -1 : 0;
}

int fchown(int fd, uid_t owner, gid_t group) {
  long result = syscall(SYS_fchown, fd, (long)owner, (long)group);
  return Failed(result) ? -1 : 0;
}

int fchownat(int dirfd, const char* path, uid_t owner, gid_t group, int flags) {
  long result =
      syscall(SYS_fchownat, dirfd, path, (long)owner, (long)group, flags);
  return Failed(result) ? -1 : 0;
}

int fchdir(int fd) {
  long result = syscall(SYS_fchdir, fd);
  return Failed(result) ? -1 : 0;
}

int chroot(const char* path) {
  long result = syscall(SYS_chroot, path);
  return Failed(result) ? -1 : 0;
}

int mkdirat(int dirfd, const char* path, mode_t mode) {
  long result = syscall(SYS_mkdirat, dirfd, path, (unsigned)mode);
  return Failed(result) ? -1 : 0;
}

int unlinkat(int dirfd, const char* path, int flags) {
  long result = syscall(SYS_unlinkat, dirfd, path, flags);
  return Failed(result) ? -1 : 0;
}

int renameat(int olddirfd, const char* oldpath, int newdirfd,
             const char* newpath) {
  long result = syscall(SYS_renameat, olddirfd, oldpath, newdirfd, newpath);
  return Failed(result) ? -1 : 0;
}

int symlinkat(const char* target, int dirfd, const char* linkpath) {
  long result = syscall(SYS_symlinkat, target, dirfd, linkpath);
  return Failed(result) ? -1 : 0;
}

ssize_t readlinkat(int dirfd, const char* path, char* buffer, size_t size) {
  long result = syscall(SYS_readlinkat, dirfd, path, buffer, size);
  if (result < 0) {
    errno = (int)-result;
    return -1;
  }
  return (ssize_t)result;
}

int linkat(int olddirfd, const char* target, int newdirfd, const char* linkpath,
           int flags) {
  long result =
      syscall(SYS_linkat, olddirfd, target, newdirfd, linkpath, flags);
  return Failed(result) ? -1 : 0;
}

int mkfifoat(int dirfd, const char* path, mode_t mode) {
  long result =
      syscall(SYS_mknodat, dirfd, path, (unsigned)(mode | 0010000), 0);
  return Failed(result) ? -1 : 0;
}

int mknodat(int dirfd, const char* path, mode_t mode, dev_t dev) {
  long result =
      syscall(SYS_mknodat, dirfd, path, (unsigned)mode, (unsigned long)dev);
  return Failed(result) ? -1 : 0;
}

int utimensat(int dirfd, const char* path, const struct timespec times[2],
              int flags) {
  long result = syscall(SYS_utimensat, dirfd, path, times, flags);
  return Failed(result) ? -1 : 0;
}

int futimens(int fd, const struct timespec times[2]) {
  return utimensat(fd, NULL, times, 0);
}

int utime(const char* path, const struct utimbuf* times) {
  struct timespec ts[2];
  if (times == NULL) {
    return utimensat(AT_FDCWD, path, NULL, 0);
  }
  ts[0].tv_sec = times->actime;
  ts[0].tv_nsec = 0;
  ts[1].tv_sec = times->modtime;
  ts[1].tv_nsec = 0;
  return utimensat(AT_FDCWD, path, ts, 0);
}

int utimes(const char* path, const struct timeval times[2]) {
  struct timespec ts[2];
  if (times == NULL) {
    return utimensat(AT_FDCWD, path, NULL, 0);
  }
  ts[0].tv_sec = times[0].tv_sec;
  ts[0].tv_nsec = times[0].tv_usec * 1000;
  ts[1].tv_sec = times[1].tv_sec;
  ts[1].tv_nsec = times[1].tv_usec * 1000;
  return utimensat(AT_FDCWD, path, ts, 0);
}
#endif

// Replaces the trailing XXXXXX of `template_name` until `create` makes a new
// file or directory there, returning create's result.
static int CreateTemporary(char* template_name,
                           int (*create)(const char* path)) {
  if (template_name == NULL) {
    errno = EINVAL;
    return -1;
  }
  size_t length = strlen(template_name);
  size_t start = length;
  while (start != 0 && template_name[start - 1] == 'X') --start;
  if (length - start < 6) {
    errno = EINVAL;
    return -1;
  }

  unsigned long value =
      (unsigned long)time(NULL) ^ (unsigned long)(uintptr_t)template_name;
  static const char alphabet[] =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  for (int attempt = 0; attempt != 100; ++attempt) {
    unsigned long current = value + (unsigned long)attempt * 1103515245UL;
    for (size_t index = start; index != length; ++index) {
      current = current * 1664525UL + 1013904223UL;
      template_name[index] = alphabet[current % (sizeof(alphabet) - 1)];
    }
    int result = create(template_name);
    if (result >= 0) return result;
    if (errno != EEXIST) return -1;
  }
  errno = EEXIST;
  return -1;
}

static int CreateTemporaryFile(const char* path) {
  return open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
}

static int CreateTemporaryDirectory(const char* path) {
  return mkdir(path, 0700);
}

int mkstemp(char* template_name) {
  return CreateTemporary(template_name, CreateTemporaryFile);
}

char* mkdtemp(char* template_name) {
  return CreateTemporary(template_name, CreateTemporaryDirectory) == 0
             ? template_name
             : NULL;
}
