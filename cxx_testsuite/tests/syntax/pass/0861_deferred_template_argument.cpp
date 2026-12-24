// RUN: -std=c++17

struct Fwd;
template<class T, bool Enabled> struct Inner {
  static_assert(Enabled, "unused argument was instantiated");
  T value;
};
template<class T> struct Shell { int value; };
template<class T> struct Indirect { const T* value; };
template<class T> struct Holder { T value; };

// Neither forcing the outer layout now nor waiting for Fwd to complete
// requires the definition of the unused specialization.
using Later = Shell<Inner<const Fwd, false>>;
using LaterPointer = Indirect<Inner<const Fwd, false>>;
using Stored = Holder<Inner<Fwd, true>>;
static_assert(sizeof(Shell<Inner<Fwd, false>>) == sizeof(int));
static_assert(sizeof(Indirect<Inner<Fwd, false>>) == sizeof(void*));
struct Fwd { int values[3]; };
static_assert(sizeof(Later) == sizeof(int));
static_assert(sizeof(LaterPointer) == sizeof(void*));
static_assert(sizeof(Stored) == sizeof(Fwd));
