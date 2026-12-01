// A class prvalue that initializes an object is built in that object
// ([dcl.init.general]/16.6.1), so only that object is destroyed: no destructor
// runs on the storage of a temporary that was never created.  Covers
// value-initialized classes, built member by member or (with a virtual base)
// through their constructor, copy-initializing a variable, an aggregate member
// and an array element.

static const void* live[16];
static int live_count = 0;
static int destroyed = 0;
static int destroyed_unknown = 0;

struct Tracker {
  Tracker() { live[live_count++] = this; }
  ~Tracker() {
    ++destroyed;
    for (int i = 0; i < live_count; i++) {
      if (live[i] == this) {
        live[i] = live[--live_count];
        return;
      }
    }
    ++destroyed_unknown;
  }
};

class Plain {
 public:
  int Get() const { return value; }

 private:
  int value;
  Tracker tracker;
};

struct VirtualBase {
  VirtualBase() : v(7) {}
  int v;
};

struct Virtual : virtual VirtualBase {
  virtual int Get() const { return v + own; }
  int own;
  Tracker tracker;
};

struct Pair {
  Plain plain;
  Virtual virt;
  int z;
};

__attribute__((noinline)) static void Dirty() {
  volatile unsigned char bytes[512];
  for (int i = 0; i < 512; i++) bytes[i] = 0x55;
}

static bool Clean(int expected_destroyed) {
  bool clean = live_count == 0 && destroyed == expected_destroyed &&
               destroyed_unknown == 0;
  destroyed = 0;
  return clean;
}

__attribute__((noinline)) static int Variables() {
  {
    Plain braced = Plain{};
    Plain parens = Plain();
    if (braced.Get() != 0 || parens.Get() != 0) return 1;
  }
  if (!Clean(2)) return 2;
  {
    Virtual braced = Virtual{};
    Virtual parens = Virtual();
    if (braced.Get() != 7 || parens.Get() != 7) return 3;
  }
  if (!Clean(2)) return 4;
  return 0;
}

__attribute__((noinline)) static int Members() {
  {
    Pair pair{Plain{}, Virtual(), 0};
    if (pair.plain.Get() != 0 || pair.virt.Get() != 7 || pair.z != 0) {
      return 11;
    }
  }
  if (!Clean(2)) return 12;
  {
    Plain plains[2] = {Plain{}, Plain()};
    Virtual virts[2] = {Virtual(), Virtual{}};
    if (plains[0].Get() != 0 || plains[1].Get() != 0) return 13;
    if (virts[0].Get() != 7 || virts[1].Get() != 7) return 14;
  }
  if (!Clean(4)) return 15;
  return 0;
}

int main() {
  Dirty();
  if (int result = Variables()) return result;
  Dirty();
  if (int result = Members()) return result;
  return 0;
}
