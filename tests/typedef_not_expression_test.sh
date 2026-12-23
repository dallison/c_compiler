#!/usr/bin/env bash
# A typedef name is a type, not a value.  Autoconf checks this with
# `sizeof((pid_t))`, which must fail to compile when pid_t is a typedef.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/typedef-not-expression.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "typedef_not_expression_test: $*" >&2
  exit 1
}

cat >"$WORK/ok.c" <<'SRC'
#include <sys/types.h>
int main(void) {
  if (sizeof(pid_t)) return 0;
  return 0;
}
SRC
"$DAVECC" -std=c99 -c -o "$WORK/ok.o" "$WORK/ok.c" ||
  fail "sizeof(pid_t) should compile"

cat >"$WORK/bad.c" <<'SRC'
#include <sys/types.h>
int main(void) {
  if (sizeof((pid_t))) return 0;
  return 0;
}
SRC
if "$DAVECC" -std=c99 -c -o "$WORK/bad.o" "$WORK/bad.c"; then
  fail "sizeof((pid_t)) compiled; typedef was treated as a value"
fi

cat >"$WORK/value.c" <<'SRC'
typedef int myint;
int f(void) { return myint; }
SRC
if "$DAVECC" -std=c99 -c -o "$WORK/value.o" "$WORK/value.c"; then
  fail "typedef name compiled as a value"
fi

echo TEST_OK
