// A default constructor that is only declared where the class is used (defined
// later, or in another translation unit as toolbelt::TCPSocket's is) is still
// user-provided, so value-initialization from `{}` must call it.
#include <new>

static int constructed = 0;

struct Base {
  int fd = -1;
};

struct Socket : Base {
  Socket();
};

struct Client {
  Socket command;
  Socket event;
  void Reset() {
    command = {};
    event = {};
  }
};

struct Holder {
  Socket socket;
};

int main() {
  Socket a;
  if (a.fd != 1) return 1;
  a = {};
  if (a.fd != 2) return 2;

  Client c;
  c.Reset();
  if (c.command.fd != 5 || c.event.fd != 6) return 3;

  Holder h{};
  if (h.socket.fd != 7) return 4;

  alignas(Holder) unsigned char storage[sizeof(Holder)];
  Holder* p = new (storage) Holder{};
  if (p->socket.fd != 8) return 5;
  p->~Holder();

  Holder* q = new Holder{};
  if (q->socket.fd != 9) return 6;
  delete q;
  return 0;
}

Socket::Socket() { fd = ++constructed; }
