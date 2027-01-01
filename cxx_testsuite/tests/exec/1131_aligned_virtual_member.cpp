// The hidden pointer precedes the members. Inserting it can either consume
// existing padding or introduce more padding before the context.
struct alignas(16) Context {
  unsigned long long regs[4];
};
struct Scheduler {
  virtual ~Scheduler() = default;
  void* state;
  Context context;
};
struct WithBase : Context {
  virtual ~WithBase() = default;
  int id;
};
static_assert(alignof(Scheduler) == 16);
static_assert(__builtin_offsetof(Scheduler, context) == 16);
static_assert(sizeof(Scheduler) == 48);
static_assert(__builtin_offsetof(WithBase, id) == 48);

int main() {
  Scheduler s;
  WithBase b;
  return reinterpret_cast<char*>(&s.context) - reinterpret_cast<char*>(&s) != 16 ||
         reinterpret_cast<char*>(static_cast<Context*>(&b)) -
             reinterpret_cast<char*>(&b) != 16;
}
