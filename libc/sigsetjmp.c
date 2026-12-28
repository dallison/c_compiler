//
//  sigsetjmp.c
//  c_compiler
//

#include <setjmp.h>
#include <signal.h>
#include <stddef.h>

#if defined(__aarch64__)
/* glibc AArch64 jmp_buf is 312 bytes: 176-byte register area, then
 * __mask_was_saved at 176 and __saved_mask at 184. Linux binaries call
 * __sigsetjmp, which saves this layout and then tail-branches to setjmp. */
void __glibc_sigjmp_save(void* env, int savemask) {
  if (env == NULL) {
    return;
  }
  int* mask_was_saved = (int*)((char*)env + 176);
  sigset_t* saved_mask = (sigset_t*)((char*)env + 184);
  *mask_was_saved = savemask;
  if (savemask) {
    pthread_sigmask(SIG_SETMASK, NULL, saved_mask);
  }
}
#endif

void __sigjmp_save(sigjmp_buf env, int savemask) {
  if (env == NULL) {
    return;
  }
  env[0].__savemask = savemask;
  if (savemask) {
    pthread_sigmask(SIG_SETMASK, NULL, &env[0].__mask);
  }
}

void siglongjmp(sigjmp_buf env, int value) {
  if (env != NULL && env[0].__savemask) {
    pthread_sigmask(SIG_SETMASK, &env[0].__mask, NULL);
  }
  longjmp(*(jmp_buf*)(void*)env, value);
}
