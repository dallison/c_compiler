// A derived class may place its own members in the tail padding of a non-POD
// base.  Zero-initialization during value-initialization or aggregate
// initialization must still reach those members even though the base
// subobject is as large as the whole object and its constructor never writes
// them.

struct Polymorphic {
  Polymorphic() : b(-1) {}
  virtual int Kind() const { return 1; }
  int b;
};

struct NonPod {
  NonPod() : b(-1) {}
  int b;

 private:
  char c = 3;
};

struct Derived : Polymorphic {
  int m;
};

struct Defaulted : Polymorphic {
  Defaulted() = default;
  Defaulted(int x) : m(x) {}
  int m;
};

struct Aggregate : NonPod {
  char m;
};

static_assert(sizeof(Derived) == sizeof(Polymorphic));
static_assert(sizeof(Aggregate) == sizeof(NonPod));

__attribute__((noinline)) static void Dirty() {
  volatile unsigned char bytes[512];
  for (int i = 0; i < 512; i++) bytes[i] = 0x55;
}

__attribute__((noinline)) static int ValueInitialization() {
  Derived a = Derived();
  Derived b{};
  if (a.m != 0 || a.b != -1 || b.m != 0 || b.b != -1) return 1;
  if (a.Kind() != 1) return 2;
  Defaulted c = Defaulted();
  Defaulted d{};
  if (c.m != 0 || c.b != -1 || d.m != 0 || d.b != -1) return 3;
  Derived* allocated = new Derived();
  int value = allocated->m;
  delete allocated;
  if (value != 0) return 5;
  return 0;
}

__attribute__((noinline)) static int AggregateInitialization() {
  Aggregate a = Aggregate();
  Aggregate b{};
  Aggregate c{{}};
  if (a.m != 0 || a.b != -1 || b.m != 0 || b.b != -1) return 11;
  if (c.m != 0 || c.b != -1) return 12;
  Aggregate d{{}, 7};
  if (d.m != 7 || d.b != -1) return 13;
  return 0;
}

int main() {
  Dirty();
  if (int result = ValueInitialization()) return result;
  Dirty();
  if (int result = AggregateInitialization()) return result;
  return 0;
}
