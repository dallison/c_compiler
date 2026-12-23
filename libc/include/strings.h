//
//  strings.h
//  c_compiler
//
//  Created by David Allison on 2/14/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

// Non-standard string functions provided by most OSes.

#ifndef __davecc_strings_h__
#define __davecc_strings_h__

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Parentheses keep a function-like macro from rewriting the declaration. */
int (bcmp)(const void *, const void *, size_t);
void (bcopy)(const void *, void *, size_t);
void (bzero)(void *, size_t);
void (explicit_bzero)(void *, size_t);
int (ffs)(int);
int (ffsl)(long);
int (ffsll)(long long);
char *(index)(const char *, int);
char *(rindex)(const char *, int);
int strcasecmp(const char *, const char *);
int strncasecmp(const char *, const char *, size_t);
char *strcasestr(const char *, const char *);

#ifdef __cplusplus
}
#endif
#endif /* __davecc_strings_h__ */
