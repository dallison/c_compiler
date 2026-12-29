#ifndef _UCONTEXT_H
#define _UCONTEXT_H

#if defined(__DAVECC_NATIVE_DARWIN__)
#include_next <ucontext.h>
#else
#include <signal.h>
#include <stdint.h>

#if defined(__x86_64__)
typedef long greg_t;
typedef greg_t gregset_t[23];

enum {
  REG_R8 = 0,
  REG_R9,
  REG_R10,
  REG_R11,
  REG_R12,
  REG_R13,
  REG_R14,
  REG_R15,
  REG_RDI,
  REG_RSI,
  REG_RBP,
  REG_RBX,
  REG_RDX,
  REG_RAX,
  REG_RCX,
  REG_RSP,
  REG_RIP,
};

typedef struct {
  gregset_t gregs;
  void* fpregs;
  unsigned long __reserved[8];
} mcontext_t;

typedef struct ucontext_t {
  unsigned long uc_flags;
  struct ucontext_t* uc_link;
  stack_t uc_stack;
  mcontext_t uc_mcontext;
  sigset_t uc_sigmask;
} ucontext_t;
#elif defined(__aarch64__)
typedef struct {
  uint64_t fault_address;
  uint64_t regs[31];
  uint64_t sp;
  uint64_t pc;
  uint64_t pstate;
#if defined(__DAVECC_DAVEOS__)
  /* Linux arm64 sigcontext extension records (FPSIMD, terminator, ...). */
  uint8_t __reserved[4096] __attribute__((aligned(16)));
#else
  uint8_t __reserved[32];
#endif
} mcontext_t;

typedef struct ucontext_t {
  unsigned long uc_flags;
  struct ucontext_t* uc_link;
  stack_t uc_stack;
  sigset_t uc_sigmask;
  mcontext_t uc_mcontext;
} ucontext_t;

#if defined(__DAVECC_DAVEOS__)
typedef char daveos_ucontext_is_4560[sizeof(ucontext_t) == 4560 ? 1 : -1];
typedef char daveos_mcontext_at_176
    [((unsigned long)&((ucontext_t*)0)->uc_mcontext) == 176 ? 1 : -1];
#endif

int getcontext(ucontext_t* ucp);
int setcontext(const ucontext_t* ucp);
void makecontext(ucontext_t* ucp, void (*func)(void), int argc, ...);
int swapcontext(ucontext_t* oucp, const ucontext_t* ucp);
#else
typedef struct {
  unsigned long __opaque[64];
} mcontext_t;

typedef struct ucontext_t {
  unsigned long uc_flags;
  struct ucontext_t* uc_link;
  stack_t uc_stack;
  mcontext_t uc_mcontext;
  sigset_t uc_sigmask;
} ucontext_t;

int getcontext(ucontext_t* ucp);
int setcontext(const ucontext_t* ucp);
void makecontext(ucontext_t* ucp, void (*func)(void), int argc, ...);
int swapcontext(ucontext_t* oucp, const ucontext_t* ucp);
#endif
#endif  // __DAVECC_NATIVE_DARWIN__

#endif
