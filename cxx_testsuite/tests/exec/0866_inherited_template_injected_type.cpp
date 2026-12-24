// RUN: -std=c++14
// EXPECT_EXIT: 0

namespace wire {
template<class T, unsigned Size = sizeof(T)>
struct Integer {
  T value;
};

typedef Integer<unsigned short> Word;

namespace layout {
struct Flags : Word {
  // The inherited injected-class-name denotes Word, not the primary template.
  Integer& operator=(unsigned short bits) {
    value = bits;
    return *this;
  }

  Integer<unsigned> wide() const { return {value}; }
};
}
}

int main() {
  wire::layout::Flags flags;
  wire::Word& word = (flags = 42);
  if (&word != &flags || word.value != 42) return 1;
  word.value = 23;
  wire::Integer<unsigned> wide = flags.wide();
  return wide.value != 23;
}
