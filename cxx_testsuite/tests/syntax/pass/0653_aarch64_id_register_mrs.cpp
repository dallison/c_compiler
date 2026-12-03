// RUN: -target aarch64-unknown-daveos-davecc -std=c++26 -O2 -fno-exceptions

// The architectural ID registers are readable with their names, as the
// assembler accepts the `_el1` spelling for each.
typedef unsigned long long u64;

u64 read_id_registers(u64* out) {
  u64 v = 0;
  __asm__ volatile("mrs %0, midr_el1" : "=r"(v));
  out[0] = v;
  __asm__ volatile("mrs %0, id_aa64pfr0_el1" : "=r"(v));
  out[1] = v;
  __asm__ volatile("mrs %0, id_aa64pfr1_el1" : "=r"(v));
  out[2] = v;
  __asm__ volatile("mrs %0, id_aa64isar0_el1" : "=r"(v));
  out[3] = v;
  __asm__ volatile("mrs %0, id_aa64isar1_el1" : "=r"(v));
  out[4] = v;
  __asm__ volatile("mrs %0, mpidr_el1" : "=r"(v));
  out[5] = v;
  return v;
}
