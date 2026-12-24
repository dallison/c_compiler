// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0

template<class T> struct Offset {
  T value;
  template<class Base>
  friend const T& operator+(const Base&, const Offset& offset) {
    return offset.value;
  }
};

struct Types {
  template<class T> using OffsetTo = Offset<T>;
};

template<class Config> struct Table {
  int header;
  typename Config::template OffsetTo<int> field;
  const int* get() const {
    auto read = [&] { return &(this + field); };
    return read();
  }
};

int main() {
  Table<Types> table{0, {42}};
  return table.get() != &table.field.value;
}
