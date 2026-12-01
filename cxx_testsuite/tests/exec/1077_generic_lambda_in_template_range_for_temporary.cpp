// A generic lambda inside a function template that is instantiated more than
// once, ranging over a temporary returned by a member of its argument.
template <class It>
struct Range {
  It b, e;
  It begin() const { return b; }
  It end() const { return e; }
};

struct A {
  int data[3] = {1, 2, 3};
  static constexpr bool is_repeated = true;
  Range<int*> Mutable() { return {data, data + 3}; }
};

struct B {
  long data[2] = {10, 20};
  static constexpr bool is_repeated = true;
  Range<long*> Mutable() { return {data, data + 2}; }
};

template <class Info>
long Sum(Info info) {
  long total = 0;
  auto visit = [&](auto x) {
    if constexpr (x.is_repeated) {
      for (auto& it : x.Mutable()) {
        total += it;
      }
    }
  };
  visit(info);
  return total;
}

int main() {
  A a;
  B b;
  if (Sum(a) != 6) return 1;
  if (Sum(b) != 30) return 2;
  return 0;
}
