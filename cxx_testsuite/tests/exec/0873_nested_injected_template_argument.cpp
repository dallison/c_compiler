// RUN: -std=c++17
// EXPECT_EXIT: 0

struct Reader {
  template<class Table>
  unsigned read(unsigned tag = Table::tag) const {
    return tag + sizeof(typename Table::Element);
  }
};

template<class T, unsigned Tag>
struct Table {
  using Element = T;
  static constexpr unsigned tag = Tag;

  struct Cursor {
    unsigned value;
    Cursor() { value = Reader().read<Table>(); }
    unsigned explicit_tag(const Reader& reader) const {
      return reader.read<Table>(10);
    }
  };
};

int main() {
  Table<char, 12>::Cursor a;
  Table<long long, 31>::Cursor b;
  Reader reader;
  return a.value != 13 || b.value != 39 ||
         a.explicit_tag(reader) != 11 || b.explicit_tag(reader) != 18;
}
