// GNU mode(TI) widens an integer typedef to __int128; noreturn may mark a
// function-pointer variable (as Dropbear does for _dropbear_exit).
typedef unsigned long wide_word __attribute__((mode(TI)));

static void die(void) __attribute__((noreturn));
static void die(void) {
  for (;;) {
  }
}

extern void (*exit_fn)(void) __attribute__((noreturn));
void (*exit_fn)(void) = die;

int main(void) {
  if (sizeof(wide_word) != 16) {
    return 1;
  }
  wide_word w = 1;
  w <<= 80;
  if (w == 0) {
    return 2;
  }
  if (exit_fn == 0) {
    return 3;
  }
  return 0;
}
