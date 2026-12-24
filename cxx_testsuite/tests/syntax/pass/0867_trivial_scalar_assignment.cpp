// RUN: -std=c++17

#include <type_traits>

template <class T = int>
void sort_auxiliary(T* = nullptr) {
  static_assert(std::is_trivially_copy_assignable<T>::value, "copy");
}

void sort() {
  unsigned index = 0;
  sort_auxiliary();
  sort_auxiliary(&index);
}

struct Custom {
  Custom& operator=(const Custom&);
  operator int() const;
};

static_assert(std::is_trivially_assignable<int&, short>::value);
static_assert(std::is_trivially_move_assignable<int*>::value);
static_assert(!std::is_trivially_assignable<int, int>::value);
static_assert(!std::is_trivially_copy_assignable<const int>::value);
static_assert(!std::is_trivially_assignable<int&, Custom>::value);
static_assert(!std::is_trivially_copy_assignable<Custom>::value);
