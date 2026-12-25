//
//  stat.h
//  c_compiler
//
//  Created by David Allison on 2/15/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef stat_h
#define stat_h

#if defined(__DAVECC_NATIVE_DARWIN__)
// libSystem's stat/fstat fill in the SDK's struct stat layout.
#include_next <sys/stat.h>
#else

#include <stdint.h>
#include <sys/types.h>
#include <time.h>

/* LP64 aarch64 layout matches Linux/glibc so prebuilt binaries can share libc. */
struct stat {
    uint64_t  st_dev;
    uint64_t  st_ino;
    uint32_t  st_mode;
    uint32_t  st_nlink;
    uint32_t  st_uid;
    uint32_t  st_gid;
    uint64_t  st_rdev;
    uint64_t  __pad1;
    int64_t   st_size;
    int32_t   st_blksize;
    int32_t   __pad2;
    int64_t   st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
    int32_t   __glibc_reserved[2];
};

struct stat64 {
    uint64_t  st_dev;
    uint64_t  st_ino;
    uint32_t  st_mode;
    uint32_t  st_nlink;
    uint32_t  st_uid;
    uint32_t  st_gid;
    uint64_t  st_rdev;
    uint64_t  __pad1;
    int64_t   st_size;
    int32_t   st_blksize;
    int32_t   __pad2;
    int64_t   st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
    int32_t   __glibc_reserved[2];
};

#define st_atime st_atim.tv_sec
#define st_atime_nsec st_atim.tv_nsec
#define st_mtime st_mtim.tv_sec
#define st_mtime_nsec st_mtim.tv_nsec
#define st_ctime st_ctim.tv_sec
#define st_ctime_nsec st_ctim.tv_nsec

#define S_IFMT  00170000
#define S_IFSOCK 0140000
#define S_IFLNK  0120000
#define S_IFREG  0100000
#define S_IFBLK  0060000
#define S_IFDIR  0040000
#define S_IFCHR  0020000
#define S_IFIFO  0010000
#define S_ISUID  0004000
#define S_ISGID  0002000
#define S_ISVTX  0001000

#define S_ISLNK(m)      (((m) & S_IFMT) == S_IFLNK)
#define S_ISREG(m)      (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m)      (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m)      (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)      (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m)     (((m) & S_IFMT) == S_IFIFO)
#define S_ISSOCK(m)     (((m) & S_IFMT) == S_IFSOCK)

#define S_IRWXU 00700
#define S_IRUSR 00400
#define S_IWUSR 00200
#define S_IXUSR 00100
#define S_IREAD S_IRUSR
#define S_IWRITE S_IWUSR
#define S_IEXEC S_IXUSR

#define S_IRWXG 00070
#define S_IRGRP 00040
#define S_IWGRP 00020
#define S_IXGRP 00010

#define S_IRWXO 00007
#define S_IROTH 00004
#define S_IWOTH 00002
#define S_IXOTH 00001

#ifdef __cplusplus
extern "C" {
#endif

extern int stat(const char* path, struct stat* buf);
extern int fstat(int fd, struct stat* buf);
extern int lstat(const char* path, struct stat* buf);
extern int fstatat(int dirfd, const char* path, struct stat* buf, int flags);
extern int stat64(const char* path, struct stat64* buf);
extern int fstat64(int fd, struct stat64* buf);
extern int lstat64(const char* path, struct stat64* buf);
extern int fstatat64(int dirfd, const char* path, struct stat64* buf, int flags);
#if defined(__DAVECC_DAVEOS__)
struct statx_timestamp {
  int64_t tv_sec;
  uint32_t tv_nsec;
  int32_t __reserved;
};
struct statx {
  uint32_t stx_mask;
  uint32_t stx_blksize;
  uint64_t stx_attributes;
  uint32_t stx_nlink;
  uint32_t stx_uid;
  uint32_t stx_gid;
  uint16_t stx_mode;
  uint16_t __spare0;
  uint64_t stx_ino;
  uint64_t stx_size;
  uint64_t stx_blocks;
  uint64_t stx_attributes_mask;
  struct statx_timestamp stx_atime;
  struct statx_timestamp stx_btime;
  struct statx_timestamp stx_ctime;
  struct statx_timestamp stx_mtime;
  uint32_t stx_rdev_major;
  uint32_t stx_rdev_minor;
  uint32_t stx_dev_major;
  uint32_t stx_dev_minor;
  uint64_t stx_mnt_id;
  uint32_t stx_dio_mem_align;
  uint32_t stx_dio_offset_align;
  uint64_t __spare3[12];
};
#define STATX_TYPE 0x0001u
#define STATX_MODE 0x0002u
#define STATX_NLINK 0x0004u
#define STATX_UID 0x0008u
#define STATX_GID 0x0010u
#define STATX_ATIME 0x0020u
#define STATX_MTIME 0x0040u
#define STATX_CTIME 0x0080u
#define STATX_INO 0x0100u
#define STATX_SIZE 0x0200u
#define STATX_BLOCKS 0x0400u
#define STATX_BASIC_STATS 0x07ffu
#define STATX_BTIME 0x0800u
#define STATX_ALL 0x0fffu
extern int statx(int dirfd, const char* path, int flags, unsigned int mask,
                 struct statx* buf);
#endif
extern int chmod(const char* path, mode_t mode);
extern int lchmod(const char* path, mode_t mode);
extern int fchmod(int fd, mode_t mode);
extern int fchmodat(int dirfd, const char* path, mode_t mode, int flags);
extern mode_t umask(mode_t mask);
extern int mkdir(const char* path, unsigned short mode);
extern int mkdirat(int dirfd, const char* path, mode_t mode);
extern int mkfifo(const char* path, mode_t mode);
extern int mkfifoat(int dirfd, const char* path, mode_t mode);
extern int mknod(const char* path, mode_t mode, dev_t dev);
extern int mknodat(int dirfd, const char* path, mode_t mode, dev_t dev);
struct timespec;
extern int utimensat(int dirfd, const char* path, const struct timespec times[2],
                     int flags);
extern int futimens(int fd, const struct timespec times[2]);

#ifndef UTIME_NOW
#define UTIME_NOW ((1L << 30) - 1L)
#define UTIME_OMIT ((1L << 30) - 2L)
#endif

#ifdef __cplusplus
}
#endif

#endif  // __DAVECC_NATIVE_DARWIN__

#endif /* stat_h */
