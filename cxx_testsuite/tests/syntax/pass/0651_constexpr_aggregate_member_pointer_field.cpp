// RUN: -std=c++20

// A constexpr aggregate whose data member is a pointer to data member, set by
// a braced initializer, is a constant expression.
typedef unsigned long long u64;

struct S {
  u64 a = 0;
  u64 b = 0;
};

struct FieldBinding {
  const char* name;
  u64 S::*reg;
  unsigned shift;
};

constexpr FieldBinding bindings[] = {
    {"a", &S::a, 4},
    {"b", &S::b, 8},
};

constexpr FieldBinding single = {"x", &S::b, 3};
constexpr FieldBinding empty_pointer = {"n", nullptr, 0};

static_assert(bindings[0].shift == 4);
static_assert(bindings[1].reg == &S::b);
static_assert(single.reg == &S::b);
static_assert(empty_pointer.reg == nullptr);

int use() {
  S s;
  s.a = 0x10;
  return (int)(s.*bindings[0].reg & 1) + (int)bindings[1].shift;
}
