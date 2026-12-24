// RUN: -std=c++14 -O3
// EXPECT_EXIT: 0

__attribute__((noinline)) bool positive(float x) { return x > 0; }
__attribute__((noinline)) int to_int(float x) {
  return positive(x) ? static_cast<int>(x) : 0;
}
__attribute__((noinline)) long to_long(float x) {
  return positive(x) ? static_cast<long>(x) : 0;
}
__attribute__((noinline)) long from_stack(
    float, float, float, float, float, float, float, float, float x) {
  return static_cast<long>(x);
}
int main() {
  if (to_int(9.5f) != 9) return 1;
  if (to_long(31.25f) != 31) return 2;
  if (from_stack(0, 0, 0, 0, 0, 0, 0, 0, 7.5f) != 7) return 3;
  return 0;
}
