// RUN: -std=c++14

#define CONST64(x) (x ## LL)

long min_like = CONST64(-1);
long plus_like = CONST64(+1);

int main(void) {
  return (min_like == -1LL && plus_like == 1LL) ? 0 : 1;
}
