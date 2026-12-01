// A class prvalue that initializes an object of the same type is materialized
// directly in that object ([dcl.init.general]/17.6.1), with no temporary that
// is copied and then destroyed.  This holds for a default member initializer,
// a mem-initializer and a new-expression, including classes with a virtual
// base and classes whose copy constructor has side effects.

static int copies = 0;
static int destroyed = 0;
static const void* live[16];
static int live_count = 0;
static int unknown = 0;

struct Tracker {
  Tracker() { live[live_count++] = this; }
  Tracker(const Tracker&) {
    ++copies;
    live[live_count++] = this;
  }
  ~Tracker() {
    ++destroyed;
    for (int i = 0; i < live_count; i++) {
      if (live[i] == this) {
        live[i] = live[--live_count];
        return;
      }
    }
    ++unknown;
  }
};

struct V {
  V() : v(7) {}
  int v;
};

class Plain {
 public:
  int Get() const { return w + 7; }

 private:
  int w;
  Tracker t;
};

struct Virtual : virtual V {
  int Get() const { return v + w; }
  int w;
  Tracker t;
};

struct Counted {
  Counted() = default;
  Counted(int x) : w(x) {}
  Counted(const Counted& o) : w(o.w + 100) { ++copies; }
  Counted(Counted&& o) : w(o.w + 1000) { ++copies; }
  int w = 0;
};

struct DefaultMembers {
  Plain plain = Plain{};
  Virtual virt = Virtual();
  Counted a = Counted{};
  Counted b = Counted(3);
  Counted c{Counted{4}};
};

struct MemInitializers {
  MemInitializers() : plain(Plain{}), virt(Virtual()), a(Counted{}), b(Counted(5)) {}
  Plain plain;
  Virtual virt;
  Counted a;
  Counted b;
};

__attribute__((noinline)) static void Dirty() {
  volatile unsigned char bytes[512];
  for (int i = 0; i < 512; i++) bytes[i] = 0x55;
}

__attribute__((noinline)) static int Members() {
  {
    DefaultMembers m;
    if (m.plain.Get() - m.plain.Get() != 0) return 1;
    if (m.virt.Get() - m.virt.Get() != 0) return 2;
    if (m.a.w + m.b.w + m.c.w != 7) return 3;
    if (live_count != 2) return 4;
  }
  if (destroyed != 2 || live_count != 0) return 5;
  {
    MemInitializers m;
    if (m.a.w + m.b.w != 5) return 6;
    if (live_count != 2) return 7;
  }
  if (destroyed != 4 || live_count != 0) return 8;
  return 0;
}

__attribute__((noinline)) static int NewExpressions() {
  Plain* plain = new Plain(Plain{});
  Virtual* virt = new Virtual(Virtual{});
  Counted* counted = new Counted(Counted{2});
  Counted* braced = new Counted{Counted(3)};
  if (live_count != 2) return 11;
  if (virt->v != 7) return 12;
  if (counted->w + braced->w != 5) return 13;
  delete plain;
  delete virt;
  delete counted;
  delete braced;
  if (destroyed != 6 || live_count != 0) return 14;
  return 0;
}

int main() {
  Dirty();
  if (int result = Members()) return result;
  Dirty();
  if (int result = NewExpressions()) return result;
  if (copies != 0) return 20;
  if (unknown != 0) return 21;
  return 0;
}
