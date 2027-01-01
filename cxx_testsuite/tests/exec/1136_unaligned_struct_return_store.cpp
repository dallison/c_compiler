// RUN: -std=c++17 -O0
// EXPECT_EXIT: 0

// An 8-byte struct with 4-byte alignment can live at a 4-aligned stack
// address. Storing the returned value must not use an 8-byte store.

struct Released {
  bool released;
  bool retired;
  int slot;
};

Released make_released(int slot) {
  Released r;
  r.released = true;
  r.retired = false;
  r.slot = slot;
  return r;
}

int use(int slot) {
  char a = 1;
  char b = 2;
  char c = 3;
  char d = 4;
  Released r = make_released(slot);
  if (!r.released || r.retired || r.slot != slot) {
    return 1;
  }
  return a + b + c + d == 10 ? 0 : 2;
}

int main() { return use(42); }
