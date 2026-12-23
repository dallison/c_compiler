//
//  sigsetjmp.c
//  c_compiler
//

#include <setjmp.h>
#include <signal.h>
#include <stddef.h>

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
