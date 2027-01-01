#!/usr/bin/env bash
# One MEMORY cursor, three loads, and location assignments at both ends.
set -euo pipefail
work="${TEST_TMPDIR:?}"
cat > "$work/layout.S" <<'ASM'
.text
.global _start
_start:
    gotaddr x0, _start
    ret
.section .rodata,"a"
    .byte 42
.data
    .quad code_lo, code_raw, code_hi, const_lo, const_raw, rounded
    .quad extra_lo, const_hi, writable_lo, zero_lo, zero_hi, _end
.section .bss,"aw",%nobits
    .space 37
.comm scratch, 13, 8
ASM
cat > "$work/layout.ld" <<'LD'
ENTRY(_start)
PHDRS {
  instructions PT_LOAD FLAGS(5);
  constants PT_LOAD FLAGS(4);
  writable PT_LOAD FLAGS(6);
}
MEMORY { area (rwx) : ORIGIN = 0xffffff8010000000, LENGTH = 1M }
SECTIONS {
  . = ALIGN(4096);
  code_lo = .;
  .code : { *(.text*) } > area :instructions
  code_raw = .;
  . = ALIGN(4096);
  code_hi = .;
  PROVIDE(const_lo = .);
  .constants : { *(.rodata*) } > area :constants
  const_raw = .;
  rounded = ALIGN(1024);
  . = ALIGN(., 64);
  .empty : { *(.absent) } > area :constants
  . = . + 16;
  extra_lo = .;
  .extra : { BYTE(123) } > area :constants
  . = BLOCK(4096);
  const_hi = .;
  writable_lo = .;
  .writable : { *(.got .got.plt .data*) } > area :writable
  . = ALIGN(256);
  zero_lo = .;
  .zero : { *(.bss* COMMON) } > area :writable
  zero_hi = .;
  . = ALIGN(8192);
  _end = .;
  /DISCARD/ : { *(.comment .note*) }
}
LD
"$1" -target aarch64 -nostdinc -c "$work/layout.S" -o "$work/layout.o"
"$1" -target aarch64 -static -nostdlib -Wl,-T -Wl,"$work/layout.ld" \
  "$work/layout.o" -o "$work/layout.elf"

python3 - "$work/layout.elf" <<'PY'
import struct, sys
elf = open(sys.argv[1], 'rb').read()
def read(fmt, off):
    return struct.unpack_from('<' + fmt, elf, off)

entry, phoff, shoff = read('QQQ', 24)
phsize, phnum, shsize, shnum, strings = read('5H', 54)
headers = [read('II6Q', phoff + i * phsize) for i in range(phnum)]
loads = [h for h in headers if h[0] == 1]
assert [h[1] for h in loads] == [5, 4, 6], loads
assert all(h[2] % h[7] == h[3] % h[7] for h in loads)
assert headers[0][3] == loads[0][3] + phoff
assert all(a[3] + a[6] <= b[3] for a, b in zip(loads, loads[1:]))
sections = [read('II4Q', shoff + i * shsize) for i in range(shnum)]
names = sections[strings][4]
sections = {elf[names+s[0]:].split(b'\0', 1)[0]: s for s in sections}
text, ro, data, bss = (sections[n] for n in (b'.text', b'.rodata', b'.data', b'.bss'))
extra = sections[b'.davecc_script_data.0']
got = sections[b'.got']
for s, load in [(text, loads[0]), (ro, loads[1]), (extra, loads[1]),
                (got, loads[2]), (data, loads[2])]:
    assert s[3] - load[3] == s[4] - load[2], (s, load)
    assert load[2] <= s[4] and s[4] + s[5] <= load[2] + load[5]
assert elf[extra[4]] == 123 and extra[3] == ro[3] + 80
assert entry == text[3] == 0xffffff8010001000
assert ro[3] == entry + 4096 and got[3] == entry + 8192
assert read('Q', got[4])[0] == entry
assert bss[3] == got[3] + 256 and bss[5] >= 37 + 13
end = bss[3] + bss[5]
assert end == loads[2][3] + loads[2][6]
# Read the relocated references so we also exercise symbol use, not just nm.
expected = (entry, entry + text[5], ro[3], ro[3], ro[3] + ro[5], ro[3] + 1024,
            extra[3], got[3], got[3], bss[3], end, (end + 8191) & -8192)
actual = read('12Q', data[4])
assert actual == expected, list(zip(map(hex, actual), map(hex, expected)))
PY

# A static executable can have an orphan exception table immediately
# after .rodata. It must not create a second mapping of the last RX page.
cat > "$work/orphan.S" <<'ASM'
.text
.global _start
_start:
    ret
.section .gcc_except_table,"a"
    .byte 1
.data
    .quad 2
ASM
cat > "$work/orphan.ld" <<'LD'
ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
MEMORY {
  rx (rx) : ORIGIN = 0x80000000, LENGTH = 64M
  rw (rw) : ORIGIN = 0x84000000, LENGTH = 64M
}
SECTIONS {
  .text : { *(.text* .rodata*) } > rx :text
  .data : { *(.data*) } > rw :data
  .bss : { *(.bss* COMMON) } > rw :data
}
LD
"$1" -target aarch64 -nostdinc -c "$work/orphan.S" -o "$work/orphan.o"
"$1" -target aarch64 -static -nostdlib -Wl,-T -Wl,"$work/orphan.ld" \
  "$work/orphan.o" -o "$work/orphan.elf"
python3 - "$work/orphan.elf" <<'PY'
import struct, sys
elf = open(sys.argv[1], 'rb').read()
phoff, = struct.unpack_from('<Q', elf, 32)
size, count = struct.unpack_from('<HH', elf, 54)
headers = [struct.unpack_from('<II6Q', elf, phoff + i * size) for i in range(count)]
loads = [h for h in headers if h[0] == 1]
assert [h[1] for h in loads] == [5, 6], loads
assert len(elf) < 65536
PY
