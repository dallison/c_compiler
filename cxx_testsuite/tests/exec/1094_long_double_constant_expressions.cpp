// `long double` values in constant expressions: conversions to and from
// `double`, `float` and integers, constexpr calls and user-defined literals
// returning `long double` (the shape of a units library's `2_hz`).
namespace units {
constexpr long double operator""_hz(long double f) { return f; }
constexpr long double operator""_khz(long double f) { return f * 1000; }
constexpr long double operator""_hz(unsigned long long f) { return f; }
constexpr long double operator""_khz(unsigned long long f) { return f * 1000; }
}  // namespace units

constexpr long double Widen(unsigned long long f) { return f; }

struct Rate {
  long double hz;
};

constexpr Rate kRate{12.5L};
constexpr long double kTable[] = {1.25L, 2.5L};

double global_from_long_double = (long double)2.0;

int main() {
  using namespace units;
  constexpr double a = 2_hz;
  constexpr double b = 1.5_hz;
  constexpr double c = 2_khz;
  constexpr double d = 0.5_khz;
  static_assert(a == 2.0 && b == 1.5 && c == 2000.0 && d == 500.0);
  constexpr long double e = Widen(3);
  constexpr double f = (long double)2.0;
  constexpr float g = 2.25L;
  constexpr int h = (int)7.75L;
  constexpr unsigned long long i = 9.0L;
  static_assert(e == 3.0L && f == 2.0 && g == 2.25f && h == 7 && i == 9);
  static_assert(kRate.hz == 12.5L && kTable[1] == 2.5L);
  static_assert(2.0L ? true : false);
  static_assert(!0.0L);
  if ((int)(a + b + c + d) != 2503) return 1;
  if (global_from_long_double != 2.0) return 2;
  if ((int)(kRate.hz * 2) != 25) return 3;
  return 0;
}
