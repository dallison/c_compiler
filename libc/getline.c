#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

ssize_t getdelim(char** lineptr, size_t* n, int delim, FILE* stream) {
  if (lineptr == NULL || n == NULL || stream == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (*lineptr == NULL || *n == 0) {
    *n = 128;
    *lineptr = malloc(*n);
    if (*lineptr == NULL) {
      *n = 0;
      return -1;
    }
  }

  size_t used = 0;
  for (;;) {
    int c = fgetc(stream);
    if (c == EOF) {
      if (used == 0) {
        return -1;
      }
      break;
    }
    if (used + 1 >= *n) {
      size_t next = *n * 2;
      char* grown = realloc(*lineptr, next);
      if (grown == NULL) {
        return -1;
      }
      *lineptr = grown;
      *n = next;
    }
    (*lineptr)[used++] = (char)c;
    if (c == delim) {
      break;
    }
  }
  (*lineptr)[used] = '\0';
  return (ssize_t)used;
}

ssize_t getline(char** lineptr, size_t* n, FILE* stream) {
  return getdelim(lineptr, n, '\n', stream);
}
