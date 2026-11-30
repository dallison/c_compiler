// Direct-initializing a scalar from one argument uses only the implicit
// conversions ([dcl.init]), so `std::is_constructible<int, const char*>` is
// false: `int(p)` does not reinterpret a pointer.  Overload resolution then
// rejects `optional<int>` for a string literal, which is how AdAstra's
// `WriteFile(path, "member")` selects `WriteFile(path, optional<string>)`.
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>

static_assert(!std::is_constructible<int, const char *>::value, "");
static_assert(!std::is_constructible<int32_t, const char(&)[7]>::value, "");
static_assert(!std::is_constructible<int64_t, const char *>::value, "");
static_assert(!std::is_constructible<float, const char *>::value, "");
static_assert(!std::is_constructible<int *, int>::value, "");

// Constructions that are valid stay valid.
static_assert(std::is_constructible<int, long>::value, "");
static_assert(std::is_constructible<double, float>::value, "");
static_assert(std::is_constructible<bool, const char *>::value, "");
static_assert(std::is_constructible<int *, std::nullptr_t>::value, "");
static_assert(std::is_constructible<const char *, const char(&)[7]>::value, "");

// Direct-initialization of a scalar from a class may use an explicit
// conversion function of that class.
struct Explicit {
  explicit operator int() const { return 9; }
};
static_assert(std::is_constructible<int, Explicit>::value, "");

static int Write(int fd, std::optional<std::string> line) {
  return line.has_value() ? static_cast<int>(line->size()) : -1;
}
static int Write(int fd, std::optional<int32_t> value) {
  return value.has_value() ? 100 : -2;
}

int main() {
  if (Write(0, "member") != 6) return 1;
  if (Write(0, std::optional<int32_t>(4)) != 100) return 2;
  return 0;
}
