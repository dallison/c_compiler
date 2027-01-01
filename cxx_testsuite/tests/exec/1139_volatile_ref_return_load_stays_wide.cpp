// RUN: -std=c++17 -O2
// EXPECT_EXIT: 0

// A helper that returns volatile T& is the usual MMIO accessor.  Reading
// that reference is a volatile load and must stay a single wide access.

volatile unsigned int g_reg = 0x11223344u;

volatile unsigned int& mmio() { return g_reg; }

int main() {
  unsigned int v = mmio();
  if (v != 0x11223344u) {
    return 1;
  }
  mmio() = 0xaabbccddu;
  if (g_reg != 0xaabbccddu) {
    return 2;
  }
  return 0;
}
