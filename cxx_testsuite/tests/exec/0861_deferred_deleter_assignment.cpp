// RUN: -std=c++26
// EXPECT_EXIT: 0

#include <memory>

struct Device {
  virtual ~Device() = default;
};

struct Disk : Device {
  // The return type names default_delete<Disk> before Disk is complete.
  static std::unique_ptr<Disk> create();
};

int main() {
  std::unique_ptr<Device> dest;
  // The converting assignment's E&& must refer to the instantiated deleter.
  dest = Disk::create();
  return dest ? 0 : 1;
}

std::unique_ptr<Disk> Disk::create() {
  return std::make_unique<Disk>();
}
