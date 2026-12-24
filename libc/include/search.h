#ifndef davecc_search_h
#define davecc_search_h

#include <stddef.h>

typedef enum { preorder, postorder, endorder, leaf } VISIT;

#ifdef __cplusplus
extern "C" {
#endif

void* tsearch(const void* key, void** rootp,
              int (*compar)(const void*, const void*));
void* tfind(const void* key, void* const* rootp,
            int (*compar)(const void*, const void*));
void* tdelete(const void* key, void** rootp,
              int (*compar)(const void*, const void*));
void twalk(const void* root, void (*action)(const void*, VISIT, int));
void tdestroy(void* root, void (*free_node)(void*));

#ifdef __cplusplus
}
#endif

#endif
