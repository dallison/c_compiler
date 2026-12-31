// RUN: -std=c++26

struct Event {
  int value;
  template<bool Flag> int read() const { return Flag ? value : 0; }
};

bool invalid(const Event& e, bool state, bool hid) {
  if (!state || e.value < 0 || e.value > (hid ? 2 : 1))
    return true;
  return false;
}

bool outside(const Event* e, int limit) {
  return e->value < 0 || e->value > (limit);
}

// Logical operators can also occur inside genuine template arguments.
int read(const Event& e) {
  return e.read<false || true>();
}
