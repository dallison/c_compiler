// A namespace-scope object whose constexpr constructor initializes a member of
// a class with a private (or protected) base is constant-initialized from an
// image of the evaluated object.  The image names every non-virtual base, not
// only public ones, so each base initializer must reach that base's subobject.
// Protobuf's generated default instances hold `RepeatedPtrField`, which derives
// privately from `RepeatedPtrFieldBase`.
#include <cstdint>

struct Off {
  constexpr Off() = default;
  constexpr explicit Off(int32_t o) : o_(o) {}
  constexpr int32_t Offset() const { return o_; }
  int32_t o_ = 0;
};

struct Res {
  constexpr Res() = default;
  constexpr explicit Res(Off o) : offset_(static_cast<uint32_t>(o.Offset())) {}
  uint32_t offset_ = 0;
};

class Base {
 protected:
  constexpr Base() : p_(nullptr), n_(0) {}
  constexpr explicit Base(Off o) : p_(nullptr), n_(7), r_(o) {}
  Base(const Base&) = delete;
  void* p_;
  int n_;
  Res r_;
};

struct Vis {
  constexpr Vis() = default;
};

template <typename E>
class PrivateField final : private Base {
 public:
  constexpr PrivateField() : Base() {}
  constexpr PrivateField(Vis, Off o) : Base(o) {}
  int count() const { return n_; }
  uint32_t offset() const { return r_.offset_; }
  bool null() const { return p_ == nullptr; }
};

template <typename E>
class ProtectedField : protected Base {
 public:
  constexpr ProtectedField(Vis, Off o) : Base(o) {}
  int count() const { return n_; }
  uint32_t offset() const { return r_.offset_; }
};

// A private base beneath a public one: both levels need initializer children.
class Middle : private Base {
 public:
  constexpr Middle(Off o) : Base(o) {}
  uint32_t offset() const { return r_.offset_; }
};
class Outer : public Middle {
 public:
  constexpr Outer(Off o) : Middle(o), tail_(5) {}
  uint32_t offset() const { return Middle::offset(); }
  int tail() const { return tail_; }

 private:
  int tail_;
};

struct Msg {
  struct Impl_ {
    constexpr Impl_(Vis v, int)
        : cached_{0},
          priv_{v, Off(-16)},
          prot_{v, Off(-32)},
          outer_(Off(-48)),
          after_(11) {}
    int cached_;
    PrivateField<int> priv_;
    ProtectedField<int> prot_;
    Outer outer_;
    int after_;
  };
  constexpr Msg(int x) : impl_(Vis(), x) {}
  Impl_ impl_;
};

struct DefaultTypeInternal {
  constexpr DefaultTypeInternal() : _instance(1) {}
  ~DefaultTypeInternal() {}
  union {
    Msg _instance;
  };
};

DefaultTypeInternal inst;

int main() {
  const Msg::Impl_& impl = inst._instance.impl_;
  if (impl.cached_ != 0) return 1;
  if (impl.priv_.count() != 7 || !impl.priv_.null()) return 2;
  if (impl.priv_.offset() != 0xFFFFFFF0u) return 3;
  if (impl.prot_.count() != 7) return 4;
  if (impl.prot_.offset() != 0xFFFFFFE0u) return 5;
  if (impl.outer_.offset() != 0xFFFFFFD0u) return 6;
  if (impl.outer_.tail() != 5) return 7;
  if (impl.after_ != 11) return 8;
  return 0;
}
