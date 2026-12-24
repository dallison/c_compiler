// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0
#include <cstdio>
#include <cstring>

int main() {
  // Two long scansets with a suppressed separator, as used by HotSpot.
  char format[640];
  char* p = format;
  for (int i = 0; i < 2; ++i) {
    if (i) {
      std::strcpy(p, "%*[ ]");
      p += 5;
    }
    std::strcpy(p, "%255[*");
    p += 6;
    for (int c = 1; c <= 239; ++c) {
      if (c != '\t' && c != ' ' && c != '(' && c != ')' && c != '.' &&
          c != '/' && c != '[' && c != ']') *p++ = (char)c;
    }
    if (!i) *p++ = '/';
    *p++ = ']';
  }
  std::strcpy(p, "%n");
  char a[256], b[256];
  int n = -1;
  if (std::sscanf("a/b  run()", format, a, b, &n) != 2 ||
      std::strcmp(a, "a/b") || std::strcmp(b, "run") || n != 8) return 1;
  if (std::sscanf("]-x", "%2[]-]%c", a, b) != 2 ||
      std::strcmp(a, "]-") || *b != 'x') return 2;
  if (std::sscanf("\xff\xfe", "%2[\x80-\xff]%n", a, &n) != 1 ||
      n != 2 || std::strcmp(a, "\xff\xfe")) return 3;
  if (std::sscanf("abc", "%255[^!]", a) != 1 || std::strcmp(a, "abc")) return 4;
  if (std::sscanf("!", "%[a-z]", a) != 0 || std::strcmp(a, "abc")) return 5;
  if (std::sscanf("", "%[a-z]", a) != EOF) return 6;
  if (std::sscanf("   ", "%*[ ]%n%c", &n, a) != 0 || n != 3) return 7;
  if (std::sscanf("%4", "%%%d", &n) != 1 || n != 4) return 8;
  return 0;
}
