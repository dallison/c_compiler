// RUN: -std=c++17
// EXPECT_EXIT: 0

template<class T, class Size> struct List {
  int width() const { return sizeof(T); }
};

template<class T, class Size, class Base> struct Slot {
  T list;
  int width() const { return list.width(); }
};

template<class T, class Base = void> using SmallSlot = Slot<T, short, Base>;

struct Types {
  using Size = short;
  template<class T, class Base = char> using Value = SmallSlot<T, Base>;
};

template<class Policy> struct Table {
  template<class U> int read(const void* p) const {
    // U and the alias's defaulted Base both have index 1, but U belongs
    // to read and must stay unbound until read is instantiated.
    using Items = List<U, typename Policy::Size>;
    return reinterpret_cast<const typename Policy::template Value<Items>*>(p)
        ->width();
  }
};

int main() {
  Types::Value<List<long long, short>> data;
  Table<Types> table;
  return table.read<long long>(&data) != sizeof(long long);
}
