// RUN: -std=c++26
// EXPECT_EXIT: 0

struct Thread {
  int* ptr;
};

static Thread* active;
static int reads;

struct CurrentThread {
  Thread* get() const {
    ++reads;
    return active;
  }
  operator Thread*() const { return get(); }
  Thread* operator->() const { return get(); }
};

static bool has_ptr(const CurrentThread& current) {
  return current && current->ptr;
}

struct WithBool {
  operator Thread*() const { return nullptr; }
  explicit operator bool() const { return true; }
};

struct WithInt {
  operator Thread*() const { return nullptr; }
  operator int() const { return 1; }
};

int main() {
  CurrentThread current;
  if (current) return 1;
  if (has_ptr(current) || reads != 2) return 2;

  Thread thread{nullptr};
  active = &thread;
  if (!current) return 3;
  if (has_ptr(current) || reads != 5) return 4;
  int value = 0;
  thread.ptr = &value;
  if (!has_ptr(current) || reads != 7) return 5;
  bool present = current;
  if (present != true || reads != 8) return 6;

  // Both identity and arithmetic conversions beat pointer-to-bool.
  if (!WithBool{}) return 7;
  if (!WithInt{}) return 8;
  return 0;
}
