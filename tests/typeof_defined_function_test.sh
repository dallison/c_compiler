#!/usr/bin/env bash
# typeof of a defined function is a function type, and declaring a different
# name with that type must not re-emit the original definition.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/typeof-defined.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "typeof_defined_function_test: $*" >&2
  exit 1
}

cat >"$WORK/typeof.c" <<'SRC'
int bar(void) { return 2; }
extern __typeof(bar) foo;
int foo(void) { return 3; }
int use(void) { return foo() + bar(); }
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -c -o "$WORK/typeof.o" \
  "$WORK/typeof.c" || fail "typeof of a defined function failed"
nm "$WORK/typeof.o" | grep -q ' foo$' || fail "foo missing"
nm "$WORK/typeof.o" | grep -q ' bar$' || fail "bar missing"
