// A range-for variable is still `auto` when the lambda is parsed. Deducing
// set_value<Str> must wait for e.name to have its actual type.
#include <string>
#include <string_view>
#include <vector>

struct Field { void Set(std::string_view) {} };
struct Sink {
  Field value_;
  template <typename Str> void set_value(Str value) { value_.Set(value); }
};
struct Reply { Sink* mutable_fs_string() { return nullptr; } };
struct Endpoint {
  template <typename Fn> void reply(int, Fn&& fn) { Reply r; fn(r); }
};
struct Ent { unsigned ino; std::string name; };
struct Svc {
  void b(Endpoint& ep) {
    std::vector<Ent> entries;
    for (const auto& e : entries) {
      ep.reply(0, [&](Reply& msg) { msg.mutable_fs_string()->set_value(e.name); });
    }
  }
};
void g(Endpoint& ep) { Svc s; s.b(ep); }

// Exercise the same deduction at runtime, including a nonzero member offset
// and a different captured reference on every iteration.
struct Recorder {
  std::string text;
  Recorder* sink() { return this; }
  template <typename Str> void append(Str value) {
    text += std::string_view(value);
  }
  void record(Endpoint& ep, const std::vector<Ent>& entries) {
    for (const auto& e : entries) {
      ep.reply(0, [&](Reply&) { sink()->append(e.name); });
    }
  }
};

int main() {
  Endpoint ep;
  g(ep);
  Recorder out;
  std::vector<Ent> entries{{1, "alpha"}, {2, "beta"}};
  out.record(ep, entries);
  return out.text == "alphabeta" ? 0 : 1;
}
