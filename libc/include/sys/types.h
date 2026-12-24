//
//  types.h
//  libc
//
//  Minimal POSIX <sys/types.h>.  Typedefs match the ones already provided by
//  <unistd.h> and <stddef.h> so the two headers can be included in either order.
//

#ifndef sys_types_h
#define sys_types_h

#include <stddef.h>
#if !defined(__DAVECC_NATIVE_DARWIN__)
#include <sys/select.h>
#endif

#if defined(__DAVECC_NATIVE_DARWIN__)
// Native code calls libSystem, and SDK headers expect every BSD type from the
// SDK's <sys/types.h>.  DaveCC's other headers define the same types with
// matching definitions; these guards stop them repeating the typedefs.
#include_next <sys/types.h>
#define __pid_t
#define __uid_t
#define __gid_t
#define __OFF_T
#define __SSIZE_T
#define __mode_t
#else

#ifndef __pid_t
#define __pid_t
typedef int pid_t;
#endif

#ifndef __uid_t
#define __uid_t
typedef int uid_t;
#endif

#ifndef __gid_t
#define __gid_t
typedef int gid_t;
#endif

#ifndef __OFF_T
#define __OFF_T
typedef long off_t;
#endif

#ifndef __LOFF_T
#define __LOFF_T
typedef long long loff_t;
#endif

#ifndef __OFF64_T
#define __OFF64_T
typedef long off64_t;
#endif

#ifndef __SSIZE_T
#if defined(__LP64__)
typedef long ssize_t;
#else
typedef int ssize_t;
#endif
#define __SSIZE_T
#endif

#ifndef __mode_t
#define __mode_t
#if defined(__6502__)
typedef char mode_t;
#else
typedef int mode_t;
#endif
#endif

/* BSD names used by Linux networking code under _GNU_SOURCE. */
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef char* caddr_t;

/* Device number. Built-in nodes are major 0 and minor equal to the kernel
 * rdev (console 1, ramdisk 2, tty 3, null 4, kmsg 5, ptmx 6, pts from 256). */
typedef unsigned int dev_t;
typedef unsigned long long ino_t;
typedef long blkcnt_t;
typedef int blksize_t;
typedef ino_t ino64_t;
typedef blkcnt_t blkcnt64_t;
#define major(dev) ((unsigned int)((dev_t)(dev) >> 20))
#define minor(dev) ((unsigned int)((dev_t)(dev) & 0xfffffu))
#define makedev(maj, min) \
  (((dev_t)(maj) << 20) | ((dev_t)(min) & 0xfffffu))

#endif /* __DAVECC_NATIVE_DARWIN__ */

#endif /* sys_types_h */
