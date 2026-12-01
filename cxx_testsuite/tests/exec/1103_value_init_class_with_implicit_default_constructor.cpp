// [dcl.init.general]/9: value-initializing a class whose default constructor
// is not user-provided zero-fills the object and then default-initializes it.
// That covers `T()`, `T{}` and `T x{}`: a polymorphic class still gets its
// vptrs (including the one in a secondary base and in a member of an
// aggregate), members the constructor leaves alone read as zero, and members
// and bases with constructors are still constructed.

struct Visitor {
  virtual int Visit() const = 0;
};

struct Impl : Visitor {
  int x;
  int Visit() const override { return 10 + x; }
};

struct Outer {
  Impl m;
  int y;
};

struct Second {
  virtual int SecondValue() const { return 1; }
  int s;
};

struct Multi : Visitor, Second {
  int Visit() const override { return 30 + s; }
  int SecondValue() const override { return 2; }
};

struct Counter {
  Counter() : count(3) {}
  int count;
};

struct Private {
  int Get() const { return hidden + counter.count; }

 private:
  int hidden;

 public:
  Counter counter;
};

struct Defaulted {
  Defaulted() = default;
  explicit Defaulted(int value) : value(value) {}
  int Get() const { return value; }

 private:
  int value;
};

class Literal {
 public:
  constexpr int Get() const { return a + b; }

 private:
  int a;
  int b = 4;
};

constexpr int ConstantValueInit() {
  Literal literal{};
  return literal.Get();
}
static_assert(ConstantValueInit() == 4);

struct VirtualBase {
  VirtualBase() : v(7) {}
  int v;
};

struct WithVirtualBase : virtual VirtualBase {
  int own;
  int Get() const { return v + own; }
};

struct PolymorphicVirtualBase : virtual VirtualBase {
  virtual int Get() const { return v + own; }
  int own;
};

static int Accept(const Visitor& visitor) { return visitor.Visit(); }
static int AcceptSecond(const Second& second) { return second.SecondValue(); }

Impl global_impl = Impl();
Outer global_outer = Outer();
constexpr Impl kConstantImpl = Impl();

template <class T>
__attribute__((noinline)) int ValueInitInTemplate() {
  T value{};
  return value.Get();
}

template <class T>
__attribute__((noinline)) int ValueInitTemporaryInTemplate() {
  return T{}.Get();
}

__attribute__((noinline)) static void Dirty() {
  volatile unsigned char bytes[512];
  for (int i = 0; i < 512; i++) bytes[i] = 0x55;
}

__attribute__((noinline)) static int Temporaries() {
  if (Accept(Impl()) != 10) return 1;
  if (Accept(Impl{}) != 10) return 2;
  if (Accept(Multi()) != 30 || AcceptSecond(Multi{}) != 2) return 3;
  if (Accept(Outer{}.m) != 10) return 4;
  if (WithVirtualBase{}.Get() != 7 || WithVirtualBase().Get() != 7) return 5;
  if (PolymorphicVirtualBase{}.Get() != 7) return 6;
  if (PolymorphicVirtualBase().Get() != 7) return 7;
  if (ValueInitTemporaryInTemplate<PolymorphicVirtualBase>() != 7) return 8;
  return 0;
}

__attribute__((noinline)) static int NamedObjects() {
  Impl impl{};
  if (Accept(impl) != 10) return 11;
  Impl copied = Impl();
  if (Accept(copied) != 10) return 12;
  Outer outer = Outer();
  if (Accept(outer.m) != 10 || outer.y != 0) return 13;
  Outer braced{};
  if (Accept(braced.m) != 10 || braced.y != 0) return 14;
  Multi multi{};
  if (Accept(multi) != 30 || AcceptSecond(multi) != 2) return 15;
  Impl array[2]{};
  if (Accept(array[0]) != 10 || Accept(array[1]) != 10) return 16;
  WithVirtualBase with_virtual_base = WithVirtualBase{};
  if (with_virtual_base.Get() != 7) return 17;
  PolymorphicVirtualBase polymorphic = PolymorphicVirtualBase();
  if (polymorphic.Get() != 7) return 18;
  return 0;
}

__attribute__((noinline)) static int NonPolymorphic() {
  Private with_private{};
  if (with_private.Get() != 3) return 21;
  Defaulted defaulted{};
  if (defaulted.Get() != 0) return 22;
  Literal literal{};
  if (literal.Get() != 4) return 23;
  WithVirtualBase with_virtual_base{};
  if (with_virtual_base.Get() != 7) return 24;
  if (ValueInitInTemplate<Private>() != 3) return 25;
  if (ValueInitInTemplate<Defaulted>() != 0) return 26;
  return 0;
}

int main() {
  if (Accept(global_impl) != 10 || Accept(global_outer.m) != 10) return 31;
  if (Accept(kConstantImpl) != 10) return 32;
  Dirty();
  if (int result = Temporaries()) return result;
  Dirty();
  if (int result = NamedObjects()) return result;
  Dirty();
  if (int result = NonPolymorphic()) return result;
  return 0;
}
