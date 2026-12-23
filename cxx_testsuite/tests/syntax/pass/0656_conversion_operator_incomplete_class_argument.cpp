// RUN: -std=c++14

// A conversion operator template of a class specialization whose argument is
// still incomplete is the primary member template: `C` is numbered after the
// class parameter.  Deduction against the requested target must subtract that
// enclosing base, or `Loader<Incomplete>` cannot convert to `const Accel*`.

struct Accel {
  int x;
};
struct Incomplete;

template <typename Data>
struct Loader {
  template <typename C>
  operator const C*() const {
    return nullptr;
  }
};

const Accel* convert(const Loader<Incomplete>& loader) { return loader; }

template <typename Returned, typename Subclass, typename Data, unsigned Where,
          typename Stored = Returned>
struct Lazy {
  const Returned* get() const { return nullptr; }
  template <typename C>
  operator const C*() const {
    return get();
  }
};

const Accel* convert_lazy(const Lazy<Accel, int, Incomplete, 1>& loader) {
  return loader;
}
