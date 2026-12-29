#include "bpf_core.h"

// Raw Linux eBPF encodings, independent of the compiler's encoder. Return the
// failing line so the same fixture can run without libc on the AArch64 VM.
#define CHECK(expr)               \
  do {                            \
    if (!(expr)) return __LINE__; \
  } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define INSN(code, dst, src, off, imm)                               \
  ((uint64_t)(code) | (uint64_t)(dst) << 8 | (uint64_t)(src) << 12 | \
   (uint64_t)(uint16_t)(off) << 16 | (uint64_t)(uint32_t)(imm) << 32)
#define MOV(reg, imm) INSN(0xb4, reg, 0, 0, imm)
#define EXIT 0x95

int main(void) {
  uint32_t verdict = 0;
  const uint64_t constant[] = {0xffff1234000000b4ULL, EXIT};
  CHECK(BpfRunFilter(constant, COUNT(constant), 0, 0, &verdict));
  CHECK(verdict == 0xffff1234);

  // The base pointer need not be naturally aligned. Both offsets are bytes.
  uint8_t context[] = {0, 1, 2, 3, 4, 0xfe, 0xdc, 0xba, 0x98};
  const uint64_t load[] = {
      INSN(0x61, 0, 1, 0, 0),
      INSN(0x61, 9, 1, 4, 0),
      INSN(0xac, 0, 9, 0, 0),
      EXIT,
  };
  CHECK(BpfRunFilter(load, COUNT(load), context + 1, 8, &verdict));
  CHECK(verdict == (0x04030201 ^ 0x98badcfe));
  CHECK(!BpfRunFilter(load, COUNT(load), context + 1, 7, &verdict));
  CHECK(!BpfRunFilter(load, COUNT(load), 0, 8, &verdict));

  // Fill all words before reading any, so aliased scratch slots are detected.
  uint64_t scratch[65];
  for (int i = 0; i < 16; ++i) {
    int off = -64 + 4 * i;
    scratch[i * 2] = MOV(2, 1u << i);
    scratch[i * 2 + 1] = INSN(0x63, 10, 2, off, 0);
    scratch[32 + i * 2] = INSN(0x61, 3, 10, off, 0);
    scratch[33 + i * 2] = INSN(0x4c, 0, 3, 0, 0);
  }
  scratch[64] = EXIT;
  CHECK(BpfRunFilter(scratch, COUNT(scratch), 0, 0, &verdict));
  CHECK(verdict == 0xffff);
  CHECK(!BpfRunFilter(scratch + 32, 33, 0, 0, &verdict));

  static const struct {
    uint8_t code;
    uint32_t lhs, rhs, result;
  } alu[] = {
      {0x04, 0xffffffff, 2, 1},
      {0x14, 0, 1, 0xffffffff},
      {0x24, 0x80000001, 2, 2},
      {0x34, 0x80000000, 2, 0x40000000},
      {0x34, 9, 0, 0},
      {0x44, 0x80000000, 9, 0x80000009},
      {0x54, 13, 7, 5},
      {0x64, 3, 33, 6},
      {0x74, 0x80000000, 31, 1},
      {0x94, 9, 5, 4},
      {0x94, 9, 0, 9},
      {0xa4, 6, 7, 1},
      {0xb4, 3, 0xffffffff, 0xffffffff},
      {0xc4, 0x80000000, 31, 0xffffffff},
  };
  for (unsigned i = 0; i < COUNT(alu); ++i) {
    uint64_t prog[] = {MOV(0, alu[i].lhs), MOV(2, alu[i].rhs),
                       INSN(alu[i].code, 0, 0, 0, alu[i].rhs), EXIT};
    CHECK(BpfRunFilter(prog, COUNT(prog), 0, 0, &verdict));
    CHECK(verdict == alu[i].result);
    prog[2] = INSN(alu[i].code | 8, 0, 2, 0, 0);
    CHECK(BpfRunFilter(prog, COUNT(prog), 0, 0, &verdict));
    CHECK(verdict == alu[i].result);
  }
  const uint64_t neg[] = {MOV(0, 0x80000000), 0x84, EXIT};
  CHECK(BpfRunFilter(neg, COUNT(neg), 0, 0, &verdict));
  CHECK(verdict == 0x80000000);

  static const struct {
    uint8_t code;
    uint32_t rhs;
    bool taken;
  } jumps[] = {
      {0x16, 0x80000000, true}, {0x16, 1, false},
      {0x56, 1, true},          {0x56, 0x80000000, false},
      {0x26, 0x7fffffff, true}, {0x26, 0x80000000, false},
      {0x36, 0x80000000, true}, {0x36, 0xffffffff, false},
      {0x46, 0x80000000, true}, {0x46, 1, false},
  };
  for (unsigned i = 0; i < COUNT(jumps); ++i) {
    uint64_t prog[] = {MOV(2, 0x80000000),
                       MOV(3, jumps[i].rhs),
                       INSN(jumps[i].code, 2, 0, 2, jumps[i].rhs),
                       MOV(0, 0),
                       INSN(0x05, 0, 0, 1, 0),
                       MOV(0, 1),
                       EXIT};
    CHECK(BpfRunFilter(prog, COUNT(prog), 0, 0, &verdict));
    CHECK(verdict == jumps[i].taken);
    prog[2] = INSN(jumps[i].code | 8, 2, 3, 2, 0);
    CHECK(BpfRunFilter(prog, COUNT(prog), 0, 0, &verdict));
    CHECK(verdict == jumps[i].taken);
  }

  static const uint64_t invalid[] = {
      MOV(1, 1),
      MOV(10, 2),
      MOV(11, 3),
      INSN(0xbc, 0, 15, 0, 0),
      INSN(0x61, 1, 1, 0, 0),
      INSN(0x61, 10, 1, 0, 0),
      INSN(0x61, 0, 1, -4, 0),
      INSN(0x61, 0, 1, 2, 0),
      INSN(0x61, 0, 2, 0, 0),
      INSN(0x63, 1, 0, 0, 0),
      INSN(0x63, 10, 0, -68, 0),
      INSN(0x63, 10, 0, -6, 0),
      INSN(0x63, 10, 0, 0, 0),
      INSN(0x61, 0, 10, -68, 0),
      INSN(0x61, 0, 10, 0, 0),
      INSN(0x61, 0, 1, 0, 1),
      INSN(0x62, 10, 0, -4, 0),
      INSN(0x79, 0, 1, 0, 0),
      INSN(0x85, 0, 0, 0, 0x7fffffff),
      INSN(0x85, 0, 1, 0, 0),
      INSN(0x05, 0, 0, -1, 0),
      INSN(0x05, 0, 0, 1, 0),
      INSN(0x16, 0, 0, 1, 1),
      INSN(0x16, 0, 0, -1, 1),
      INSN(0x05, 0, 0, 0, 1),
      INSN(0x95, 0, 0, 1, 0),
      INSN(0xbc, 0, 2, 0, 1),
      INSN(0xb4, 0, 2, 0, 0),
      INSN(0x34, 0, 0, 1, 2),
      INSN(0x84, 0, 0, 0, 1),
      0x18,
      0xb7,
      0x8c,
      0xd4,
      0x06,
      0x15,
      0x66,
      0x96,
      0xff,
  };
  verdict = 0xdeadbeef;
  for (unsigned i = 0; i < COUNT(invalid); ++i) {
    uint64_t prog[] = {invalid[i], EXIT};
    CHECK(!BpfRunFilter(prog, COUNT(prog), context + 1, 8, &verdict));
    CHECK(verdict == 0xdeadbeef);
  }
  CHECK(!BpfRunFilter(0, 1, 0, 0, &verdict));
  CHECK(!BpfRunFilter(constant, 0, 0, 0, &verdict));
  CHECK(!BpfRunFilter(constant, 1, 0, 0, &verdict));
  CHECK(!BpfRunFilter(constant, 2, 0, 0, 0));
  CHECK(verdict == 0xdeadbeef);
  return 0;
}
