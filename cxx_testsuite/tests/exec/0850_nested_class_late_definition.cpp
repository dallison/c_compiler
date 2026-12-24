// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0
template<class C, int F> struct Table {
  struct Bucket {
    int value;
    Bucket(int n);
    void increment();
    int get() const;
  };
  int run();
};
struct Dict {
  struct Config {};
  using Map = Table<Config, 1>;
  Map* data;
};
template<class C, int F> inline Table<C,F>::Bucket::Bucket(int n) : value(n) {}
template<class C, int F> inline void Table<C,F>::Bucket::increment() { value += F; }
template<class C, int F> inline int Table<C,F>::Bucket::get() const { return value; }
template<class C, int F> int Table<C,F>::run() {
  Bucket b(3);
  b.increment();
  return b.get();
}
int main() { Dict::Map m; return m.run() != 4; }
