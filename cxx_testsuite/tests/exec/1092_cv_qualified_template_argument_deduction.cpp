// Deducing `M` from `Message<const M>` against `Message<const Answer>` strips
// the pattern's cv-qualifiers: `M` is `Answer`, not `const Answer`
// ([temp.deduct.type]/8).  A callback member naming its own class template
// (`SerSub` holding a std::function taking shared_ptr<SerSub>) must not send
// deduction into a loop.
#include <functional>
#include <memory>
#include <string>
#include <type_traits>

struct MsgBase {};
struct Answer : MsgBase {
  int v = 7;
};

template <typename T>
struct Message {
  T* p;
};

template <typename M>
int One(Message<const M>) {
  return std::is_const_v<M> ? 1 : 2;
}
template <typename M>
int Two(M*, Message<const M>) {
  return std::is_const_v<M> ? 10 : 20;
}
template <typename M>
int Three(Message<const M>, M*) {
  return std::is_const_v<M> ? 100 : 200;
}
template <typename M>
int Four(Message<volatile const M>) {
  return std::is_const_v<M> || std::is_volatile_v<M> ? 1000 : 2000;
}

template <typename T>
struct Deserializer {};

template <typename T, typename D>
struct SerSub {
  std::function<void(std::shared_ptr<SerSub<T, D>>, Message<const T>)>
      callback;
};

template <typename T>
using ProtoSub = SerSub<T, Deserializer<T>>;

struct Options {
  int depth = 0;
};

struct Module {
  template <typename M, typename = std::enable_if_t<
                            std::is_base_of<MsgBase, M>::value>>
  int Reg(const std::string& channel, const Options& options,
          std::function<void(std::shared_ptr<ProtoSub<M>>,
                             Message<const M>)> cb) {
    M m;
    cb(nullptr, Message<const M>{&m});
    return (int)channel.size() + options.depth;
  }
  template <typename M, typename = std::enable_if_t<
                            std::is_base_of<MsgBase, M>::value>>
  int Reg(const std::string& channel,
          std::function<void(std::shared_ptr<ProtoSub<M>>,
                             Message<const M>)> cb) {
    return Reg(channel, {}, std::move(cb));
  }
};

int got = 0;

int main() {
  Message<const Answer> m{};
  Answer a;
  Message<const volatile Answer> cv{};
  if (One(m) + Two(&a, m) + Three(m, &a) != 222) return 1;
  if (Four(cv) != 2000) return 2;
  Module module;
  int r = module.Reg<Answer>(
      "abc", [](std::shared_ptr<ProtoSub<Answer>>, Message<const Answer> msg) {
        got = msg.p->v;
      });
  if (r != 3 || got != 7) return 3;
  return 0;
}
