#!/usr/bin/env bash
# GNU symver must publish the default unversioned name, including when the
# attribute is attached after the definition and when the version string is
# written as adjacent literals.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-symver.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_symver_test: $*" >&2
  exit 1
}

cat >"$WORK/late.c" <<'SRC'
int __foo(void) { return 7; }
extern __typeof(__foo) __foo __attribute__((symver("foo" "@@" "VER_1")));
int foo(void);
int use(void) { return foo(); }
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIC -S -o "$WORK/late.s" \
  "$WORK/late.c" || fail "compile late.c to assembly failed"
grep -q '\.symver __foo, foo@@VER_1' "$WORK/late.s" ||
  fail "late adjacent-string symver missing from assembly"

"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIC -c -o "$WORK/late.o" \
  "$WORK/late.c" || fail "compile late.c to object failed"
nm "$WORK/late.o" | grep -q ' foo$' || fail "default unversioned foo missing"
nm "$WORK/late.o" | grep -q ' foo@@VER_1$' || fail "versioned foo@@VER_1 missing"

cat >"$WORK/early.c" <<'SRC'
int __bar(void) __attribute__((symver("bar@@VER_1")));
int __bar(void) { return 3; }
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIC -c -o "$WORK/early.o" \
  "$WORK/early.c" || fail "compile early.c failed"
nm "$WORK/early.o" | grep -q ' bar$' || fail "early default unversioned bar missing"

# visibility("default") on a prototype must survive onto the definition
# when -fvisibility=hidden is in effect.  Expat exports XML_* that way.
cat >"$WORK/vis.c" <<'SRC'
__attribute__((visibility("default"))) int exported(void);
int exported(void) { return 1; }
int hidden_fn(void) { return 2; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIC -fvisibility=hidden \
  -c -o "$WORK/vis.o" "$WORK/vis.c" || fail "compile vis.c failed"
objdump -t "$WORK/vis.o" | grep ' exported$' | grep -vq hidden ||
  fail "prototype visibility(default) did not reach the definition"
objdump -t "$WORK/vis.o" | grep ' hidden_fn$' | grep -q hidden ||
  fail "hidden_fn was not given hidden visibility"
