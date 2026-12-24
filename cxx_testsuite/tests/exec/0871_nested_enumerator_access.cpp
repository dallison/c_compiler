// RUN: -std=c++14
// EXPECT_EXIT: 0

struct Header {
  enum Flags { Type = 0xffu, Reverse = 0x80000000u, None = 0 };
  unsigned bits;
};

struct Table {
  union { Header header; } u;
  unsigned type() const { return u.header.bits & u.header.Type; }
};

template<class T>
bool reversed(const T* table) {
  return (table->u.header.bits & table->u.header.Reverse) != 0;
}

int calls;
Table& next(Table& table) {
  ++calls;
  return table;
}

int main() {
  Table table;
  table.u.header.bits = 0x80000007u;
  if (table.type() != 7 || !reversed(&table)) return 1;
  if (next(table).u.header.None != 0 || calls != 1) return 2;
  table.u.header.bits = 7;
  return reversed(&table);
}
