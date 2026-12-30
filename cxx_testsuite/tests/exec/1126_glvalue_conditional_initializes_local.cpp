// A class object initialized from a glvalue conditional is copied from the
// selected operand. The conditional designates that operand; it does not
// construct a result in the destination.

struct Addr {
  unsigned family = 2;
  unsigned ipv4 = 0;
  unsigned short port = 0;
};

struct Sock {
  Addr local{};
  Addr peer{};
};

template <class F>
__attribute__((noinline)) int call(F&& f) {
  return f();
}

__attribute__((noinline)) void dirty_stack() {
  volatile unsigned junk[64];
  for (unsigned i = 0; i < 64; i++) {
    junk[i] = 0xa5a5a5a5u;
  }
}

__attribute__((noinline)) int port_of(Sock* s, bool peer) {
  const Addr a = peer ? s->peer : s->local;
  if (a.family != 2 || a.ipv4 != (peer ? 7u : 9u)) {
    return -1;
  }
  return call([a]() { return static_cast<int>(a.port); });
}

__attribute__((noinline)) Addr make(unsigned short port) {
  Addr a;
  a.port = port;
  return a;
}

// Prvalue operands still construct the destination directly.
__attribute__((noinline)) int made_port(bool first) {
  const Addr a = first ? make(11) : make(22);
  return a.port;
}

int main() {
  Sock s;
  s.local.ipv4 = 9;
  s.local.port = 49152;
  s.peer.ipv4 = 7;
  s.peer.port = 80;
  dirty_stack();
  if (port_of(&s, false) != 49152) {
    return 1;
  }
  dirty_stack();
  if (port_of(&s, true) != 80) {
    return 2;
  }
  // The conditional is an lvalue, so it can also be written through.
  bool peer = true;
  (peer ? s.peer : s.local).port = 81;
  if (s.peer.port != 81 || s.local.port != 49152) {
    return 3;
  }
  dirty_stack();
  if (made_port(true) != 11 || made_port(false) != 22) {
    return 4;
  }
  return 0;
}
