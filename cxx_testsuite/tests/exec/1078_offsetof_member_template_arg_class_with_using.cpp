// offsetof(Self, member) as an explicit argument of a member function template,
// written in an out-of-line constructor of a class template whose layout
// depends on its parameter.  The class has a member using-declaration, so
// unresolved names in its members may come from a base; __builtin_offsetof
// must still be parsed as the builtin, not as this->__builtin_offsetof(...).
#include <cstddef>
#include <cstdint>

struct Offset {
  int32_t off = 0;
  constexpr Offset() = default;
  constexpr explicit Offset(int32_t o) : off(o) {}
  template <size_t kMemberOffset>
  constexpr Offset Translate() const {
    return Offset(off - static_cast<int32_t>(kMemberOffset));
  }
};

struct Rep {
  constexpr Rep() = default;
  explicit constexpr Rep(Offset o) : o_(o) {}
  Offset o_;
};

struct Base {
  int Value() const { return 7; }
};

template <typename T>
class Box : private Base {
 public:
  using Base::Value;
  constexpr explicit Box(Offset o);
  int Get() const { return rep_.o_.off; }
  static constexpr size_t RepOffset() { return offsetof(Box, rep_); }

 private:
  T pad_;
  Rep rep_;
};

template <typename T>
constexpr Box<T>::Box(Offset o)
    : pad_(), rep_(o.Translate<offsetof(Box, rep_)>()) {}

int main() {
  Box<char> small(Offset(100));
  Box<long long> large(Offset(100));
  if (Box<char>::RepOffset() == Box<long long>::RepOffset()) return 1;
  if (small.Get() != 100 - static_cast<int>(Box<char>::RepOffset())) return 2;
  if (large.Get() != 100 - static_cast<int>(Box<long long>::RepOffset()))
    return 3;
  if (small.Value() != 7) return 4;
  return 0;
}
