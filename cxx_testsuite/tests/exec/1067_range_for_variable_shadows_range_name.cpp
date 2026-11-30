// The range-initializer of a range-based for is evaluated before the loop
// variable comes into scope, so the loop variable may have the name of the
// object it ranges over: `for (auto &name : name)` iterates the parameter
// `name`.  This is how AdAstra's `Client::DeleteParameters` is written.  The
// loop body sees the loop variable.
#include <string>
#include <vector>

struct Collector {
  std::vector<std::string> out;
  void add(const std::string &s) { out.push_back(s); }
};

static int Collect(const std::vector<std::string> &name) {
  Collector c;
  for (auto &name : name) {
    c.add(name);
  }
  return static_cast<int>(c.out.size());
}

static int Total(const std::vector<int> &values) {
  int sum = 0;
  for (int values : values) {
    sum += values;
  }
  return sum;
}

int main() {
  std::vector<std::string> names = {"a", "bb", "ccc"};
  if (Collect(names) != 3) return 1;
  if (Total({1, 2, 3, 4}) != 10) return 2;
  return 0;
}
