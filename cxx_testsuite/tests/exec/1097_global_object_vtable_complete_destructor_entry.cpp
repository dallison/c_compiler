// A class with a virtual base and a virtual destructor whose vtable is used only
// by the dynamic initializer of a global object (as `std::cout` is in the
// library): the vtable's complete-object destructor entry is still emitted.
static int destroyed;

struct Ios {
  virtual ~Ios() { ++destroyed; }
  int state = 1;
};

template <typename CharT>
struct BasicStream : virtual Ios {
  explicit BasicStream(CharT* buffer) : buffer(buffer) {}
  ~BasicStream() override { ++destroyed; }
  CharT* buffer;
};

static char storage[4] = "abc";
static BasicStream<char> stream(storage);

int main() {
  Ios* base = &stream;
  if (base->state != 1 || stream.buffer[1] != 'b') return 1;
  Ios* heap = new BasicStream<char>(storage);
  delete heap;
  if (destroyed != 2) return 2;
  return 0;
}
