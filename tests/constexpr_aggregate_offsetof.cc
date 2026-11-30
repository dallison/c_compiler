#include <stddef.h>

struct Table {
  int header;
  int entries[2];
};

constexpr Table table = {offsetof(Table, entries), {1, 2}};

static_assert(table.header == offsetof(Table, entries));
static_assert(table.entries[0] == 1);
static_assert(table.entries[1] == 2);

int main() { return table.header == 4 ? 0 : 1; }
