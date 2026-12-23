#!/usr/bin/env bash
# -E must emit preprocessing numbers as single tokens.  ALSA version
# scripts name nodes ALSA_0.9.0rc4, which the C lexer would split.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-pp-number.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_pp_number_test: $*" >&2
  exit 1
}

printf '%s\n' 'ALSA_0.9.0rc4' '1.2.3' '0x1p+2' '1e+10foo' >"$WORK/in.c"
out="$("$DAVECC" -E -x c "$WORK/in.c")"
echo "$out" | grep -qx 'ALSA_0.9.0rc4' || fail "ALSA_0.9.0rc4 was split: $out"
echo "$out" | grep -qx '1.2.3' || fail "1.2.3 was split: $out"
echo "$out" | grep -qx '0x1p+2' || fail "0x1p+2 was split: $out"
echo "$out" | grep -qx '1e+10foo' || fail "1e+10foo was split: $out"

# Computed includes: FreeType uses `#include FT_CONFIG_CONFIG_H`.
mkdir -p "$WORK/inc"
printf '%s\n' '#define COMPUTED_HEADER <computed.h>' >"$WORK/inc/config.h"
printf '%s\n' 'int computed_ok = 1;' >"$WORK/inc/computed.h"
cat >"$WORK/computed.c" <<'SRC'
#include "config.h"
#include COMPUTED_HEADER
int use(void) { return computed_ok; }
SRC
"$DAVECC" -target aarch64-unknown-daveos-davecc -I"$WORK/inc" -c \
  -o "$WORK/computed.o" "$WORK/computed.c" ||
  fail "computed #include failed"

echo TEST_OK
