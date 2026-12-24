// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0

using Size = decltype(sizeof(0));
static Size bytes;
alignas(long) static unsigned char storage[8 * sizeof(long)];

template<class T> struct Outer {
  struct Inner {
    T value;
    static void* operator new[](Size n) {
      bytes = n;
      return storage;
    }
    static void operator delete[](void*) {}
  };

  static bool check(Size count) {
    // A trivial destructor means there is no cookie in the allocation size.
    Inner* items = new Inner[count];
    bool correct = bytes == count * sizeof(T);
    delete[] items;
    return correct;
  }
};

int main() {
  if (!Outer<int>::check(5)) return 1;
  if (!Outer<long>::check(3)) return 2;
  return 0;
}
