#!/usr/bin/env bash
# C++ <math.h> must provide isnan/isfinite in the global namespace.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/cxx-math-isnan.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "cxx_math_isnan_test: $*" >&2
  exit 1
}

cat >"$WORK/isnan.cpp" <<'SRC'
#include <math.h>
int probe(float f, double d) {
  return isnan(f) + isnan(d) + isfinite(f) + isfinite(d);
}
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -std=c++14 -c -o "$WORK/isnan.o" \
  "$WORK/isnan.cpp" || fail "compile isnan.cpp failed"
