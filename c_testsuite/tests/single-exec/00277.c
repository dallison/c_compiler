#include <stdio.h>

static int first(int n, int a[n]) {
  if (sizeof(a) != sizeof(int*)) {
    return -1;
  }
  return a[0];
}

static void set_first(int n, unsigned char buf[n], unsigned char v) {
  buf[0] = v;
}

int main(void) {
  int x[3] = {42, 0, 0};
  unsigned char b[2] = {0, 0};
  if (first(3, x) != 42) {
    return 1;
  }
  set_first(2, b, 9);
  if (b[0] != 9) {
    return 1;
  }
  puts("ok");
  return 0;
}
