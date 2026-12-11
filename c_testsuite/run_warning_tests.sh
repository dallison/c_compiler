#! /usr/bin/env bash
set -Eeuo pipefail
trap 'echo "$0: line $LINENO: command failed: $BASH_COMMAND" >&2' ERR

usage() {
  echo "usage: $0 --davecc PATH" >&2
  exit 2
}

DAVECC=
while [ "$#" -gt 0 ]; do
  case "$1" in
    --davecc) DAVECC=$2; shift 2 ;;
    *) usage ;;
  esac
done

if [ -z "$DAVECC" ]; then
  usage
fi
# Bazel passes a runfiles-relative path such as "davecc", which would
# otherwise be looked up in PATH.
if [[ "$DAVECC" != /* ]]; then
  DAVECC="$PWD/$DAVECC"
fi
if [ -z "${DAVECC_INCLUDE_DIR:-}" ] && [ -d "$PWD/libc/include" ]; then
  export DAVECC_INCLUDE_DIR="$PWD/libc/include"
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/davecc-warnings.XXXXXX")
trap 'rm -rf "$work"' EXIT

run_ok() {
  local name=$1
  local source=$2
  shift 2
  : >"$work/$name.out"
  : >"$work/$name.err"
  for opt in -O0 -O1; do
    if ! "$DAVECC" -target x86_64 "$opt" -S "$@" "$source" \
      -o "$work/$name${opt}.s" >>"$work/$name.out" 2>>"$work/$name.err"; then
      echo "$name failed to compile at $opt" >&2
      sed 's/^/  /' "$work/$name.err" >&2
      exit 1
    fi
  done
}

run_fail_o0() {
  local name=$1
  local source=$2
  shift 2
  : >"$work/$name.out"
  : >"$work/$name.err"
  if "$DAVECC" -target x86_64 -O0 -S "$@" "$source" -o "$work/$name-O0.s" \
    >>"$work/$name.out" 2>>"$work/$name.err"; then
    echo "expected $name to fail to compile" >&2
    exit 1
  fi
}

expect_warn() {
  local name=$1
  local pattern=$2
  if ! grep -E "$pattern" "$work/$name.err" >/dev/null; then
    echo "missing warning pattern for $name: $pattern" >&2
    echo "--- stderr ---" >&2
    sed 's/^/  /' "$work/$name.err" >&2
    exit 1
  fi
}

expect_no_warn() {
  local name=$1
  local pattern=$2
  if grep -E "$pattern" "$work/$name.err" >/dev/null; then
    echo "unexpected warning pattern for $name: $pattern" >&2
    echo "--- stderr ---" >&2
    sed 's/^/  /' "$work/$name.err" >&2
    exit 1
  fi
}

cat >"$work/unknown.c" <<'EOF'
int main(void) { return 0; }
EOF
run_ok unknown "$work/unknown.c" -Wdefinitely-not-a-warning
expect_warn unknown 'unknown-warning-option'
run_ok unknown_no "$work/unknown.c" -Wno-definitely-not-a-warning
expect_no_warn unknown_no 'unknown-warning-option'

cat >"$work/frontend.c" <<'EOF'
static int helper(void) { return 1; }
int main(void) {
  1 + 2;
label:
  (void)0;
  int later = 1;
  return later;
}
EOF
cat >"$work/oldstyle.c" <<'EOF'
int old(a)
int a;
{
  return 0;
}
int main(void) { return old(1); }
EOF
cat >"$work/implicit.c" <<'EOF'
extern implicit_decl;
int main(void) { return 0; }
EOF
run_ok implicit "$work/implicit.c" -Wall -Wpedantic
expect_warn implicit 'implicit-int'
run_ok oldstyle "$work/oldstyle.c" -Wextra
expect_warn oldstyle 'old-style-definition'
cat >"$work/generated.c" <<'EOF'
int unnamed_param(int) { return 0; }
typedef __builtin_va_list va_list;
int use_builtin(int n, ...) {
  va_list ap;
  __builtin_va_start(ap, n);
  __builtin_va_arg(ap, int);
  __builtin_va_end(ap);
  return 0;
}
int main(void) { return unnamed_param(1) + use_builtin(1, 2); }
EOF
run_ok generated "$work/generated.c" -Weverything
expect_no_warn generated '__invented'
expect_no_warn generated '__builtin_va'
expect_no_warn generated 'unused-parameter'
expect_no_warn generated 'unused-value'
run_ok default_frontend "$work/frontend.c"
expect_no_warn default_frontend 'unused-function'
expect_no_warn default_frontend 'old-style-definition'
expect_no_warn default_frontend 'unused-label'
expect_no_warn default_frontend 'unused-value'
expect_no_warn default_frontend 'declaration-after-statement'
run_ok frontend "$work/frontend.c" -Wall -Wextra -Wpedantic
expect_warn frontend 'unused-function'
expect_warn frontend 'unused-label'
expect_warn frontend 'unused-value'
expect_warn frontend 'declaration-after-statement'
run_fail_o0 werror_unused_value "$work/frontend.c" -Wunused-value -Werror=unused-value
expect_warn werror_unused_value 'error: \[unused-value\]'
run_ok wno_error_unused_value "$work/frontend.c" -Wunused-value -Werror -Wno-error=unused-value
expect_warn wno_error_unused_value 'warning\[unused-value\]'
expect_no_warn wno_error_unused_value 'error: \[unused-value\]'

cat >"$work/locals.cpp" <<'EOF'
constexpr int function_alias() {
  using Callback = int();
  static_assert(sizeof(Callback*) == sizeof(void*));
  return 42;
}
static_assert(function_alias() == 42);

int main() {
  struct Local {
    using ClassAlias = int;
    enum { field_number = 42 };
    static int run() {
      int inner_unused = 0;
      return 0;
    }
  };
  using UsedAlias = int;
  using UnusedAlias = int;
  typedef int UnusedTypedef;
  UsedAlias outer_unused = 0;
  int assigned;
  assigned = 42;
  return Local::run();
}
EOF
run_ok locals "$work/locals.cpp" -std=c++26 -Wall -Wextra
expect_warn locals "unused-variable.*'inner_unused'.*function 'run"
expect_warn locals "unused-variable.*'outer_unused'.*function 'main"
expect_warn locals "unused-but-set-variable.*'assigned'.*function 'main"
expect_warn locals "unused-local-typedef.*'UnusedAlias'.*function 'main"
expect_warn locals "unused-local-typedef.*'UnusedTypedef'.*function 'main"
expect_no_warn locals "unused-.*'(Callback|Local|ClassAlias|field_number|UsedAlias|run)'"
expect_no_warn locals "unused-.*'inner_unused'.*function 'main"
expect_no_warn locals "unused-.*'(outer_unused|assigned|UnusedAlias|UnusedTypedef)'.*function 'run"

cat >"$work/format.c" <<'EOF'
void logf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void logf(const char *fmt, ...) { (void)fmt; }
int main(void) {
  int x = 1;
  logf("");
  logf("%q", 1);
  logf("%s", 1);
  logf(x ? "%d" : "%s");
  return 0;
}
EOF
run_ok format "$work/format.c" -Wall -Wformat-nonliteral -Wformat-security
expect_warn format 'format-zero-length'
expect_warn format 'format-invalid-specifier'
expect_warn format 'format argument 2 has the wrong type'
expect_warn format 'format-nonliteral'
expect_warn format 'format-security'

cat >"$work/conversion.c" <<'EOF'
enum E { EA, EB };
int main(void) {
  unsigned u = 1;
  int i = -1;
  signed char *p = 0;
  unsigned char *up = 0;
  const signed char *cp = 0;
  if (u < i) {
    return 1;
  }
  p = up;
  p = cp;
  i = p;
  switch ((enum E)EA) {
    case EA: break;
    default: break;
  }
  return 0;
}
EOF
run_ok conversion "$work/conversion.c" -Wall -Wextra
expect_warn conversion 'sign-compare'
expect_warn conversion 'pointer-sign'
expect_warn conversion 'discarded-qualifiers'
expect_warn conversion 'int-conversion'
expect_warn conversion 'switch-enum'
run_ok everything_conversion "$work/conversion.c" -Weverything
expect_warn everything_conversion 'sign-compare'
expect_warn everything_conversion 'pointer-sign'
expect_warn everything_conversion 'discarded-qualifiers'
expect_warn everything_conversion 'int-conversion'
expect_warn everything_conversion 'switch-enum'
expect_warn everything_conversion 'conversion'
run_ok no_everything_conversion "$work/conversion.c" -Weverything -Wno-everything
expect_no_warn no_everything_conversion 'sign-compare'
expect_no_warn no_everything_conversion 'pointer-sign'
expect_no_warn no_everything_conversion 'discarded-qualifiers'
expect_no_warn no_everything_conversion 'int-conversion'
expect_no_warn no_everything_conversion 'switch-enum'

cat >"$work/prelex.c" <<'EOF'
#if MISSING_MACRO
int x = 1;
#endif
#pragma unknown_thing
#pragma davecc diagnostic pop
int main(void) {
  int c = 'ab';
  return c == 0;
}
EOF
run_ok prelex "$work/prelex.c" -Wundef -Wunknown-pragmas -Wmultichar
expect_warn prelex 'undef'
expect_warn prelex 'unknown-pragmas'
expect_warn prelex 'multichar'

cat >"$work/incomplete.c" <<'EOF'
struct Never;
struct Never never;
struct Member { struct Never member; };
int f(struct Never* p) {
  struct Never local;
  p++;
  return sizeof(struct Never);
}
void g(struct Never value) {}
int main(void) { return 0; }
EOF
run_fail_o0 incomplete "$work/incomplete.c"
expect_warn incomplete "Tentative definition has type 'struct Never' that is never completed"
expect_warn incomplete "Field has incomplete type 'struct Never'"
expect_warn incomplete "Variable has incomplete type 'struct Never'"
expect_warn incomplete "arithmetic on a pointer to an incomplete type 'struct Never'"
expect_warn incomplete "invalid application of 'sizeof' to an incomplete type 'struct Never'"

cat >"$work/completed_later.c" <<'EOF'
struct Later g;
extern struct Never n;
struct Never* np;
struct Later { int a[4]; };
static struct Later s;
int main(void) { g.a[3] = 1; return g.a[3] + s.a[0] - 1 + (np != 0); }
EOF
run_ok completed_later "$work/completed_later.c"

cat >"$work/nodiscard.c" <<'EOF'
[[nodiscard]] int must_use(void);
[[nodiscard("keep")]] int must_keep(void);
struct [[nodiscard]] Box { int x; };
enum [[nodiscard]] Color { Red, Green };
struct Box make_box(void);
enum Color make_color(void);
typedef struct Box BoxAlias;
BoxAlias make_alias(void);
typedef struct Box (*BoxMaker)(void);
int main(void) {
  must_use();
  must_keep();
  make_box();
  make_color();
  make_alias();
  BoxMaker maker = make_box;
  maker();
  (void)must_use();
  struct Box b = make_box();
  enum Color c = make_color();
  return b.x + (int)c;
}
EOF
run_ok nodiscard "$work/nodiscard.c" -std=c23 -Wall
expect_warn nodiscard "ignoring return value of function 'must_use' declared with 'nodiscard' attribute"
expect_warn nodiscard "ignoring return value of function 'must_keep' declared with 'nodiscard' attribute: keep"
expect_warn nodiscard "ignoring return value of function that returns 'nodiscard' type 'Box'"
expect_warn nodiscard "ignoring return value of function that returns 'nodiscard' type 'Color'"

cat >"$work/nodiscard.cpp" <<'EOF'
struct [[nodiscard]] S {
  [[nodiscard]] S();
  S(int);
  int x;
};
S make_s();
struct T {
  [[nodiscard]] T();
  T(int);
};
int main() {
  make_s();
  S{};
  S(1);
  T{};
  T(1);
  (void)make_s();
  S s = make_s();
  return s.x;
}
EOF
run_ok nodiscard_cxx "$work/nodiscard.cpp" -std=c++20 -Wall
expect_warn nodiscard_cxx "ignoring return value of function that returns 'nodiscard' type 'S'"
expect_warn nodiscard_cxx "ignoring temporary of 'nodiscard' type 'S'"
expect_warn nodiscard_cxx "ignoring temporary created by constructor"

echo "warning diagnostics ok"
