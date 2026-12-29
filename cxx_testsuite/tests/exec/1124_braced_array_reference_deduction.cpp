// RUN: -std=c++26
// EXPECT_EXIT: 0

#include <cstddef>

struct Entry {
  unsigned short tag;
  unsigned value;
};

constexpr Entry first{1, 2};
constexpr Entry make(unsigned value) { return {3, value}; }

template <std::size_t N>
bool check(const Entry (&entries)[N], unsigned expected) {
  unsigned result = N;
  for (std::size_t i = 0; i < N; ++i)
    result = result * 100 + entries[i].tag * 10 + entries[i].value;
  return result == expected;
}

template <class T, std::size_t N>
int sum(const T (&values)[N]) {
  int result = 0;
  for (std::size_t i = 0; i < N; ++i) result += values[i];
  return result;
}

int main() {
  if (!check({first}, 112)) return 1;
  if (!check({make(4)}, 134)) return 2;
  if (!check({first, {5, 6}, make(7)}, 3125637)) return 3;
  if (!check({{8, 9}, first}, 28912)) return 4;
  Entry named[] = {make(4), first};
  if (!check(named, 23412)) return 5;
  if (sum({1, 2, 3}) != 6) return 6;
  return 0;
}
