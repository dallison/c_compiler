// [dcl.link]: a declaration directly contained in a linkage specification is
// treated as if it contains `extern` when deciding whether it is a definition.
// `extern "C" char** environ;` (AdAstra's zygote) must name the C library's
// variable, not define a zero-initialized copy of it.
extern "C" char* tzname[2];

extern "C" const int kLimit;
extern "C" int counter;
extern "C" int Limit() { return kLimit + counter; }
extern "C" const int kLimit = 42;
int counter = 8;

extern "C" {
int braced_definition;
}

int main() {
  if (tzname[0] == nullptr || tzname[1] == nullptr) return 1;
  if (Limit() != 50) return 2;
  braced_definition = 3;
  return braced_definition == 3 ? 0 : 3;
}
