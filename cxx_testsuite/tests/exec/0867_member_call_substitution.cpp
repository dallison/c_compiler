// RUN: -std=c++17
// EXPECT_EXIT: 0

#include <utility>

template<class...> struct MakeVoid { using type = void; };
template<class... Ts> using Void = typename MakeVoid<Ts...>::type;
template<class T> T value();

struct Invoke {
  template<class F, class... Args>
  auto operator()(F&& f, Args&&... args) const
      -> decltype(std::forward<F>(f)(std::forward<Args>(args)...)) {
    return std::forward<F>(f)(std::forward<Args>(args)...);
  }
};
constexpr Invoke invoke{};

struct Low {};
struct High : Low {};

template<class T, class Step> struct Counter {
  // A failed substitution of the only operator() must reject this overload
  // before Void discards the result of the call.
  template<class S = Step>
  auto inc(S s, High) -> Void<decltype(invoke(std::forward<S>(s), value<T&>()))> {
    v = invoke(std::forward<S>(s), v);
  }
  void inc(Step s, Low) { v += s; }
  void next() { inc(step, High{}); }
  T v;
  Step step;
};

struct Twice {
  unsigned operator()(unsigned n) const { return 2 * n; }
};

int main() {
  Counter<unsigned, unsigned> arithmetic{2, 3};
  Counter<unsigned, Twice> callable{3, Twice{}};
  arithmetic.next();
  callable.next();
  return arithmetic.v != 5 || callable.v != 6;
}
