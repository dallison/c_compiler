// An alias template that does not name a class template is still a valid
// template template argument outside any template declaration.
template <template <typename> class ValueT, typename... Keys>
struct Holder {
  template <typename K>
  static int Size() {
    return (int)sizeof(ValueT<K>);
  }
};

template <typename T>
using IntT = int;
template <typename T>
using PointerT = T*;
template <typename T>
using Same = T;

Holder<IntT, char, double> global_ints;

int main() {
  Holder<PointerT, char> pointers;
  Holder<Same, double> same;
  (void)pointers;
  (void)same;
  (void)global_ints;
  if (Holder<IntT, char, double>::Size<double>() != (int)sizeof(int)) return 1;
  if (Holder<PointerT, char>::Size<char>() != (int)sizeof(char*)) return 2;
  if (Holder<Same, double>::Size<double>() != (int)sizeof(double)) return 3;
  return 0;
}
