// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0

struct Entry {
  void* interface;
  static int words() { return sizeof(Entry) / sizeof(void*); }
  int offset;
};

struct alignas(32) Aligned {
  char byte;
  static int bytes() { return sizeof(Aligned); }
};

struct Base { long x; };
struct Derived : virtual Base {
  int y;
  static int bytes() { return sizeof(Derived); }
};

int main() {
  if (Entry::words() != 2) return 1;
  if (Aligned::bytes() != 32) return 2;
  if (Derived::bytes() != sizeof(Derived)) return 3;
  return 0;
}
