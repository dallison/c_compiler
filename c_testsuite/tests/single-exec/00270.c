#include <stdio.h>

/* LibTomMath MP_HAS pattern: sizeof of a stringized macro token detects
   whether the token was #defined (empty → sizeof("") == 1 → true) or
   left undefined (sizeof("TOKEN_NAME") > 1 → false).

   When the token is undefined the controlling expression is a compile-time
   false, so the guarded branch must be dead-code-eliminated and must NOT
   emit a reference to the missing symbol.  This exercises both the simple
   `if (MP_HAS(X))` form and the `if (MP_HAS(X) && runtime_cond)` form
   that requires constant folding inside functions with parameters. */

#define MP_STRINGIZE(x)   MP__STRINGIZE(x)
#define MP__STRINGIZE(x)  ""#x""
#define MP_HAS(x)         (sizeof(MP_STRINGIZE(BN_##x##_C)) == 1u)

/* BN_S_MP_MUL_DIGS_C is defined (empty) → MP_HAS yields true.
   BN_S_MP_TOOM_MUL_C and BN_S_MP_KARATSUBA_MUL_C are NOT defined. */
#define BN_S_MP_MUL_DIGS_C

/* Only s_mp_mul_digs is provided; the others are intentionally missing
   so that any surviving reference would be a link error. */
static int s_mp_mul_digs(int n) { return n + 1; }

int test_simple(int used) {
  /* Simple form: if (MP_HAS(X)) — no &&. */
  if (MP_HAS(S_MP_TOOM_MUL)) {
    /* Dead: BN_S_MP_TOOM_MUL_C is not defined. */
    extern int s_mp_toom_mul_simple(int);
    return s_mp_toom_mul_simple(used);
  }
  return s_mp_mul_digs(used);
}

int test_and(int used) {
  /* Combined form: MP_HAS && runtime condition. */
  if (MP_HAS(S_MP_TOOM_MUL) && used >= 100) {
    extern int s_mp_toom_mul_and(int);
    return s_mp_toom_mul_and(used);
  } else if (MP_HAS(S_MP_KARATSUBA_MUL) && used >= 80) {
    extern int s_mp_karatsuba_mul_and(int);
    return s_mp_karatsuba_mul_and(used);
  }
  return s_mp_mul_digs(used);
}

int test_or(int used) {
  /* || form: false || runtime → just runtime. */
  if (MP_HAS(S_MP_TOOM_MUL) || used >= 100) {
    return s_mp_mul_digs(used);
  }
  return 0;
}

int test_true_simple(void) {
  /* BN_S_MP_MUL_DIGS_C IS defined → MP_HAS is true. */
  if (MP_HAS(S_MP_MUL_DIGS)) {
    return s_mp_mul_digs(42);
  }
  return -1;
}

int test_true_and(int used) {
  /* true && runtime — the branch survives. */
  if (MP_HAS(S_MP_MUL_DIGS) && used > 0) {
    return s_mp_mul_digs(used);
  }
  return -1;
}

int main(void) {
  int rc = 0;
  if (test_simple(5) != 6) rc |= 1;
  if (test_and(5) != 6) rc |= 2;
  if (test_or(5) != 0) rc |= 4;
  if (test_true_simple() != 43) rc |= 8;
  if (test_true_and(10) != 11) rc |= 16;
  if (test_true_and(-1) != -1) rc |= 32;
  if (rc == 0) puts("ok");
  return rc;
}
