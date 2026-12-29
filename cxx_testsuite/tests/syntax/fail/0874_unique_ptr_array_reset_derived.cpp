// RUN: -std=c++20
#include <memory>

struct Base { int value; };
struct Derived : Base { int more; };

int main() {
  std::unique_ptr<const Base[]> array;
  array.reset(new Derived[2]);
}
