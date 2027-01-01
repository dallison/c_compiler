// RUN: -std=c++17 -O0
// EXPECT_EXIT: 0

// A pointer whose pointee is a small struct is still a pointer. Storing it
// must write the whole address, not the pointee's size.

struct Small {
  int x;
};

Small g{7};
Small* global_ptr;

struct Holder {
  Small* p;
  int n;
};

Holder holder;

int main() {
  global_ptr = &g;
  if (global_ptr != &g || global_ptr->x != 7) {
    return 1;
  }
  Small* local = &g;
  Small* copy = local;
  if (copy != &g || copy->x != 7) {
    return 2;
  }
  holder.p = &g;
  holder.n = 3;
  if (holder.p != &g || holder.p->x != 7 || holder.n != 3) {
    return 3;
  }
  return 0;
}
