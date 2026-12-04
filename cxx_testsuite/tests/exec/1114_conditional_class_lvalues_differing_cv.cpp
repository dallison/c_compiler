// RUN: -std=c++26
// EXPECT_EXIT: 0

// [expr.cond]/4: `c ? lvalue : const_lvalue` of one class type is an lvalue
// of the const type. It names the selected object: no temporary is made, so
// nothing is copied bytewise and nothing extra is destroyed.

static int live = 0;

struct Tracked {
  Tracked() : self(this) { live++; }
  Tracked(const Tracked&) : self(this) { live++; }
  Tracked& operator=(const Tracked& other) {
    source_was_whole = other.self == &other;
    return *this;
  }
  ~Tracked() { live--; }

  const Tracked* self;
  bool source_was_whole = false;
};

static const Tracked& pick(bool first, Tracked& a, const Tracked& b) {
  return first ? a : b;
}

int main() {
  Tracked a;
  Tracked b;
  const Tracked& cb = b;
  volatile bool yes = true;
  bool first = yes;
  Tracked out;

  out = first ? a : cb;
  if (!out.source_was_whole || live != 3) {
    return 1;
  }
  out = !first ? a : cb;
  if (!out.source_was_whole || live != 3) {
    return 2;
  }
  if (&(first ? a : cb) != &a || &(!first ? a : cb) != &b) {
    return 3;
  }
  if (&(first ? cb : a) != &b || &(!first ? cb : a) != &a) {
    return 4;
  }
  if (&pick(true, a, b) != &a || &pick(false, a, b) != &b) {
    return 5;
  }
  return live == 3 ? 0 : 6;
}
