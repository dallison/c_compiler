// An init-capture is a variable declared in the lambda body's scope, so it
// hides a data member of the enclosing class with the same name:
// `[sender = sender]` reads the member once, and the body uses the capture.
#include <functional>
#include <map>
#include <string>

struct Target {
  int value = 40;
};

struct Guard {
  Target* server;
  int sender;
  int Go() {
    auto both = [server = server, sender = sender]() {
      return server->value + sender;
    };
    auto shifted = [sender = sender + 1](int value) { return value + sender; };
    return both() * 10 + shifted(0);
  }
};

template <typename T>
struct Holder {
  T value;
  int sender;
  int Go() {
    auto f = [value = value, sender = sender]() {
      auto g = [value, &sender]() { return value + sender; };
      return g();
    };
    return f();
  }
};

struct Server {
  std::map<std::string, int> channels;
  std::function<void()> pending;
  void Run(std::function<void()> f) { pending = std::move(f); }
  void Bridge(const std::string& name, int sender) {
    struct BridgeGuard {
      Server* server;
      std::string channel_name;
      int sender;
      ~BridgeGuard() {
        server->Run([server = server, channel_name = channel_name,
                     sender = sender]() {
          auto it = server->channels.find(channel_name);
          if (it != server->channels.end()) {
            it->second += sender;
          }
        });
      }
    } guard{this, name, sender};
  }
};

int main() {
  Target target;
  Guard guard{&target, 2};
  if (guard.Go() != 423) return 1;
  Holder<int> holder{30, 4};
  if (holder.Go() != 34) return 2;
  Server s;
  s.channels["a"] = 1;
  s.Bridge("a", 41);
  s.pending();
  if (s.channels["a"] != 42) return 3;
  return 0;
}
