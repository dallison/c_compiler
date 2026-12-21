#include <stdio.h>

static int classify(int x) {
  switch (x) {
    case 1:
      x += 10;
      __attribute__((__fallthrough__));
    case 2:
      return x + 1;
    default:
      return 0;
  }
}

int main(void) {
  if (classify(1) != 12) return 1;
  if (classify(2) != 3) return 2;
  puts("ok");
  return 0;
}
