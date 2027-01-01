// RUN: -std=c++17
// EXPECT_EXIT: 0

// Value-initializing a multidimensional scalar array member zeros every
// element. The first dimension's rows are arrays, so the constructor must
// not assign the integer 0 to a row.

struct Term {
  bool have_saved = false;
  short pairs[4][2]{};
  int unget[3]{};
};

Term g_term;

int main() {
  if (g_term.have_saved) {
    return 1;
  }
  for (int i = 0; i < 4; i++) {
    if (g_term.pairs[i][0] != 0 || g_term.pairs[i][1] != 0) {
      return 2;
    }
  }
  for (int i = 0; i < 3; i++) {
    if (g_term.unget[i] != 0) {
      return 3;
    }
  }
  Term local;
  local.pairs[3][1] = 9;
  if (local.pairs[3][1] != 9 || local.pairs[0][0] != 0) {
    return 4;
  }
  return 0;
}
