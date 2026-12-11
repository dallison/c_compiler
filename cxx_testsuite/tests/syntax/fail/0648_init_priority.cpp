// RUN: -std=c++20
// EXPECT: 'init_priority' attribute applies only to namespace-scope variables
// EXPECT: 'init_priority' attribute argument must be an integer between 101 and 65535

void function_scope(void) {
  static int local __attribute__((init_priority(200)));
  (void)local;
}

int too_low __attribute__((init_priority(10)));
