// RUN: -std=c++26
// EXPECT_EXIT: 0

#include <cstddef>
#include <expected>
#include <initializer_list>

enum class Err : int { Ok = 0, Bad = 1 };
using Status = std::expected<void, Err>;

// `T{}` with an empty list value-initializes through the default constructor
// ([dcl.init.list]). A constructor that takes an initializer_list in a later
// position is not an initializer-list constructor and must not capture `{}`.
struct Tag {};
struct SecondParam {
  constexpr SecondParam() : count(100) {}
  constexpr SecondParam(int) : count(200) {}
  constexpr explicit SecondParam(Tag, std::initializer_list<int> il)
      : count(il.size()) {}
  std::size_t count;
};

// A true initializer-list constructor (first parameter) still takes the list.
struct FirstParam {
  constexpr FirstParam() : count(7) {}
  constexpr FirstParam(std::initializer_list<int> il) : count(il.size()) {}
  std::size_t count;
};

constexpr Status make_status() { return Status{}; }

constexpr bool compare_status() {
  Status s = make_status();
  return s == Status{};
}

constexpr bool unexpected_is_not_empty() {
  Status failed = std::unexpected(Err::Bad);
  return !(failed == Status{});
}

static_assert(make_status().has_value());
static_assert(compare_status());
static_assert(unexpected_is_not_empty());
static_assert(SecondParam{}.count == 100);
static_assert(SecondParam{Tag{}, {1, 2, 3}}.count == 3);
static_assert(FirstParam{}.count == 7);
static_assert(FirstParam{1, 2}.count == 2);

int main() {
  if (!make_status().has_value()) {
    return 1;
  }
  if (!compare_status()) {
    return 2;
  }
  if (!unexpected_is_not_empty()) {
    return 3;
  }
  if (SecondParam{}.count != 100) {
    return 4;
  }
  if (SecondParam{Tag{}, {1, 2, 3}}.count != 3) {
    return 5;
  }
  if (FirstParam{}.count != 7) {
    return 6;
  }
  if (FirstParam{1, 2}.count != 2) {
    return 7;
  }
  return 0;
}
