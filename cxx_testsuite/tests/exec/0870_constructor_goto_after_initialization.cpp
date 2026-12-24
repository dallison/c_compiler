// RUN: -std=c++14
// EXPECT_EXIT: 0

template<class T>
struct Reader {
  int result = 0;
  int error = -1;

  Reader(const T* input) {
    const T* data = input;
    if (!data) goto fail;
    result = *data;
    if (!result) goto fail;
    return;
  fail:
    result = error;
  }
};

int main() {
  int n = 42;
  Reader<int> valid(&n);
  Reader<int> missing(nullptr);
  return valid.result != 42 || missing.result != -1;
}
