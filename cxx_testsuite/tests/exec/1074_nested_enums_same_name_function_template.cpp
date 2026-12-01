// Enums with the same name declared in different classes are different types.
// A function template instantiated for one must not be reused for the other
// (the mangled names have to include the enclosing class).
#include <type_traits>
#include <utility>

struct A {
  enum Type { kA0, kA1 };
};

struct B {
  enum class Type { kB0, kB1 };
};

namespace ns {
struct C {
  enum class Type : unsigned char { kC0, kC1 };
};
}  // namespace ns

template <typename T>
T Make() {
  return T{};
}

template <typename T>
constexpr int Size() {
  return sizeof(T);
}

static_assert(std::is_same_v<decltype(Make<A::Type>()), A::Type>);
static_assert(std::is_same_v<decltype(Make<B::Type>()), B::Type>);
static_assert(std::is_same_v<decltype(Make<ns::C::Type>()), ns::C::Type>);
static_assert(std::is_same_v<decltype(std::declval<const B::Type&>()),
                             const B::Type&>);
static_assert(std::is_same_v<decltype(std::declval<const A::Type&>()),
                             const A::Type&>);
static_assert(Size<ns::C::Type>() == 1);
static_assert(Size<A::Type>() == sizeof(A::Type));

int main() {
  B::Type b = Make<B::Type>();
  A::Type a = Make<A::Type>();
  ns::C::Type c = Make<ns::C::Type>();
  if (b != B::Type::kB0 || a != A::kA0 || c != ns::C::Type::kC0) {
    return 1;
  }
  return 0;
}
