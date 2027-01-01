// RUN: -std=c++17
// EXPECT_EXIT: 0

// An unaligned 64-bit load is assembled from bytes. Each byte must be
// zero-extended; sign-extending a byte >= 0x80 corrupts the reconstructed
// value, including kernel pointers whose high bytes are 0xff.

unsigned long load_unaligned(unsigned char* p) {
  return *reinterpret_cast<unsigned long*>(p + 1);
}

void store_unaligned(unsigned char* p, unsigned long v) {
  *reinterpret_cast<unsigned long*>(p + 1) = v;
}

int main() {
  unsigned char buf[16];
  for (int i = 0; i < 16; i++) {
    buf[i] = static_cast<unsigned char>(0x80 + i);
  }
  unsigned long got = load_unaligned(buf);
  unsigned long expect = 0;
  for (int i = 0; i < 8; i++) {
    expect |= static_cast<unsigned long>(buf[i + 1]) << (i * 8);
  }
  if (got != expect) {
    return 1;
  }
  store_unaligned(buf, 0xffffff80401234f0UL);
  if (buf[1] != 0xf0 || buf[4] != 0x40 || buf[8] != 0xff) {
    return 2;
  }
  if (load_unaligned(buf) != 0xffffff80401234f0UL) {
    return 3;
  }
  return 0;
}
