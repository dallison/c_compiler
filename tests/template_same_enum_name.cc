template <class T>
struct atomic {
  T load() const { return {}; }
};

namespace a {
struct P {
  enum State { kAvailable, kQueued };
  atomic<State> s;
};
}  // namespace a

namespace b {
struct Q {
  enum State { STATE_MODIFIED_MAP = 0, CLEAN = 2 };
  atomic<State> s;
  State get() const {
    return s.load() == STATE_MODIFIED_MAP ? STATE_MODIFIED_MAP : CLEAN;
  }
};
}  // namespace b

int main() { return 0; }
