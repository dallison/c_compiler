// RUN: -std=c++20
// EXPECT_EXIT: 0

#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

int main() {
  using It = std::istreambuf_iterator<char>;
  const char* tmp = std::getenv("TMPDIR");
  const std::string path = std::string(tmp ? tmp : "/tmp") + "/davecc_istreambuf_iterator_1129.bin";
  const char bytes[] = {'a', '\0', ' ', '\n', char(0xff), 'z'};
  {
    std::ofstream out(path.c_str(), std::ios::binary);
    if (!out.write(bytes, sizeof(bytes))) return 1;
  }
  std::ifstream in(path.c_str(), std::ios::binary);
  if (!in.is_open()) return 2;
  std::string contents((std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
  in.close();
  std::remove(path.c_str());
  if (contents != std::string(bytes, sizeof(bytes))) return 3;

  std::istringstream empty("");
  if (It(empty) != It()) return 4;
  std::istringstream source("ab");
  std::istringstream other("x");
  It it(source.rdbuf());
  if (it != It(other)) return 5;  // Both non-end, regardless of value.
  if (*it != 'a' || *it++ != 'a') return 6;
  if (*it != 'b' || ++it != It()) return 7;
  if (it != std::default_sentinel) return 8;
  return 0;
}
