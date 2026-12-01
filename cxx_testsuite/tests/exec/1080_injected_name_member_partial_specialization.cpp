// Inside a member class template's partial specialization, the bare class name
// is the injected-class-name of that specialization, not a request for class
// template argument deduction.  This is googletest's CartesianProductGenerator.
#include <cstddef>
#include <utility>

struct Iface {
  virtual ~Iface() = default;
  virtual Iface* Clone() const = 0;
  virtual int Value() const = 0;
};

template <typename... T>
class Generator {
 public:
  Iface* Begin() const { return new Iterator(10); }

 private:
  template <class I>
  class IteratorImpl;
  template <size_t... I>
  class IteratorImpl<std::index_sequence<I...>> : public Iface {
   public:
    explicit IteratorImpl(int base) : base_(base) {}
    Iface* Clone() const override { return new IteratorImpl(*this); }
    int Value() const override { return base_ + (int)sizeof...(I); }

   private:
    int base_;
  };
  using Iterator = IteratorImpl<std::make_index_sequence<sizeof...(T)>>;
};

struct Outer {
  template <class X>
  class In;
  template <class X>
  class In<X*> : public Iface {
   public:
    explicit In(int v) : v_(v) {}
    Iface* Clone() const override { return new In(*this); }
    int Value() const override { return v_ + (int)sizeof(X); }

   private:
    int v_;
  };
};

template <class U>
struct OuterT {
  template <class X>
  class In;
  template <class X>
  class In<X*> : public Iface {
   public:
    explicit In(int v) : v_(v) {}
    Iface* Clone() const override {
      In* copy = new In(*this);
      copy->v_ += (int)sizeof(U);
      return copy;
    }
    int Value() const override { return v_; }

   private:
    int v_;
  };
};

static int CloneValue(const Iface& original) {
  Iface* copy = original.Clone();
  int value = copy->Value();
  delete copy;
  return value;
}

int main() {
  Generator<int, char, long> generator;
  Iface* begin = generator.Begin();
  int generated = CloneValue(*begin);
  delete begin;
  if (generated != 13) return 1;

  Outer::In<short*> plain(5);
  if (CloneValue(plain) != 5 + (int)sizeof(short)) return 2;

  OuterT<double>::In<int*> templated(1);
  if (CloneValue(templated) != 1 + (int)sizeof(double)) return 3;
  return 0;
}
