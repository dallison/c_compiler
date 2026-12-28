#ifndef mbstate_priv_h
#define mbstate_priv_h

#include <wchar.h>

/* glibc aarch64 mbstate_t is 8 bytes. Partial UTF-8 lives in __wchb with
 * __count in 1..3. Negative __count is a pending char16/char8 fragment. */
static inline void mbstate_reset(mbstate_t* state) {
  state->__count = 0;
  state->__value.__wch = 0;
}

static inline int mbstate_idle(const mbstate_t* state) {
  return state->__count == 0 && state->__value.__wch == 0;
}

static inline int mbstate_utf8_expected(unsigned char first) {
  if (first >= 0xc2 && first <= 0xdf) return 2;
  if (first >= 0xe0 && first <= 0xef) return 3;
  if (first >= 0xf0 && first <= 0xf4) return 4;
  return 0;
}

#endif
