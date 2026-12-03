#!/usr/bin/env bash
# An integer cast of a string literal yields the literal's address, not 1.
# (long)"abc" once folded to the constant 1 in the constant evaluator, so
# syscall(..., (long)"/bin/x", ...) passed 1 as the path. A bool conversion is
# still a constant 1.
set -euo pipefail

DAVECC=${1:?davecc}

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat >"$tmp/lit.c" <<'EOF'
long as_long(void) { return (long)"abc"; }
unsigned long as_ulong(void) { return (unsigned long)"abc"; }
_Bool as_bool(void) { return (_Bool)"abc"; }
EOF

"$DAVECC" -nostdinc -target aarch64-unknown-daveos-davecc -O0 -S \
  -o "$tmp/lit.s" "$tmp/lit.c"

# Body of one function: from its label up to its ret.
body() {
  awk -v F="$1" '$0 ~ "^"F":" {p=1} p {print} p && /ret$/ {exit}' "$tmp/lit.s"
}

for f in as_long as_ulong; do
  b=$(body "$f")
  echo "$b" | grep -q 'adrp' || {
    echo "$f: expected the string address (adrp) in:" >&2
    echo "$b" >&2
    exit 1
  }
  if echo "$b" | grep -Eq 'movz [wx]0, #0x1'; then
    echo "$f: folded to 1 instead of the address:" >&2
    echo "$b" >&2
    exit 1
  fi
done

b=$(body as_bool)
echo "$b" | grep -Eq 'movz [wx]0, #0x1' || {
  echo "as_bool: expected a constant 1 in:" >&2
  echo "$b" >&2
  exit 1
}
echo ok
