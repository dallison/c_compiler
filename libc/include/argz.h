#ifndef davecc_argz_h
#define davecc_argz_h

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __error_t_defined
typedef int error_t;
#define __error_t_defined
#endif

error_t argz_create_sep(const char* string, int sep, char** argz,
                        size_t* argz_len);
error_t argz_create(char* const argv[], char** argz, size_t* argz_len);
size_t argz_count(const char* argz, size_t argz_len);
void argz_stringify(char* argz, size_t len, int sep);
char* argz_next(const char* argz, size_t argz_len, const char* entry);

#ifdef __cplusplus
}
#endif

#endif
