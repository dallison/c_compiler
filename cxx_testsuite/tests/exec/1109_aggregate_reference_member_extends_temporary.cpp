// A temporary bound to a reference member by aggregate initialization from a
// braced-init-list lives as long as the aggregate ([class.temporary]/6),
// through nested aggregates and arrays with or without elided braces.  It is
// destroyed after the aggregate, in reverse order of construction, on every
// path out of the scope.  Temporaries that only compute a non-reference
// member, and temporaries bound by a parenthesized expression-list, still end
// with the full-expression.

static int events[64];
static int event_count = 0;

static void Record(int event) {
  if (event_count < 64) events[event_count++] = event;
}

struct K {
  K(int v) : v(v) { Record(v); }
  K(const K& o) : v(o.v) { Record(v); }
  ~K() {
    Record(-v);
    v = -1000;
  }
  int v;
};

struct Ref {
  const K& r;
};

struct TwoRefs {
  const K& a;
  int z;
  K&& b;
};

struct Outer {
  Ref ref;
  int z;
};

struct WithDestructor {
  const K& r;
  ~WithDestructor() { Record(99); }
};

static int Value(const K& k) { return k.v; }

static bool Expect(const int* expected, int count) {
  if (event_count != count) return false;
  for (int i = 0; i < count; i++) {
    if (events[i] != expected[i]) return false;
  }
  event_count = 0;
  return true;
}

__attribute__((noinline)) static int Basic() {
  {
    Ref a{K(1)};
    Ref b = {K(2)};
    if (a.r.v != 1 || b.r.v != 2) return 1;
    TwoRefs two{K(3), 7, K(4)};
    if (two.a.v != 3 || two.b.v != 4 || two.z != 7) return 2;
    const int during[] = {1, 2, 3, 4};
    if (!Expect(during, 4)) return 3;
  }
  const int after[] = {-4, -3, -2, -1};
  if (!Expect(after, 4)) return 4;
  return 0;
}

__attribute__((noinline)) static int Nested() {
  {
    Outer elided{K(5), 1};
    Outer braced{{K(6)}, Value(K(7))};
    if (elided.ref.r.v != 5 || braced.ref.r.v != 6 || braced.z != 7) return 11;
    Ref array[2]{{K(8)}, {K(9)}};
    if (array[0].r.v != 8 || array[1].r.v != 9) return 12;
    const int during[] = {5, 6, 7, -7, 8, 9};
    if (!Expect(during, 6)) return 13;
  }
  const int after[] = {-9, -8, -6, -5};
  if (!Expect(after, 4)) return 14;
  return 0;
}

__attribute__((noinline)) static int Order() {
  {
    WithDestructor w{K(10)};
    if (w.r.v != 10) return 21;
  }
  const int events_expected[] = {10, 99, -10};
  if (!Expect(events_expected, 3)) return 22;
  return 0;
}

__attribute__((noinline)) static int Loop(int n) {
  int sum = 0;
  for (int i = 0; i < n; i++) {
    Ref a{K(20 + i)};
    if (i == 1) continue;
    if (i == 2) break;
    sum += a.r.v;
  }
  Ref b{K(30)};
  if (n > 0) return sum + b.r.v;
  return 0;
}

template <class T>
__attribute__((noinline)) static int Template(T x) {
  Ref a{K(x)};
  return a.r.v;
}

__attribute__((noinline)) static int Paths() {
  if (Loop(5) != 50) return 31;
  const int loop[] = {20, -20, 21, -21, 22, -22, 30, -30};
  if (!Expect(loop, 8)) return 32;
  if (Template(40) != 40) return 33;
  const int templ[] = {40, -40};
  if (!Expect(templ, 2)) return 34;
  return 0;
}

__attribute__((noinline)) static int NotExtended() {
  {
    Ref paren(K(50));
    const int paren_events[] = {50, -50};
    if (!Expect(paren_events, 2)) return 41;
  }
  if (event_count != 0) return 42;
  Ref* allocated = new Ref{K(51)};
  const int new_events[] = {51, -51};
  if (!Expect(new_events, 2)) return 43;
  delete allocated;
  return 0;
}

int main() {
  if (int result = Basic()) return result;
  if (int result = Nested()) return result;
  if (int result = Order()) return result;
  if (int result = Paths()) return result;
  if (int result = NotExtended()) return result;
  return 0;
}
