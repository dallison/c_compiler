// RUN: -target aarch64-unknown-daveos-davecc -std=c++26

namespace Wire {
namespace {
struct PathBeneath {
  unsigned long allowed;
  int parent_fd;
} __attribute__((packed));
static_assert(sizeof(PathBeneath) == 12);
static_assert(alignof(PathBeneath) == 1);

// Inline bodies must see the final offsets and tail padding.
struct Packet {
  char tag;
  int value;
  static constexpr int bytes() { return sizeof(Packet); }
} __attribute__((__packed__)) __attribute__((aligned(2)));
static_assert(__builtin_offsetof(Packet, value) == 1);
static_assert(alignof(Packet) == 2);
static_assert(sizeof(Packet) == 6);
static_assert(Packet::bytes() == 6);
}  // namespace
}  // namespace Wire
