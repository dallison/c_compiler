// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0
enum Flag { first = 23, second = 25 };
static int allocated, released;
static unsigned long storage[8];

template<Flag F> struct Heap {
  void* operator new(unsigned long) {
    allocated = F;
    return storage;
  }
  void operator delete(void*) { released = F; }
};

template<class C, Flag F> struct Table : Heap<F> {
  struct Inner : Heap<F> {
    int n;
    Inner(int x) : n(x) {}
  };
  Inner* ptr;
  Table(int);
  ~Table();
};
template<class C, Flag F> Table<C,F>::Table(int n) { ptr = new Inner(n); }
template<class C, Flag F> Table<C,F>::~Table() {
  Inner* old = ptr;
  delete old;
}

template<class C, Flag F> struct Entry : Heap<F> {
  typename C::Value n;
  Entry(int x) : n(x) {}
};
struct Config;
typedef Entry<Config, first> Item;
static Item* item;
struct Config { typedef int Value; };

int main() {
  {
    Table<int,first> t(1);
    if (allocated != first || t.ptr->n != 1) return 1;
  }
  if (released != first) return 2;
  {
    Table<int,second> t(2);
    if (allocated != second || t.ptr->n != 2) return 3;
  }
  if (released != second) return 4;
  item = new Item(3);
  if (allocated != first || item->n != 3) return 5;
  delete item;
  return released != first;
}
