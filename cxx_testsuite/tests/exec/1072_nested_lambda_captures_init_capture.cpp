// A lambda nested in the body of a lambda with an init-capture captures that
// init-capture by copy.  The init-capture's type is only known once its
// initializer has been analyzed, after the body (and the nested lambda) has
// been parsed, so the nested closure's field must be deduced afterwards rather
// than keep a placeholder type.
#include <memory>

struct Proc : std::enable_shared_from_this<Proc> {
  int value = 7;
  int Name() { return value; }
  Proc* Self() { return this; }

  int Pointer() {
    auto outer = [proc = Self()] {
      auto inner = [proc] { return proc->Name(); };
      return inner();
    };
    return outer();
  }

  int Shared() {
    auto outer = [proc = shared_from_this(), bias = value + 1] {
      auto inner = [proc, bias](int v) -> int { return proc->Name() + bias + v; };
      return inner(2);
    };
    return outer();
  }
};

struct Client {
  int Send(int x) { return x * 2; }
};

int Nested(Proc* p, Client* c) {
  auto outer = [proc = p->Self(), client = c] {
    auto inner = [proc, client](int v) -> int {
      return client->Send(proc->Name() + v);
    };
    return inner(1);
  };
  return outer();
}

int main() {
  auto p = std::make_shared<Proc>();
  Client c;
  if (p->Pointer() != 7) return 1;
  if (p->Shared() != 7 + 8 + 2) return 2;
  if (Nested(p.get(), &c) != 16) return 3;
  return 0;
}
