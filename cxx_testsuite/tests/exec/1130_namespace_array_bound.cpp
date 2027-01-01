// RUN: -std=c++26
// EXPECT_EXIT: 0

// Both range-for lowering and local array bounds need the inferred extent
// before the enclosing namespace's declaration list is compiled.
namespace bus {
namespace {
template <class T> struct Slot { T value; };
struct Device { int id; Slot<int> state; };
Device devices[] = {{1, {}}, {2, {}}, {4, {}}};
static_assert(sizeof(devices) / sizeof(devices[0]) == 3);

int collect() {
  Slot<int> saved[sizeof(devices) / sizeof(devices[0])];
  int count = 0;
  for (auto& device : devices)
    saved[count++].value = device.id;
  if (count != 3) return -1;
  int sum = 0;
  for (auto& slot : saved)
    sum += slot.value;
  return sum;
}
}  // namespace
}  // namespace bus

int main() { return bus::collect() == 7 ? 0 : 1; }
