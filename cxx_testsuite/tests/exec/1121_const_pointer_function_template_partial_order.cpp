// RUN: -std=c++20
// EXPECT_EXIT: 0
// Partial ordering prefers `const T*` over `T*` for a pointer-to-const
// argument. Call deduction still lets `T*` bind a `const T*` argument when
// that is the only candidate. Phaser's C handle helper uses this pair.

template <class T>
int Pick(T*) {
  return 1;
}

template <class T>
int Pick(const T*) {
  return 2;
}

template <class Msg, class Opaque>
int AsHandle(Opaque*) {
  return 1;
}

template <class Msg, class Opaque>
int AsHandle(const Opaque*) {
  return 2;
}

struct Box {
  int value;
};

int main() {
  Box box;
  box.value = 7;
  Box* plain = &box;
  const Box* frozen = &box;
  if (Pick(plain) != 1) {
    return 1;
  }
  if (Pick(frozen) != 2) {
    return 2;
  }
  if (AsHandle<Box>(plain) != 1) {
    return 3;
  }
  if (AsHandle<Box>(frozen) != 2) {
    return 4;
  }
  return 0;
}
