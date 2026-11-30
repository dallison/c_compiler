// A nested class is a member of each class that encloses it and has that
// class's access to its members ([class.access.nest]).  Two uses:
//
//  * A static data member initializer in a nested class of a class template
//    (defined out of line) may name a protected member of the enclosing class,
//    as in protobuf's `MapEntry<...>::_Internal`.
//  * A member of a nested class may name a protected member inherited by the
//    enclosing class, through an object of the enclosing class, as in protobuf's
//    `KeyMapBase<Key>::Inserter`, which calls `map_->ShouldInsertAfterHead()`
//    where that member is protected in `UntypedMapBase`.
#include <cstddef>

struct Impl {
  int has;
  int value;
};

template <typename K, typename V>
struct Entry {
 protected:
  Impl impl_;

  struct Internal;
};

template <typename K, typename V>
struct Entry<K, V>::Internal {
  static constexpr long kHasOffset = (long)(&((Entry*)0)->impl_.has);
  static constexpr long kValueOffset = (long)offsetof(Entry, impl_.value);
};

struct Untyped {
 protected:
  bool ShouldInsertAfterHead(void* node) const { return node != nullptr; }
  int size_ = 5;
};

template <typename Key>
class Keyed : public Untyped {
 public:
  struct Inserter {
    Keyed* map;
    int Insert(void* node) {
      // Protected member of Untyped, named through a Keyed*.
      return map->ShouldInsertAfterHead(node) ? map->size_ : -1;
    }
  };
};

struct Outer {
 protected:
  int secret_ = 9;

 public:
  struct Nested {
    static int Get(Outer& o) { return o.secret_; }
  };
};

int main() {
  static_assert(Entry<int, int>::Internal::kHasOffset == 0, "");
  static_assert(Entry<int, int>::Internal::kValueOffset == 4, "");

  Keyed<int> k;
  Keyed<int>::Inserter ins{&k};
  if (ins.Insert(&k) != 5) return 1;
  if (ins.Insert(nullptr) != -1) return 2;

  Outer o;
  if (Outer::Nested::Get(o) != 9) return 3;
  return 0;
}
