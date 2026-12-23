//
//  memcpy.c
//  c_compiler
//
//  Created by David Allison on 4/30/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#include <stddef.h>
#include <stdint.h>

#if defined(__aarch64__)
/* The NEON implementation lives in aarch64 support/memcpy.s. */
#else
void *memcpy(void *dest, const void *src, size_t n) {
  unsigned char *d = dest;
  const unsigned char *s = src;
  const size_t align = sizeof(unsigned long);

  /* Word copies need both pointers aligned. HDMI scanout, COW breaks, and
   * page fills are page-aligned, so the wide path is the common case. */
  if (n >= align &&
      ((((uintptr_t)d) | ((uintptr_t)s)) & (align - 1u)) == 0) {
    unsigned long *dw = (unsigned long *)d;
    const unsigned long *sw = (const unsigned long *)s;
    while (n >= align) {
      *dw++ = *sw++;
      n -= align;
    }
    d = (unsigned char *)dw;
    s = (const unsigned char *)sw;
  }
  while (n-- > 0) {
    *d++ = *s++;
  }
  return dest;
}
#endif
