// RUN: -std=c++20
// EXPECT_EXIT: 0

// Capcom-shaped overload set: Wait({fd, stop}, POLLIN) must prefer the
// initializer_list / vector-like candidate over aggregate pollfd.  Ranking
// every aggregate braced-init as exact (0) made int→short for pollfd::events
// beat vector<int>, so Capcom registered the stop-fd number as the epoll mask.

#include <cstdint>
#include <initializer_list>

struct pollfd {
  int fd;
  short events;
  short revents;
};

template <class T>
struct Vector {
  int n;
  Vector(std::initializer_list<T> init) : n(static_cast<int>(init.size())) {}
};

enum : int { kViaVector = 1, kViaPollfd = 2 };

int Wait(const Vector<int>& fds, uint32_t events) {
  (void)fds;
  (void)events;
  return kViaVector;
}

int Wait(pollfd pfd) {
  (void)pfd;
  return kViaPollfd;
}

int main() {
  int cmd = 28;
  int stop = 32;
  return Wait({cmd, stop}, /*POLLIN*/ 1u) == kViaVector ? 0 : 1;
}
