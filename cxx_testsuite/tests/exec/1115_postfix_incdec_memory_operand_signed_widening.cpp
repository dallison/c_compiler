// RUN: -std=c++26
// EXPECT_EXIT: 0

// The value of `x++` / `x--` on an int held in memory is the old int value.
// Widening it -- as an array index or as a long result -- must sign-extend,
// so a negative old value addresses before the base, not ~16 GiB past it.

struct Slot {
  long a;
  long b;
};

struct Machine {
  Slot* stack;
  int sp;
};

[[gnu::noinline]] Slot* push_slot(Machine* m) { return &m->stack[m->sp++]; }
[[gnu::noinline]] Slot* pop_slot(Machine* m) { return &m->stack[m->sp--]; }
[[gnu::noinline]] long read_post(long* base, int* index) {
  return base[(*index)++];
}
[[gnu::noinline]] char* byte_post(char* base, int* index) {
  return &base[(*index)++];
}
[[gnu::noinline]] long widen_post(int* value) { return (*value)++; }
[[gnu::noinline]] long widen_post_dec(int* value) { return (*value)--; }
[[gnu::noinline]] unsigned long widen_post_unsigned(unsigned* value) {
  return (*value)++;
}

int main() {
  Slot slots[4] = {};
  Machine m{&slots[2], -1};
  if (push_slot(&m) != &slots[1] || m.sp != 0) {
    return 1;
  }
  m.sp = -2;
  if (pop_slot(&m) != &slots[0] || m.sp != -3) {
    return 2;
  }

  long longs[3] = {10, 20, 30};
  int index = -1;
  if (read_post(&longs[1], &index) != 10 || index != 0) {
    return 3;
  }

  char bytes[4] = {};
  index = -2;
  if (byte_post(&bytes[3], &index) != &bytes[1] || index != -1) {
    return 4;
  }

  int value = -5;
  if (widen_post(&value) != -5L || value != -4) {
    return 5;
  }
  value = -1;
  if (widen_post_dec(&value) != -1L || value != -2) {
    return 6;
  }

  unsigned big = 0xffffffffu;
  if (widen_post_unsigned(&big) != 0xffffffffUL || big != 0) {
    return 7;
  }
  return 0;
}
