// Defaults may be added across the in-class declaration and the out-of-line
// definition ([dcl.fct.default]).  Phaser's generated CreateDynamicMutable
// uses this pattern.
struct Tuning {
  static Tuning kPerf;
  int v;
};
Tuning Tuning::kPerf{1};

struct Msg {
  static Msg Create(int initial_size, Tuning tuning = Tuning::kPerf);
  int size;
  int tune;
};

Msg Msg::Create(int initial_size = 8192, Tuning tuning) {
  Msg m;
  m.size = initial_size;
  m.tune = tuning.v;
  return m;
}

int main() {
  Msg a = Msg::Create();
  if (a.size != 8192 || a.tune != 1) return 1;
  Msg b = Msg::Create(4);
  if (b.size != 4 || b.tune != 1) return 2;
  Msg c = Msg::Create(5, Tuning{9});
  if (c.size != 5 || c.tune != 9) return 3;
  return 0;
}
