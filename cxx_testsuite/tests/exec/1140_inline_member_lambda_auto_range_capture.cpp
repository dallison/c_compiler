// RUN: -std=c++17 -O0
// EXPECT_EXIT: 0

// An inline member can analyze a lambda while a range-for `const auto&`
// capture is still undeduced.  The capture field must be refreshed from
// the deduced element type so a member-function template can take `e.name`.

#include <string>
#include <vector>

struct DirEnt {
  std::string name;
  unsigned ino;
};

struct Str {
  template <typename T>
  void set_value(T value) {
    stored = value;
  }
  std::string stored;
};

struct Reply {
  Str* mutable_fs_string() { return &s; }
  Str s;
};

template <class Fill>
void reply(Fill&& fill) {
  Reply msg;
  fill(msg);
}

struct Svc {
  std::string found;

  void f(const std::vector<DirEnt>* entries, unsigned child) {
    for (const auto& e : *entries) {
      if (e.ino == child) {
        reply([&](Reply& msg) {
          msg.mutable_fs_string()->set_value(e.name);
          found = msg.s.stored;
        });
        return;
      }
    }
  }
};

int main() {
  std::vector<DirEnt> v{{"alpha", 1}, {"beta", 2}};
  Svc s;
  s.f(&v, 2);
  if (s.found != "beta") {
    return 1;
  }
  return 0;
}
