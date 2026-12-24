// RUN: -std=c++14

namespace font {
struct Accelerator;

struct Glyph {
  template<class T> int read(const T& a) const { return a.metrics->advance(); }
  int width(const Accelerator& a, const Accelerator& b) const {
    // Both the first call and the cache hit must wait for Accelerator.
    return read(a) + read(b);
  }
};
}

// The first namespace block ends before the deduced argument is complete.
namespace font {
struct Metrics { int advance() const { return 42; } };
struct Accelerator { const Metrics* metrics; };
}

int width(const font::Accelerator& a, const font::Accelerator& b) {
  return font::Glyph{}.width(a, b);
}
