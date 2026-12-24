// RUN: -std=c++14
// EXPECT_EXIT: 0

struct Flags {
  enum Mask { Priority = 15 };
  enum Priority { High = 1, Low = 2 };
  static int mask() { return Priority; }
};

int main() {
  enum Flags::Priority p = Flags::High;
  return Flags::Priority == 15 && Flags::mask() == 15 && p == 1 ? 0 : 1;
}
