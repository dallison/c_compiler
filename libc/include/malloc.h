#ifndef malloc_h
#define malloc_h

/* glibc compatibility: allocation lives in <stdlib.h>.  mallinfo /
 * malloc_info / malloc_usable_size are declared only when implemented. */
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

void *memalign(size_t alignment, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* malloc_h */
