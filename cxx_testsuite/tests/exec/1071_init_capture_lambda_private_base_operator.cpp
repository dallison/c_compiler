// `Result<T>` privately derives from `OperatorBase<T>`, which provides the
// dereference operators, and re-exposes them with a using-declaration in its
// public section (the shape of `absl::StatusOr`).  `*r` inside a lambda with an
// init-capture is analyzed again once the capture fields are known.  That second
// analysis runs in the closure's context, which is not `Result` or a friend of
// it, so the implicit object must convert to the private base by the access
// already checked for the member.
template <typename T>
struct OperatorBase;

template <typename T>
class Result : private OperatorBase<T> {
 public:
  friend struct OperatorBase<T>;
  explicit Result(T v) : data_(v) {}
  using Result::OperatorBase::operator*;

 private:
  T data_;
};

template <typename T>
struct OperatorBase {
  T& operator*() & { return static_cast<Result<T>&>(*this).data_; }
  const T& operator*() const& { return static_cast<const Result<T>&>(*this).data_; }
};

static int Check(int base) {
  auto f = [n = base](int source) -> int {
    Result<int> r(n);
    auto m = *r;
    return m + source;
  };
  return f(1);
}

static int CheckMutating(int base) {
  auto f = [n = base](int source) -> int {
    Result<int> r(n);
    *r = source;
    return *r + n;
  };
  return f(3);
}

int main() {
  if (Check(5) != 6) return 1;
  if (CheckMutating(9) != 12) return 2;
  return 0;
}
