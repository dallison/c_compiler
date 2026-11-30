// An opaque-enum-declaration (`enum E : int;`) declares E in the innermost
// declarative region.  An enum of the same name in an enclosing namespace is a
// different entity, so the declaration must not be rejected as redeclaring it
// with different scopedness.  This is how protobuf's generated headers declare
// `enum AdminState : int;` in `adastra::proto` while `adastra` already has an
// `enum class AdminState`.

namespace outer {
enum class State { kA, kB };
namespace inner {
enum State : int;
enum State : int { kX = 1, kY = 2 };
}  // namespace inner
}  // namespace outer

namespace outer2 {
enum class Mode { kA };
namespace proto {
enum Mode : int;
enum Mode : int { kP = 3 };
}  // namespace proto
}  // namespace outer2

namespace outer3 {
enum class Kind { kA };
namespace inner3 {
// A definition with no earlier declaration also declares a new enum here.
enum Kind : int { kZ = 5 };
}  // namespace inner3
}  // namespace outer3

int main() {
  outer::inner::State s = outer::inner::kY;
  outer2::proto::Mode m = outer2::proto::kP;
  if (static_cast<int>(s) != 2) return 1;
  if (static_cast<int>(m) != 3) return 2;
  if (static_cast<int>(outer3::inner3::kZ) != 5) return 3;
  // The outer scoped enums are unaffected.
  if (static_cast<int>(outer::State::kB) != 1) return 4;
  return 0;
}
