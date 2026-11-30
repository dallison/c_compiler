#include <type_traits>

struct Map {
  template <class K>
  static int f(std::true_type, K&&) {
    return 1;
  }
  template <class K, class... Args>
  static int f(std::true_type, K&&, Args&&...) {
    return 2;
  }
  template <class... Args>
  static int f(std::false_type, Args&&...) {
    return 3;
  }
  static int call(int k) { return f(std::true_type(), k); }
};

int main() { return Map::call(0) == 1 ? 0 : 1; }
