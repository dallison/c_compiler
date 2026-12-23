#!/usr/bin/env bash
# LD64_GOT_LO12_NC names its own GOT slot.  The linker used to recover the
# matching ADR_GOT_PAGE by searching every input relocation for linked
# address P-4.  Non-allocatable sections keep address 0, so an earlier
# object's relocation can share that numeric address and the link fails
# with "Missing ADR_GOT_PAGE".  HotSpot hit this with .debug_line; the
# test uses .comment because the assembler owns .debug_line contents.
set -euo pipefail

if [[ $# -ne 2 ]]; then
  echo "usage: $0 davecc elfdump" >&2
  exit 2
fi

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
ELFDUMP="$ROOT/$2"
TARGET="aarch64-unknown-linux-davecc"

WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/aarch64-got-debug-alias.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "aarch64_got_debug_alias_test: $*" >&2
  exit 1
}

section_size() {
  local obj="$1"
  local name="$2"
  "$ELFDUMP" -S "$obj" | awk -v name="$name" '$2 == name { print $(NF-1); exit }'
}

section_addr() {
  local obj="$1"
  local name="$2"
  "$ELFDUMP" -S "$obj" | awk -v name="$name" '$2 == name { print $(NF-3); exit }'
}

got_lo12_offset() {
  "$ELFDUMP" -r "$1" | awk '
    $2 == ".text" && $4 ~ /00000138$/ { print $3; exit }
  '
}

comment_reloc_offset() {
  "$ELFDUMP" -r "$1" | awk '
    $2 == ".comment" { print $3; exit }
  '
}

hex_to_dec() {
  printf '%d' "0x$1"
}

# Place the non-alloc relocation on an address congruent to 4 mod 8, which
# is where the lo12 instruction sits when the GOT object is 8-aligned and
# the ldr is at offset 8.
ALIAS_OFF=0x2004

cat >"$WORK/early.s" <<EOF
.text
.globl early_anchor
early_anchor:
  nop
  ret
.section .comment,"",@progbits
.fill $ALIAS_OFF, 1, 0
.quad early_anchor
EOF

cat >"$WORK/got.c" <<'SRC'
extern int exported;
int *get_exported(void) { return &exported; }
SRC

cat >"$WORK/tls.c" <<'SRC'
__thread int tls_value = 7;
int exported = 42;
SRC

"$DAVECC" -target "$TARGET" -nostdinc -c "$WORK/early.s" -o "$WORK/early.o"
"$DAVECC" -target "$TARGET" -fPIC -nostdinc -c "$WORK/got.c" -o "$WORK/got.o"
"$DAVECC" -target "$TARGET" -fPIC -nostdinc -c "$WORK/tls.c" -o "$WORK/tls.o"

alias_off_hex="$(comment_reloc_offset "$WORK/early.o")"
[[ -n "$alias_off_hex" ]] || fail "early.o is missing a .comment relocation"
alias_off="$(hex_to_dec "$alias_off_hex")"
[[ "$alias_off" -eq "$ALIAS_OFF" ]] || fail "comment reloc offset $alias_off_hex, expected $ALIAS_OFF"

lo12_hex="$(got_lo12_offset "$WORK/got.o")"
[[ -n "$lo12_hex" ]] || fail "got.o is missing LD64_GOT_LO12_NC"
lo12_off="$(hex_to_dec "$lo12_hex")"

"$DAVECC" -target "$TARGET" -shared -fPIC -nostdlib -nostdinc -o "$WORK/probe.so" \
  "$WORK/early.o" "$WORK/got.o" "$WORK/tls.o"

text_start="$(hex_to_dec "$(section_addr "$WORK/probe.so" .text)")"
early_text="$(hex_to_dec "$(section_size "$WORK/early.o" .text)")"

align8() { echo $(( ($1 + 7) & ~7 )); }

early_aligned="$(align8 "$early_text")"
# got_start = align8(text_start + early_aligned + pad)
# P-4 = got_start + lo12_off - 4 == alias_off
need_got_start=$((alias_off - lo12_off + 4))
[[ $((need_got_start % 8)) -eq 0 ]] || fail "cannot 8-align GOT object at $need_got_start"

pad=$((need_got_start - text_start - early_aligned))
[[ "$pad" -ge 0 ]] || fail "alias reloc $alias_off is below the unpadded GOT pair"
pad="$(align8 "$pad")"

got_start="$(align8 $((text_start + early_aligned + pad)))"
p_minus_4=$((got_start + lo12_off - 4))
[[ "$p_minus_4" -eq "$alias_off" ]] || fail "layout P-4 $p_minus_4 != alias reloc $alias_off"

cat >"$WORK/pad.s" <<EOF
.text
.globl pad_bytes
pad_bytes:
.fill $pad, 1, 0
EOF
"$DAVECC" -target "$TARGET" -nostdinc -c "$WORK/pad.s" -o "$WORK/pad.o"
pad_text="$(hex_to_dec "$(section_size "$WORK/pad.o" .text)")"
[[ "$pad_text" -eq "$pad" ]] || fail "pad.o .text size $pad_text, expected $pad"

"$DAVECC" -target "$TARGET" -shared -fPIC -nostdlib -nostdinc -o "$WORK/collide.so" \
  "$WORK/early.o" "$WORK/pad.o" "$WORK/got.o" "$WORK/tls.o" \
  || fail "shared link failed when a non-alloc relocation aliased the GOT pair"

collide_start="$(hex_to_dec "$(section_addr "$WORK/collide.so" .text)")"
[[ "$collide_start" -eq "$text_start" ]] || fail "collide.so .text start moved from probe"

echo "aarch64_got_debug_alias_test: ok"
