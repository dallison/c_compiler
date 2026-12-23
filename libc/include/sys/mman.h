//
//  mman.h
//  c_compiler
//
//  Created by David Allison on 2/15/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef mman_h
#define mman_h

#include <stddef.h>
#include <sys/types.h>

#ifndef __OFF_T
#define __OFF_T
#if defined(__DAVECC_NATIVE_DARWIN__)
typedef long long off_t;
#else
typedef long off_t;
#endif
#endif

#define PROT_READ       0x1             /* Page can be read.  */
#define PROT_WRITE      0x2             /* Page can be written.  */
#define PROT_EXEC       0x4             /* Page can be executed.  */
#define PROT_NONE       0x0             /* Page can not be accessed.  */
#define MAP_SHARED      0x01            /* Share changes.  */
#define MAP_PRIVATE     0x02            /* Changes are private.  */
#define MAP_FILE        0               /* Map a file.  Ignored; the fd selects the file.  */

#define MAP_FIXED       0x10            /* Interpret addr exactly.  */
#if !defined(__DAVECC_NATIVE_DARWIN__)
#define MAP_FIXED_NOREPLACE 0x100000    /* Fail with EEXIST on overlap.  */
#endif
#if defined(__DAVECC_NATIVE_DARWIN__)
#define MAP_ANONYMOUS   0x1000          /* Don't use a file.  */
#else
#define MAP_ANONYMOUS   0x20            /* Don't use a file.  */
#endif

#define MAP_ANON  MAP_ANONYMOUS

#if !defined(__DAVECC_NATIVE_DARWIN__)
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0x4000
#endif
#ifndef MAP_POPULATE
#define MAP_POPULATE 0x8000
#endif
#endif

#define MAP_FAILED ((void *)-1)

#define MREMAP_MAYMOVE  1
#define MREMAP_FIXED    2

#ifndef MS_ASYNC
#define MS_ASYNC 1
#endif
#ifndef MS_INVALIDATE
#define MS_INVALIDATE 2
#endif
#ifndef MS_SYNC
#define MS_SYNC 4
#endif

/* mlockall(2) flags (Linux). */
#ifndef MCL_CURRENT
#define MCL_CURRENT 1
#endif
#ifndef MCL_FUTURE
#define MCL_FUTURE 2
#endif
#ifndef MCL_ONFAULT
#define MCL_ONFAULT 4
#endif

#if !defined(__DAVECC_NATIVE_DARWIN__)
#ifndef POSIX_MADV_NORMAL
#define POSIX_MADV_NORMAL 0
#endif
#ifndef POSIX_MADV_RANDOM
#define POSIX_MADV_RANDOM 1
#endif
#ifndef POSIX_MADV_SEQUENTIAL
#define POSIX_MADV_SEQUENTIAL 2
#endif
#ifndef POSIX_MADV_WILLNEED
#define POSIX_MADV_WILLNEED 3
#endif
#ifndef POSIX_MADV_DONTNEED
#define POSIX_MADV_DONTNEED 4
#endif
#ifndef MADV_NORMAL
#define MADV_NORMAL POSIX_MADV_NORMAL
#endif
#ifndef MADV_RANDOM
#define MADV_RANDOM POSIX_MADV_RANDOM
#endif
#ifndef MADV_SEQUENTIAL
#define MADV_SEQUENTIAL POSIX_MADV_SEQUENTIAL
#endif
#ifndef MADV_WILLNEED
#define MADV_WILLNEED POSIX_MADV_WILLNEED
#endif
#ifndef MADV_DONTNEED
#define MADV_DONTNEED POSIX_MADV_DONTNEED
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

extern void*  mmap(void *, size_t, int, int, int, off_t);
extern void*  mmap64(void *, size_t, int, int, int, off_t);
extern int    munmap(void *, size_t);
extern int    msync(const void *, size_t, int);
extern int    mprotect(const void *, size_t, int);
extern void*  mremap(void *, size_t, size_t, unsigned long);

extern int    mlockall(int);
extern int    munlockall(void);
extern int    mlock(const void *, size_t);
extern int    munlock(const void *, size_t);
extern int    madvise(const void *, size_t, int);
extern int    posix_madvise(void *, size_t, int);

extern int    mlock(const void *addr, size_t len);
extern int    munlock(const void *addr, size_t len);

extern int    mincore(void*  start, size_t  length, unsigned char*  vec);

// Variadic like open(): Apple arm64 passes the mode on the stack.
extern int    shm_open(const char* name, int oflag, ...);
extern int    shm_unlink(const char* name);

#if defined(__DAVECC_DAVEOS__)
#define MFD_CLOEXEC 0x0001U
#define MFD_ALLOW_SEALING 0x0002U
#define MFD_HUGETLB 0x0004U
#define MFD_NOEXEC_SEAL 0x0008U
#define MFD_EXEC 0x0010U
int memfd_create(const char* name, unsigned int flags);
int memfd_secret(unsigned int flags);
#endif

#ifdef __cplusplus
}
#endif

#endif /* mman_h */
