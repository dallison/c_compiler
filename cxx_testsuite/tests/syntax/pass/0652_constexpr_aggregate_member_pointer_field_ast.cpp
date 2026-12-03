// RUN: -std=c++20 -fconstexpr-eval=ast

// The AST evaluator also accepts a member pointer as a brace element of a
// constexpr aggregate.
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

static_assert(bindings[0].reg == &S::a);
static_assert(bindings[1].shift == 8);
