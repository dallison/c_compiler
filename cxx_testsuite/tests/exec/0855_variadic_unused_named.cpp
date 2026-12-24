// RUN: -std=c++14 -O3
// EXPECT_EXIT: 0
#include <stdarg.h>

// JNI-style dispatch: the class parameter is unused, but consumes x1.
static int call(int env, void* cls, int method, ...) {
  va_list ap;
  va_start(ap, method);
  int flag = va_arg(ap, int);
  int* obj = va_arg(ap, int*);
  va_end(ap);
  return env == 11 && method == 33 && flag == 1 && obj && *obj == 77;
}

static int mixed(double unused, int a, int b, int c, int d, int e, int f,
                 int g, int h, int i, int j, ...) {
  va_list ap;
  va_start(ap, j);
  double x = va_arg(ap, double);
  int y = va_arg(ap, int);
  va_end(ap);
  return i == 9 && j == 10 && x == 1.5 && y == 12;
}

int main() {
  int value = 77;
  if (!call(11, nullptr, 33, 1, &value)) return 1;
  if (!mixed(0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 1.5, 12)) return 2;
  return 0;
}
