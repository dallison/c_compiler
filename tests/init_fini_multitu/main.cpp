#include <threads.h>

int lifetime_state;
int tls_destroyed;
thread_local int tls_constructed;

extern "C" void _Exit(int);
extern "C" int first_anchor();
extern "C" int bump_first();
extern "C" int bump_second();
extern "C" int shared_first();
extern "C" int shared_second();

static int worker(void*) {
  if (bump_first() != 11 || bump_second() != 21) return 1;
  if (tls_constructed != 1) return 2;
  if (shared_first() != 31 || shared_second() != 32) return 3;
  return 0;
}

static void check_worker() {
  thrd_t thread;
  int result;
  if (thrd_create(&thread, worker, nullptr) != thrd_success ||
      thrd_join(thread, &result) != thrd_success) {
    _Exit(31);
  }
  if (result != 0) _Exit(31 + result);
  // B constructs shared, then nested inside TlsSecond, then A constructs
  // TlsFirst. Destruction reverses completion order, not TU or scope order.
  if (tls_destroyed != 1234) _Exit(35);
  tls_destroyed = 0;
}

// Even a worker started by B's own TLS constructor needs A's initializer.
// Set the flag before thread creation so the worker won't launch another.
static int startup_checks;
extern "C" void during_tls_init() {
  if (startup_checks == 0) {
    startup_checks = 1;
    check_worker();
  }
}

__attribute__((constructor(101))) static void early_worker() {
  if (startup_checks != 1 || lifetime_state != 1) _Exit(36);
  check_worker();
  startup_checks = 2;
}

extern "C" void foreign_preinit() {
  if (lifetime_state == 0) {
    lifetime_state = 1;
  }
}

extern "C" void foreign_fini() {
  _Exit(lifetime_state == 6 && tls_destroyed == 1234 ? 0 : 30);
}

int main() {
  if (first_anchor() != 7 || lifetime_state != 3 || startup_checks != 2) {
    return lifetime_state + 20;
  }
  if (worker(nullptr) != 0) return 28;
  check_worker();
  if (bump_first() != 12 || bump_second() != 22) {
    return 29;
  }
  lifetime_state = 4;
  return 0;
}
