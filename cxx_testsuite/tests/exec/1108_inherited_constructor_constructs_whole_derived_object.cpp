// A constructor inherited by `using Base::Base` initializes the whole derived
// object ([class.inhctor.init]): virtual bases, other bases, the derived
// vptr and default member initializers, with the arguments forwarded to the
// base constructor.  A constructor the derived class declares hides an
// inherited one with the same parameters in either declaration order, and
// is preferred when only the parameters receiving arguments match
// ([over.match.best]/2.7).

#include <type_traits>

static int destroyed = 0;

struct Base {
  Base(int x, int y = 2) : b(x * 10 + y) {}
  Base() : b(-1) {}
  virtual int Kind() const { return 1; }
  int b;
};

struct Members : Base {
  using Base::Base;
  int n = 3;
};

struct Overrides : Base {
  using Base::Base;
  int Kind() const override { return 2; }
};

struct Other {
  Other() : o(4) {}
  int o;
};

struct TwoBases : Other, Base {
  using Base::Base;
  int m = 5;
};

struct Multi : Members {
  using Members::Members;
  int c = 6;
};

struct V {
  V(int v) : v(v) {}
  V() : v(-1) {}
  int v;
};

struct InheritsVirtual : virtual V {
  using V::V;
  int k = 2;
};

struct MostDerived : InheritsVirtual {
  MostDerived() : InheritsVirtual(3) {}
};

struct OtherVirtual : virtual V, Base {
  using Base::Base;
};

struct DeclaredAfter : Base {
  using Base::Base;
  DeclaredAfter(int x, int y) : Base(0, x + y) {}
};

struct DeclaredBefore : Base {
  DeclaredBefore(int x, int y) : Base(0, x * y) {}
  using Base::Base;
};

struct Shorter : Base {
  using Base::Base;
  Shorter(int x) : Base(x, 9) {}
};

struct Literal {
  constexpr Literal(int x) : x(x) {}
  int x;
};

struct LiteralDerived : Literal {
  using Literal::Literal;
  int y = 2;
};

constexpr LiteralDerived kLiteral(3);
static_assert(kLiteral.x + kLiteral.y == 5);

struct TemplateConstructor {
  template <class U>
  TemplateConstructor(U u, U v) : t(int(u) + int(v)) {}
  int t;
};

struct InheritsTemplate : TemplateConstructor {
  using TemplateConstructor::TemplateConstructor;
};

template <class T>
struct DerivedTemplate : Base {
  using Base::Base;
  T t = T(6);
};

template <class T>
struct BaseTemplate {
  BaseTemplate(T x) : tb(x) {}
  T tb;
};

template <class T>
struct FromBaseTemplate : BaseTemplate<T> {
  using BaseTemplate<T>::BaseTemplate;
  int m = 3;
};

struct MoveOnly {
  MoveOnly(int v) : v(v) {}
  MoveOnly(MoveOnly&& o) : v(o.v) { o.v = 0; }
  MoveOnly(const MoveOnly&) = delete;
  int v;
};

struct TakesMoveOnly {
  TakesMoveOnly(MoveOnly m) : m(static_cast<MoveOnly&&>(m)) {}
  TakesMoveOnly(const int& a, int&& b) : m(a + b) {}
  MoveOnly m;
};

struct ForwardsMoveOnly : TakesMoveOnly {
  using TakesMoveOnly::TakesMoveOnly;
};

struct Explicit {
  explicit Explicit(int x) : x(x) {}
  int x;
};

struct InheritsExplicit : Explicit {
  using Explicit::Explicit;
};

struct Destroyed : Base {
  using Base::Base;
  ~Destroyed() { ++destroyed; }
};

// Value-initialization zero-fills a class that declares no constructor of its
// own before default-constructing it, even through an inherited `Base()`.
struct ValueInit : Base {
  using Base::Base;
  int m;
};

struct ValueInitVirtual : virtual V {
  using V::V;
  int m;
};

static_assert(std::is_constructible_v<Members, int>);
static_assert(std::is_convertible_v<int, Members>);
static_assert(std::is_constructible_v<InheritsExplicit, int>);
static_assert(!std::is_convertible_v<int, InheritsExplicit>);

__attribute__((noinline)) static void Dirty() {
  volatile unsigned char bytes[512];
  for (int i = 0; i < 512; i++) bytes[i] = 0x55;
}

__attribute__((noinline)) static int TakeMembers(Members m) { return m.b + m.n; }
__attribute__((noinline)) static int KindOf(const Base& b) { return b.Kind(); }

__attribute__((noinline)) static int WholeObject() {
  Members members(4);
  if (members.b != 42 || members.n != 3) return 1;
  Members defaulted;
  if (defaulted.b != -1 || defaulted.n != 3) return 2;
  Members copied = 7;
  if (copied.b != 72 || copied.n != 3) return 3;
  if (TakeMembers(5) != 55) return 4;
  Overrides overrides(1, 1);
  if (KindOf(overrides) != 2 || overrides.b != 11) return 5;
  TwoBases two(2);
  if (two.o != 4 || two.b != 22 || two.m != 5) return 6;
  Multi multi(5, 6);
  if (multi.b != 56 || multi.n != 3 || multi.c != 6) return 7;
  Members* allocated = new Members(8);
  int value = allocated->b + allocated->n;
  delete allocated;
  if (value != 85) return 8;
  Members braced{9};
  if (braced.b != 92 || braced.n != 3) return 9;
  return 0;
}

__attribute__((noinline)) static int VirtualBases() {
  InheritsVirtual inherits(9);
  if (inherits.v != 9 || inherits.k != 2) return 11;
  // The inherited constructor does not initialize the virtual base of a
  // more-derived object; MostDerived default-constructs it.
  MostDerived most;
  if (most.v != -1 || most.k != 2) return 12;
  OtherVirtual other(3, 4);
  if (other.v != -1 || other.b != 34) return 13;
  return 0;
}

__attribute__((noinline)) static int Hiding() {
  DeclaredAfter after(2, 3);
  if (after.b != 5) return 21;
  DeclaredBefore before(2, 3);
  if (before.b != 6) return 22;
  Shorter shorter(1);
  if (shorter.b != 19) return 23;
  Shorter longer(1, 3);
  if (longer.b != 13) return 24;
  return 0;
}

__attribute__((noinline)) static int Forwarding() {
  if (kLiteral.x != 3) return 31;
  InheritsTemplate from_int(4, 5);
  InheritsTemplate from_double(2.5, 1.5);
  if (from_int.t != 9 || from_double.t != 3) return 32;
  DerivedTemplate<int> derived_template(1);
  if (derived_template.b != 12 || derived_template.t != 6) return 33;
  FromBaseTemplate<int> from_int_base(7);
  FromBaseTemplate<long> from_long_base(8);
  if (from_int_base.tb + from_int_base.m != 10) return 34;
  if (from_long_base.tb + from_long_base.m != 11) return 35;
  MoveOnly source(5);
  ForwardsMoveOnly moved(static_cast<MoveOnly&&>(source));
  if (moved.m.v != 5 || source.v != 0) return 36;
  int a = 3;
  ForwardsMoveOnly refs(a, 4);
  if (refs.m.v != 7) return 37;
  InheritsExplicit inherits_explicit(6);
  if (inherits_explicit.x != 6) return 38;
  {
    Destroyed d(1);
    Destroyed e(2, 3);
    if (d.b + e.b != 35) return 39;
  }
  if (destroyed != 2) return 40;
  return 0;
}

__attribute__((noinline)) static int ValueInitialization() {
  ValueInit a = ValueInit();
  ValueInit b{};
  if (a.m != 0 || a.b != -1 || b.m != 0 || b.b != -1) return 51;
  ValueInitVirtual c = ValueInitVirtual();
  ValueInitVirtual d{};
  if (c.m != 0 || c.v != -1 || d.m != 0 || d.v != -1) return 52;
  ValueInit* allocated = new ValueInit();
  int value = allocated->m;
  delete allocated;
  if (value != 0) return 53;
  return 0;
}

int main() {
  Dirty();
  if (int result = WholeObject()) return result;
  Dirty();
  if (int result = VirtualBases()) return result;
  Dirty();
  if (int result = Hiding()) return result;
  Dirty();
  if (int result = Forwarding()) return result;
  Dirty();
  if (int result = ValueInitialization()) return result;
  return 0;
}
