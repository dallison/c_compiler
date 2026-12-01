// A class template declared before it is defined (as absl::Span is) still gets
// implicit deduction guides from the constructors of its definition.
#include <cstddef>
#include <string>

namespace absl {
template <typename T>
class Span;

inline namespace lts {
template <typename T>
class Pair;
}

template <typename T>
class Span {
 public:
  using pointer = T*;
  using size_type = size_t;
  constexpr Span(pointer array, size_type length) noexcept
      : ptr_(array), len_(length) {}
  size_type size() const { return len_; }
  pointer data() const { return ptr_; }

 private:
  pointer ptr_;
  size_type len_;
};

inline namespace lts {
template <typename T>
class Pair {
 public:
  Pair(T a, T b) : first(a), second(b) {}
  T first;
  T second;
};
}  // namespace lts
}  // namespace absl

int main() {
  std::string bytes(10, 'a');
  auto s = absl::Span(bytes.data(), bytes.size());
  if (s.size() != 10 || s.data()[3] != 'a') return 1;
  using absl::Span;
  const char text[] = "abc";
  auto t = Span(text, 2);
  if (t.size() != 2) return 2;
  auto p = absl::Pair(3, 4);
  if (p.first + p.second != 7) return 3;
  return 0;
}
