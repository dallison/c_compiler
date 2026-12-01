// A class template specialization named inside a class whose member list is
// still open (`std::map<std::string, Value>` in AdAstra's parameters::Value)
// can be instantiated before the class is complete.  Its layout must be redone
// once the class closes, or `pair<const std::string, Value>` keeps only the
// members seen so far and map nodes are allocated too small.
#include <map>
#include <string>
#include <variant>
#include <vector>

template <class A, class B>
struct Pair {
  A first;
  B second;
};

template <class K, class T>
struct Node {
  Node* left;
  Pair<const K, T> value;
};

template <class K, class T>
struct Tree {
  using value_type = Pair<const K, T>;
  Node<K, T>* root;
};

struct Open {
  int type;
  Tree<int, Open> tree;
  double pad[4];
};

struct Value {
  int type = 0;
  std::variant<std::string, long, std::vector<Value>,
               std::map<std::string, Value>>
      value;
};

int main() {
  if (sizeof(Pair<const int, Open>) < sizeof(int) + sizeof(Open)) return 1;
  if (sizeof(Node<int, Open>) < sizeof(void*) + sizeof(Pair<const int, Open>))
    return 2;
  if (sizeof(std::pair<const std::string, Value>) <
      sizeof(std::string) + sizeof(Value))
    return 3;

  std::map<std::string, Value> map;
  for (int i = 0; i < 20; i++) {
    Value& v = map[std::string(40, static_cast<char>('a' + i))];
    v.type = i;
    v.value = std::string(60, 'x');
  }
  Value outer;
  outer.value = map;
  Value copy = outer;
  const auto& copied = std::get<std::map<std::string, Value>>(copy.value);
  if (copied.size() != 20) return 4;
  int sum = 0;
  for (const auto& [key, value] : copied) {
    if (key.size() != 40 || std::get<std::string>(value.value).size() != 60)
      return 5;
    sum += value.type;
  }
  return sum == 190 ? 0 : 6;
}
