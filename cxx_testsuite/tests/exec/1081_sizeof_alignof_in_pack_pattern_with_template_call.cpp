// `sizeof(T)` and `alignof(T)` inside a pack-expansion pattern measure the
// pattern's own element even when the pattern also calls a function template
// with that element.  This is protobuf's FlatAllocation CalculateEnds.
#include <initializer_list>

template <template <typename> class ValueT, typename... Keys>
class TypeMap {
 public:
  template <typename K>
  ValueT<K>& Get() {
    return static_cast<Base<K>&>(payload_).value;
  }
  template <typename K>
  const ValueT<K>& Get() const {
    return static_cast<const Base<K>&>(payload_).value;
  }

 private:
  template <typename K>
  struct Base {
    ValueT<K> value{};
  };
  struct Payload : Base<Keys>... {};
  Payload payload_;
};

template <typename T>
using IntT = int;

struct ExpressionEater {
  template <typename T>
  ExpressionEater(T&&) {}
};
static void Fold(std::initializer_list<ExpressionEater>) {}
static void FoldInts(std::initializer_list<long>) {}

struct Wide {
  char bytes[40];
};
struct alignas(16) Aligned {
  char c;
};

template <typename... T>
TypeMap<IntT, T...> CalculateEnds(const TypeMap<IntT, T...>& sizes) {
  int total = 0;
  TypeMap<IntT, T...> out;
  Fold({(out.template Get<T>() = total +=
         sizeof(T) * sizes.template Get<T>())...});
  return out;
}

template <typename K>
long One() {
  return 1;
}

template <typename... T>
long SizeTimesCall() {
  long total = 0;
  FoldInts({(total += (long)sizeof(T) * One<T>())...});
  return total;
}

template <typename... T>
long AlignPlusCall() {
  long total = 0;
  FoldInts({(total += (long)alignof(T) + (One<T>() - 1))...});
  return total;
}

int main() {
  TypeMap<IntT, char, Wide, short, Aligned> sizes;
  sizes.Get<char>() = 100;
  sizes.Get<Wide>() = 3;
  sizes.Get<short>() = 5;
  sizes.Get<Aligned>() = 2;
  TypeMap<IntT, char, Wide, short, Aligned> ends = CalculateEnds(sizes);
  if (ends.Get<char>() != 100) return 1;
  if (ends.Get<Wide>() != 100 + 3 * 40) return 2;
  if (ends.Get<short>() != 220 + 5 * 2) return 3;
  if (ends.Get<Aligned>() != 230 + 2 * 16) return 4;

  if (SizeTimesCall<char, Wide, short>() != 1 + 40 + 2) return 5;
  if (AlignPlusCall<char, Aligned, long>() != 1 + 16 + alignof(long)) return 6;
  return 0;
}
