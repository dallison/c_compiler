// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0
//
// Instantiation for a vtable precedes the out-of-line method body.
struct Base {
  virtual int read() = 0;
};
template<class T> struct Log : Base {
  int depth = 0;
  int read();
};
struct Small : Log<char> {};
struct Large : Log<int> {};

template<class T> inline int Log<T>::read() {
  struct Guard {
    int* depth;
    Guard(int* p) : depth(p) { *depth += sizeof(T); }
    ~Guard() { *depth -= sizeof(T); }
  };
  Guard g(&depth);
  return depth;
}
int read(Base& b) { return b.read(); }
int main() {
  Small s;
  Large l;
  if (read(s) != 1 || read(l) != sizeof(int)) return 1;
  return s.depth || l.depth;
}
