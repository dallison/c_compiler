// A static member function template of a class template with a deduced
// return type is called first (instantiating S<int>::destroy<int>), and only
// afterwards named inside decltype from another member template.  The second
// use must see the deduced return type, so `::value` resolves to the
// integral_constant member instead of being left as an unresolved name.
#include <type_traits>

struct NonTrivial {
  ~NonTrivial() {}
};

template <class T>
constexpr auto IsTrivial() {
  constexpr bool result = std::is_trivially_destructible<T>::value;
  return std::integral_constant<bool, result>();
}

template <class P>
struct Traits {
  template <class A>
  static auto destroy(A*) {
    return IsTrivial<P>();
  }
  template <class A>
  static constexpr bool destroy_is_trivial() {
    return std::is_same<decltype(destroy<A>(nullptr)), std::true_type>::value;
  }
  template <class A>
  static constexpr bool destroy_value() {
    return decltype(destroy<A>(nullptr))::value;
  }
};

int DestroyBoth() {
  int a = 0;
  auto x = Traits<NonTrivial>::destroy(&a);
  auto y = Traits<int>::destroy(&a);
  return (x ? 1 : 0) + (y ? 2 : 0);
}

bool (*volatile non_trivial)() = &Traits<NonTrivial>::destroy_is_trivial<int>;
bool (*volatile trivial)() = &Traits<int>::destroy_is_trivial<int>;
bool (*volatile trivial_value)() = &Traits<int>::destroy_value<int>;

int main() {
  if (DestroyBoth() != 2) return 1;
  if (non_trivial()) return 2;
  if (!trivial()) return 3;
  if (!trivial_value()) return 4;
  return 0;
}
