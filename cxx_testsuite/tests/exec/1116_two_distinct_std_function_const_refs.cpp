// RUN: -std=c++26 -fno-exceptions
// EXPECT_EXIT: 0
//
// Two const std::function& parameters of different signatures must be passed
// in declaration order. DaveCC previously swapped them at the call site, so
// operator() branched through a null invoke pointer (davewm key delivery).
#include <functional>

static int g_bool = 0;
static int g_char = 0;

static void run(const std::function<void(bool)>& on_bool,
                const std::function<void(char)>& on_char) {
  on_bool(true);
  on_char('Z');
}

int main() {
  run([](bool b) { g_bool = b ? 11 : 0; }, [](char c) { g_char = static_cast<int>(c); });
  if (g_bool != 11) return 1;
  if (g_char != static_cast<int>('Z')) return 2;

  // Same types, opposite order of construction at the call site.
  g_bool = 0;
  g_char = 0;
  std::function<void(char)> fc = [](char c) { g_char = static_cast<int>(c) + 1; };
  std::function<void(bool)> fb = [](bool b) { g_bool = b ? 22 : 0; };
  run(fb, fc);
  if (g_bool != 22) return 3;
  if (g_char != static_cast<int>('Z') + 1) return 4;
  return 0;
}
