#!/usr/bin/env bash
# C offsetof of an array element must be a constant expression.
# FreeType's FT_FRAME_FIELD expands to offsetof(T, field[i]).
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/offsetof-array.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "offsetof_array_test: $*" >&2
  exit 1
}

cat >"$WORK/in.c" <<'SRC'
#include <stddef.h>
struct Inner { short pad; unsigned long Created[2]; };
struct S {
  unsigned char panose[10];
  struct Inner inner;
  short x;
};
static const unsigned short a = (unsigned short)offsetof(struct S, panose[3]);
static const unsigned short b =
    (unsigned short)offsetof(struct S, inner.Created[1]);
static const unsigned short c = (unsigned short)offsetof(struct S, x);
int values[3] = { a, b, c };
SRC

"$DAVECC" -std=c99 -c -o "$WORK/in.o" "$WORK/in.c" ||
  fail "offsetof array element was not a constant"

echo TEST_OK
