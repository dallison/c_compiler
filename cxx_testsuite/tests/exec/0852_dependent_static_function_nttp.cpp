// RUN: -std=c++14
// EXPECT_EXIT: 0

template<class K, int F, unsigned (*Hash)(const K&)>
struct Table {
  unsigned get(K k) const { return Hash(k); }
};

template<int F> struct Bits {
  // The signature is non-dependent, but each specialization has its own hash.
  static unsigned hash(const unsigned long& k) { return k + F; }
  typedef Table<unsigned long, F, hash> T;
  T table;
  Table<unsigned long, 0, &hash> fixed;
};

int main() {
  Bits<1> a;
  Bits<2> b;
  if (a.table.get(3) != 4 || b.table.get(4) != 6) return 1;
  if (a.fixed.get(3) != 4 || b.fixed.get(4) != 6) return 2;
  return 0;
}
