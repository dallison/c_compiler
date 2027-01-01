// RUN: -std=c++17 -O0
// EXPECT_EXIT: 0

// Assigning a small array to a pointer member decays to the array address.
// The store must write the whole pointer, not the array's byte size.

struct Iov {
  void* base;
  unsigned long len;
};

int main() {
  char buf[4];
  Iov iov{};
  iov.base = buf;
  iov.len = sizeof(buf);
  if (iov.base != buf) {
    return 1;
  }
  if (iov.len != 4) {
    return 2;
  }
  return 0;
}
