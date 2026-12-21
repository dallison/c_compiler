#include <stdio.h>

extern int add1(int x);
inline int add1(int x) {
  return x + 1;
}

int main(void) {
  if (add1(41) != 42) return 1;
  puts("ok");
  return 0;
}
