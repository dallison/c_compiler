// RUN: -std=c++14
// EXPECT_EXIT: 0

namespace Source {
struct Lookup { int original; };
}

namespace Tables {
using namespace Source;
template<class T> struct Lookup;
Lookup<long>* forward_use;
template<class T> struct Lookup {
  T value;
  T get() const { return value; }
};
int read(const Lookup<int>& table) { return table.get(); }
}

template<class T> struct Traits;
template<class T> struct Traits<Tables::Lookup<T>> { using Value = T; };

int main() {
  Source::Lookup original{42};
  Traits<Tables::Lookup<int>>::Value n = original.original;
  Tables::Lookup<int> table{n};
  Tables::Lookup<long> other{23};
  Tables::forward_use = &other;
  return Tables::read(table) != 42 || Tables::forward_use->get() != 23;
}
