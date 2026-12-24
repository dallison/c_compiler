// Minimal gconv wrappers so Debian iconv can resolve private libc names.
// Conversion itself goes through iconv_open/iconv. Compiled only into
// libcdaveos.so.

#include <errno.h>
#include <iconv.h>
#include <stdlib.h>
#include <string.h>

struct gconv_spec {
  char* fromcode;
  char* tocode;
  int translit;
  int ignore;
};

int __gconv_create_spec(struct gconv_spec* spec, const char* tocode,
                        const char* fromcode) {
  if (spec == NULL) {
    errno = EINVAL;
    return -1;
  }
  spec->fromcode = fromcode != NULL ? strdup(fromcode) : NULL;
  spec->tocode = tocode != NULL ? strdup(tocode) : NULL;
  spec->translit = 0;
  spec->ignore = 0;
  return 0;
}

void __gconv_destroy_spec(struct gconv_spec* spec) {
  if (spec == NULL) return;
  free(spec->fromcode);
  free(spec->tocode);
  spec->fromcode = NULL;
  spec->tocode = NULL;
}

void* __gconv_get_alias_db(void) { return NULL; }
void* __gconv_get_modules_db(void) { return NULL; }
void* __gconv_get_cache(void) { return NULL; }

int __gconv_open(struct gconv_spec* spec, iconv_t* handle, int flags) {
  (void)flags;
  if (spec == NULL || handle == NULL) {
    errno = EINVAL;
    return -1;
  }
  *handle = iconv_open(spec->tocode != NULL ? spec->tocode : "UTF-8",
                       spec->fromcode != NULL ? spec->fromcode : "UTF-8");
  return *handle == (iconv_t)-1 ? -1 : 0;
}
