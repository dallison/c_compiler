// GNU obstack ABI. Layout matches glibc so compiled macros in Linux
// binaries see the same fields. Compiled only into libcdaveos.so.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct _obstack_chunk {
  char* limit;
  struct _obstack_chunk* prev;
  char contents[4];
};

struct obstack {
  long chunk_size;
  struct _obstack_chunk* chunk;
  char* object_base;
  char* next_free;
  char* chunk_limit;
  union {
    long tempint;
    void* tempptr;
  } temp;
  int alignment_mask;
  struct _obstack_chunk* (*chunkfun)(void*, long);
  void (*freefun)(void*, struct _obstack_chunk*);
  void* extra_arg;
  unsigned int use_extra_arg : 1;
  unsigned int maybe_empty_object : 1;
  unsigned int alloc_failed : 1;
};

void (*obstack_alloc_failed_handler)(void) = 0;
int obstack_exit_failure = 1;

void _obstack_newchunk(struct obstack* h, int length);

static void default_failed(void) {
  static const char msg[] = "memory exhausted\n";
  (void)fwrite(msg, 1, sizeof(msg) - 1, stderr);
  exit(obstack_exit_failure);
}

static struct _obstack_chunk* default_chunkfun(void* unused, long size) {
  (void)unused;
  return (struct _obstack_chunk*)malloc((size_t)size);
}

static void default_freefun(void* unused, struct _obstack_chunk* chunk) {
  (void)unused;
  free(chunk);
}

static struct _obstack_chunk* call_chunkfun(struct obstack* h, long size) {
  if (h->use_extra_arg) {
    return h->chunkfun(h->extra_arg, size);
  }
  return ((struct _obstack_chunk * (*)(long))h->chunkfun)(size);
}

static void call_freefun(struct obstack* h, struct _obstack_chunk* chunk) {
  if (h->use_extra_arg) {
    h->freefun(h->extra_arg, chunk);
  } else {
    ((void (*)(struct _obstack_chunk*))h->freefun)(chunk);
  }
}

static int begin_common(struct obstack* h, int size, int alignment,
                        int use_extra) {
  long chunk_size;
  if (h == NULL) return 0;
  memset(h, 0, sizeof(*h));
  if (alignment == 0) alignment = (int)sizeof(void*);
  h->alignment_mask = alignment - 1;
  chunk_size = size > 0 ? size : 4096 - 16;
  h->chunk_size = chunk_size;
  h->use_extra_arg = use_extra ? 1 : 0;
  return 1;
}

int _obstack_begin(struct obstack* h, int size, int alignment,
                   void* (*chunkfun)(long), void (*freefun)(void*)) {
  if (!begin_common(h, size, alignment, 0)) return 0;
  h->chunkfun = chunkfun != NULL
                    ? (struct _obstack_chunk * (*)(void*, long))chunkfun
                    : (struct _obstack_chunk * (*)(void*, long))default_chunkfun;
  h->freefun = freefun != NULL
                   ? (void (*)(void*, struct _obstack_chunk*))freefun
                   : (void (*)(void*, struct _obstack_chunk*))default_freefun;
  _obstack_newchunk(h, 1);
  return h->chunk != NULL;
}

int _obstack_begin_1(struct obstack* h, int size, int alignment,
                     void* (*chunkfun)(void*, long),
                     void (*freefun)(void*, void*), void* arg) {
  if (!begin_common(h, size, alignment, 1)) return 0;
  h->extra_arg = arg;
  h->chunkfun = chunkfun != NULL ? (struct _obstack_chunk * (*)(void*, long))chunkfun
                                 : default_chunkfun;
  h->freefun = freefun != NULL ? (void (*)(void*, struct _obstack_chunk*))freefun
                               : default_freefun;
  _obstack_newchunk(h, 1);
  return h->chunk != NULL;
}

void _obstack_newchunk(struct obstack* h, int length) {
  struct _obstack_chunk* old = h->chunk;
  struct _obstack_chunk* chunk;
  long size = h->chunk_size;
  long obj_size;
  char* object;
  if (length < 0) length = 0;
  obj_size = old != NULL ? h->next_free - h->object_base : 0;
  if (size < obj_size + length + h->alignment_mask +
                 (long)sizeof(struct _obstack_chunk)) {
    size = obj_size + length + h->alignment_mask +
           (long)sizeof(struct _obstack_chunk) + 128;
  }
  chunk = call_chunkfun(h, size);
  if (chunk == NULL) {
    if (obstack_alloc_failed_handler != NULL) {
      obstack_alloc_failed_handler();
    } else {
      default_failed();
    }
    return;
  }
  chunk->limit = (char*)chunk + size;
  chunk->prev = old;
  h->chunk = chunk;
  h->chunk_limit = chunk->limit;
  object = chunk->contents;
  object += h->alignment_mask;
  object = (char*)((unsigned long)object & ~(unsigned long)h->alignment_mask);
  if (obj_size > 0) memcpy(object, h->object_base, (size_t)obj_size);
  if (old != NULL && !h->maybe_empty_object &&
      h->object_base ==
          (char*)(((unsigned long)old->contents + (unsigned long)h->alignment_mask) &
                  ~(unsigned long)h->alignment_mask)) {
    call_freefun(h, old);
    chunk->prev = NULL;
  }
  h->object_base = object;
  h->next_free = object + obj_size;
  h->maybe_empty_object = 0;
}

void _obstack_free(struct obstack* h, void* obj) {
  struct _obstack_chunk* chunk;
  if (h == NULL) return;
  chunk = h->chunk;
  while (chunk != NULL) {
    struct _obstack_chunk* prev = chunk->prev;
    if (obj != NULL && (char*)obj >= (char*)chunk &&
        (char*)obj < chunk->limit) {
      h->object_base = h->next_free = (char*)obj;
      h->chunk = chunk;
      h->chunk_limit = chunk->limit;
      return;
    }
    call_freefun(h, chunk);
    chunk = prev;
  }
  h->chunk = NULL;
  h->object_base = NULL;
  h->next_free = NULL;
  h->chunk_limit = NULL;
}

int _obstack_memory_used(struct obstack* h) {
  int total = 0;
  struct _obstack_chunk* chunk;
  if (h == NULL) return 0;
  for (chunk = h->chunk; chunk != NULL; chunk = chunk->prev) {
    total += (int)(chunk->limit - (char*)chunk);
  }
  return total;
}

void obstack_free(struct obstack* h, void* obj) { _obstack_free(h, obj); }

int obstack_printf(struct obstack* h, const char* format, ...) {
  va_list ap;
  va_list aq;
  int n;
  char* buf;
  va_start(ap, format);
  va_copy(aq, ap);
  n = vsnprintf(NULL, 0, format, aq);
  va_end(aq);
  if (n < 0) {
    va_end(ap);
    return n;
  }
  buf = (char*)malloc((size_t)n + 1);
  if (buf == NULL) {
    va_end(ap);
    return -1;
  }
  (void)vsnprintf(buf, (size_t)n + 1, format, ap);
  va_end(ap);
  if (h->next_free + n > h->chunk_limit) _obstack_newchunk(h, n);
  memcpy(h->next_free, buf, (size_t)n);
  h->next_free += n;
  free(buf);
  return n;
}

int obstack_vprintf(struct obstack* h, const char* format, va_list ap) {
  va_list aq;
  int n;
  char* buf;
  va_copy(aq, ap);
  n = vsnprintf(NULL, 0, format, aq);
  va_end(aq);
  if (n < 0) return n;
  buf = (char*)malloc((size_t)n + 1);
  if (buf == NULL) return -1;
  (void)vsnprintf(buf, (size_t)n + 1, format, ap);
  if (h->next_free + n > h->chunk_limit) _obstack_newchunk(h, n);
  memcpy(h->next_free, buf, (size_t)n);
  h->next_free += n;
  free(buf);
  return n;
}
