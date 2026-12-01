// Itanium C++ ABI array cookies: `new T[n]` stores the element count ahead of
// the elements only when T has a non-trivial destructor.  Otherwise the
// pointer it yields is exactly what operator new[] returned, so it may be
// handed straight to operator delete[] (as protobuf's ExtensionSet does).
#include <new>
#include <stddef.h>
#include <stdlib.h>

static void* last_new = nullptr;
static size_t last_new_size = 0;
static void* last_delete = nullptr;

void* operator new[](size_t size) {
  last_new_size = size;
  last_new = malloc(size == 0 ? 1 : size);
  return last_new;
}

void* operator new[](size_t size, const std::nothrow_t&) noexcept {
  last_new_size = size;
  last_new = malloc(size == 0 ? 1 : size);
  return last_new;
}

void operator delete[](void* p) noexcept {
  last_delete = p;
  free(p);
}

void operator delete[](void* p, size_t) noexcept {
  last_delete = p;
  free(p);
}

struct Trivial {
  int a;
  long b;
};

static int destroyed = 0;

struct NonTrivial {
  int value = 7;
  ~NonTrivial() { destroyed++; }
};

struct HoldsNonTrivial {
  NonTrivial member;
};

template <typename T>
T* MakeArray(size_t n) {
  return new T[n];
}

template <typename T>
void FreeArray(T* p) {
  delete[] p;
}

constexpr int ConstexprInts() {
  int* p = new int[3]{1, 2, 3};
  int sum = p[0] + p[2];
  delete[] p;
  return sum;
}
static_assert(ConstexprInts() == 4);

struct ConstexprCounted {
  int value = 5;
  constexpr ~ConstexprCounted() {}
};

constexpr int ConstexprClasses() {
  ConstexprCounted* p = new ConstexprCounted[2];
  int sum = p[0].value + p[1].value;
  delete[] p;
  return sum;
}
static_assert(ConstexprClasses() == 10);

int main() {
  // Trivially destructible: no cookie.
  int* ints = new int[4];
  if (static_cast<void*>(ints) != last_new) return 1;
  if (last_new_size != 4 * sizeof(int)) return 2;
  ::operator delete[](ints);
  if (last_delete != static_cast<void*>(ints)) return 3;

  Trivial* trivial = new Trivial[3];
  if (static_cast<void*>(trivial) != last_new) return 4;
  if (last_new_size != 3 * sizeof(Trivial)) return 5;
  delete[] trivial;
  if (last_delete != static_cast<void*>(trivial)) return 6;

  // Non-trivial destructor: a cookie precedes the elements (its size is the
  // target ABI's business).
  destroyed = 0;
  NonTrivial* objects = new NonTrivial[5];
  void* objects_storage = last_new;
  size_t cookie = last_new_size - 5 * sizeof(NonTrivial);
  if (cookie < sizeof(size_t) ||
      static_cast<void*>(objects) !=
          static_cast<char*>(objects_storage) + cookie)
    return 7;
  if (objects[4].value != 7) return 8;
  delete[] objects;
  if (destroyed != 5 || last_delete != objects_storage) return 9;

  // An implicitly non-trivial destructor also needs the cookie.
  destroyed = 0;
  HoldsNonTrivial* holders = new HoldsNonTrivial[2];
  if (last_new_size != 2 * sizeof(HoldsNonTrivial) + cookie) return 10;
  delete[] holders;
  if (destroyed != 2) return 11;

  // Multidimensional: one cookie for the whole allocation.
  destroyed = 0;
  NonTrivial(*grid)[2] = new NonTrivial[3][2];
  if (last_new_size != 6 * sizeof(NonTrivial) + cookie) return 12;
  delete[] grid;
  if (destroyed != 6) return 13;
  int(*int_grid)[2] = new int[3][2];
  if (last_new_size != 6 * sizeof(int) ||
      static_cast<void*>(int_grid) != last_new)
    return 14;
  delete[] int_grid;

  // Dependent element types decide at instantiation, and agree with
  // non-template new and delete.
  long* longs = MakeArray<long>(6);
  if (static_cast<void*>(longs) != last_new) return 15;
  if (last_new_size != 6 * sizeof(long)) return 16;
  delete[] longs;
  if (last_delete != static_cast<void*>(longs)) return 17;

  destroyed = 0;
  NonTrivial* made = MakeArray<NonTrivial>(4);
  void* made_storage = last_new;
  if (last_new_size != 4 * sizeof(NonTrivial) + cookie) return 18;
  if (made[3].value != 7) return 19;
  delete[] made;
  if (destroyed != 4 || last_delete != made_storage) return 20;

  destroyed = 0;
  NonTrivial* plain = new NonTrivial[3];
  void* plain_storage = last_new;
  FreeArray(plain);
  if (destroyed != 3 || last_delete != plain_storage) return 21;

  Trivial* trivial_made = MakeArray<Trivial>(2);
  FreeArray(trivial_made);
  if (last_delete != static_cast<void*>(trivial_made)) return 22;

  // nothrow new follows the same layout.
  int* nothrow_ints = new (std::nothrow) int[8];
  if (nothrow_ints == nullptr || static_cast<void*>(nothrow_ints) != last_new)
    return 23;
  delete[] nothrow_ints;
  return 0;
}
