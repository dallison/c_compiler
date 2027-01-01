// RUN: -std=c++17

// A using-directive makes names visible without declaring them, so a later
// object, typedef, or function declaration of the same name is not a
// redeclaration.

namespace imported {
constexpr unsigned kValue = 1;
typedef int Number;
void foo();
int bar;
}

using namespace imported;

constexpr unsigned kValue = 15;
typedef long Number;
int foo;
void bar();

namespace inner {
using namespace imported;
constexpr unsigned kValue = 15;
typedef long Number;
Number n = 0;
}

int main() {
  using namespace imported;
  constexpr unsigned kValue = 15;
  return (int)kValue + (int)inner::kValue + (int)inner::n;
}
