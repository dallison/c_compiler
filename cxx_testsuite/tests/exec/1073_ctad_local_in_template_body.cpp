// Class template argument deduction for a local declared in a template body.
// The arguments depend on the template parameters, so deduction has to wait
// for instantiation; the primary template must not stand in for the deduced
// class.
#include <type_traits>
#include <utility>

template <typename T>
struct Box {
  Box(T v) : v_(v) {}
  T* operator->() { return &v_; }
  T& operator*() { return v_; }
  T v_;
};

template <typename T>
struct Agg {
  T a;
  T b;
};

struct Sock {
  int Get() { return 5; }
};

struct Listener {
  Box<Sock> Accept(int) { return Box<Sock>(Sock()); }
};

// Copy-initialization from a dependent call.
template <typename L>
int CopyInit(L l) {
  Box box = l.Accept(1);
  return box->Get() + (*box).Get();
}

// Direct-initialization with parentheses and with braces.
template <typename T>
int ParenInit(T a) {
  Box b(a);
  return b.v_;
}

template <typename T>
int BraceInit(T a) {
  Box b{a};
  return b.v_;
}

// Aggregate deduction.
template <typename T>
int AggregateInit(T a, T b) {
  Agg g{a, b};
  return g.a * 10 + g.b;
}

template <typename T>
int StdPair(T a, T b) {
  std::pair p(a, b);
  return p.first * 10 + p.second;
}

// The deduced type is the instantiation's, not the primary template's.
template <typename T>
bool DeducesBoxOfArgument(T a) {
  Box b(a);
  return std::is_same_v<decltype(b), Box<T>>;
}

// A member of a class template, and a lambda in a function template whose
// init-capture is the dependent object.
template <typename T>
struct Holder {
  int Run(T a) {
    Box b(a);
    return b.v_ + 1;
  }
};

template <typename L>
int InLambda(L l) {
  auto fn = [listen = static_cast<L&&>(l)](int c) mutable {
    Box box = listen.Accept(c);
    return box->Get() + (*box).Get();
  };
  return fn(1);
}

// Outside a template, from an init-capture of a lambda.
int InitCapture() {
  auto fn = [listen = Listener()](int c) mutable {
    Box box = listen.Accept(c);
    return box->Get() + (*box).Get();
  };
  return fn(1);
}

int main() {
  if (CopyInit(Listener()) != 10) return 1;
  if (ParenInit(7) != 7) return 2;
  if (ParenInit(7L) != 7) return 3;
  if (BraceInit(8) != 8) return 4;
  if (AggregateInit(1, 2) != 12) return 5;
  if (StdPair(3, 4) != 34) return 6;
  if (!DeducesBoxOfArgument(1)) return 7;
  if (!DeducesBoxOfArgument(1.5)) return 8;
  if (Holder<int>().Run(9) != 10) return 9;
  if (InLambda(Listener()) != 10) return 10;
  if (InitCapture() != 10) return 11;
  return 0;
}
