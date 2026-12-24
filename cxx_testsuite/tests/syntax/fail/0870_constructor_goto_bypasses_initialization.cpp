// RUN: -std=c++14
// EXPECT: Goto cannot enter a scope by bypassing a variable initialization
// EXPECT: Initialization of 'skipped' is bypassed
// EXPECT-NOT: Initialization of 'ready' is bypassed

struct Reader {
  int result = 0;
  int error = -1;

  Reader(int input) {
    int ready = input;
    if (!ready) goto fail;
    int skipped = ready;
  fail:
    result = skipped;
  }
};

Reader reader(1);
