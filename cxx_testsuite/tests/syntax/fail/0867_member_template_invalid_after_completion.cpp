// RUN: -std=c++17
// EXPECT: No matching overload for dispatch

struct Visitor {
  template<class T> auto dispatch(const T& t) -> decltype(t.visit());
};

struct Target;
template<class T> struct Handle {
  const T* target;
  template<class V> int apply(V& visitor) const {
    return visitor.dispatch(*target);
  }
};

int read(const Handle<Target>& h, Visitor& v) {
  return h.apply(v);
}

// Retrying the body must still reject dispatch when visit really is absent.
struct Target {};
