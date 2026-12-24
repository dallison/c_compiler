//
//  getenv.c
//  c_compiler
//
//  Created by David Allison on 6/29/22.
//  Copyright © 2022 David Allison. All rights reserved.
//

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <syscall.h>

// environ is a pointer to an array of pointers to env vars.  Each env
// var is VAR=VALUE or VAR.  The end is a NULL pointer.
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__6502__) || \
    defined(__wasm32__) || defined(__DAVECC_DAVEOS__)
char** environ;
#if defined(__DAVECC_DAVEOS__)
/* glibc Linux binaries bind this name; keep it the same object as environ. */
extern char** __environ __attribute__((__alias__("environ")));
#endif

enum {
  ENV_EMPTY = 0,
  ENV_OCCUPIED = 1,
  ENV_TOMBSTONE = 2,
};

typedef struct {
  uint64_t hash;
  char* entry;
  size_t name_len;
  size_t slot;
  uint8_t state;
  uint8_t owned;
} EnvBucket;

static EnvBucket* env_table = NULL;
static size_t env_table_cap = 0;
static size_t env_table_count = 0;
static size_t env_table_tombstones = 0;

// The environ pointer for which env_table was last built.
static char** env_cached_environ = NULL;
// Shells often rebuild the environ vector in place: same `environ` pointer
// and entry count, but newly allocated "NAME=value" strings. Snapshot every
// entry pointer — malloc can reuse the old front address alone, which would
// fool a front-only check while PATH's bucket still dangles.
static char** env_cached_entries = NULL;
static size_t env_cached_count = 0;

// Libc-owned copy of environ, allocated on the first setenv/putenv/unsetenv.
static char** env_owned = NULL;
static size_t env_owned_count = 0;
static size_t env_owned_cap = 0;

static uint64_t env_hash(const char* name, size_t len) {
  uint64_t h = 14695981039346656037ULL;
  for (size_t i = 0; i < len; i++) {
    h ^= (unsigned char)name[i];
    h *= 1099511628211ULL;
  }
  return h;
}

static void env_table_clear(void) {
  free(env_table);
  env_table = NULL;
  env_table_cap = 0;
  env_table_count = 0;
  env_table_tombstones = 0;
  env_cached_environ = NULL;
  free(env_cached_entries);
  env_cached_entries = NULL;
  env_cached_count = 0;
}

static size_t env_count(char** env) {
  size_t count = 0;
  if (env == NULL) {
    return 0;
  }
  while (env[count] != NULL) {
    count++;
  }
  return count;
}

static int env_cache_is_current(void) {
  if (environ != env_cached_environ) {
    return 0;
  }
  if (environ == NULL) {
    return env_cached_count == 0;
  }
  size_t count = env_count(environ);
  if (count != env_cached_count || (count > 0 && env_cached_entries == NULL)) {
    return 0;
  }
  for (size_t i = 0; i < count; i++) {
    if (environ[i] != env_cached_entries[i]) {
      return 0;
    }
  }
  return 1;
}

static int env_table_rehash(size_t new_cap) {
  EnvBucket* nt = (EnvBucket*)calloc(new_cap, sizeof(EnvBucket));
  if (nt == NULL) {
    return 0;
  }
  size_t mask = new_cap - 1;
  for (size_t i = 0; i < env_table_cap; i++) {
    if (env_table[i].state != ENV_OCCUPIED) {
      continue;
    }
    size_t idx = (size_t)env_table[i].hash & mask;
    while (nt[idx].state == ENV_OCCUPIED) {
      idx = (idx + 1) & mask;
    }
    nt[idx] = env_table[i];
  }
  free(env_table);
  env_table = nt;
  env_table_cap = new_cap;
  env_table_tombstones = 0;
  return 1;
}

static EnvBucket* env_table_find(const char* name, size_t len, uint64_t h) {
  if (env_table == NULL || env_table_cap == 0) {
    return NULL;
  }
  size_t mask = env_table_cap - 1;
  size_t idx = (size_t)h & mask;
  for (;;) {
    EnvBucket* b = &env_table[idx];
    if (b->state == ENV_EMPTY) {
      return NULL;
    }
    if (b->state == ENV_OCCUPIED && b->hash == h && b->name_len == len &&
        memcmp(b->entry, name, len) == 0) {
      return b;
    }
    idx = (idx + 1) & mask;
  }
}

static int env_table_insert(char* entry, size_t name_len, size_t slot,
                            uint8_t owned) {
  if (env_table_cap == 0) {
    if (!env_table_rehash(64)) {
      return 0;
    }
  } else if ((env_table_count + env_table_tombstones + 1) * 10 >=
             env_table_cap * 7) {
    size_t new_cap =
        (env_table_count * 10 < env_table_cap * 4) ? env_table_cap
                                                   : env_table_cap * 2;
    if (!env_table_rehash(new_cap)) {
      return 0;
    }
  }

  uint64_t h = env_hash(entry, name_len);
  size_t mask = env_table_cap - 1;
  size_t idx = (size_t)h & mask;
  EnvBucket* first_tomb = NULL;
  for (;;) {
    EnvBucket* b = &env_table[idx];
    if (b->state == ENV_EMPTY) {
      EnvBucket* dst = first_tomb != NULL ? first_tomb : b;
      if (dst->state == ENV_TOMBSTONE) {
        env_table_tombstones--;
      }
      dst->hash = h;
      dst->entry = entry;
      dst->name_len = name_len;
      dst->slot = slot;
      dst->state = ENV_OCCUPIED;
      dst->owned = owned;
      env_table_count++;
      return 1;
    }
    if (b->state == ENV_TOMBSTONE && first_tomb == NULL) {
      first_tomb = b;
    }
    idx = (idx + 1) & mask;
  }
}

static int env_cache_rebuild(void) {
  if (env_owned != NULL && environ != env_owned) {
    // External code replaced environ; detach libc ownership.
    env_owned = NULL;
    env_owned_count = 0;
    env_owned_cap = 0;
  }
  env_table_clear();
  if (environ == NULL) {
    return 1;
  }

  size_t count = env_count(environ);
  size_t cap = 64;
  while (cap * 7 < (count + 1) * 10) {
    cap *= 2;
  }
  if (!env_table_rehash(cap)) {
    return 0;
  }

  for (size_t i = 0; i < count; i++) {
    char* entry = environ[i];
    char* eq = strchr(entry, '=');
    if (eq == NULL || eq == entry) {
      continue;
    }
    size_t nlen = (size_t)(eq - entry);
    uint64_t h = env_hash(entry, nlen);
    if (env_table_find(entry, nlen, h) == NULL) {
      if (!env_table_insert(entry, nlen, i, 0)) {
        env_table_clear();
        return 0;
      }
    }
  }
  free(env_cached_entries);
  env_cached_entries = NULL;
  if (count > 0) {
    env_cached_entries = (char**)malloc(count * sizeof(char*));
    if (env_cached_entries == NULL) {
      env_table_clear();
      return 0;
    }
    for (size_t i = 0; i < count; i++) {
      env_cached_entries[i] = environ[i];
    }
  }
  env_cached_environ = environ;
  env_cached_count = count;
  return 1;
}

static int env_ensure_owned(void) {
  if (env_owned != NULL && environ == env_owned) {
    if (env_cached_environ != env_owned) {
      return env_cache_rebuild();
    }
    return 1;
  }

  size_t count = env_count(environ);
  size_t cap = count < 16 ? 32 : count * 2;
  if (cap <= count) {
    cap = count + 1;
  }
  char** arr = (char**)malloc(cap * sizeof(char*));
  if (arr == NULL) {
    return 0;
  }
  for (size_t i = 0; i < count; i++) {
    arr[i] = environ[i];
  }
  arr[count] = NULL;

  env_owned = arr;
  env_owned_count = count;
  env_owned_cap = cap;
  environ = arr;
  return env_cache_rebuild();
}

static int env_grow_owned(void) {
  if (env_owned_count + 1 < env_owned_cap) {
    return 1;
  }
  size_t new_cap = env_owned_cap == 0 ? 32 : env_owned_cap * 2;
  char** arr = (char**)realloc(env_owned, new_cap * sizeof(char*));
  if (arr == NULL) {
    return 0;
  }
  env_owned = arr;
  env_owned_cap = new_cap;
  environ = arr;
  /* Entry pointers are unchanged; only the array storage moved. */
  env_cached_environ = arr;
  return 1;
}

static char* getenv_linear(const char* var, size_t requested_length) {
  char** p = environ;
  while (p != NULL && *p != NULL) {
    char* v = *p++;
    char* s = v;
    while (*s != '\0' && *s != '=') {
      s++;
    }
    size_t name_length = (size_t)(s - v);
    if (*s == '=' && name_length == requested_length &&
        memcmp(var, v, name_length) == 0) {
      return s + 1;
    }
  }
  return NULL;
}
#endif

#if defined(__DAVECC_NATIVE_LINUX__) || defined(__wasm32__) || \
    defined(__DAVECC_DAVEOS__)
void __davecc_environ_init(char** environment) {
  environ = environment;
  env_cached_environ = NULL;
  env_owned = NULL;
  env_owned_count = 0;
  env_owned_cap = 0;
}
#endif

char* getenv(const char* var) {
  if (var == NULL || *var == '\0' || strchr(var, '=') != NULL) {
    return NULL;
  }
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__6502__) || \
    defined(__wasm32__) || defined(__DAVECC_DAVEOS__)
  if (environ == NULL) {
    return NULL;
  }
  size_t requested_length = strlen(var);
  if (!env_cache_is_current()) {
    if (!env_cache_rebuild()) {
      return getenv_linear(var, requested_length);
    }
  }
  uint64_t h = env_hash(var, requested_length);
  EnvBucket* b = env_table_find(var, requested_length, h);
  if (b == NULL) {
    return NULL;
  }
  /* Full in-place rebuilds are caught above; also reject a single stale slot. */
  if (b->slot >= env_cached_count || environ[b->slot] != b->entry) {
    if (!env_cache_rebuild()) {
      return getenv_linear(var, requested_length);
    }
    b = env_table_find(var, requested_length, h);
    if (b == NULL) {
      return NULL;
    }
  }
  return b->entry + b->name_len + 1;
#else
  static char value[4096];
  long result = syscall(SYS_ENVIRONMENT_VALUE, var, value, sizeof(value));
  if (result > 0) return value;
  if (result < 0) errno = (int)-result;
  return NULL;
#endif
}

int setenv(const char* name, const char* value, int overwrite) {
  if (name == NULL || *name == '\0' || strchr(name, '=') != NULL) {
    errno = EINVAL;
    return -1;
  }
  if (value == NULL) {
    value = "";
  }
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__6502__) || \
    defined(__wasm32__) || defined(__DAVECC_DAVEOS__)
  if (!env_ensure_owned()) {
    errno = ENOMEM;
    return -1;
  }
  size_t nlen = strlen(name);
  uint64_t h = env_hash(name, nlen);
  EnvBucket* b = env_table_find(name, nlen, h);
  if (b != NULL && !overwrite) {
    return 0;
  }

  size_t vlen = strlen(value);
  char* entry = (char*)malloc(nlen + 1 + vlen + 1);
  if (entry == NULL) {
    errno = ENOMEM;
    return -1;
  }
  memcpy(entry, name, nlen);
  entry[nlen] = '=';
  memcpy(entry + nlen + 1, value, vlen + 1);

  if (b != NULL) {
    if (b->owned) {
      free(b->entry);
    }
    b->entry = entry;
    b->owned = 1;
    env_owned[b->slot] = entry;
    return 0;
  }

  if (!env_grow_owned()) {
    free(entry);
    errno = ENOMEM;
    return -1;
  }
  size_t slot = env_owned_count;
  if (!env_table_insert(entry, nlen, slot, 1)) {
    free(entry);
    errno = ENOMEM;
    return -1;
  }
  env_owned[slot] = entry;
  env_owned[slot + 1] = NULL;
  env_owned_count++;
  return 0;
#else
  (void)overwrite;
  return 0;
#endif
}

int unsetenv(const char* name) {
  if (name == NULL || *name == '\0' || strchr(name, '=') != NULL) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__6502__) || \
    defined(__wasm32__) || defined(__DAVECC_DAVEOS__)
  if (environ == NULL) {
    return 0;
  }
  if (!env_ensure_owned()) {
    errno = ENOMEM;
    return -1;
  }
  size_t nlen = strlen(name);
  uint64_t h = env_hash(name, nlen);
  EnvBucket* b = env_table_find(name, nlen, h);
  if (b == NULL) {
    return 0;
  }

  size_t slot = b->slot;
  if (b->owned) {
    free(b->entry);
  }
  b->state = ENV_TOMBSTONE;
  b->entry = NULL;
  b->owned = 0;
  env_table_count--;
  env_table_tombstones++;

  size_t last = env_owned_count - 1;
  if (slot != last) {
    char* moved = env_owned[last];
    env_owned[slot] = moved;
    char* eq = strchr(moved, '=');
    if (eq != NULL && eq != moved) {
      size_t mlen = (size_t)(eq - moved);
      EnvBucket* mb = env_table_find(moved, mlen, env_hash(moved, mlen));
      if (mb != NULL) {
        mb->slot = slot;
      }
    }
  }
  env_owned[last] = NULL;
  env_owned_count--;
  return 0;
#else
  return 0;
#endif
}

int putenv(char* string) {
  if (string == NULL || *string == '\0') {
    errno = EINVAL;
    return -1;
  }
  char* eq = strchr(string, '=');
  if (eq == NULL) {
    return unsetenv(string);
  }
  size_t nlen = (size_t)(eq - string);
  if (nlen == 0) {
    errno = EINVAL;
    return -1;
  }
#if defined(__DAVECC_NATIVE_LINUX__) || defined(__6502__) || \
    defined(__wasm32__) || defined(__DAVECC_DAVEOS__)
  if (!env_ensure_owned()) {
    errno = ENOMEM;
    return -1;
  }
  uint64_t h = env_hash(string, nlen);
  EnvBucket* b = env_table_find(string, nlen, h);
  if (b != NULL) {
    if (b->owned && b->entry != string) {
      free(b->entry);
    }
    b->entry = string;
    b->owned = 0;
    env_owned[b->slot] = string;
    return 0;
  }

  if (!env_grow_owned()) {
    errno = ENOMEM;
    return -1;
  }
  size_t slot = env_owned_count;
  if (!env_table_insert(string, nlen, slot, 0)) {
    errno = ENOMEM;
    return -1;
  }
  env_owned[slot] = string;
  env_owned[slot + 1] = NULL;
  env_owned_count++;
  return 0;
#else
  return 0;
#endif
}
