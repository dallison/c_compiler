extern int lifetime_state;

extern "C" int first_anchor() {
  return 7;
}

struct First {
  First() {
    if (lifetime_state == 2) {
      lifetime_state = 3;
    }
  }

  ~First() {
    if (lifetime_state == 4) {
      lifetime_state = 5;
    }
  }
};

First first;

extern int tls_destroyed;
extern thread_local int tls_constructed;
struct Shared {
  int value;
  Shared() : value(30) { ++tls_constructed; }
  ~Shared() { tls_destroyed = tls_destroyed * 10 + 4; }
};
inline thread_local Shared shared;
extern "C" int shared_first() { return ++shared.value; }

struct TlsFirst {
  int value;
  TlsFirst() : value(10) {}
  ~TlsFirst() { tls_destroyed = tls_destroyed * 10 + 1; }
};
static thread_local TlsFirst local;
extern "C" int bump_first() { return ++local.value; }
