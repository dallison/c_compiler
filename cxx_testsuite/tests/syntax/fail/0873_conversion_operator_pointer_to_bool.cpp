// RUN: -std=c++26
// EXPECT: cannot convert from 'ExplicitPointer' to 'bool'
// EXPECT: cannot convert from 'TwoPointers' to 'bool'
// EXPECT: cannot convert from 'Pointer' to 'int'

struct ExplicitPointer {
  explicit operator int*() const;
};

struct TwoPointers {
  operator int*() const;
  operator char*() const;
};

struct Pointer {
  operator int*() const;
};

int test(ExplicitPointer x, TwoPointers y, Pointer z) {
  if (x) return 1;
  if (!y) return 2;
  return z;
}
