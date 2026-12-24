// RUN: -std=c++17
// EXPECT_EXIT: 0

struct Visitor {
  template<class T>
  auto dispatch(const T& obj) -> decltype(obj.visit()) {
    return obj.visit();
  }
};

struct Target;

template<class T> struct Handle {
  const T* target;
  template<class V> int apply(V& visitor) const {
    return visitor.dispatch(*target);
  }
};

int read(const Handle<Target>& handle, Visitor& visitor) {
  // The function argument is complete but the enclosing class's template
  // argument isn't. Instantiating apply here would reject dispatch.
  return handle.apply(visitor) + handle.apply(visitor);
}

struct Target {
  int visit() const { return 21; }
};

int main() {
  Target target;
  Visitor visitor;
  return read(Handle<Target>{&target}, visitor) != 42;
}
