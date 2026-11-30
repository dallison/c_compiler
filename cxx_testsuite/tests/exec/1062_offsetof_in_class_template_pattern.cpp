// `offsetof` of a member of a class whose own body is a class template pattern
// must use the layout of each instantiation, not the pattern's.  Inside
// `template <size_t N> struct HeapRep`, the injected-class-name
// `offsetof(HeapRep, elements_)` follows `char padding[N]`, so its value depends
// on N.  Protobuf's RepeatedField computes its header size this way.
//
// `offsetof` in C++ expands to `__builtin_offsetof`, which, like GCC and Clang,
// is not subject to access control, so a protected member can be named.
#include <cstddef>
#include <cstdint>

template <size_t kMinSize>
class alignas(8) HeapRep {
 public:
  static constexpr size_t SizeOf() { return offsetof(HeapRep, elements_); }
  static constexpr size_t Padding() { return offsetof(HeapRep, tail_); }

 private:
  union {
    struct {
      uint32_t capacity_;
      const uint32_t unused_;
    };
    char padding_[kMinSize];
  };
  uint8_t elements_[1];

 protected:
  uint64_t tail_;
};

static_assert(HeapRep<8>::SizeOf() == 8, "header of an 8-byte minimum");
static_assert(HeapRep<16>::SizeOf() == 16, "header follows a 16-byte pad");
static_assert(HeapRep<24>::SizeOf() == 24, "header follows a 24-byte pad");
static_assert(HeapRep<16>::SizeOf() >= sizeof(uint64_t) * 2, "");

template <typename T, int kHeapRepHeaderSize>
constexpr int LowerLimit() {
  static_assert(sizeof(T) <= kHeapRepHeaderSize, "pad covers one element");
  return kHeapRepHeaderSize / sizeof(T);
}

struct Wide {
  long a, b;
};

// The element type's size is the padding of the header, so the header size
// must be the instantiation's, which is 16 for Wide.
static_assert(LowerLimit<Wide, static_cast<int>(HeapRep<16>::SizeOf())>() == 1,
              "");
static_assert(LowerLimit<int, static_cast<int>(HeapRep<8>::SizeOf())>() == 2,
              "");

// Use of the protected member from outside the class, through a template that
// names the offset of a protected member of a class template pattern.
template <typename Derived>
struct Holder {
  static constexpr size_t kOff = offsetof(Derived, value_);
};

struct Shape {
  int first_;

 protected:
  int value_;
};

struct Derived : Shape {};

int main() {
  // 4 bytes precede `value_` in Shape, and `Derived` adds no offset.
  return HeapRep<16>::SizeOf() == 16 && HeapRep<24>::SizeOf() == 24 &&
                 LowerLimit<Wide, 16>() == 1 && offsetof(Shape, value_) == 4 &&
                 Holder<Shape>::kOff == 4
             ? 0
             : 1;
}
