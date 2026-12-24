// RUN: -std=c++14
// EXPECT_EXIT: 0
#include <type_traits>

template<class T> struct Offset {
  Offset() = default;
  Offset(const Offset&) = delete;
  void operator=(const Offset&) = delete;
  Offset& operator=(T n) { value = n; return *this; }
  T value;
};

struct Record { Offset<int> offset; };
struct Table { Record records[3][2]; };

static_assert(!std::is_copy_assignable<Table>::value, "deleted element assignment");
static_assert(!std::is_copy_constructible<Table>::value, "deleted element copy");

int main() {
  Table table{};
  table.records[1][0].offset = 42;
  return table.records[1][0].offset.value != 42;
}
