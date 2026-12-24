// RUN: -std=c++14 -O3
// EXPECT_EXIT: 0

using Address = unsigned char*;
volatile int observed;

__attribute__((noinline)) Address handler() {
  return reinterpret_cast<Address>(-1L);
}
__attribute__((noinline)) void notify(int event, int index) {
  observed = event + index;
}

int main() {
  long index = reinterpret_cast<long>(handler());
  notify(3, static_cast<int>(index));
  if (observed != 2) return 1;
  return index != -1L;
}
