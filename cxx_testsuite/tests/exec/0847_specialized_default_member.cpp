// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0
//
// Neither the dependent constant in the constructor default nor the
// enumerator passed through an object expression has an external definition.
using Size = unsigned long;
template<class E> struct Block {
  static const Size capacity = (4096 - 2 * sizeof(E*)) / sizeof(E);
  Block(Size n = capacity);
  Size size;
};
template<class E> Block<E>::Block(Size n) : size(n) {}

struct Verifier {
  enum Mode { Normal = 1, Full = 64 };
  static bool check(Mode mode) { return mode == Full; }
};
int calls;
Verifier verifier;
Verifier* get() { ++calls; return &verifier; }

int main() {
  Block<int> a;
  Block<char> b;
  if (a.size != (4096 - 2 * sizeof(int*)) / sizeof(int)) return 1;
  if (b.size != 4096 - 2 * sizeof(char*)) return 2;
  if (!get()->check(Verifier::Full) || calls != 1) return 3;
  return 0;
}
