#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

struct CookieStream {
  FILE* stream;
  void* cookie;
  ssize_t (*read_fn)(void*, char*, size_t);
  ssize_t (*write_fn)(void*, const char*, size_t);
  int (*seek_fn)(void*, long long*, int);
  int (*close_fn)(void*);
  struct CookieStream* next;
};

static struct CookieStream* cookies;

static struct CookieStream* FindCookie(FILE* stream) {
  struct CookieStream* entry = cookies;
  while (entry != NULL) {
    if (entry->stream == stream) {
      return entry;
    }
    entry = entry->next;
  }
  return NULL;
}

int __davecc_cookie_attach(FILE* stream, void* cookie,
                           ssize_t (*read_fn)(void*, char*, size_t),
                           ssize_t (*write_fn)(void*, const char*, size_t),
                           int (*seek_fn)(void*, long long*, int),
                           int (*close_fn)(void*)) {
  struct CookieStream* entry = malloc(sizeof(*entry));
  if (entry == NULL) {
    errno = ENOMEM;
    return -1;
  }
  entry->stream = stream;
  entry->cookie = cookie;
  entry->read_fn = read_fn;
  entry->write_fn = write_fn;
  entry->seek_fn = seek_fn;
  entry->close_fn = close_fn;
  entry->next = cookies;
  cookies = entry;
  return 0;
}

int __davecc_cookie_is(FILE* stream) { return FindCookie(stream) != NULL; }

void __davecc_cookie_detach(FILE* stream) {
  struct CookieStream** link = &cookies;
  while (*link != NULL) {
    if ((*link)->stream == stream) {
      struct CookieStream* entry = *link;
      *link = entry->next;
      free(entry);
      return;
    }
    link = &(*link)->next;
  }
}

ssize_t __davecc_stdio_read(FILE* stream, void* buf, size_t n) {
  struct CookieStream* entry = FindCookie(stream);
  if (entry != NULL) {
    if (entry->read_fn == NULL) {
      errno = EBADF;
      return -1;
    }
    return entry->read_fn(entry->cookie, buf, n);
  }
  return read(stream->fd, buf, n);
}

ssize_t __davecc_stdio_write(FILE* stream, const void* buf, size_t n) {
  struct CookieStream* entry = FindCookie(stream);
  if (entry != NULL) {
    if (entry->write_fn == NULL) {
      errno = EBADF;
      return -1;
    }
    return entry->write_fn(entry->cookie, buf, n);
  }
  return write(stream->fd, buf, n);
}

long __davecc_stdio_seek(FILE* stream, long offset, int whence) {
  struct CookieStream* entry = FindCookie(stream);
  if (entry != NULL) {
    long long pos = offset;
    if (entry->seek_fn == NULL) {
      errno = ESPIPE;
      return -1;
    }
    if (entry->seek_fn(entry->cookie, &pos, whence) != 0) {
      return -1;
    }
    return (long)pos;
  }
  return lseek(stream->fd, offset, whence);
}

int __davecc_stdio_close(FILE* stream) {
  struct CookieStream* entry = FindCookie(stream);
  if (entry != NULL) {
    int result = 0;
    if (entry->close_fn != NULL) {
      result = entry->close_fn(entry->cookie);
    }
    __davecc_cookie_detach(stream);
    return result;
  }
  return close(stream->fd);
}
