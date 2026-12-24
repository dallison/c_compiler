// RUN: -std=c++14
// EXPECT: Integer type expected

struct Number {
  operator double() const { return 1.5; }
};

void update(unsigned& flags, Number number) {
  flags &= number;
}
