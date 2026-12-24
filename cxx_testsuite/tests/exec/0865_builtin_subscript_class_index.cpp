// RUN: -std=c++14 -O2
// EXPECT_EXIT: 0

static int conversions;

template<class T> struct Index {
  T value;
  operator unsigned() const {
    ++conversions;
    return value;
  }
  operator int*() const { return nullptr; }
};

struct Condition {
  Index<unsigned short> axis;
  template<class T> int evaluate(const T* coords) const {
    return coords[axis];
  }
};

int main() {
  int coords[] = {17, 34, 51};
  const Condition condition{{2}};
  if (condition.evaluate(coords) != 51 || conversions != 1) return 1;
  coords[condition.axis] = 68;
  if (coords[2] != 68 || conversions != 2) return 2;
  if (condition.axis[coords] != 68 || conversions != 3) return 3;
  return 0;
}
