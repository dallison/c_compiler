#!/bin/bash
# PC-relative AArch64 operands: `#imm` displacements, label + constant,
# relocations against undefined symbols, and range checks.
set -eu
davecc="$1"
tmp="$(mktemp -d "${TEST_TMPDIR:-/tmp}/pcrel.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT

assemble() {
  "$davecc" -nostdinc -target aarch64 -c "$1" -o "$2"
}

cat > "$tmp/imm.S" <<'SRC'
f:	adr x17, #16376
	adr x1, #-4
	adrp x2, #-8192
	b #8
	bl #-8
	b.eq #12
	cbz x0, #8
	tbnz w1, #3, #-8
	ldr x3, #8
	ldr x9, .+8
	b f+4
	adr x0, f+4
SRC
assemble "$tmp/imm.S" "$tmp/imm.o"
hex="$(od -An -v -tx1 "$tmp/imm.o" | tr -d ' \n')"
want="d1ff0110""e1ffff10""e2ffffd0""02000014""feffff97""60000054"
want="$want""400000b4""c1ff1f37""43000058""49000058""f7ffff17""c0feff10"
case "$hex" in
  *"$want"*) ;;
  *) echo "wrong pc-relative encodings" >&2; exit 1 ;;
esac

# Undefined targets are left to the linker, with their addends.
cat > "$tmp/ext.S" <<'SRC'
	b.eq ext
	cbz x0, ext
	tbz x0, #3, ext
	b ext+4
	bl ext+0x100000000
	adrp x1, ext+0x80000000
SRC
assemble "$tmp/ext.S" "$tmp/ext.o"
hex="$(od -An -v -tx1 "$tmp/ext.o" | tr -d ' \n')"
# Relocation type (CONDBR19 0x118, TSTBR14 0x117, JUMP26 0x11a), symbol, addend.
for rela in "18010000........0000000000000000" "17010000........0000000000000000" \
            "1a010000........0400000000000000" "1b010000........0000000001000000" \
            "13010000........0000008000000000"; do
  printf '%s' "$hex" | grep -q "$rela" ||
    { echo "missing relocation $rela" >&2; exit 1; }
done

expect_out_of_range() {
  printf '%b' "$1" > "$tmp/far.S"
  if assemble "$tmp/far.S" "$tmp/far.o" 2> "$tmp/err"; then
    echo "out-of-range branch accepted: $1" >&2
    exit 1
  fi
  grep -q "out of range" "$tmp/err" || { cat "$tmp/err" >&2; exit 1; }
}
expect_out_of_range '\tcbz x0, 1f\n\t.space 1500000\n1:\tnop\n'
expect_out_of_range '\tb.ne 1f\n\t.space 1500000\n1:\tnop\n'
expect_out_of_range '\ttbz x0, #1, 1f\n\t.space 40000\n1:\tnop\n'
expect_out_of_range 'f:\tb f+0x100000000\n'
expect_out_of_range 'f:\tbl f-0x100000000\n'

# Out-of-section displacements must be checked once the linker knows the PC.
printf '.globl main\nmain:\tbl far+0x100000000\n.data\nfar:\t.word 0\n' > "$tmp/link.S"
assemble "$tmp/link.S" "$tmp/link.o"
if "$davecc" -target aarch64 -nostdlib -static -Wl,-e -Wl,main \
    "$tmp/link.o" -o "$tmp/link" 2> "$tmp/err"; then
  echo "out-of-range relocated branch accepted" >&2
  exit 1
fi
grep -q "out of range" "$tmp/err" || { cat "$tmp/err" >&2; exit 1; }

# A missing weak hook has no destination to range-check in a static link.
printf '.weak hook\n.globl main\nmain:\tbl hook\n\tret\n' > "$tmp/weak.S"
assemble "$tmp/weak.S" "$tmp/weak.o"
"$davecc" -target aarch64 -nostdlib -static -Wl,-e -Wl,main \
  "$tmp/weak.o" -o "$tmp/weak"
hex="$(od -An -v -tx1 "$tmp/weak" | tr -d ' \n')"
case "$hex" in
  *01000094c0035fd6*) ;;  # bl .+4 ; ret
  *) echo "missing weak call did not fall through" >&2; exit 1 ;;
esac
echo "aarch64_pcrel_operand_test passed"
