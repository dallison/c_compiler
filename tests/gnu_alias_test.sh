#!/usr/bin/env bash
# GNU alias must publish the public name, including fontconfig's
# `extern __typeof(name) name __attribute__((alias("IA__name")))` form.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-alias.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_alias_test: $*" >&2
  exit 1
}

cat >"$WORK/alias.c" <<'SRC'
int IA__foo(void) { return 7; }
extern int foo(void) __attribute__((alias("IA__foo")));
int use(void) { return foo(); }
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIC -c -o "$WORK/alias.o" \
  "$WORK/alias.c" || fail "compile alias.c failed"
nm "$WORK/alias.o" | grep -q ' foo$' || fail "alias foo missing from object"
nm "$WORK/alias.o" | grep -q ' IA__foo$' || fail "target IA__foo missing"

cat >"$WORK/fc.c" <<'SRC'
void FcStrFree(char *s);
extern __typeof(FcStrFree) IA__FcStrFree __attribute__((visibility("hidden")));
#define FcStrFree IA__FcStrFree
void FcStrFree(char *s) { (void)s; }
#undef FcStrFree
extern __typeof(FcStrFree) FcStrFree __attribute__((alias("IA__FcStrFree")));
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIC -fvisibility=hidden \
  -c -o "$WORK/fc.o" "$WORK/fc.c" || fail "compile fontconfig-style alias failed"
nm "$WORK/fc.o" | grep -q ' FcStrFree$' || fail "public FcStrFree alias missing"
nm "$WORK/fc.o" | grep -q ' IA__FcStrFree$' || fail "hidden IA__FcStrFree missing"
