#!/usr/bin/env bash
# GCC accepts -pipe; DaveCC must accept it as a no-op.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-pipe.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_pipe_flag_test: $*" >&2
  exit 1
}

cat >"$WORK/pipe.c" <<'SRC'
int pipe_flag_probe(void) { return 3; }
SRC

"$DAVECC" -target aarch64-unknown-daveos-davecc -pipe -c -o "$WORK/pipe.o" \
  "$WORK/pipe.c" || fail "compile with -pipe failed"
test -s "$WORK/pipe.o" || fail "missing object"
