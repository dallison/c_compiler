// RUN: -std=c++26 -fcontracts=observe
// EXPECT_EXIT: 0

// A contract predicate is a complete-class context ([class.mem]): it can name
// members declared after the function.  Each predicate must also be evaluated.

#include <contracts>

int violations;

void handle_contract_violation(const std::contracts::contract_violation&) {
  violations++;
}

class Counter {
 public:
  explicit Counter(int start) pre(start < kLimit) : value_(start) {}

  int twice() const pre(value_ > 0) post(r : r == doubled()) {
    return value_ * 2;
  }
  int& slot() pre [[maybe_unused]] ((value_ > 0) && positive(limit_)) {
    return value_;
  }
  int add(const int n) const pre(n < limit_) post(r : r == n + value_);
  static int clamp(int n) pre(positive(n)) { return n; }

  template <class T>
  T scaled(const T n) const pre(n < static_cast<T>(limit_)) {
    return n * value_;
  }

 private:
  static bool positive(int n) { return n > 0; }
  int doubled() const { return value_ * 2; }

  static constexpr int kLimit = 100;
  int value_;
  int limit_ = 10;
};

int Counter::add(const int n) const { return n + value_; }

template <class T>
struct Box {
  T get() const pre(full_) post(r : r == value_) { return value_; }
  void set(const T& v) pre(accepts(v)) {
    value_ = v;
    full_ = true;
  }
  bool accepts(const T& v) const { return v != T{}; }
  T value_{};
  bool full_ = false;
};

int main() {
  Counter c(3);
  if (c.twice() != 6 || c.slot() != 3 || c.add(4) != 7 ||
      Counter::clamp(1) != 1 || c.scaled(2L) != 6) {
    return 1;
  }
  Box<int> box;
  box.set(5);
  if (box.get() != 5 || violations != 0) return 2;

  Counter low(-1);
  (void)low.twice();
  if (violations != 1) return 3;
  (void)low.slot();
  if (violations != 2) return 4;
  (void)c.add(50);
  if (violations != 3) return 5;
  (void)Counter::clamp(-4);
  if (violations != 4) return 6;
  (void)c.scaled(11);
  if (violations != 5) return 7;
  Counter high(100);
  if (violations != 6) return 8;
  Box<long> empty;
  (void)empty.get();
  if (violations != 7) return 9;
  empty.set(0);
  if (violations != 8) return 10;
  return 0;
}
