#!/usr/bin/env bash
# C++ class members accept `const static`, extra semicolons, and empty
# function-like macros that leave those semicolons (HotSpot DEBUG_ONLY).
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/cxx-class-declspec.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "cxx_class_declspec_test: $*" >&2
  exit 1
}

cat >"$WORK/member.cpp" <<'SRC'
#define DEBUG_ONLY(code)
class CodeBlobToOopClosure {
 public:
  const static bool FixRelocations = true;
  DEBUG_ONLY(bool frozen_ = false);
  ;
  int value_ = 1;
};
int probe() {
  return CodeBlobToOopClosure::FixRelocations ? 0 : 1;
}
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c -o "$WORK/member.o" \
  "$WORK/member.cpp" || fail "compile member.cpp failed"
