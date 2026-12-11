int putchar(int c) asm("putchar");

// Lower init_priority runs first, even when the variable is declared later.
// A reader at 102 must observe the writer at 101, and an unadorned global
// runs after both.

int log[4];
int n;

struct Mark {
  int id;
  Mark(int i) : id(i) { log[n++] = id; }
};

__attribute__((init_priority(102))) Mark second(2);
__attribute__((init_priority((101)))) Mark first(1);
Mark third(3);

int main(void) {
  if (n != 3) {
    return 1;
  }
  if (log[0] != 1 || log[1] != 2 || log[2] != 3) {
    return 2;
  }
  putchar('M');
  return 0;
}
