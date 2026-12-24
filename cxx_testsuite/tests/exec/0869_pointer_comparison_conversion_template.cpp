// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0

static int conversions;

template<class T> struct View {
  T* data;
  unsigned length;

  template<class U> operator U*() const {
    ++conversions;
    return data;
  }
  bool operator==(const View& other) const {
    return data == other.data && length == other.length;
  }
  bool operator!=(const View& other) const { return !(*this == other); }
};

int main() {
  const unsigned char bytes[] = {3, 4};
  const unsigned char* p = bytes;
  const View<const unsigned char> view{p, 2};
  const View<const unsigned char> shorter{p, 1};
  if (view == shorter || conversions != 0) return 1;
  if (!(view == p) || conversions != 1) return 2;
  if (!(view != p + 1) || conversions != 2) return 3;
  if (!(p == view) || conversions != 3) return 4;
  return 0;
}
