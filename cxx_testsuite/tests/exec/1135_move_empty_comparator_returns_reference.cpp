// RUN: -std=c++17 -O0
// EXPECT_EXIT: 0

// std::move of a reference to an empty comparator must return the object's
// address. A one-byte reload of the reference slot truncates that pointer.

struct Empty {
  bool operator()(int a, int b) const { return a < b; }
};

Empty&& move_empty(Empty& x) {
  return static_cast<Empty&&>(x);
}

int call_moved(Empty& x) {
  Empty&& moved = move_empty(x);
  return moved(1, 2) ? 0 : 1;
}

int main() {
  Empty e;
  if (call_moved(e) != 0) {
    return 1;
  }
  Empty&& again = move_empty(e);
  return again(3, 1) ? 2 : 0;
}
