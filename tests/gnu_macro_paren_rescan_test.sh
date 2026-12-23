#!/usr/bin/env bash
# A `(` produced by expanding one macro must not invoke an earlier
# function-like macro.  Fontconfig defines the FcCacheDir function as
#   FcCacheDir args1(const FcCache *c)
# while FcCacheDir is also a macro.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-macro-paren.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_macro_paren_rescan_test: $*" >&2
  exit 1
}

cat >"$WORK/in.c" <<'SRC'
#define FOO(x) ((x)+1)
#define args1(x) (x)
#define LP (
#define RP )
int kept = FOO args1(2);
int from_lp = FOO LP 2 RP;
int expanded = FOO(2);
#define CAT(a,b) a##b
#define IF_1(a,b) a
int pasted = CAT(IF_,1)(7,8);
SRC

out="$("$DAVECC" -E -x c "$WORK/in.c")"
echo "$out" | grep -q 'int kept=FOO(2);' ||
  fail "FOO args1(2) expanded FOO: $out"
echo "$out" | grep -q 'int from_lp=FOO(2);' ||
  fail "FOO LP 2 RP expanded FOO: $out"
echo "$out" | grep -q 'int expanded=((2)+1);' ||
  fail "FOO(2) did not expand: $out"
echo "$out" | grep -q 'int pasted=7;' ||
  fail "CAT(IF_,1)(7,8) did not expand: $out"

cat >"$WORK/split.c" <<'SRC'
#define HB_AUTO_RETURN(E) -> decltype ((E)) { return (E); }
int split = HB_AUTO_RETURN
((1));
SRC
split_out="$("$DAVECC" -E -x c "$WORK/split.c")"
echo "$split_out" | grep -q 'decltype' ||
  fail "function-like macro with ( on the next line did not expand: $split_out"

cat >"$WORK/fn.c" <<'SRC'
#define FcCacheDir(c) ((c)+1)
#define args1(x) (x)
int FcCacheDir args1(int c)
{
  return FcCacheDir(c);
}
SRC
"$DAVECC" -std=c99 -c -o "$WORK/fn.o" "$WORK/fn.c" ||
  fail "function definition beside a same-named macro failed"

echo TEST_OK
