// Deleting through a pointer to a virtual or secondary base runs the most
// derived destructor and frees the address that `new` returned, also when the
// most derived class has virtual bases and the static type does not.
#include <cstddef>
#include <new>

static int destroyed;
static void* freed;

struct Module {
  virtual ~Module() { destroyed += 1; }
  static void operator delete(void* p) {
    freed = p;
    ::operator delete(p);
  }
  int id = 7;
};

struct Single : virtual Module {
  int x = 1;
};

struct Left : virtual Module {
  ~Left() { destroyed += 10; }
  int left = 5;
};

struct Right : virtual Module {
  int right = 3;
};

struct Diamond : Left, Right {
  ~Diamond() { destroyed += 100; }
};

struct Other {
  int pad[3] = {1, 2, 3};
};

// `Shared` reuses the destructor slot of its primary base `Module` but, having
// a virtual base, takes the hidden complete-object flag itself.
struct Shared : Module, virtual Other {
  ~Shared() { destroyed += 1000; }
};

struct Plain {
  long pad = 9;
};

struct Secondary : Plain, Module {
  ~Secondary() { destroyed += 10000; }
};

template <typename Base, typename Derived>
static bool Deletes(int expected) {
  destroyed = 0;
  freed = nullptr;
  Derived* object = new Derived;
  Base* base = object;
  delete base;
  return destroyed == expected && freed == static_cast<void*>(object);
}

int main() {
  if (!Deletes<Module, Single>(1)) return 1;
  if (!Deletes<Module, Diamond>(111)) return 2;
  if (!Deletes<Left, Diamond>(111)) return 3;
  if (!Deletes<Right, Diamond>(111)) return 4;
  if (!Deletes<Module, Shared>(1001)) return 5;
  if (!Deletes<Shared, Shared>(1001)) return 6;
  if (!Deletes<Module, Secondary>(10001)) return 7;
  destroyed = 0;
  {
    Diamond diamond;
    Shared shared;
  }
  if (destroyed != 1112) return 8;
  return 0;
}
