#include <stddef.h>

template <class T>
struct Base {
  size_t apply(const T& x) const { return (size_t)x; }
};

struct E : Base<int> {
  template <class U>
  size_t apply(U x) const {
    return Base<int>::apply(x);
  }
};

int main() {
  E e;
  return e.apply(3) == 3 ? 0 : 1;
}
