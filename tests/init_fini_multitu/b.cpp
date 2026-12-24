extern int lifetime_state;

struct Second {
  Second() {
    if (lifetime_state == 1) {
      lifetime_state = 2;
    }
  }

  ~Second() {
    if (lifetime_state == 5) {
      lifetime_state = 6;
    }
  }
};

Second second;

extern int tls_destroyed;
extern thread_local int tls_constructed;
struct Shared {
  int value;
  Shared() : value(30) { ++tls_constructed; }
  ~Shared() { tls_destroyed = tls_destroyed * 10 + 4; }
};
inline thread_local Shared shared;
extern "C" int shared_second() { return ++shared.value; }

struct Nested {
  int value;
  Nested() : value(20) {}
  ~Nested() { tls_destroyed = tls_destroyed * 10 + 3; }
};
inline int nested_value() {
  static thread_local Nested nested;
  return nested.value;
}

extern "C" void during_tls_init();
struct TlsSecond {
  int value;
  TlsSecond() : value(nested_value()) { during_tls_init(); }
  ~TlsSecond() { tls_destroyed = tls_destroyed * 10 + 2; }
};
static thread_local TlsSecond local;
extern "C" int bump_second() { return ++local.value; }
