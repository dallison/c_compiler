// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0
//
// A placement allocator chosen on the primary must be looked up again
// on the allocated specialization.
using Size = unsigned long;
struct Arena {
  alignas(long) unsigned char data[64];
  Size bytes;
};
template<class T> struct Array {
  void* operator new(Size, Arena*, int) throw();
  T value;
};
template<class T>
void* Array<T>::operator new(Size size, Arena* arena, int extra) throw() {
  arena->bytes = size + sizeof(T) * extra;
  return arena->data;
}
template<class T> Array<T>* make(Arena* a) {
  return new(a, 3) Array<T>();
}
int main() {
  Arena a;
  if ((void*)make<int>(&a) != a.data || a.bytes != 4 * sizeof(int)) return 1;
  if ((void*)make<char>(&a) != a.data || a.bytes != 4) return 2;
  return 0;
}
