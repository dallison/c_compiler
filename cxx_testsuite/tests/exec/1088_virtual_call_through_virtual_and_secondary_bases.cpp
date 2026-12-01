// Virtual calls must reach the final overrider with the right `this` whether
// the call goes through the class that overrides, a virtual base, or a
// polymorphic base that is not at offset 0.  A class whose only polymorphic
// bases are virtual, or whose first polymorphic base is not at offset 0, keeps
// its own vptr; the base's vtable reaches the override through a thunk.

#include <typeinfo>

static int destroyed = 0;

struct Module {
  virtual ~Module() { destroyed++; }
  virtual int Init() = 0;
  virtual int Name() const { return 1; }
  int id = 7;
};

// Override in a class that derives only virtually from the base.
struct Single : virtual Module {
  int x = 11;
  int Init() override { return x; }
};

// Diamond: one class overrides, the other only adds data.
struct Left : virtual Module {
  int left = 5;
};
struct Right : virtual Module {
  int right = 3;
  int Name() const override { return right * 10; }
};
struct Diamond : Left, Right {
  int Init() override { return left + right; }
};

// The final overrider of Init is in an intermediate class.
struct Middle : virtual Module {
  int middle = 20;
  int Init() override { return middle; }
};
struct Padding {
  long pad[3] = {1, 2, 3};
};
struct Bottom : Padding, Middle {
  int bottom = 9;
};

// A derived class overrides an override that has its own vtable slot.
struct Again : Single {
  int again = 40;
  int Init() override { return again + x; }
};

// A polymorphic base that is not at offset 0.
struct Plain {
  int z = 1;
};
struct Poly {
  virtual ~Poly() = default;
  virtual int F() { return -1; }
  virtual int G() { return -2; }
  int p = 2;
};
struct Secondary : Plain, Poly {
  int d = 30;
  int F() override { return d; }
  virtual int H() { return d + p; }
};

// A virtual polymorphic base listed before a non-virtual one at offset 0.
struct VirtualFirst : virtual Module, Poly {
  int v = 50;
  int Init() override { return v; }
  int G() override { return v + 1; }
};

static int CallInit(Module& m) { return m.Init(); }
static int CallName(const Module& m) { return m.Name(); }
static int CallF(Poly& p) { return p.F(); }
static int CallG(Poly& p) { return p.G(); }

int main() {
  Single single;
  Single& single_ref = single;
  if (CallInit(single) != 11 || single_ref.Init() != 11) return 1;
  if (CallName(single) != 1) return 2;

  Diamond diamond;
  Left& left = diamond;
  Right& right = diamond;
  if (CallInit(diamond) != 8 || left.Init() != 8 || right.Init() != 8) return 3;
  if (CallName(diamond) != 30 || left.Name() != 30) return 4;

  Bottom bottom;
  Middle& middle = bottom;
  if (CallInit(bottom) != 20 || middle.Init() != 20 || bottom.Init() != 20)
    return 5;

  Again again;
  Single& again_as_single = again;
  if (CallInit(again) != 51 || again_as_single.Init() != 51) return 6;

  Secondary secondary;
  Secondary& secondary_ref = secondary;
  if (CallF(secondary) != 30 || secondary_ref.F() != 30) return 7;
  if (CallG(secondary) != -2 || secondary_ref.H() != 32) return 8;

  VirtualFirst first;
  VirtualFirst& first_ref = first;
  if (CallInit(first) != 50 || first_ref.Init() != 50) return 9;
  if (CallG(first) != 51 || first_ref.G() != 51 || CallF(first) != -1)
    return 10;

  // The virtual base's vtable describes the complete object.
  Module* module = &diamond;
  if (dynamic_cast<Diamond*>(module) != &diamond) return 11;
  if (typeid(*module) != typeid(Diamond)) return 12;
  if (dynamic_cast<Right*>(module) != &right) return 13;

  // Deleting through the virtual base runs every destructor once.
  Module* owned = new Diamond;
  destroyed = 0;
  delete owned;
  if (destroyed != 1) return 14;
  Poly* poly = new Secondary;
  if (poly->F() != 30) return 15;
  delete poly;
  return 0;
}
