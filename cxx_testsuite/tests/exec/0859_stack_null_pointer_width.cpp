// RUN: -std=c++14 -O3
// EXPECT_EXIT: 0

// The ninth and tenth arguments reuse their previous stack slots. A 32-bit
// store of a null pointer leaves the high bits of the first call behind.
__attribute__((noinline)) unsigned long read_args(
    int, int, int, int, int, int, int, int, void* p, void* q) {
  return reinterpret_cast<unsigned long>(p) | reinterpret_cast<unsigned long>(q);
}

int main() {
  void* high = reinterpret_cast<void*>(1UL << 40);
  if (!read_args(0, 0, 0, 0, 0, 0, 0, 0, high, high)) return 1;
  if (read_args(0, 0, 0, 0, 0, 0, 0, 0, nullptr, nullptr)) return 2;
  return 0;
}
