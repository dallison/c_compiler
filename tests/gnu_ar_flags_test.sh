#!/usr/bin/env bash
# GNU ar accepts combined flags such as `crvs` and `-crvs`.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
ARCHIVIST="$ROOT/$1"
DAVECC="$ROOT/$2"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-ar-flags.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_ar_flags_test: $*" >&2
  exit 1
}

cat >"$WORK/one.c" <<'SRC'
int cups_ar_flag_probe(void) { return 1; }
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -c -o "$WORK/one.o" \
  "$WORK/one.c" || fail "compile failed"

"$ARCHIVIST" crvs "$WORK/libcrvs.a" "$WORK/one.o" || fail "ar crvs failed"
"$ARCHIVIST" -crvs "$WORK/libdash.a" "$WORK/one.o" || fail "ar -crvs failed"
"$ARCHIVIST" t "$WORK/libcrvs.a" | grep -q 'one.o' || fail "crvs archive missing member"
"$ARCHIVIST" t "$WORK/libdash.a" | grep -q 'one.o' || fail "-crvs archive missing member"
