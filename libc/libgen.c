#include <libgen.h>
#include <stddef.h>
#include <string.h>

/* POSIX basename/dirname: may modify path. Null or empty yields ".". */

char* basename(char* path) {
  static char dot[] = ".";
  size_t len;
  char* slash;

  if (path == NULL || path[0] == '\0') {
    return dot;
  }
  len = strlen(path);
  while (len > 1 && path[len - 1] == '/') {
    path[--len] = '\0';
  }
  slash = strrchr(path, '/');
  if (slash == NULL) {
    return path;
  }
  if (slash[1] == '\0') {
    return slash;
  }
  return slash + 1;
}

char* dirname(char* path) {
  static char dot[] = ".";
  size_t len;
  char* slash;

  if (path == NULL || path[0] == '\0') {
    return dot;
  }
  len = strlen(path);
  while (len > 1 && path[len - 1] == '/') {
    path[--len] = '\0';
  }
  slash = strrchr(path, '/');
  if (slash == NULL) {
    path[0] = '.';
    path[1] = '\0';
    return path;
  }
  while (slash > path && slash[-1] == '/') {
    slash--;
  }
  if (slash == path) {
    path[1] = '\0';
    return path;
  }
  *slash = '\0';
  return path;
}
