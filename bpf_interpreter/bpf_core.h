#ifndef bpf_core_h
#define bpf_core_h

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Run a prevalidated, forward-only eBPF filter, at most count instructions.
// Each word has the opcode in bits 0..7 and the immediate in bits 32..63.
// r1 addresses little-endian context words; r10 addresses 16 private words.
// Only a successful EXIT writes the full low 32 bits of r0 to *verdict.
bool BpfRunFilter(const uint64_t* insns, uint32_t count, const void* context,
                  uint32_t context_size, uint32_t* verdict);

#ifdef __cplusplus
}
#endif

#endif
