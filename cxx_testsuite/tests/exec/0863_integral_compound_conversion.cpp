// RUN: -std=c++14
// EXPECT_EXIT: 0

struct Bits {
  unsigned value;
  operator unsigned() const { return value; }
};

int main() {
  unsigned flags = 7;
  const Bits mask{3};
  flags &= mask;
  flags |= Bits{8};
  flags ^= Bits{1};
  if (flags != 10) return 1;
  flags %= Bits{6};
  flags <<= Bits{2};
  flags >>= mask;
  return flags == 2 ? 0 : 2;
}
