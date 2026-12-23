#!/usr/bin/env bash
# `defined( NAME )` may have spaces before the closing parenthesis.
# FreeType's fterrors.h include guard is:
#   #if !( defined( FTERRORS_H_ ) && defined ( __FTERRORS_H__ ) )
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-defined-space.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_defined_space_test: $*" >&2
  exit 1
}

cat >"$WORK/in.c" <<'SRC'
#if !( defined( FOO ) && defined ( BAR ) )
int guard = 1;
#else
int guard = 0;
#endif
#if !(defined(FOO ) && 0)
int spaced_close = 1;
#else
int spaced_close = 0;
#endif
#define FOO 1
#if defined( FOO )
int after_define = 1;
#else
int after_define = 0;
#endif
SRC

out="$("$DAVECC" -E -x c "$WORK/in.c")"
echo "$out" | grep -q 'int guard=1;' || fail "include-guard form evaluated false: $out"
echo "$out" | grep -q 'int spaced_close=1;' || fail "space before ) broke defined(): $out"
echo "$out" | grep -q 'int after_define=1;' || fail "defined( FOO ) missed a defined macro: $out"

echo TEST_OK
