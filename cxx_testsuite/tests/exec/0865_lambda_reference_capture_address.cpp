// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0

template<class T> struct View {
  T* data;
  T* operator&() const { return data; }
};

int main() {
  int first = 1, second = 2;
  View<const int> view{&first};
  // Capturing the object stores its real address; an explicit & still
  // calls the overload and observes changes made after capture.
  auto read = [&] { return &view; };
  auto alias = [&v = view] { return v.data; };
  view.data = &second;
  if (read() != &second) return 1;
  if (alias() != &second) return 2;
  return 0;
}
