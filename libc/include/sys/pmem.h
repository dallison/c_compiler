#ifndef _SYS_PMEM_H
#define _SYS_PMEM_H

/*
 * Physically contiguous pinned buffers for DMA (DaveOS).
 * Allocate with pmem_create, map with mmap(MAP_SHARED), query phys with
 * pmem_info, and sync caches with pmem_sync before/after device access.
 * Close the fd (and munmap) to free.
 */

#include <stddef.h>
#include <stdint.h>
#include <davecc_daveos_syscalls.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PMEM_CLOEXEC
#define PMEM_CLOEXEC DAVEOS_PMEM_CLOEXEC
#endif
#ifndef PMEM_SYNC_CLEAN
#define PMEM_SYNC_CLEAN DAVEOS_PMEM_SYNC_CLEAN
#endif
#ifndef PMEM_SYNC_INVAL
#define PMEM_SYNC_INVAL DAVEOS_PMEM_SYNC_INVAL
#endif
#ifndef PMEM_SYNC_FLUSH
#define PMEM_SYNC_FLUSH DAVEOS_PMEM_SYNC_FLUSH
#endif

typedef struct DaveOsPmemInfo pmem_info_t;

int pmem_create(size_t size, unsigned flags);
int pmem_info(int fd, pmem_info_t* info);
int pmem_sync(int fd, int op, size_t offset, size_t length);

#ifdef __cplusplus
}
#endif

#endif /* _SYS_PMEM_H */
