// RUN: -std=c++17
// EXPECT_EXIT: 0

template<class T, class Record>
const T& field(const Record& record) {
  return record.data;
}

template<class T> struct Record {
  T data;
};

template<class T> struct Table {
  Record<T> item;

  T read() const {
    const auto& row = item;
    const auto& result = field<decltype(row.data)>(row);
    return result;
  }
};

int main() {
  Table<int> a{{42}};
  Table<long long> b{{1LL << 34}};
  return a.read() != 42 || b.read() != (1LL << 34);
}
