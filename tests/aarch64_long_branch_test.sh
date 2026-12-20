#!/bin/sh
set -eu

root="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
davecc="$root/$1"
aarch64="$root/$2"
work="$(mktemp -d "${TMPDIR:-/tmp}/aarch64-long-branch.XXXXXX")"
if [ -z "${DAVECC_KEEP_TEST_WORK:-}" ]; then
  trap 'rm -rf "$work"' EXIT
else
  echo "test work directory: $work"
fi

# tbz/tbnz reach only ±32KB. This function stays small enough for the
# bit-test fold and large enough that the taken edge needs relaxation.
{
  echo 'volatile unsigned long sink;'
  echo '__attribute__((noinline)) int far_bit(unsigned value) {'
  echo '  if ((value & 1u) == 0u) {'
  i=0
  while [ "$i" -lt 745 ]; do
    echo '    sink = sink + 0x123456789abcdef0UL;'
    i=$((i + 1))
  done
  echo '    return 3;'
  echo '  }'
  echo '  return 7;'
  echo '}'
  echo 'int main(void) {'
  echo '  return far_bit(1) == 7 && far_bit(2) == 3 && sink != 0 ? 0 : 1;'
  echo '}'
} >"$work/long_branch.c"

"$davecc" -target aarch64 -O2 -nostdinc -S "$work/long_branch.c" \
  -o "$work/long_branch.s"
if ! grep -q '\.Lrelax_branch_' "$work/long_branch.s"; then
  echo "expected a relaxed long branch" >&2
  exit 1
fi

"$davecc" -target aarch64 -O2 -nostdinc -nostdlib -static -Wl,-e -Wl,main \
  "$work/long_branch.c" -o "$work/long_branch.bin"
"$aarch64" -i "$work/long_branch.bin"
