// Constructors inherited from a class template specialization.  The base may
// be named by its injected-class-name (`using Set::Set` in a class deriving
// from `Set<int>`), which denotes the specialization rather than the
// template, and the base constructors' default arguments are written against
// the template's parameters (`const Hash& hash = Hash()`).  Constructors
// inherited through two levels (absl::flat_hash_map's shape) must still be
// found by list-initialization.

#include <initializer_list>
#include <utility>

template <class T>
struct Hasher {
  int seed = 5;
};

template <class P, class Hash>
struct Set {
  Set() {}
  explicit Set(unsigned long buckets, const Hash& hash = Hash())
      : n(int(buckets) * 100 + hash.seed) {}
  Set(std::initializer_list<P> init, unsigned long buckets = 0,
      const Hash& hash = Hash())
      : n(int(init.size()) * 10 + int(buckets) + hash.seed) {}
  int Size() const { return n; }
  int n = 0;
};

template <class P, class Hash>
struct Map : Set<P, Hash> {
  using Map::Set::Set;
};

template <class K, class V>
struct FlatMap : Map<std::pair<const K, V>, Hasher<K>> {
  using Base = typename FlatMap::Map;
  FlatMap() {}
  using Base::Base;
};

struct Concrete : Set<int, Hasher<int>> {
  using Set::Set;
  using Set::Size;
  int extra = 7;
};

__attribute__((noinline)) static int InjectedClassName() {
  Concrete from_buckets(2);
  if (from_buckets.n != 205 || from_buckets.extra != 7) return 1;
  Concrete from_list{1, 2, 3};
  if (from_list.Size() != 35) return 2;
  Concrete with_hash(3, Hasher<int>{1});
  if (with_hash.n != 301) return 3;
  return 0;
}

__attribute__((noinline)) static int TwoLevels() {
  FlatMap<int, int> local{{1, 2}, {3, 4}};
  if (local.n != 25) return 11;
  FlatMap<int, int>* allocated = new FlatMap<int, int>{{1, 2}, {3, 4}, {5, 6}};
  int value = allocated->n;
  delete allocated;
  if (value != 35) return 12;
  FlatMap<int, int> sized(4);
  if (sized.n != 405) return 13;
  static const FlatMap<long, int> table{{1, 2}};
  if (table.n != 15) return 14;
  return 0;
}

int main() {
  if (int result = InjectedClassName()) return result;
  if (int result = TwoLevels()) return result;
  return 0;
}
