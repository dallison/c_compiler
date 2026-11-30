// A class derived from a specialization of a class template may name that base
// with its template-id as a qualifier: `Base<int, long>::member` inside the
// derived class refers to the inherited member.  The qualifier is not an
// unqualified name in scope, so it must be matched against the base itself,
// including its template arguments.  As in AdAstra's
// `TCPH<int, int, int>::shared_from_this()`, the member may also be inherited
// by the base from `std::enable_shared_from_this`.
#include <memory>

template <typename A, typename B>
struct Base : public std::enable_shared_from_this<Base<A, B>> {
  int Tag() const { return 7; }
  static int Sum(int x) { return x + 1; }
  int value_ = 3;
};

struct Derived : public Base<int, long> {
  int Call() const { return Base<int, long>::Tag() + Base<int, long>::Sum(1); }
  int Value() const { return Base<int, long>::value_; }
  std::shared_ptr<Base<int, long>> Self() {
    return std::static_pointer_cast<Base<int, long>>(
        Base<int, long>::shared_from_this());
  }
};

template <typename T>
struct Holder : public Base<T, T> {
  int Call() const { return Base<T, T>::Tag(); }
};

int main() {
  Derived d;
  if (d.Call() != 9) return 1;
  if (d.Value() != 3) return 2;
  // shared_from_this requires an owning shared_ptr to the object.
  auto owner = std::make_shared<Derived>();
  if (owner->Self().get() != static_cast<Base<int, long>*>(owner.get())) return 3;
  Holder<char> h;
  if (h.Call() != 7) return 4;
  return 0;
}
