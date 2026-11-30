#include <type_traits>
#include <utility>

template <class T>
struct Base {
  using init_type = std::pair<int, T>;
  template <class U>
  using Bound = std::conditional_t<std::is_same<U, init_type>::value,
                                   std::false_type, std::true_type>;
  void insert(init_type&&) requires(!Bound<init_type>::value);
  void insert(init_type&&) requires(Bound<init_type>::value);
};

template <class T>
struct Map : Base<T> {
  using Base<T>::insert;
};

void g() {
  Base<int> b;
  b.insert({1, 2});
  Map<int> m;
  m.insert({1, 2});
}

int main() { return 0; }
