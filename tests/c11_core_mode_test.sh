#!/bin/bash
set -euo pipefail

DAVECC="$1"
ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/c11-core-mode.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

compile_source() {
  local name="$1"
  local target="$2"
  local source="$3"
  shift 3
  local src="$WORK/$name.c"
  printf '%s\n' "$source" > "$src"
  "$ROOT/$DAVECC" -target "$target" -std=c11 -S "$@" "$src" \
      -o "$WORK/$name.s" >"$WORK/$name.out" 2>&1
}

expect_compile() {
  local name="$1"
  local target="$2"
  local source="$3"
  shift 3
  if ! compile_source "$name" "$target" "$source" "$@"; then
    echo "$name: expected compilation success" >&2
    sed 's/^/  /' "$WORK/$name.out" >&2
    exit 1
  fi
  if [[ -s "$WORK/$name.out" ]]; then
    echo "$name: unexpected diagnostics" >&2
    sed 's/^/  /' "$WORK/$name.out" >&2
    exit 1
  fi
}

expect_fail() {
  local name="$1"
  local target="$2"
  local pattern="$3"
  local source="$4"
  shift 4
  set +e
  compile_source "$name" "$target" "$source" "$@"
  local status=$?
  set -e
  local output
  output="$(<"$WORK/$name.out")"
  if [[ "$status" -eq 0 && "$output" != *"error:"* ]]; then
    echo "$name: expected compilation failure" >&2
    exit 1
  fi
  if [[ "$output" != *"$pattern"* ]]; then
    echo "$name: missing expected diagnostic: $pattern" >&2
    sed 's/^/  /' "$WORK/$name.out" >&2
    exit 1
  fi
}

expect_compile atomic_language x86_64 \
  '_Atomic int value = 1;
_Atomic(int *) pointer;
struct holder { _Atomic unsigned count; };
_Noreturn void stop(void) { for (;;) {} }
int test(void) {
  int old = value;
  value = old + 1;
  value++;
  ++value;
  value += 3;
  value -= 2;
  return value;
}'

expect_fail atomic_aarch64_profile aarch64 \
  "atomic types are unavailable on this target" \
  '#ifndef __STDC_NO_ATOMICS__
#error aarch64 must advertise incomplete C11 atomic support
#endif
_Atomic int value;'

expect_compile atomic_language_riscv riscv \
  '_Atomic int value;
int test(void) { value++; value += 2; return value; }'

expect_compile noreturn_redeclaration x86_64 \
  'void stop(void);
_Noreturn void stop(void) { for (;;) {} }
_Noreturn void again(void);
void again(void) { for (;;) {} }'

expect_compile atomic_header x86_64 \
  '#include <stdatomic.h>
#include <stdnoreturn.h>
atomic_int value = ATOMIC_VAR_INIT(1);
atomic_flag flag = ATOMIC_FLAG_INIT;
noreturn void stop(void) { for (;;) {} }
int test(void) {
  int expected = 1;
  atomic_store(&value, 2);
  if (!atomic_compare_exchange_strong(&value, &expected, 3)) {
    return 1;
  }
  if (atomic_fetch_add(&value, 2) != 3) {
    return 2;
  }
  if (atomic_fetch_or(&value, 2) != 5 ||
      atomic_fetch_and(&value, 6) != 7 ||
      atomic_fetch_xor(&value, 3) != 6) {
    return 5;
  }
  if (atomic_flag_test_and_set(&flag)) {
    return 3;
  }
  atomic_flag_clear(&flag);
  atomic_thread_fence(memory_order_seq_cst);
  return atomic_load(&value) == 5 ? 0 : 4;
}'

expect_compile c23_stdnoreturn x86_64 \
  '#include <stdnoreturn.h>
noreturn void stop(void) { for (;;) {} }
int test(void) { return 0; }' \
  -std=c23

expect_compile c23_fenv x86_64 \
  '#include <fenv.h>
int test(void) {
  femode_t mode;
  fexcept_t flags = FE_INVALID;
  return fegetmode(&mode) || fesetmode(FE_DFL_MODE) ||
         fesetexcept(FE_INVALID) ||
         fetestexceptflag(&flags, FE_INVALID) != FE_INVALID;
}' \
  -std=c23

expect_compile c23_complex_header x86_64 \
  '#include <complex.h>
#if __STDC_VERSION_COMPLEX_H__ != 202311L
#error incorrect C23 complex header version
#endif
double complex value = CMPLX(1.0, 2.0);
int test(void) { return creal(value) != 1.0 || cimag(value) != 2.0; }' \
  -std=c23 -isystem "$ROOT/libc/include"

expect_fail atomic_aggregate x86_64 \
  "_Atomic currently supports only scalar and pointer types" \
  'struct pair { int x; int y; };
_Atomic(struct pair) value;'

expect_fail atomic_bitfield x86_64 \
  "Atomic-qualified member cannot be a bitfield" \
  'struct bits { _Atomic unsigned value : 1; };'

expect_fail atomic_nested x86_64 \
  "_Atomic cannot be applied to an atomic type" \
  '_Atomic(_Atomic int) value;'

expect_fail atomic_redeclaration x86_64 \
  "redeclared with different type" \
  '_Atomic int value;
int value;'

expect_fail noreturn_object x86_64 \
  "'noreturn' attribute applies only to functions" \
  '_Noreturn int value;'

expect_fail noreturn_typedef x86_64 \
  "'noreturn' attribute applies only to functions" \
  'typedef _Noreturn void function_type(void);'

expect_fail atomic_unsupported_compound x86_64 \
  "atomic compound assignment is not supported" \
  '_Atomic int value;
int test(void) { return value *= 2; }'

expect_fail atomic_float_increment x86_64 \
  "atomic increment and decrement require integral or pointer type" \
  '_Atomic float value;
int test(void) { return value++ != 0; }'

expect_fail atomic_pcode pcode \
  "atomic types are unavailable on this target" \
  '#ifndef __STDC_NO_ATOMICS__
#error pcode must advertise unavailable atomics
#endif
_Atomic int value;'

expect_fail atomic_arm_profile arm \
  "atomic types are unavailable on this target" \
  '#ifndef __STDC_NO_ATOMICS__
#error arm must advertise incomplete C11 atomic support
#endif
_Atomic int value;'

expect_compile unsupported_profile_macros pcode \
  '#if __STDC_NO_ATOMICS__ != 1
#error unsupported target must define __STDC_NO_ATOMICS__
#endif
#if __STDC_NO_THREADS__ != 1
#error unsupported target must advertise unavailable threads
#endif
#ifdef __STDC_NO_COMPLEX__
#error complex arithmetic is supported
#endif
#ifdef __STDC_NO_VLA__
#error VLA support must not be disabled
#endif
int test(void) { return 0; }'

expect_compile optional_macros x86_64 \
  '#ifdef __STDC_NO_ATOMICS__
#error native target must support milestone atomics
#endif
#ifdef __STDC_NO_THREADS__
#error native target must support C11 threads
#endif
#ifdef __STDC_NO_COMPLEX__
#error complex arithmetic is supported
#endif
#ifdef __STDC_NO_VLA__
#error VLA support must not be disabled
#endif
int test(int n) { int values[n]; return sizeof(values) != 0; }'

expect_compile complex_generic x86_64 \
  'typedef float _Complex complex_float;
typedef double _Complex complex_double;
typedef long _Complex complex_long_double;
_Static_assert(_Generic((complex_float){0}, complex_float: 1, default: 0),
               "float complex generic selection");
_Static_assert(_Generic((complex_double){0}, complex_double: 1, default: 0),
               "double complex generic selection");
_Static_assert(_Generic((complex_long_double){0},
                        long double _Complex: 1, default: 0),
               "long complex means long double complex");
int test(void) { return 0; }'

expect_compile tgmath_c99_dispatch x86_64 \
  '#include <tgmath.h>
typedef char sin_float[
    _Generic((sin(0.0f)), float: 1, default: -1)];
typedef char sin_integer[
    _Generic((sin(1)), double: 1, default: -1)];
typedef char sqrt_complex_float[
    _Generic((sqrt(CMPLXF(4.0f, 0.0f))),
             float _Complex: 1, default: -1)];
typedef char pow_integer_promotes_to_double[
    _Generic((pow(2.0f, 3)), double: 1, default: -1)];
typedef char conjugate_long_double[
    _Generic((conj(CMPLXL(1.0L, 2.0L))),
             long double _Complex: 1, default: -1)];
typedef char real_component_float[
    _Generic((creal(CMPLXF(1.0f, 2.0f))), float: 1, default: -1)];
typedef char imaginary_integer_is_double[
    _Generic((cimag(1)), double: 1, default: -1)];
int test(void) {
  int evaluations = 0;
  (void)sin(evaluations++);
  return evaluations != 1;
}' \
  -std=c99 -isystem "$ROOT/libc/include"

expect_compile complex_header_function_contract x86_64 \
  '#include <complex.h>
double (*real_part)(double _Complex) = creal;
double (*imaginary_part)(double _Complex) = cimag;
typedef char unsuffixed_creal_returns_double[
    _Generic((creal(CMPLXF(1.0f, 2.0f))), double: 1, default: -1)];
int test(void) {
  return real_part(1.0) != 1.0 || imaginary_part(1.0) != 0.0;
}' \
  -std=c99 -isystem "$ROOT/libc/include"

expect_fail complex_increment x86_64 \
  "Cannot increment or decrement a complex value" \
  'double _Complex value;
int test(void) { ++value; return 0; }'

expect_compile character_type_macros x86_64 \
  'typedef __CHAR16_TYPE__ compiler_char16_t;
typedef __CHAR32_TYPE__ compiler_char32_t;
typedef __WCHAR_TYPE__ compiler_wchar_t;
_Static_assert(sizeof(compiler_char16_t) == 2, "char16 type width");
_Static_assert(sizeof(compiler_char32_t) == 4, "char32 type width");
_Static_assert(sizeof(compiler_wchar_t) == 4, "wchar type width");
int test(void) { return 0; }'

expect_compile character_type_macros_65c02 65c02 \
  'typedef __CHAR16_TYPE__ compiler_char16_t;
typedef __CHAR32_TYPE__ compiler_char32_t;
typedef __WCHAR_TYPE__ compiler_wchar_t;
_Static_assert(sizeof(compiler_char16_t) == 2, "char16 type width");
_Static_assert(sizeof(compiler_char32_t) == 4, "char32 type width");
_Static_assert(sizeof(compiler_wchar_t) == 2, "wchar type width");
int test(void) { return 0; }'

expect_compile pre_c11_identifiers x86_64 \
  '#ifdef __STDC_NO_COMPLEX__
#error C99 has no optional-complex feature macro
#endif
int _Atomic;
int _Noreturn;
int test(void) { return 0; }' \
  -std=c99

# A variable bound is an expression, so the two declarations below hold different
# expressions for the same parameter type and are still the same declaration.  The
# bound must not be compared as a number: it shares storage with the pointer to
# that expression, which would make the comparison read pointer bits and reject
# these, and would put those bits in the diagnostic.
expect_compile vla_parameter_redeclared x86_64 \
  'int outer(int n, char m[1][n]);
int outer(int n, char m[1][n]) { return n + (m != 0); }
void inner(int n, int m[n][n]);
void inner(int n, int m[n][n]) { (void)m; }
void mixed(int n, int m[3][n]);
void mixed(int n, int m[4][n]) { (void)m; }
int test(void) { return 0; }'

# The element type still has to agree, and a bound that is a constant on both
# sides still has to match.
expect_fail vla_parameter_element_mismatch x86_64 \
  "redeclared with different type" \
  'int f(int n, char m[1][n]);
int f(int n, short m[1][n]) { return 0; }'

expect_fail array_bound_mismatch x86_64 \
  "redeclared with different type" \
  'extern int a[5];
extern int a[6];'

# A variable bound has no number to report, so the diagnostic spells it "[*]"
# rather than printing whatever the bound expression's pointer happens to be.
vla_msg_src="$WORK/vla_bound_spelling.c"
printf '%s\n' 'int f(int n, char m[1][n]);
int f(int n, short m[1][n]) { return 0; }' > "$vla_msg_src"
set +e
"$ROOT/$DAVECC" -target x86_64 -std=c11 -S "$vla_msg_src" \
    -o "$WORK/vla_bound_spelling.s" >"$WORK/vla_bound_spelling.out" 2>&1
set -e
vla_msg="$(<"$WORK/vla_bound_spelling.out")"
if [[ "$vla_msg" != *"char[*]"* ]]; then
  echo "vla_bound_spelling: variable bound not reported as [*]" >&2
  sed 's/^/  /' "$WORK/vla_bound_spelling.out" >&2
  exit 1
fi
if [[ "$vla_msg" =~ char\[[0-9-]+\] ]]; then
  echo "vla_bound_spelling: variable bound reported as a number" >&2
  sed 's/^/  /' "$WORK/vla_bound_spelling.out" >&2
  exit 1
fi

c23_src="$WORK/c23_noreturn.c"
printf '%s\n' '_Noreturn void stop(void) { for (;;) {} }' > "$c23_src"
"$ROOT/$DAVECC" -target x86_64 -std=c23 -Wdeprecated-declarations -S \
    "$c23_src" -o "$WORK/c23_noreturn.s" >"$WORK/c23_noreturn.out" 2>&1
c23_output="$(<"$WORK/c23_noreturn.out")"
if [[ "$c23_output" != *"'_Noreturn' is deprecated in C23"* ]]; then
  echo "c23_noreturn: missing deprecation warning" >&2
  sed 's/^/  /' "$WORK/c23_noreturn.out" >&2
  exit 1
fi

deprecated_src="$WORK/deprecated_attribute.c"
cat >"$deprecated_src" <<'EOF'
int old_function(void);
int old_function(void) __attribute__((deprecated("use replacement")));
int use_old_function(void) { return old_function(); }
EOF
set +e
"$ROOT/$DAVECC" -target x86_64 -std=c11 \
    -Werror=deprecated-declarations -S "$deprecated_src" \
    -o "$WORK/deprecated_attribute.s" >"$WORK/deprecated_attribute.out" 2>&1
deprecated_status=$?
set -e
deprecated_output="$(<"$WORK/deprecated_attribute.out")"
if [[ "$deprecated_status" -eq 0 ||
      "$deprecated_output" != *"'old_function' is deprecated: use replacement"* ||
      "$deprecated_output" != *"'old_function' was marked deprecated here"* ||
      "$deprecated_output" != *"int use_old_function(void) { return old_function(); }"* ||
      "$deprecated_output" != *"^^^^^^^^^^^^"* ||
      "$deprecated_output" != *"^^^^^^^^^^"* ]]; then
  echo "deprecated_attribute: missing C diagnostic or declaration note" >&2
  sed 's/^/  /' "$WORK/deprecated_attribute.out" >&2
  exit 1
fi

# A `static inline` definition has internal linkage, so it is emitted wherever
# it is called; C11 6.7.4p7 inline-definition rules apply only to external
# linkage.
static_inline_src="$WORK/static_inline.c"
cat >"$static_inline_src" <<'EOF2'
#define FORCE_INLINE __attribute__((always_inline)) inline
static FORCE_INLINE int is_ascii(unsigned char c) { return (c & 0x80) == 0; }
static inline int plus_one(int x) { return x + 1; }
int use_static_inline(void) { return is_ascii('a') + plus_one(1); }
EOF2
"$ROOT/$DAVECC" -target x86_64 -std=c11 -S "$static_inline_src" \
    -o "$WORK/static_inline.s"
for fn in is_ascii plus_one; do
  if grep -qw "$fn" "$WORK/static_inline.s" &&
     ! grep -q "^$fn:" "$WORK/static_inline.s"; then
    echo "static_inline: $fn is called but not defined" >&2
    exit 1
  fi
done

# __builtin_types_compatible_p ignores top-level qualifiers, treats arrays as
# distinct from pointers, and accepts an incomplete array bound.
types_compatible_src="$WORK/types_compatible.c"
cat >"$types_compatible_src" <<'EOF2'
enum E { kE };
typedef int MyInt;
_Static_assert(__builtin_types_compatible_p(int, const int), "qual");
_Static_assert(__builtin_types_compatible_p(MyInt, int), "typedef");
_Static_assert(!__builtin_types_compatible_p(int[4], int *), "decay");
_Static_assert(__builtin_types_compatible_p(int[4], int[4]), "same");
_Static_assert(!__builtin_types_compatible_p(int[4], int[5]), "bound");
_Static_assert(__builtin_types_compatible_p(int[], int[4]), "incomplete");
_Static_assert(!__builtin_types_compatible_p(enum E, int), "enum");
_Static_assert(!__builtin_types_compatible_p(const int *, int *), "pointee");
#if !__has_builtin(__builtin_types_compatible_p)
#error missing __builtin_types_compatible_p
#endif
int array_len(void) {
  int values[3];
  return (int)(sizeof(values) / sizeof(values[0])) +
         __builtin_types_compatible_p(__typeof__(values),
                                      __typeof__(&(values)[0]));
}
EOF2
"$ROOT/$DAVECC" -target x86_64 -std=c11 -S "$types_compatible_src" \
    -o "$WORK/types_compatible.s" >"$WORK/types_compatible.out" 2>&1
if [[ -s "$WORK/types_compatible.out" ]]; then
  echo "types_compatible: unexpected diagnostics" >&2
  sed 's/^/  /' "$WORK/types_compatible.out" >&2
  exit 1
fi

# sizeof(expr) owns its parentheses, including when the operand starts with a
# unary operator and a nested parenthesis: sizeof(*(p)).
sizeof_paren_src="$WORK/sizeof_paren.c"
cat >"$sizeof_paren_src" <<'EOF2'
int values[4];
_Static_assert(sizeof(*(values)) == sizeof(int), "deref");
_Static_assert(sizeof(-(values[0])) == sizeof(int), "minus");
_Static_assert(sizeof(&(values[0])) == sizeof(int *), "addr");
_Static_assert(sizeof((values, values[0])) == sizeof(int), "comma");
int paren_sizeof(void) {
  int *p = values;
  return (int)(sizeof(*(p)) + sizeof(*p) + sizeof(values) / sizeof(*(values)));
}
EOF2
"$ROOT/$DAVECC" -target x86_64 -std=c11 -S "$sizeof_paren_src" \
    -o "$WORK/sizeof_paren.s" >"$WORK/sizeof_paren.out" 2>&1
if [[ -s "$WORK/sizeof_paren.out" ]]; then
  echo "sizeof_paren: unexpected diagnostics" >&2
  sed 's/^/  /' "$WORK/sizeof_paren.out" >&2
  exit 1
fi

# A block-scope array with a deduced bound is complete after its initializer,
# so sizeof of that array is an integer constant expression.
deduced_bound_src="$WORK/deduced_bound.c"
cat >"$deduced_bound_src" <<'EOF2'
void deduced_bound(void) {
  const unsigned short sigs[] = {1, 2, 0};
  static const unsigned char magic[] = {'D', 'O', 'W', 'N', 'G', 'R', 'D', 1};
  _Static_assert(sizeof(sigs) / sizeof(sigs[0]) == 3, "sigs");
  _Static_assert(sizeof(magic) == 8, "magic");
  enum { count = sizeof(sigs) / sizeof(sigs[0]) };
  (void)count;
}
EOF2
"$ROOT/$DAVECC" -target x86_64 -std=c11 -S "$deduced_bound_src" \
    -o "$WORK/deduced_bound.s" >"$WORK/deduced_bound.out" 2>&1
if [[ -s "$WORK/deduced_bound.out" ]]; then
  echo "deduced_bound: unexpected diagnostics" >&2
  sed 's/^/  /' "$WORK/deduced_bound.out" >&2
  exit 1
fi

# A C constant initializer may convert a constant address through void*,
# including the null pointer written as NULL.
void_cast_src="$WORK/void_cast.c"
cat >"$void_cast_src" <<'EOF2'
#include <stddef.h>
static int value = 3;
static int *from_object = (int *)(void *)&value;
static int *from_null = (int *)NULL;
int read_void_cast(void) { return *from_object + (from_null != 0); }
EOF2
"$ROOT/$DAVECC" -target x86_64 -std=c11 -S "$void_cast_src" \
    -o "$WORK/void_cast.s" >"$WORK/void_cast.out" 2>&1
if [[ -s "$WORK/void_cast.out" ]]; then
  echo "void_cast: unexpected diagnostics" >&2
  sed 's/^/  /' "$WORK/void_cast.out" >&2
  exit 1
fi

# A static function prototype may be followed by a definition that omits
# static. The definition keeps internal linkage.
static_proto_src="$WORK/static_proto.c"
cat >"$static_proto_src" <<'EOF2'
static int hidden(void);
int hidden(void) { return 7; }
int use_hidden(void) { return hidden(); }
EOF2
"$ROOT/$DAVECC" -target x86_64 -std=c11 -S "$static_proto_src" \
    -o "$WORK/static_proto.s" >"$WORK/static_proto.out" 2>&1
if [[ -s "$WORK/static_proto.out" ]]; then
  echo "static_proto: unexpected diagnostics" >&2
  sed 's/^/  /' "$WORK/static_proto.out" >&2
  exit 1
fi
if ! grep -Eq '(^|[[:space:]])hidden:' "$WORK/static_proto.s" &&
   ! grep -q 'hidden' "$WORK/static_proto.s"; then
  echo "static_proto: missing hidden" >&2
  exit 1
fi
