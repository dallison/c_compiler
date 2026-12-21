#include <stdio.h>

int main(void) {
#if defined(__aarch64__)
  if (__ARM_64BIT_STATE != 1) {
    return 1;
  }
#endif
#if defined(__arm__)
  if (__ARM_32BIT_STATE != 1) {
    return 1;
  }
#endif
  puts("ok");
  return 0;
}
