// RUN: -O2
// Tail-call rewrite at -O2 must not assign through const (or reference)
// parameters.  Abseil's constexpr str_format parser uses
// `const char* const end` and recurses into another template specialization;
// rejecting the rewrite keeps those TUs compiling under -O2.
template <bool B>
constexpr int accumulate(int sum, const int step) {
  if (!B) {
    return accumulate<true>(sum + step, step);
  }
  return sum;
}

template <bool Positional>
constexpr const char* consume(const char* pos, const char* const end,
                              int* next_arg) {
  const char* const original = pos;
  if (!Positional) {
    *next_arg = -1;
    return consume<true>(original, end, next_arg);
  }
  return pos;
}

int main() {
  if (accumulate<false>(1, 2) != 3) {
    return 1;
  }
  int next = 0;
  const char* p = "x";
  if (consume<false>(p, p + 1, &next) != p) {
    return 2;
  }
  if (next != -1) {
    return 3;
  }
  return 0;
}
