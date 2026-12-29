// RUN: -std=c++26
// EXPECT_EXIT: 0

struct Record {
  unsigned id;
  unsigned long keys[32];
  int grid[2][3];
  bool operator==(const Record&) const = default;
};

int main() {
  Record a{}, b{};
  if (a != b) return 1;
  b.grid[1][2] = 7;
  if (a == b) return 2;
  a.grid[1][2] = 7;
  b.keys[31] = 1UL << 36;
  if (a == b) return 3;
  a.keys[31] = b.keys[31];
  if (a != b) return 4;
  ++a.id;
  if (a == b) return 5;
  return 0;
}
