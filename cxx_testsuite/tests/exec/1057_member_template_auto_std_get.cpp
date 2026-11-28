// Member templates of a class template may write
// `auto& x = std::get<I>(t);` while `I` is still the member's own NTTP.
// Instantiating the enclosing class must not overload-resolve `get` against
// that unbound index (or `auto` deduction fails with "no matching overload").
#include <tuple>

template <class Tup>
struct ByType {
  Tup t;
  template <int I>
  int at() {
    auto& a = std::get<I>(t);
    return a;
  }
};

template <class... T>
struct ByPack {
  std::tuple<T...> t;
  template <int I, typename U>
  void set(const U& v) {
    auto& arm = std::get<I>(t);
    arm = static_cast<decltype(arm)>(v);
  }
  template <int I>
  auto& get_arm() {
    auto& a = std::get<I>(t);
    return a;
  }
};

int main() {
  ByType<std::tuple<int, int>> a{{1, 2}};
  if (a.at<0>() != 1) return 1;
  if (a.at<1>() != 2) return 2;

  ByPack<int, char> b{{3, 4}};
  b.set<0>(9);
  if (b.get_arm<0>() != 9) return 3;
  if (b.get_arm<1>() != 4) return 4;
  return 0;
}
