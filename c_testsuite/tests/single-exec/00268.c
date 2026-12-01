#include <stdio.h>

// Adding a negative int to a char pointer must sign-extend the index, whether
// it comes from a variable, a parameter or a call's return value.

static int Neg(int x) { return -x; }

static char *Offset(char *p, int i) { return p + i; }

static const char *Back(const char *p, int n) { return p + Neg(n); }

struct Resolver {
  unsigned offset;
};

static int ResolverOffset(const struct Resolver *r) { return (int)r->offset; }

int main(void) {
  char buf[64];
  char *end = buf + 48;
  int i = -32;
  struct Resolver r = {(unsigned)-16};
  if (end + i != buf + 16) return 1;
  if (Offset(end, -8) != buf + 40) return 2;
  if (Back(end, 40) != buf + 8) return 3;
  if (end + ResolverOffset(&r) != buf + 32) return 4;
  if (&end[Neg(48)] != buf) return 5;
  puts("ok");
  return 0;
}
