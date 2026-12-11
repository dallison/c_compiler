struct Handle {
  int* ptr = nullptr;

  Handle() = default;
  Handle(const Handle& other) : ptr(other.ptr) {}
  Handle(Handle&& other) noexcept : ptr(other.ptr) {
    other.ptr = nullptr;
    ++moves;
  }

  static int moves;
};

int Handle::moves = 0;

struct Entry {
  unsigned id;
  Handle handle;
  char name[4];
};

int main() {
  int value = 42;
  Entry src{7, {}, "shm"};
  src.handle.ptr = &value;
  Entry dst(static_cast<Entry&&>(src));
  if (Handle::moves != 1 || dst.handle.ptr != &value || src.handle.ptr)
    return 1;
  if (dst.id != 7 || dst.name[0] != 's' || dst.name[2] != 'm')
    return 2;
  return 0;
}
