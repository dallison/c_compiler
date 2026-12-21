#include <stdio.h>
#include <string.h>

int main(void) {
  char src[8] = "abcdefg";
  char dst[8];
  __builtin_memset(dst, 0, sizeof(dst));
  __builtin_memcpy(dst, src, 8);
  if (memcmp(dst, src, 8) != 0) return 1;
  __builtin_memmove(dst + 1, dst, 6);
  if (dst[0] != 'a' || dst[1] != 'a' || dst[6] != 'f') return 2;
  puts("ok");
  return 0;
}
