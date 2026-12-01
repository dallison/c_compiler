// A new-expression whose type is a template parameter constructs a complete
// object, so a class with virtual bases gets them constructed exactly once.
#include <memory>
#include <new>

static int bases_built;

struct Base {
  Base() { ++bases_built; }
  int base = 1;
};

struct Defaulted : virtual Base {
  int value = 2;
};

struct WithArgument : virtual Base {
  explicit WithArgument(int v) : value(v) {}
  int value;
};

struct Joined : Defaulted, virtual Base {
  int joined = 4;
};

template <typename T>
T* Make() {
  return new T;
}

template <typename T>
T* MakeValue() {
  return new T();
}

template <typename T, typename... Args>
T* MakeWith(Args... args) {
  return new T(args...);
}

template <typename T>
T* MakeAt(void* storage) {
  return new (storage) T;
}

template <typename T>
void Destroy(T* object) {
  object->~T();
}

static int base_destroyed;

struct Counted {
  ~Counted() { ++base_destroyed; }
};

struct CountedChild : virtual Counted {
  int child = 8;
};

int main() {
  Defaulted* defaulted = Make<Defaulted>();
  if (defaulted->base + defaulted->value != 3 || bases_built != 1) return 1;
  Defaulted* value = MakeValue<Defaulted>();
  if (value->value != 2 || bases_built != 2) return 2;
  WithArgument* with = MakeWith<WithArgument>(5);
  if (with->base + with->value != 6 || bases_built != 3) return 3;
  Joined* joined = Make<Joined>();
  if (joined->base + joined->joined != 5 || bases_built != 4) return 4;
  std::unique_ptr<WithArgument> owned = std::make_unique<WithArgument>(7);
  if (owned->value != 7 || bases_built != 5) return 5;
  alignas(Defaulted) unsigned char storage[sizeof(Defaulted)];
  Defaulted* placed = MakeAt<Defaulted>(storage);
  if (placed->value != 2 || bases_built != 6) return 6;
  placed->~Defaulted();
  alignas(CountedChild) unsigned char counted[sizeof(CountedChild)];
  Destroy(MakeAt<CountedChild>(counted));
  if (base_destroyed != 1) return 7;
  std::destroy_at(MakeAt<CountedChild>(counted));
  if (base_destroyed != 2) return 8;
  delete defaulted;
  delete value;
  delete with;
  delete joined;
  return 0;
}
