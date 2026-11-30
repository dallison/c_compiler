// Inside a member of a class, the injected-class-name of a base class is found
// before a namespace-scope declaration of the same name.  `Client` derives from
// `common::Channel<int>`, and an enclosing namespace also declares a class
// template named `Channel` that has no `Open` member.  `Channel::Open` must name
// the inherited injected-class-name, as in AdAstra's `TCPClient::Init` inside
// `adastra::capcom::client::Client`.  Choosing the namespace template would
// fail, because it has no `Open`.
namespace common {
template <typename T> class Channel {
 public:
  static int Open(int x) { return x + 1; }
};
}  // namespace common

namespace app {

template <typename T> struct Channel {};

namespace client {
class Client : public common::Channel<int> {
 public:
  static int Connect(int x) { return Channel::Open(x) * 10; }
};
}  // namespace client

// A class template that uses its own injected-class-name as a qualifier still
// resolves it to itself.
namespace self {
template <typename T> struct Self {
  static int Value() { return Self::Helper() + 1; }
  static int Helper() { return 4; }
};
}  // namespace self
}  // namespace app

int main() {
  if (app::client::Client::Connect(2) != 30) return 1;
  if (app::self::Self<char>::Value() != 5) return 2;
  return 0;
}
