#!/bin/bash
set -euo pipefail

DAVECC="$1"
AARCH64="$2"

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/aarch64-inline-asm.XXXXXX")"

run_case() {
  local name="$1"
  local expected="$2"
  local src="$WORK/$name.c"
  local exe="$WORK/$name.exe"
  shift 2
  printf '%s\n' "$@" > "$src"
  "$ROOT/$DAVECC" -target aarch64 -nostdinc -nostdlib -static \
    -Wl,-e -Wl,main \
    "$src" -o "$exe"
  set +e
  "$ROOT/$AARCH64" -i "$exe"
  local status=$?
  set -e
  if [[ "$status" -ne "$expected" ]]; then
    echo "$name: expected exit $expected, got $status" >&2
    exit 1
  fi
}

run_optimized_case() {
  local name="$1"
  local src="$WORK/$name.c"
  local exe="$WORK/$name.exe"
  shift
  printf '%s\n' "$@" > "$src"
  "$ROOT/$DAVECC" -target aarch64 -O2 -nostdinc -nostdlib -static \
    -Wl,-e -Wl,main \
    "$src" -o "$exe"
  "$ROOT/$AARCH64" -i "$exe"
}

run_case basic 0 \
  'int main(void) {' \
  '  int x = 41;' \
  '  int y;' \
  '  __asm__ volatile ("add %w[out], %w[in], #1" : [out] "=r" (y) : [in] "r" (x) : "cc");' \
  '  return y - 42;' \
  '}'

run_case readwrite_goto_decl 0 \
  'int renamed_value(void) asm("renamed_value_impl");' \
  'int renamed_value(void) { return 5; }' \
  'int main(void) {' \
  '  int x = renamed_value();' \
  '  __asm__ volatile ("add %w0, %w0, %1" : "+r" (x) : "i" (37) : "cc", "memory");' \
  '  __asm__ goto ("b %l0" ::: "memory" : done);' \
  '  return 99;' \
  'done:' \
  '  return x - 42;' \
  '}'

# A shift/add chain must continue shifting the original multiplicand. Register
# coalescing previously changed x * 15 into x * 63.
run_optimized_case multiply_by_15 \
  'int main(void) {' \
  '  volatile int x = 7;' \
  '  return x * 15 == 105 ? 0 : 1;' \
  '}'

# Named operands with the AArch64 %x modifier. This sequence leaves an x8
# fixed-register pseudo that the emitter must treat like the other ABI registers.
run_case named_x_modifier 0 \
  'int main(void) {' \
  '  unsigned long x = 1;' \
  '  unsigned long s;' \
  '  __asm__ volatile ("neg %x[s], %x[x]\n\t"' \
  '                    "orr %x[x], %x[s], %x[x]\n\t"' \
  '                    "asr %x[x], %x[x], 63\n\t"' \
  '                    : [s] "=&r" (s), [x] "+&r" (x) : : );' \
  '  return x == ~0ul ? 0 : 1;' \
  '}'

# Memory operands are addresses, including array lvalues, and operand
# registers must avoid the asm clobber list.
run_case memory_array_and_clobbers 0 \
  'int main(void) {' \
  '  unsigned long buf[2];' \
  '  unsigned long *p;' \
  '  unsigned long c;' \
  '  unsigned long b;' \
  '  buf[0] = 1;' \
  '  buf[1] = 2;' \
  '  p = buf;' \
  '  c = 0;' \
  '  b = 40;' \
  '  __asm__ volatile (' \
  '    "ldr x4, [%x1]\n\t"' \
  '    "add x4, x4, %x3\n\t"' \
  '    "str x4, [%x1]\n\t"' \
  '    : "+r"(c), "+r"(p), "+m"(*(unsigned long (*)[2])buf)' \
  '    : "r"(b), "m"(*(const unsigned long (*)[2])buf)' \
  '    : "x4", "x5", "x6", "x7", "cc", "memory");' \
  '  if (buf[0] != 41 || buf[1] != 2 || p != buf) return 1;' \
  '  unsigned long x = 1;' \
  '  __asm__ volatile ("ldr x4, %1\n\t"' \
  '                    "add x4, x4, #1\n\t"' \
  '                    "str x4, %0"' \
  '                    : "=m"(x) : "m"(x) : "x4", "memory");' \
  '  return x == 2 ? 0 : 1;' \
  '}'

# Dropbear sntrup761 uses AArch64 extended-asm forms the assembler must accept:
# sxth on W registers, register-count asr/lsl, cmp with uxth/sxth, and a bare
# negative logical immediate.
run_case sntrup_kex_asm 0 \
  'int main(void) {' \
  '  short x = -2;' \
  '  short y;' \
  '  __asm__ volatile ("sbfx %w0,%w1,15,1" : "=r"(y) : "r"(x));' \
  '  if (y != -1) return 1;' \
  '  short v = -8;' \
  '  short s = 1;' \
  '  __asm__ volatile ("sxth %w0,%w0\n asr %w0,%w0,%w1" : "+&r"(v) : "r"(s));' \
  '  if (v != -4) return 2;' \
  '  unsigned int u = 0x1234abcd;' \
  '  unsigned int z;' \
  '  __asm__ volatile ("and %w0,%w1,65535\n cmp %w0,%w2,uxth\n cset %w0,eq" : "=r"(z) : "r"(u), "r"(0xabcdu) : "cc");' \
  '  if (z != 1) return 3;' \
  '  int n = 0x0000ffff;' \
  '  int m;' \
  '  __asm__ volatile ("sxth %w0,%w1\n cmp %w0,%w2,sxth\n csel %w0,%w0,%w2,lt" : "=r"(m) : "r"(n), "r"(-1) : "cc");' \
  '  if (m != -1) return 4;' \
  '  unsigned int bits = 1;' \
  '  unsigned int ctz;' \
  '  __asm__ volatile ("orr %w0,%w1,-65536\n rbit %w0,%w0\n clz %w0,%w0" : "=r"(ctz) : "r"(bits));' \
  '  if (ctz != 0) return 5;' \
  '  long wide = 0x100;' \
  '  __asm__ volatile ("asr %0,%1,63" : "=r"(wide) : "r"(wide));' \
  '  if (wide != 0) return 6;' \
  '  return 0;' \
  '}'

# Register outputs overwrite their C lvalues even without a "memory" clobber.
run_optimized_case output_replaces_initializer \
  'int main(void) {' \
  '  unsigned long x = 0, y = 7;' \
  '  __asm__ volatile ("mov %0, #0x1005" : "=r"(x));' \
  '  __asm__ volatile ("add %0, %0, #35" : "+r"(y));' \
  '  return (x & 4) && (x & 4096) && y == 42 ? 0 : 1;' \
  '}'

bad="$WORK/bad.c"
printf '%s\n' \
  'int main(void) {' \
  '  int x = 0;' \
  '  __asm__ volatile ("nop" : "=q" (x));' \
  '  return x;' \
  '}' > "$bad"
if "$ROOT/$DAVECC" -target aarch64 -nostdinc -c "$bad" \
    -o "$WORK/bad.o" >"$WORK/bad.out" 2>&1; then
  echo "bad: expected unsupported constraint failure" >&2
  exit 1
fi
bad_output="$(<"$WORK/bad.out")"
if [[ "$bad_output" != *"Unsupported aarch64 asm output constraint"* ]]; then
  echo "bad: missing unsupported constraint diagnostic" >&2
  exit 1
fi
