// A member function template default may name the enclosing class parameter
// (`template <class Iter2 = Iter>`).  Calling that member from another member
// of the instantiation must substitute `Iter` from the class arguments; the
// member's own argument list does not contain `Iter`.
// EXPECT_EXIT: 0

struct true_type {
  static constexpr bool value = true;
};
struct false_type {
  static constexpr bool value = false;
};

template <typename Iter>
struct Trait {
  template <typename Iter2 = Iter>
  static constexpr true_type impl(int) {
    return {};
  }
  static constexpr false_type impl(...) { return {}; }

  static constexpr bool from_member() { return impl(0).value; }
  static constexpr bool from_decltype() {
    return decltype(impl(0))::value;
  }
  static constexpr bool value = decltype(impl(0))::value;
};

int main() {
  if (!Trait<int>::from_member()) {
    return 1;
  }
  if (!Trait<int>::from_decltype()) {
    return 2;
  }
  if (!Trait<int>::value) {
    return 3;
  }
  if (!Trait<int>::impl(0).value) {
    return 4;
  }
  return 0;
}
