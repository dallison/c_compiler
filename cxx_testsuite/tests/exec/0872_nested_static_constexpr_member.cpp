// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0

#include <type_traits>

template<class K, class V> struct Table {
  struct Item {
    K key;
    V value;
    static constexpr bool trivial =
        std::is_trivially_constructible<K>::value &&
        std::is_trivially_destructible<V>::value;
  };

  bool needs_cleanup() const { return !Item::trivial; }
};

struct Nontrivial {
  ~Nontrivial() {}
};

int main() {
  Table<int, int> simple;
  Table<int, Nontrivial> complex;
  if (simple.needs_cleanup()) return 1;
  if (!complex.needs_cleanup()) return 2;
  return 0;
}
