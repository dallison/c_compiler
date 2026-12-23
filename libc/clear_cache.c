#include <stddef.h>
#include <stdint.h>

void __clear_cache(void* begin, void* end) {
#if defined(__aarch64__)
  uintptr_t start = (uintptr_t)begin;
  uintptr_t stop = (uintptr_t)end;
  if (start >= stop) {
    return;
  }
  const uintptr_t line = 64;
  start &= ~(line - 1);
  for (uintptr_t p = start; p < stop; p += line) {
    __asm__ volatile("dc cvau, %0" : : "r"(p) : "memory");
  }
  __asm__ volatile("dsb ish" : : : "memory");
  for (uintptr_t p = start; p < stop; p += line) {
    __asm__ volatile("ic ivau, %0" : : "r"(p) : "memory");
  }
  __asm__ volatile("dsb ish" : : : "memory");
  __asm__ volatile("isb" : : : "memory");
#else
  (void)begin;
  (void)end;
#endif
}
