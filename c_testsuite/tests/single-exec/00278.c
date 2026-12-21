#include <stdio.h>

struct Inner {
  unsigned expect;
  unsigned flag;
};

struct Outer {
  struct Inner* inner;
  unsigned avail;
};

__attribute__((noinline)) static int handle(struct Outer* o) {
  o->inner->expect = 0;
  o->inner->flag = 1;
  return 1;
}

__attribute__((noinline)) static int finish(struct Outer* o) {
  struct Inner* s = o->inner;
  if (s->expect != o->avail) {
    return -1;
  }
  if (!handle(o)) {
    return -1;
  }
  if (s->expect > 0) {
    return 3;
  }
  if (s->flag == 0) {
    return 3;
  }
  return 4;
}

int main(void) {
  struct Inner inner = {9, 0};
  struct Outer outer = {&inner, 9};
  if (finish(&outer) != 4) {
    return 1;
  }
  puts("ok");
  return 0;
}
