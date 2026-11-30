#include <memory>

int main() {
  std::unique_ptr<unsigned char[]> buffer;
  if (buffer == 0) {
    return 1;
  }
  if (buffer == NULL) {
    return 0;
  }
  return 2;
}
