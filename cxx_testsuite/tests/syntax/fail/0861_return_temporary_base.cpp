// RUN: -std=c++26
// EXPECT: returned reference cannot be initialized with a temporary expression

struct First { int a; };
struct Base { int b; };
struct Derived : First, Base {};
Derived make();

Base&& dangling() {
  return make();
}
