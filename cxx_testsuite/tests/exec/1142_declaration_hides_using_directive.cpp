// RUN: -std=c++17
// EXPECT_EXIT: 0

// A using-directive does not declare names in this scope ([namespace.udir]).
// A later declaration of the same name is valid, and unqualified lookup in
// this scope finds that declaration.  Other imported names stay visible.

namespace Regs {
constexpr unsigned kTrbStopEndpoint = 1;
constexpr unsigned kOther = 7;
typedef int Number;
}

namespace {
using namespace Regs;
constexpr unsigned kTrbStopEndpoint = 15;
typedef long Number;

int read() {
  Number extra = 0;
  return (int)kTrbStopEndpoint + (int)kOther + (int)extra;
}
}

int block_scope() {
  using namespace Regs;
  constexpr unsigned kTrbStopEndpoint = 15;
  return (int)kTrbStopEndpoint + (int)kOther;
}

int main() {
  if (read() != 22) {
    return 1;
  }
  if (block_scope() != 22) {
    return 2;
  }
  return 0;
}
