// RUN: -target aarch64-unknown-daveos-davecc -std=c++26 -O2 -fno-exceptions

// PMUv3 system registers are named in the assembler.
typedef unsigned long long u64;

u64 read_pmu_registers(u64* out) {
  u64 v = 0;
  __asm__ volatile("mrs %0, pmcr_el0" : "=r"(v));
  out[0] = v;
  __asm__ volatile("mrs %0, pmccntr_el0" : "=r"(v));
  out[1] = v;
  __asm__ volatile("mrs %0, pmcntenset_el0" : "=r"(v));
  out[2] = v;
  __asm__ volatile("msr pmselr_el0, %0" : : "r"(v));
  __asm__ volatile("mrs %0, pmxevcntr_el0" : "=r"(v));
  out[3] = v;
  __asm__ volatile("mrs %0, pmuserenr_el0" : "=r"(v));
  out[4] = v;
  return v;
}
