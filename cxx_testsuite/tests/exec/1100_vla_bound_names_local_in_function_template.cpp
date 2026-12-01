// A variable length array (GNU extension) in a function template whose bound
// names an earlier local must read the instantiation's copy of that local,
// not the template pattern's, which is never initialized.
#include <stddef.h>

int rows = 3;

template <typename T>
int Runtime(int count) {
  int n = count * static_cast<int>(sizeof(T));
  char buffer[n];
  for (int i = 0; i < n; i++) {
    buffer[i] = static_cast<char>(i);
  }
  return static_cast<int>(sizeof(buffer)) + buffer[n - 1];
}

template <typename T>
int ConstDependent() {
  const size_t n = sizeof(T) * 2;
  char buffer[n];
  buffer[0] = 1;
  return static_cast<int>(sizeof(buffer)) + buffer[0];
}

template <typename T>
int TwoDimensional(int height) {
  int cols = static_cast<int>(sizeof(T));
  T grid[height][cols];
  grid[height - 1][cols - 1] = 5;
  return static_cast<int>(sizeof(grid) / sizeof(T)) +
         static_cast<int>(grid[height - 1][cols - 1]);
}

int main() {
  if (Runtime<int>(rows - 1) != 15) return 1;
  if (Runtime<short>(rows) != 11) return 2;
  if (ConstDependent<int>() != 9) return 3;
  if (ConstDependent<double>() != 17) return 4;
  if (TwoDimensional<int>(rows) != 17) return 5;
  return 0;
}
