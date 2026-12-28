// RUN: -std=c++26
// EXPECT_EXIT: 0

// Returning `inlined_helper(...) ? ok : err` builds the helper's by-value
// class parameter while the caller's struct-return slot is the current
// destination.  That parameter must still be constructed in its own
// temporary; writing it into the return slot leaves the helper reading an
// uninitialized object.

#include <cstdint>
#include <expected>
#include <string_view>

enum class Err : int { Ok = 0, Bad = 1 };
using Status = std::expected<void, Err>;

struct Obj {
  std::uint64_t mem_max;
  std::uint64_t mem_high;
};

static bool parse_u64(std::string_view v, std::uint64_t* out) {
  if (v.empty() || out == nullptr) {
    return false;
  }
  std::uint64_t n = 0;
  for (char c : v) {
    if (c < '0' || c > '9') {
      return false;
    }
    n = n * 10 + static_cast<std::uint64_t>(c - '0');
  }
  *out = n;
  return true;
}

static bool parse_limit(std::string_view v, std::uint64_t* out) {
  if (v == "max") {
    *out = ~std::uint64_t{0};
    return true;
  }
  return parse_u64(v, out);
}

static Status apply(Obj* c, int kind, std::string_view v) {
  switch (kind) {
    case 1:
      return v == "domain" ? Status{} : std::unexpected(Err::Bad);
    case 2: {
      std::uint64_t n = 0;
      if (!parse_limit(v, &n)) {
        return std::unexpected(Err::Bad);
      }
      c->mem_high = n;
      return {};
    }
    case 3:
      return parse_limit(v, &c->mem_max) ? Status{} : std::unexpected(Err::Bad);
    default:
      return std::unexpected(Err::Bad);
  }
}

int main() {
  Obj o{0, 0};
  Status a = apply(&o, 3, "max");
  if (!a || o.mem_max != ~std::uint64_t{0}) {
    return 1;
  }
  Status b = apply(&o, 2, "12");
  if (!b || o.mem_high != 12) {
    return 2;
  }
  Status c = apply(&o, 1, "domain");
  if (!c) {
    return 3;
  }
  Status e = apply(&o, 3, "99");
  if (!e || o.mem_max != 99) {
    return 4;
  }
  return 0;
}
