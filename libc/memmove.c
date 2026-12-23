//
//  memmove.c
//  c_compiler
//
//  Created by David Allison on 1/4/19.
//  Copyright © 2019 David Allison. All rights reserved.
//

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__aarch64__)
/* The NEON implementation lives in aarch64 support/memmove.s. */
#else
void* memmove(void* dest, const void* src, size_t n) {
  unsigned char* p = dest;
  const unsigned char* s = src;
  uintptr_t destination_address;
  uintptr_t source_address;
  if (n == 0 || dest == src) {
    return dest;
  }
  destination_address = (uintptr_t)dest;
  source_address = (uintptr_t)src;
  if (destination_address > source_address &&
      destination_address - source_address < n) {
    const size_t align = sizeof(unsigned long);
    p += n;
    s += n;
    while (n > 0 && ((((uintptr_t)p) | ((uintptr_t)s)) & (align - 1u)) != 0) {
      *--p = *--s;
      n--;
    }
    if (n >= align &&
        ((((uintptr_t)p) | ((uintptr_t)s)) & (align - 1u)) == 0) {
      unsigned long* dw = (unsigned long*)p;
      const unsigned long* sw = (const unsigned long*)s;
      while (n >= align) {
        *--dw = *--sw;
        n -= align;
      }
      p = (unsigned char*)dw;
      s = (const unsigned char*)sw;
    }
    while (n != 0) {
      --n;
      *--p = *--s;
    }
  } else {
    memcpy(dest, src, n);
  }
  return dest;
}
#endif
