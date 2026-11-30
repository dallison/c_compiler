template <class Derived, class Key, class T, int K, int V>
struct MapField {
  template <typename U>
  static constexpr int MakeVTable() {
    return sizeof(U);
  }
  static const int kVTable;
};

template <class Derived, class Key, class T, int K, int V>
const int MapField<Derived, Key, T, K, V>::kVTable =
    MapField::template MakeVTable<MapField>();

struct Entry {};

int main() { return MapField<Entry, int, int, 1, 2>::kVTable == 0; }
