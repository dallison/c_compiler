// RUN: -std=c++26 -fno-exceptions
// EXPECT_EXIT: 0
//
// Range-for over a prvalue vector<string> whose elements need heap storage
// must keep the vector alive for the whole loop.  A regression here showed up
// in DaveOS /bin/sh as a freelist crash (FAR containing the string bytes)
// when expanding home=$HOME through ifs_split().

#include <string>
#include <vector>

static std::vector<std::string> make_fields() {
  std::string s;
  // Longer than DaveCC's SSO (15 payload chars) so the element owns a heap
  // buffer; a premature destructor frees that buffer while the loop still
  // reads it.
  const char* lit = "home=/home/dallison";
  for (const char* p = lit; *p != 0; ++p) {
    s.push_back(*p);
  }
  std::vector<std::string> out;
  out.push_back(s);
  return out;
}

int main() {
  int saw = 0;
  for (const std::string& f : make_fields()) {
    if (f.size() != 19) {
      return 1;
    }
    if (f[0] != 'h' || f[5] != '=' || f[6] != '/') {
      return 2;
    }
    saw++;
  }
  if (saw != 1) {
    return 3;
  }

  // Named temporary must keep working too.
  std::vector<std::string> fields = make_fields();
  for (size_t i = 0; i < fields.size(); i++) {
    if (fields[i].size() != 19) {
      return 4;
    }
  }
  return 0;
}
