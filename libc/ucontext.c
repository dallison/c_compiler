#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <ucontext.h>

extern void __ucontext_start(void);

int ucontext_einval(void) {
  errno = EINVAL;
  return -1;
}

int daveos_ucontext_layout_ok(void) {
  ucontext_t sample;
  char* base = (char*)&sample;
  char* mc = (char*)&sample.uc_mcontext;
  if ((char*)&sample.uc_sigmask - base != 40) return 0;
  if (mc - base != 176) return 0;
  if ((char*)&sample.uc_mcontext.regs[0] - mc != 8) return 0;
  if ((char*)&sample.uc_mcontext.sp - mc != 256) return 0;
  if ((char*)&sample.uc_mcontext.pc - mc != 264) return 0;
  if ((char*)&sample.uc_mcontext.pstate - mc != 272) return 0;
  return 1;
}

void makecontext(ucontext_t* ucp, void (*func)(void), int argc, ...) {
  uintptr_t top;
  int stacked;
  unsigned long* slot;
  va_list ap;
  int i;
  if (ucp == NULL || func == NULL || ucp->uc_stack.ss_sp == NULL ||
      ucp->uc_stack.ss_size < (unsigned long)MINSIGSTKSZ) {
    return;
  }
  top = (uintptr_t)ucp->uc_stack.ss_sp + (uintptr_t)ucp->uc_stack.ss_size;
  top &= ~(uintptr_t)15;
  stacked = argc > 8 ? argc - 8 : 0;
  if (stacked > 0) {
    uintptr_t bytes = (uintptr_t)stacked * 8u;
    if ((bytes & 15u) != 0) bytes += 8u;
    if (bytes >= top - (uintptr_t)ucp->uc_stack.ss_sp) return;
    top -= bytes;
  }
  slot = (unsigned long*)top;
  va_start(ap, argc);
  for (i = 0; i < argc && i < 8; i++) {
    ucp->uc_mcontext.regs[i] = va_arg(ap, unsigned long);
  }
  for (; i < argc; i++) {
    slot[i - 8] = va_arg(ap, unsigned long);
  }
  va_end(ap);
  ucp->uc_mcontext.regs[19] = (uint64_t)(uintptr_t)ucp->uc_link;
  ucp->uc_mcontext.regs[30] = (uint64_t)(uintptr_t)__ucontext_start;
  ucp->uc_mcontext.sp = (uint64_t)top;
  ucp->uc_mcontext.pc = (uint64_t)(uintptr_t)func;
  ucp->uc_mcontext.pstate = 0;
}
