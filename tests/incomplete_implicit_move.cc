struct Value;

template <class T>
void make(void* p) {
  new (p) T();
}

void trigger(void* p) { make<Value>(p); }

struct Value {
  Value() {}
  Value(const Value&) {}
  Value(Value&&) noexcept {}
  ~Value() {}
};

int main() { return 0; }
