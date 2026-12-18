// A by-value argument whose size is not a single add/sub immediate (bigger
// than 4095, and not a multiple of 4096) used to adjust SP with
// `add xzr, xzr, xN`.  The copy of the argument then landed on the
// callee-saved registers, so a pointer the caller kept across the call came
// back as the first bytes of the struct.

struct Big {
  unsigned char bytes[5000];
};

static int consume(Big b) {
  return (int)b.bytes[0] + (int)b.bytes[4999];
}

int main(void) {
  int local = 7;
  int* keep = &local;
  Big b;
  b.bytes[0] = 1;
  b.bytes[4999] = 2;
  if (consume(b) != 3) {
    return 1;
  }
  if (keep != &local || *keep != 7) {
    return 2;
  }
  return 0;
}
