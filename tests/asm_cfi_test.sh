#!/bin/bash
# .cfi_* directives in hand-written assembly produce .eh_frame entries.
set -eu
davecc="$1"
tmp="$(mktemp -d "${TEST_TMPDIR:-/tmp}/cfi.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/ok.S" <<'SRC'
	.text
	.globl f
f:
	.cfi_startproc
	stp x29, x30, [sp, #-32]!
	.cfi_adjust_cfa_offset 32
	.cfi_rel_offset x29, 0
	.cfi_rel_offset x30, 8
	mov x29, sp
	.cfi_def_cfa_register x29
	ldp x29, x30, [sp], #32
	.cfi_def_cfa sp, 0
	.cfi_restore x29 ; .cfi_restore x30
	ret
	.cfi_endproc
SRC
"$davecc" -nostdinc -target aarch64 -c "$tmp/ok.S" -o "$tmp/ok.o"

# The frame is the CIE followed by the FDE, whose instructions are fixed.
want="0e209d049e03"  # def_cfa_offset 32; offset x29; offset x30
hex="$(od -An -v -tx1 "$tmp/ok.o" | tr -d ' \n')"
for bytes in "017a520001781e011b0c1f00" "$want" "0d1d" "0c1f00ddde"; do
  case "$hex" in
    *"$bytes"*) ;;
    *) echo "missing .eh_frame bytes $bytes" >&2; exit 1 ;;
  esac
done

expect_error() {
  if "$davecc" -nostdinc -target aarch64 -c "$1" -o "$tmp/bad.o" 2> "$tmp/err"; then
    echo "$1 was accepted" >&2
    exit 1
  fi
  grep -q "$2" "$tmp/err" || { cat "$tmp/err" >&2; exit 1; }
}
printf '\tnop\n\t.cfi_endproc\n' > "$tmp/end.S"
expect_error "$tmp/end.S" "without corresponding"
printf '\t.cfi_startproc\n\tnop\n' > "$tmp/open.S"
expect_error "$tmp/open.S" "missing .cfi_endproc"
printf '\tnop\n\t.cfi_def_cfa_offset 8\n' > "$tmp/stray.S"
expect_error "$tmp/stray.S" "without previous .cfi_startproc"

# Inline assembly inside a function relies on the compiler's own unwind data.
cat > "$tmp/inline.c" <<'SRC'
asm(".cfi_sections .eh_frame\n\t.cfi_startproc\n\t.cfi_endproc");
int g(void) {
  asm("nop\n\t.cfi_adjust_cfa_offset 0\n\tnop");
  return 1;
}
SRC
"$davecc" -nostdinc -target aarch64 -c "$tmp/inline.c" -o "$tmp/inline.o"

# RV64: the FDE's initial PC at offset 28 is a 32-bit difference. An
# absolute relocation would invite the loader to write a 64-bit address.
printf 'f:\n\t.cfi_startproc\n\tnop\n\t.cfi_endproc\n' > "$tmp/rv.S"
"$davecc" -nostdinc -target riscv -c "$tmp/rv.S" -o "$tmp/rv.o"
hex="$(od -An -v -tx1 "$tmp/rv.o" | tr -d ' \n')"
for type in 23 27; do  # R_RISCV_ADD32, R_RISCV_SUB32
  case "$hex" in
    *"1c00000000000000${type}000000"*) ;;
    *) echo "missing RISC-V FDE relocation 0x$type" >&2; exit 1 ;;
  esac
done
echo "asm_cfi_test passed"
