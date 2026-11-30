// A conversion function that returns a reference (`operator const X&()`) is a
// user-defined conversion to `X` as well: the lvalue it yields is of type
// `const X` ([class.conv.fct]).  Overload resolution must consider it when the
// name has several candidates.  This is how `std::filesystem::directory_entry`
// (`operator const path&()`) passes to `is_directory(const path&)` among the
// `is_directory(file_status)` and `is_directory(const path&, error_code&)`
// overloads.

struct X {
  int v = 7;
};

struct Y {
  X x;
  operator const X&() const noexcept { return x; }
};

struct S {
  int z = 0;
};

int f(S s) { return s.z; }
int f(const X& a) { return a.v; }

int main() {
  Y y;
  if (f(y) != 7) return 1;

  const Y cy{};
  if (f(cy) != 7) return 2;
  return 0;
}
