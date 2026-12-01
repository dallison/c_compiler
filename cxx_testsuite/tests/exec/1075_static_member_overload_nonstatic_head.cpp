// An unqualified call inside a static member function must find the static
// overload even when the first-declared overload of that name is non-static.
struct S {
  bool IsD() const;
  static bool IsD(int x);
  static int Pick(int x);
  int v = 0;
};

bool S::IsD() const { return v == 0; }
bool S::IsD(int x) { return x == 0; }
int S::Pick(int x) { return IsD(x) ? 7 : 3; }

int main() {
  if (S::Pick(0) != 7) return 1;
  if (S::Pick(5) != 3) return 2;
  S s;
  if (!s.IsD()) return 3;
  return 0;
}
