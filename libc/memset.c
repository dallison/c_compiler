//
//  memset.c
//  c_compiler
//
//  Created by David Allison on 4/30/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#include <stddef.h>
#include <stdint.h>

#if defined(__aarch64__)
/* The NEON implementation lives in aarch64 support/memset.s. */
#else
void *memset(void *s, int c, size_t n) {
  unsigned char *p = s;
  const unsigned char byte = (unsigned char)c;
  const size_t align = sizeof(unsigned long);

  while (n > 0 && (((uintptr_t)p) & (align - 1u)) != 0) {
    *p++ = byte;
    n--;
  }
  if (n >= align) {
    unsigned long word = byte;
    for (size_t i = 1; i < align; i++) {
      word |= (unsigned long)byte << (i * 8u);
    }
    unsigned long *wp = (unsigned long *)p;
    while (n >= align) {
      *wp++ = word;
      n -= align;
    }
    p = (unsigned char *)wp;
  }
  while (n-- > 0) {
    *p++ = byte;
  }
  return s;
}
#endif
