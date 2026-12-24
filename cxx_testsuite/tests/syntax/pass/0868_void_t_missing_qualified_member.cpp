// RUN: -std=c++14

template<class...> using void_t = void;
template<unsigned N> struct Constant { static constexpr unsigned value = N; };
template<class T, class = void> struct Size : Constant<sizeof(T)> {};
template<class T>
struct Size<T, void_t<decltype(T::static_size)>> : Constant<T::static_size> {};

template<class T> struct Box { T item; };
template<class T> struct Sized { static constexpr unsigned static_size = 17; };

// A concrete specialization is not a dependent scope just because it
// originated from a template. Missing members must discard the partial.
static_assert(Size<Box<int>>::value == sizeof(Box<int>), "use primary");
static_assert(Size<Sized<int>>::value == 17, "use partial");

unsigned consume(unsigned);
template<class T> unsigned check(const T*) { return consume(Size<T>::value); }
unsigned run(const Box<int>* p) { return check(p); }
