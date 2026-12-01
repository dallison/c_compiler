// A function parameter whose template parameters are all explicitly specified
// takes no part in deduction ([temp.arg.explicit]/7), so a capturing lambda
// converts to `std::function<int(M&)>` once `M` is given.  A defaulted trailing
// template parameter must not make the explicit `M` look deducible again.
#include <cstddef>
#include <functional>
#include <memory>

struct Big {
  char bytes[40];
};

template <typename T>
struct Publisher {
  T value;
};

struct Sizer {
  template <typename M, typename = void>
  int Size(std::function<int(M&)> f) {
    M m{};
    return (int)sizeof(M) + f(m);
  }
};

template <typename M, typename = void>
int FreeSize(std::function<int(M&)> f) {
  M m{};
  return (int)sizeof(M) + f(m);
}

struct Module {
  int id = 1;
};

struct ProtoModule : virtual Module {
  template <typename M, typename = void>
  int Register(int a,
               std::function<size_t(std::shared_ptr<Publisher<M>>, M&)> cb) {
    M m{};
    return (int)cb(nullptr, m) + a;
  }
};

struct Talker : ProtoModule {
  int count = 5;
  int Init() {
    return Register<Big>(
        1, [this](std::shared_ptr<Publisher<Big>>, Big&) -> size_t {
          return 10 + count + id;
        });
  }
};

int main() {
  Sizer s;
  int c = 1;
  if (s.Size<Big>([c](Big&) { return 3 + c; }) != 44) return 1;
  if (FreeSize<Big>([c](Big&) { return 3 + c; }) != 44) return 2;
  if (FreeSize<Big>([&c](Big&) { return 4 + c; }) != 45) return 3;
  if (s.Size<Big>([](Big&) { return 4; }) != 44) return 4;
  Talker t;
  if (t.Init() != 17) return 5;
  return 0;
}
