/*
 * Regression: external environ rebuilds that reuse the same `environ`
 * pointer (DaveOS sh::rebuild_environ) must still invalidate getenv's cache.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern char** environ;
void __davecc_environ_init(char** environment);

static int fail(const char* msg) {
  fprintf(stderr, "getenv_rebuild_test: %s\n", msg);
  return 1;
}

int main(void) {
  char* e0 = strdup("PATH=/bin");
  char* e1 = strdup("HOME=/");
  if (e0 == NULL || e1 == NULL) {
    return fail("strdup");
  }
  char* env[3] = {e0, e1, NULL};
  __davecc_environ_init(env);

  const char* p0 = getenv("PATH");
  if (p0 == NULL || strcmp(p0, "/bin") != 0) {
    return fail("initial PATH");
  }

  /* Same environ array address; new strings (old ones freed). */
  char* n0 = strdup("PATH=/usr/sbin:/usr/bin:/sbin:/bin");
  char* n1 = strdup("HOME=/root");
  if (n0 == NULL || n1 == NULL) {
    return fail("strdup rebuild");
  }
  free(e0);
  free(e1);
  env[0] = n0;
  env[1] = n1;

  const char* p1 = getenv("PATH");
  if (p1 == NULL || strcmp(p1, "/usr/sbin:/usr/bin:/sbin:/bin") != 0) {
    fprintf(stderr, "getenv_rebuild_test: after rebuild PATH=%s\n",
            p1 != NULL ? p1 : "(null)");
    return 1;
  }

  /* Replace a non-front entry only. */
  char* n1b = strdup("HOME=/tmp");
  if (n1b == NULL) {
    return fail("strdup home");
  }
  free(n1);
  env[1] = n1b;
  const char* h = getenv("HOME");
  if (h == NULL || strcmp(h, "/tmp") != 0) {
    fprintf(stderr, "getenv_rebuild_test: after HOME replace HOME=%s\n",
            h != NULL ? h : "(null)");
    return 1;
  }

  /* Allocator may reuse the old front address; still must see new PATH. */
  char* recycled = n0;
  char* n0b = strdup("PATH=/only/bin");
  char* n1c = strdup("HOME=/root");
  if (n0b == NULL || n1c == NULL) {
    return fail("strdup recycle");
  }
  free(n1b);
  env[0] = n0b;
  env[1] = n1c;
  free(recycled);
  const char* p2 = getenv("PATH");
  if (p2 == NULL || strcmp(p2, "/only/bin") != 0) {
    fprintf(stderr, "getenv_rebuild_test: after recycle PATH=%s\n",
            p2 != NULL ? p2 : "(null)");
    return 1;
  }

  free(n0b);
  free(n1c);
  puts("getenv_rebuild_test ok");
  return 0;
}
