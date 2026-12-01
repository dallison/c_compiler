// Value-initializing a class whose default constructor is defaulted on its
// first declaration zero-initializes the object before default-initializing
// it ([dcl.init.general]/9.1), even when the class declares other
// constructors.  `T()`, `T{}`, `new T()` and `T x{}` must all see zeros.

#include <new>

struct Padded {
  Padded() = default;
  Padded(int x) : w(x) {}
  int w;
  int pad[3];
};

struct Polymorphic {
  Polymorphic() = default;
  Polymorphic(const Polymorphic&) = default;
  virtual int Get() const { return w; }
  int w;
};

struct WithInitializer {
  WithInitializer() = default;
  WithInitializer(int x) : w(x) {}
  int w;
  int n = 5;
};

struct V {
  V() : v(7) {}
  int v;
};

struct VirtualBase : virtual V {
  VirtualBase() = default;
  VirtualBase(int x) : w(x) {}
  int w;
};

template <class T>
struct Holder {
  Holder() = default;
  Holder(T x) : value(x) {}
  T value;
  T pad[3];
};

__attribute__((noinline)) static void Dirty() {
  volatile unsigned char bytes[512];
  for (int i = 0; i < 512; i++) bytes[i] = 0x55;
}

// Scribbles over the heap block that the next allocation of `size` reuses.
__attribute__((noinline)) static void DirtyHeap(unsigned long size) {
  void* block = ::operator new(size);
  volatile unsigned char* bytes = static_cast<unsigned char*>(block);
  for (unsigned long i = 0; i < size; i++) bytes[i] = 0x55;
  ::operator delete(block);
}

template <class T>
__attribute__((noinline)) static T* NewValueInitialized() {
  DirtyHeap(sizeof(T));
  return new T();
}

template <class T>
__attribute__((noinline)) static T* NewListInitialized() {
  DirtyHeap(sizeof(T));
  return new T{};
}

template <class T>
__attribute__((noinline)) static Holder<T>* NewHolder() {
  DirtyHeap(sizeof(Holder<T>));
  return new Holder<T>();
}

template <class T>
__attribute__((noinline)) static Holder<T>* NewHolderList() {
  DirtyHeap(sizeof(Holder<T>));
  return new Holder<T>{};
}

__attribute__((noinline)) static int Padding() {
  Padded a = Padded();
  if (a.w != 0 || a.pad[0] != 0 || a.pad[2] != 0) return 1;
  Padded b{};
  if (b.w != 0 || b.pad[1] != 0) return 2;
  Padded c = Padded{};
  if (c.w != 0 || c.pad[2] != 0) return 3;
  DirtyHeap(sizeof(Padded));
  Padded* p = new Padded();
  int value = p->w + p->pad[0] + p->pad[2];
  delete p;
  if (value != 0) return 4;
  if (Padded(9).w != 9) return 5;
  DirtyHeap(sizeof(Padded));
  p = new Padded{};
  value = p->w + p->pad[0] + p->pad[2];
  delete p;
  if (value != 0) return 6;
  return 0;
}

__attribute__((noinline)) static int NewExpressions() {
  Padded* padded = NewValueInitialized<Padded>();
  int value = padded->w + padded->pad[2];
  delete padded;
  if (value != 0) return 21;
  padded = NewListInitialized<Padded>();
  value = padded->w + padded->pad[2];
  delete padded;
  if (value != 0) return 22;
  WithInitializer* with = NewValueInitialized<WithInitializer>();
  value = with->w * 100 + with->n;
  delete with;
  if (value != 5) return 23;
  VirtualBase* virt = NewValueInitialized<VirtualBase>();
  value = virt->w * 100 + virt->v;
  delete virt;
  if (value != 7) return 24;
  DirtyHeap(sizeof(VirtualBase));
  virt = new VirtualBase();
  value = virt->w * 100 + virt->v;
  delete virt;
  if (value != 7) return 25;
  Holder<int>* holder = NewHolder<int>();
  value = holder->value + holder->pad[2];
  delete holder;
  if (value != 0) return 27;
  holder = NewHolderList<int>();
  value = holder->value + holder->pad[2];
  delete holder;
  if (value != 0) return 28;

  alignas(Padded) unsigned char storage[sizeof(Padded)];
  for (unsigned i = 0; i < sizeof(storage); i++) storage[i] = 0x55;
  Padded* placed = new (storage) Padded();
  if (placed->w != 0 || placed->pad[2] != 0) return 26;
  return 0;
}

__attribute__((noinline)) static int Others() {
  Polymorphic poly = Polymorphic();
  if (poly.Get() != 0) return 11;
  Polymorphic poly2{};
  if (poly2.Get() != 0) return 12;
  WithInitializer with = WithInitializer();
  if (with.w != 0 || with.n != 5) return 13;
  WithInitializer with2{};
  if (with2.w != 0 || with2.n != 5) return 14;
  VirtualBase virt = VirtualBase();
  if (virt.w != 0 || virt.v != 7) return 15;
  VirtualBase virt2{};
  if (virt2.w != 0 || virt2.v != 7) return 16;
  return 0;
}

int main() {
  Dirty();
  if (int result = Padding()) return result;
  Dirty();
  if (int result = Others()) return result;
  if (int result = NewExpressions()) return result;
  return 0;
}
