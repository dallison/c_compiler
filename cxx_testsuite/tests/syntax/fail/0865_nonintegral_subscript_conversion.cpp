// RUN: -std=c++14
// EXPECT: Subscripts must be integral types

struct Index {
  operator double() const { return 1.5; }
};

int read(const int* data, Index index) {
  // A trailing double-to-integer conversion is not applied by built-in [].
  return data[index];
}
