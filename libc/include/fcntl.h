//
//  fcntl.h
//  c_compiler
//
//  Created by David Allison on 1/18/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef fcntl_h
#define fcntl_h

#include <sys/types.h>


#ifndef __SIZE_T
#if defined(__LP64__)
typedef unsigned long size_t;
#else
typedef unsigned int size_t;
#endif
#define __SIZE_T
#endif

#ifndef __SSIZE_T
#if defined(__LP64__)
typedef long ssize_t;
#else
typedef int ssize_t;
#endif
#define __SSIZE_T
#endif

#ifndef __FPOS_T
typedef long fpos_t;
#define __FPOS_T
#endif

#define O_ACCMODE 00000003
#define O_RDONLY 00000000
#define O_WRONLY 00000001
#define O_RDWR 00000002
#if defined(__DAVECC_NATIVE_DARWIN__)
/* Values match Darwin's <sys/fcntl.h>; native code calls libSystem. */
#define O_NONBLOCK 0x00000004
#define O_APPEND 0x00000008
#define O_SHLOCK 0x00000010
#define O_EXLOCK 0x00000020
#define O_ASYNC 0x00000040
#define FASYNC O_ASYNC
#define O_SYNC 0x00000080
#define O_FSYNC O_SYNC
#define O_NOFOLLOW 0x00000100
#define O_CREAT 0x00000200
#define O_TRUNC 0x00000400
#define O_EXCL 0x00000800
#define O_NOCTTY 0x00020000
#define O_DIRECTORY 0x00100000
#define O_SYMLINK 0x00200000
#define O_DSYNC 0x00400000
#define O_CLOEXEC 0x01000000
#define O_NDELAY O_NONBLOCK

#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_GETOWN 5
#define F_SETOWN 6
#define F_GETLK 7
#define F_SETLK 8
#define F_SETLKW 9
#define F_GETPATH 50
#define F_FULLFSYNC 51
#define F_DUPFD_CLOEXEC 67

#define FD_CLOEXEC 1

#define F_RDLCK 1
#define F_UNLCK 2
#define F_WRLCK 3

#define AT_FDCWD -2
#define AT_EACCESS 0x0010
#define AT_SYMLINK_NOFOLLOW 0x0020
#define AT_SYMLINK_FOLLOW 0x0040
#define AT_REMOVEDIR 0x0080
#else
#ifndef AT_FDCWD
#define AT_FDCWD (-100)
#endif
#ifndef AT_SYMLINK_NOFOLLOW
#define AT_SYMLINK_NOFOLLOW 0x100
#endif
#ifndef AT_REMOVEDIR
#define AT_REMOVEDIR 0x200
#endif
#ifndef AT_EACCESS
#define AT_EACCESS 0x200
#endif
#ifndef AT_SYMLINK_FOLLOW
#define AT_SYMLINK_FOLLOW 0x400
#endif
#ifndef O_CREAT
#define O_CREAT 00000100
#endif
#ifndef O_EXCL
#define O_EXCL 00000200
#endif
#ifndef O_NOCTTY
#define O_NOCTTY 00000400
#endif
#ifndef O_TRUNC
#define O_TRUNC 00001000
#endif
#ifndef O_APPEND
#define O_APPEND 00002000
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 00004000
#endif
#ifndef O_DSYNC
#define O_DSYNC 00010000
#endif
#ifndef O_SYNC
#define O_SYNC 04010000
#endif
#ifndef O_RSYNC
#define O_RSYNC O_SYNC
#endif
#ifndef FASYNC
#define FASYNC 00020000
#endif
#ifndef O_ASYNC
#define O_ASYNC FASYNC
#endif
#ifndef O_DIRECT
#if defined(__aarch64__)
#define O_DIRECT 0200000
#else
#define O_DIRECT 00040000
#endif
#endif
#ifndef O_LARGEFILE
#if defined(__aarch64__)
#define O_LARGEFILE 0
#else
#define O_LARGEFILE 00100000
#endif
#endif
#ifndef O_DIRECTORY
#if defined(__aarch64__)
#define O_DIRECTORY 040000
#else
#define O_DIRECTORY 00200000
#endif
#endif
#ifndef O_NOFOLLOW
#if defined(__aarch64__)
#define O_NOFOLLOW 0100000
#else
#define O_NOFOLLOW 00400000
#endif
#endif
#ifndef O_NOATIME
#define O_NOATIME 01000000
#endif
#ifndef O_NDELAY
#define O_NDELAY O_NONBLOCK
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 02000000
#endif
#ifndef O_PATH
#define O_PATH 010000000
#endif

#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_SETPIPE_SZ 1031
#ifndef F_DUPFD_CLOEXEC
#define F_DUPFD_CLOEXEC 1030
#endif
#define F_GETPIPE_SZ 1032
#ifndef F_ADD_SEALS
#define F_ADD_SEALS 1033
#define F_GET_SEALS 1034
#define F_SEAL_SEAL 0x0001
#define F_SEAL_SHRINK 0x0002
#define F_SEAL_GROW 0x0004
#define F_SEAL_WRITE 0x0008
#define F_SEAL_FUTURE_WRITE 0x0010
#define F_SEAL_EXEC 0x0020
#endif
#ifndef AT_EMPTY_PATH
#define AT_EMPTY_PATH 0x1000
#endif
#ifndef F_GETLK
#define F_GETLK 5
#define F_SETLK 6
#define F_SETLKW 7
#endif
#ifndef F_SETOWN
#define F_SETOWN 8
#define F_GETOWN 9
#endif
#ifndef F_SETSIG
#define F_SETSIG 10
#define F_GETSIG 11
#endif
#ifndef F_OFD_GETLK
#define F_OFD_GETLK 36
#define F_OFD_SETLK 37
#define F_OFD_SETLKW 38
#endif

#define FD_CLOEXEC 1

#ifndef F_RDLCK
#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2
#endif

#ifndef F_EXLCK
#define F_EXLCK 4
#define F_SHLCK 8
#endif

#ifndef F_INPROGRESS
#define F_INPROGRESS 16
#endif
#ifndef F_GETLK64
#define F_GETLK64 F_GETLK
#define F_SETLK64 F_SETLK
#define F_SETLKW64 F_SETLKW
#endif
#endif /* __DAVECC_NATIVE_DARWIN__ */

#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8

#define LOCK_MAND 32
#define LOCK_READ 64
#define LOCK_WRITE 128
#define LOCK_RW 192  

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#include <unistd.h>

#ifndef __DAVECC_NATIVE_DARWIN__
struct flock {
  short l_type;
  short l_whence;
  off_t l_start;
  off_t l_len;
  pid_t l_pid;
};

struct flock64 {
  short l_type;
  short l_whence;
  off64_t l_start;
  off64_t l_len;
  pid_t l_pid;
};
#endif

#ifdef __cplusplus
extern "C" {
#endif
#ifndef POSIX_FADV_NORMAL
#define POSIX_FADV_NORMAL 0
#define POSIX_FADV_RANDOM 1
#define POSIX_FADV_SEQUENTIAL 2
#define POSIX_FADV_WILLNEED 3
#define POSIX_FADV_DONTNEED 4
#define POSIX_FADV_NOREUSE 5
#endif

int open(const char* filename, int mode, ...);
int openat(int dirfd, const char* filename, int mode, ...);
int open64(const char* filename, int mode, ...);
int openat64(int dirfd, const char* filename, int mode, ...);
int creat64(const char* filename, unsigned short mode);
int close(int fd);
int fcntl(int fd, int cmd, ...);
int fcntl64(int fd, int cmd, ...);
int posix_fadvise(int fd, off_t offset, off_t len, int advice);
int posix_fadvise64(int fd, off_t offset, off_t len, int advice);
int posix_fallocate(int fd, off_t offset, off_t len);
#if defined(__DAVECC_DAVEOS__)
int fallocate(int fd, int mode, off_t offset, off_t len);
#endif
#if defined(__DAVECC_DAVEOS__)
int posix_fallocate64(int fd, long offset, long len);
#endif

#ifdef __cplusplus
}
#endif

#endif /* fcntl_h */
