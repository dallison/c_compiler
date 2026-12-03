#include <dirent.h>
#include <errno.h>
#include <glob.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

enum { GLOB_MAX = 64 };

typedef struct {
  glob_t* g;
  int flags;
  int (*errfunc)(const char*, int);
  int aborted;
  int nspace;
  int nfound;
  char* found[GLOB_MAX];
} GlobAcc;

static int has_meta(const char* s, size_t n, int noescape) {
  size_t i = 0;
  while (i < n) {
    if (s[i] == '*' || s[i] == '?' || s[i] == '[') return 1;
    if (s[i] == '\\' && !noescape && i + 1 < n) {
      i += 2;
      continue;
    }
    i++;
  }
  return 0;
}

static int wild(const char* pat, const char* name, int noescape) {
  for (;;) {
    if (*pat == '\0') return *name == '\0';
    if (*pat == '*') {
      while (*pat == '*') pat++;
      if (*pat == '\0') return 1;
      for (;;) {
        if (wild(pat, name, noescape)) return 1;
        if (*name == '\0') return 0;
        name++;
      }
    }
    if (*name == '\0') return 0;
    if (*pat == '?') {
      pat++;
      name++;
      continue;
    }
    if (*pat == '[') {
      int neg = 0;
      int matched = 0;
      const char* p = pat + 1;
      if (*p == '!' || *p == '^') {
        neg = 1;
        p++;
      }
      if (*p == ']') {
        if (*name == ']') matched = 1;
        p++;
      }
      while (*p != '\0' && *p != ']') {
        if (p[1] == '-' && p[2] != '\0' && p[2] != ']') {
          if (*name >= p[0] && *name <= p[2]) matched = 1;
          p += 3;
        } else {
          if (*name == *p) matched = 1;
          p++;
        }
      }
      if (*p != ']') return 0;
      if (neg) matched = !matched;
      if (!matched) return 0;
      pat = p + 1;
      name++;
      continue;
    }
    if (*pat == '\\' && !noescape && pat[1] != '\0') pat++;
    if (*pat != *name) return 0;
    pat++;
    name++;
  }
}

static int match_comp(const char* pat, const char* name, int noescape) {
  if (name[0] == '.' && pat[0] != '.') return 0;
  return wild(pat, name, noescape);
}

static int join_path(char* out, size_t cap, const char* dir, const char* name) {
  size_t nd = strlen(dir);
  size_t nn = strlen(name);
  if (nd == 0) {
    if (nn + 1 > cap) return -1;
    memcpy(out, name, nn + 1);
    return 0;
  }
  if (nd == 1 && dir[0] == '/') {
    if (nn + 2 > cap) return -1;
    out[0] = '/';
    memcpy(out + 1, name, nn + 1);
    return 0;
  }
  if (nd + nn + 2 > cap) return -1;
  memcpy(out, dir, nd);
  out[nd] = '/';
  memcpy(out + nd + 1, name, nn + 1);
  return 0;
}

static void free_found(GlobAcc* a) {
  int i;
  for (i = 0; i < a->nfound; i++) free(a->found[i]);
  a->nfound = 0;
}

static int add_match(GlobAcc* a, const char* path, int as_dir) {
  size_t n;
  int slash = 0;
  char* s;
  if (a->nfound >= GLOB_MAX) {
    a->nspace = 1;
    return -1;
  }
  n = strlen(path);
  if (as_dir || (a->flags & GLOB_MARK)) {
    int isdir = as_dir;
    if (!isdir) {
      struct stat st;
      if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) isdir = 1;
    }
    if (isdir && (n == 0 || path[n - 1] != '/')) slash = 1;
  }
  s = malloc(n + (size_t)slash + 1);
  if (s == NULL) {
    a->nspace = 1;
    return -1;
  }
  memcpy(s, path, n);
  if (slash) s[n++] = '/';
  s[n] = '\0';
  a->found[a->nfound++] = s;
  return 0;
}

static int glob_walk(GlobAcc* a, const char* dir, const char* pat);

static int glob_walk(GlobAcc* a, const char* dir, const char* pat) {
  const char* slash;
  char comp[256];
  size_t clen;
  int last;
  const char* rest;
  int noescape;
  char next[512];
  if (a->aborted || a->nspace) return 0;
  while (*pat == '/') pat++;
  if (*pat == '\0') {
    struct stat st;
    const char* look = dir[0] != '\0' ? dir : ".";
    if (stat(look, &st) == 0 && S_ISDIR(st.st_mode)) add_match(a, look, 1);
    return 0;
  }
  slash = pat;
  while (*slash != '\0' && *slash != '/') slash++;
  clen = (size_t)(slash - pat);
  last = *slash == '\0';
  if (clen == 0 || clen >= sizeof comp) {
    a->nspace = 1;
    return 0;
  }
  memcpy(comp, pat, clen);
  comp[clen] = '\0';
  rest = last ? slash : slash + 1;
  noescape = (a->flags & GLOB_NOESCAPE) != 0;
  if (!has_meta(comp, clen, noescape)) {
    if (join_path(next, sizeof next, dir, comp) != 0) {
      a->nspace = 1;
      return 0;
    }
    if (!last) return glob_walk(a, next, rest);
    {
      struct stat st;
      if (stat(next, &st) == 0) add_match(a, next, 0);
    }
    return 0;
  }
  {
    const char* open_dir = dir[0] != '\0' ? dir : ".";
    DIR* d = opendir(open_dir);
    if (d == NULL) {
      int err = errno;
      if (a->errfunc != NULL) {
        if (a->errfunc(open_dir, err) != 0) a->aborted = 1;
      } else if (a->flags & GLOB_ERR) {
        a->aborted = 1;
      }
      return 0;
    }
    for (;;) {
      struct dirent* ent = readdir(d);
      if (ent == NULL) break;
      if (!match_comp(comp, ent->d_name, noescape)) continue;
      if (join_path(next, sizeof next, dir, ent->d_name) != 0) {
        a->nspace = 1;
        break;
      }
      if (!last) {
        struct stat st;
        if (stat(next, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        glob_walk(a, next, rest);
      } else {
        add_match(a, next, 0);
      }
      if (a->aborted || a->nspace) break;
    }
    closedir(d);
  }
  return 0;
}

static int glob_cmp(const void* a, const void* b) {
  const char* sa = *(const char**)a;
  const char* sb = *(const char**)b;
  return strcmp(sa, sb);
}

int glob(const char* pattern, int flags, int (*errfunc)(const char*, int), glob_t* pglob) {
  GlobAcc acc;
  size_t offs = 0;
  size_t oldc = 0;
  char** oldv = NULL;
  size_t total;
  char** vec;
  size_t i;
  if (pattern == NULL || pglob == NULL) return GLOB_ABORTED;
  memset(&acc, 0, sizeof acc);
  acc.flags = flags;
  acc.errfunc = errfunc;
  if (pattern[0] != '\0') {
    if (pattern[0] == '/' && pattern[1] == '\0') add_match(&acc, "/", 1);
    else if (pattern[0] == '/') glob_walk(&acc, "/", pattern + 1);
    else glob_walk(&acc, "", pattern);
  }
  if (acc.aborted) {
    free_found(&acc);
    return GLOB_ABORTED;
  }
  if (acc.nspace) {
    free_found(&acc);
    return GLOB_NOSPACE;
  }
  if (acc.nfound == 0) {
    if ((flags & GLOB_NOCHECK) == 0) {
      if ((flags & GLOB_APPEND) == 0) {
        pglob->gl_pathc = 0;
        pglob->gl_pathv = NULL;
        pglob->gl_offs = 0;
      }
      return GLOB_NOMATCH;
    }
    if (add_match(&acc, pattern, 0) != 0) {
      free_found(&acc);
      return GLOB_NOSPACE;
    }
  }
  if ((flags & GLOB_NOSORT) == 0 && acc.nfound > 1) {
    qsort(acc.found, (size_t)acc.nfound, sizeof(char*), glob_cmp);
  }
  if ((flags & GLOB_APPEND) && pglob->gl_pathv != NULL) {
    oldc = pglob->gl_pathc;
    oldv = pglob->gl_pathv;
    offs = pglob->gl_offs;
  } else if (flags & GLOB_DOOFFS) {
    offs = pglob->gl_offs;
  }
  if (offs > 256) {
    free_found(&acc);
    return GLOB_NOSPACE;
  }
  total = offs + oldc + (size_t)acc.nfound;
  vec = calloc(total + 1, sizeof(char*));
  if (vec == NULL) {
    free_found(&acc);
    return GLOB_NOSPACE;
  }
  for (i = 0; i < oldc; i++) vec[offs + i] = oldv[offs + i];
  for (i = 0; i < (size_t)acc.nfound; i++) vec[offs + oldc + i] = acc.found[i];
  vec[total] = NULL;
  if (oldv != NULL) free(oldv);
  pglob->gl_pathv = vec;
  pglob->gl_pathc = oldc + (size_t)acc.nfound;
  pglob->gl_offs = offs;
  return 0;
}

void globfree(glob_t* pglob) {
  size_t i;
  if (pglob == NULL || pglob->gl_pathv == NULL) return;
  for (i = 0; i < pglob->gl_pathc; i++) free(pglob->gl_pathv[pglob->gl_offs + i]);
  free(pglob->gl_pathv);
  pglob->gl_pathv = NULL;
  pglob->gl_pathc = 0;
}
