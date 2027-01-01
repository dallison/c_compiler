// RUN: -std=c++17
// EXPECT_EXIT: 0

// A float stored through a pointer has unproven alignment, so the store is
// split into bytes. Those bytes must be the IEEE encoding of the value.

struct Table {
  unsigned long buckets;
  unsigned long bucket_count;
  unsigned long size;
  float max_load_factor;
};

void init_table(Table* t) {
  t->buckets = 0;
  t->bucket_count = 0;
  t->size = 0;
  t->max_load_factor = 1.0f;
}

int main() {
  Table t;
  init_table(&t);
  if (t.max_load_factor != 1.0f) {
    return 1;
  }
  unsigned bits = 0;
  unsigned char* p = reinterpret_cast<unsigned char*>(&t.max_load_factor);
  bits = static_cast<unsigned>(p[0]) | (static_cast<unsigned>(p[1]) << 8) |
         (static_cast<unsigned>(p[2]) << 16) |
         (static_cast<unsigned>(p[3]) << 24);
  if (bits != 0x3f800000u) {
    return 2;
  }
  return 0;
}
