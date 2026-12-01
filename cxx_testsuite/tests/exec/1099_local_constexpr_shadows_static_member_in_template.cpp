// A block-scope constant in a class template's member function hides the
// class's same-named static member.  Instantiating the body must keep the
// local's own declaration (AdAstra's TCPClientHandler::VLog shadows
// kMaxMessageSize with a smaller buffer size).
#include <stddef.h>

template <typename T>
struct Handler {
  int Fixed();
  int Dependent();
  int Inline() {
    constexpr size_t kMaxMessageSize = 64;
    char buffer[kMaxMessageSize];
    buffer[0] = 3;
    const size_t* size = &kMaxMessageSize;
    return static_cast<int>(*size + sizeof(buffer)) + buffer[0];
  }
  size_t Member() const { return kMaxMessageSize; }

 protected:
  static constexpr size_t kMaxMessageSize = 4096;
  static constexpr size_t kScaled = sizeof(T) * 4;
};

template <typename T>
int Handler<T>::Fixed() {
  constexpr size_t kMaxMessageSize = 256;
  char buffer[kMaxMessageSize];
  buffer[0] = 1;
  const size_t* size = &kMaxMessageSize;
  return static_cast<int>(*size + sizeof(buffer)) + buffer[0];
}

template <typename T>
int Handler<T>::Dependent() {
  const size_t kScaled = sizeof(T) * 2;
  char buffer[kScaled];
  buffer[0] = 2;
  const size_t* size = &kScaled;
  return static_cast<int>(*size + sizeof(buffer)) + buffer[0];
}

int main() {
  Handler<int> h;
  if (h.Fixed() != 513) return 1;
  if (h.Dependent() != 18) return 2;
  if (h.Inline() != 131) return 3;
  if (h.Member() != 4096) return 4;
  Handler<double> d;
  if (d.Dependent() != 34) return 5;
  return 0;
}
