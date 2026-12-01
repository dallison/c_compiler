// The constructors of a class with a virtual base take a hidden flag saying
// whether they construct the complete object.  A temporary made by a functional
// cast (`T(args)`, `T{}`) or by a conversion through a converting constructor
// is a complete object: it passes the flag, its virtual base is constructed,
// and the source arguments still reach the declared parameters.

struct Base {
  Base() : base(7) {}
  explicit Base(int b) : base(b) {}
  int base;
};

struct Defaulted : virtual Base {
  Defaulted(int x = 3) : x(x) {}
  int Get() const { return base + x; }
  int x;
};

struct UserDefault : virtual Base {
  UserDefault() : x(5) {}
  int Get() const { return base + x; }
  int x;
};

struct Two : virtual Base {
  Two(int a, int b) : Base(1), x(a * 10 + b) {}
  Two(const Two& other) : Base(2), x(other.x + 1) {}
  int Get() const { return base + x; }
  int x;
};

struct Derived : Two {
  Derived() : Base(2), Two(3, 4) {}
};

struct FromString : virtual Base {
  FromString(const char* s) : x(s[0] - 'a') {}
  int Get() const { return base + x; }
  int x;
};

struct FromDouble : virtual Base {
  FromDouble(double d) : x(static_cast<int>(d * 2)) {}
  int Get() const { return base + x; }
  int x;
};

struct FromAny : virtual Base {
  template <class U>
  FromAny(U u) : x(static_cast<int>(sizeof(U)) + static_cast<int>(u)) {}
  int Get() const { return base + x; }
  int x;
};

__attribute__((noinline)) static int TakeDefaulted(Defaulted d) {
  return d.Get();
}
__attribute__((noinline)) static int TakeTwo(const Two& t) { return t.Get(); }
__attribute__((noinline)) static int TakeString(FromString s) {
  return s.Get();
}
__attribute__((noinline)) static int TakeDouble(const FromDouble& d) {
  return d.Get();
}
__attribute__((noinline)) static int TakeAny(FromAny a) { return a.Get(); }
__attribute__((noinline)) static Defaulted ReturnDefaulted() { return 4; }
__attribute__((noinline)) static FromString ReturnString() { return "c"; }

template <class T, class... Args>
__attribute__((noinline)) int Construct(Args... args) {
  return T(args...).Get();
}

__attribute__((noinline)) static void Dirty() {
  volatile unsigned char bytes[512];
  for (int i = 0; i < 512; i++) bytes[i] = 0x55;
}

__attribute__((noinline)) static int FunctionalCasts() {
  if (Defaulted(4).Get() != 11 || Defaulted{4}.Get() != 11) return 1;
  if (Defaulted().Get() != 10 || Defaulted{}.Get() != 10) return 2;
  if (UserDefault().Get() != 12 || UserDefault{}.Get() != 12) return 3;
  UserDefault user_default = UserDefault{};
  if (user_default.Get() != 12) return 4;
  if (Two(1, 2).Get() != 13 || Two{1, 2}.Get() != 13) return 5;
  Two two(1, 2);
  if (Two(two).Get() != 15) return 6;
  if (TakeTwo(Two(1, 2)) != 13 || TakeTwo({1, 2}) != 13) return 7;
  if (Derived().Get() != 36) return 8;
  if (FromAny(static_cast<char>(1)).Get() != 9) return 9;
  return 0;
}

__attribute__((noinline)) static int Conversions() {
  if (TakeDefaulted(4) != 11) return 21;
  if (static_cast<Defaulted>(4).Get() != 11) return 22;
  if (((Defaulted)4).Get() != 11) return 23;
  if (ReturnDefaulted().Get() != 11) return 24;
  Defaulted defaulted = 4;
  if (defaulted.Get() != 11) return 25;
  if (TakeString("b") != 8 || ReturnString().Get() != 9) return 26;
  if (TakeDouble(1.5) != 10) return 27;
  if (TakeAny(2) != 13) return 28;
  return 0;
}

__attribute__((noinline)) static int Templates() {
  if (Construct<Two>(1, 2) != 13) return 31;
  if (Construct<Defaulted>(4) != 11) return 32;
  if (Construct<UserDefault>() != 12) return 33;
  Two* allocated = new Two(1, 2);
  int value = allocated->Get();
  delete allocated;
  if (value != 13) return 34;
  return 0;
}

int main() {
  Dirty();
  if (int result = FunctionalCasts()) return result;
  Dirty();
  if (int result = Conversions()) return result;
  Dirty();
  if (int result = Templates()) return result;
  return 0;
}
