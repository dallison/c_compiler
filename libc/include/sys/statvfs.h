#ifndef davecc_sys_statvfs_h
#define davecc_sys_statvfs_h

#include <sys/types.h>

#ifndef __FSBLKCNT_T
#define __FSBLKCNT_T
typedef unsigned long fsblkcnt_t;
typedef unsigned long fsfilcnt_t;
#endif

#ifndef __FSBLKCNT64_T
#define __FSBLKCNT64_T
typedef unsigned long fsblkcnt64_t;
typedef unsigned long fsfilcnt64_t;
#endif

#define ST_RDONLY 1
#define ST_NOSUID 2

/* Layout matches Linux aarch64 glibc so native code can share the struct. */
struct statvfs {
  unsigned long f_bsize;
  unsigned long f_frsize;
  fsblkcnt_t f_blocks;
  fsblkcnt_t f_bfree;
  fsblkcnt_t f_bavail;
  fsfilcnt_t f_files;
  fsfilcnt_t f_ffree;
  fsfilcnt_t f_favail;
  unsigned long f_fsid;
  unsigned long f_flag;
  unsigned long f_namemax;
  int __f_spare[6];
};

struct statvfs64 {
  unsigned long f_bsize;
  unsigned long f_frsize;
  fsblkcnt64_t f_blocks;
  fsblkcnt64_t f_bfree;
  fsblkcnt64_t f_bavail;
  fsfilcnt64_t f_files;
  fsfilcnt64_t f_ffree;
  fsfilcnt64_t f_favail;
  unsigned long f_fsid;
  unsigned long f_flag;
  unsigned long f_namemax;
  int __f_spare[6];
};

#ifdef __cplusplus
extern "C" {
#endif

int statvfs(const char* path, struct statvfs* buf);
int fstatvfs(int fd, struct statvfs* buf);
int statvfs64(const char* path, struct statvfs64* buf);
int fstatvfs64(int fd, struct statvfs64* buf);

#ifdef __cplusplus
}
#endif

#endif
