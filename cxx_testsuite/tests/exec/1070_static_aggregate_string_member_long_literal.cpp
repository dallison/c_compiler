// A namespace-scope aggregate whose class member is constructed from a string
// literal longer than the string's inline buffer.  The member constructor
// allocates, so the object is not constant-initialized: it is dynamically
// initialized before main ([basic.start.static]).  This is the shape of
// AdAstra's capability name table.
#include <string>

struct Entry {
  int num;
  std::string name;
};

static Entry symbol_table[] = {
    {0, "CAP_CHOWN"},
    {1, "CAP_DAC_OVERRIDE"},
    {2, "CAP_DAC_READ_SEARCH_LONG_NAME_FOR_INLINE_BUFFER"},
};

static Entry single = {7, "CAP_SINGLE_ENTRY_WITH_A_LONG_NAME"};

static const char *Lookup(int num) {
  for (const Entry &e : symbol_table) {
    if (e.num == num) return e.name.c_str();
  }
  return nullptr;
}

static int Check() {
  if (sizeof(symbol_table) / sizeof(symbol_table[0]) != 3) return 1;
  if (std::string(Lookup(1)) != "CAP_DAC_OVERRIDE") return 2;
  if (std::string(Lookup(2)) != "CAP_DAC_READ_SEARCH_LONG_NAME_FOR_INLINE_BUFFER") return 3;
  if (Lookup(9) != nullptr) return 4;
  if (single.num != 7) return 5;
  if (single.name.size() != 33) return 6;
  return 0;
}

int main() { return Check(); }
