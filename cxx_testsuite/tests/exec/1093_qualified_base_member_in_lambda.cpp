// Inside a lambda in a member function, `Base::member` names a member of the
// enclosing class reached through the captured `this`; the closure itself has
// no bases.
struct Module {
  int Get(int a) { return a + 1; }
  template <typename M>
  int TGet(M a) {
    return (int)a + 2;
  }
  int value = 10;
};

struct Proto : Module {};
struct VirtualProto : virtual Module {};

struct Local : Proto {
  int Get(int a) { return a + 100; }
  int Run() {
    auto direct = [this] { return Proto::Get(1); };
    auto templ = [this] { return Proto::TGet<int>(1); };
    auto grand = [this] { return Module::Get(1); };
    auto own = [this] { return Local::Get(1); };
    auto data = [this] { return Module::value; };
    auto nested = [this] { return [this] { return Proto::Get(2); }(); };
    return direct() * 1 + templ() * 10 + grand() * 100 + own() * 1000 +
           data() * 100000 + nested() * 1000000;
  }
};

struct VirtualLocal : VirtualProto {
  int Run() {
    auto f = [this] { return VirtualProto::Get(4) + Module::value; };
    return f();
  }
};

int main() {
  Local l;
  if (l.Run() != 3000000 + 1000000 + 101000 + 200 + 30 + 2) return 1;
  VirtualLocal v;
  if (v.Run() != 15) return 2;
  return 0;
}
