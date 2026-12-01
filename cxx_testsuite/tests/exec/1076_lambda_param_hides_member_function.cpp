// A lambda parameter named like a member function hides it inside the lambda
// body; no implicit `this` capture is involved.
struct Arena { int id; };
struct Msg {
  int New(Arena* a) const { return a->id; }
};
struct B {
  Arena fixed{1};
  Arena* arena() { return &fixed; }
  int Merge(Arena* arena, int n);
  template <typename F> int Visit(F f) { return f(2); }
  int Sync(const Msg* prototype) {
    Arena other{40};
    auto f = [prototype](Arena* arena, int extra) {
      return prototype->New(arena) + extra;
    };
    return f(&other, 2);
  }
};

// A parameter of the enclosing member function, used inside a generic lambda,
// hides the member function of the same name.
int B::Merge(Arena* arena, int n) {
  return Visit([&](auto k) { return arena->id + n + k; });
}

int main() {
  B b;
  Msg m;
  if (b.Sync(&m) != 42) return 1;
  Arena other{10};
  return b.Merge(&other, 5) == 17 ? 0 : 2;
}
