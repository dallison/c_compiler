// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0
static int live;
static int destroyed;
struct Handle {
  Handle() { ++live; }
  ~Handle() { --live; ++destroyed; }
};
struct Iterator {
  Handle handle;
  int i;
  Iterator() : i(0) {}
  int next() { return i++ < 2; }
};

static int early() {
  for (Iterator it; it.next();) return live;
  return -1;
}

int main() {
  for (Iterator it; int ok = it.next();) {
    if (!ok || live != 1) return 1;
    continue;
  }
  if (live || destroyed != 1) return 2;
  for (Iterator it; it.next();) break;
  if (live || destroyed != 2) return 3;
  if (early() != 1 || live || destroyed != 3) return 4;
  for (Iterator it; false;) return 5;
  if (live || destroyed != 4) return 6;
  return 0;
}
