#include <mntent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FILE* setmntent(const char* file, const char* mode) {
  return fopen(file, mode);
}

int endmntent(FILE* fp) {
  if (fp != NULL) {
    fclose(fp);
  }
  return 1;
}

struct mntent* getmntent_r(FILE* fp, struct mntent* mnt, char* buf, int buflen) {
  if (fp == NULL || mnt == NULL || buf == NULL || buflen <= 0) {
    return NULL;
  }
  while (fgets(buf, buflen, fp) != NULL) {
    if (buf[0] == '#' || buf[0] == '\n') {
      continue;
    }
    char* save = buf;
    char* fsname = strtok_r(save, " \t\n", &save);
    char* dir = strtok_r(NULL, " \t\n", &save);
    char* type = strtok_r(NULL, " \t\n", &save);
    char* opts = strtok_r(NULL, " \t\n", &save);
    char* freq = strtok_r(NULL, " \t\n", &save);
    char* passno = strtok_r(NULL, " \t\n", &save);
    if (fsname == NULL || dir == NULL || type == NULL || opts == NULL) {
      continue;
    }
    mnt->mnt_fsname = fsname;
    mnt->mnt_dir = dir;
    mnt->mnt_type = type;
    mnt->mnt_opts = opts;
    mnt->mnt_freq = freq != NULL ? atoi(freq) : 0;
    mnt->mnt_passno = passno != NULL ? atoi(passno) : 0;
    return mnt;
  }
  return NULL;
}

char* hasmntopt(const struct mntent* mnt, const char* opt) {
  if (mnt == NULL || mnt->mnt_opts == NULL || opt == NULL) {
    return NULL;
  }
  size_t n = strlen(opt);
  const char* p = mnt->mnt_opts;
  while (*p != '\0') {
    if (strncmp(p, opt, n) == 0 &&
        (p[n] == '\0' || p[n] == ',')) {
      return (char*)p;
    }
    while (*p != '\0' && *p != ',') {
      p++;
    }
    if (*p == ',') {
      p++;
    }
  }
  return NULL;
}

struct mntent* getmntent(FILE* fp) {
  static struct mntent mnt;
  static char buf[512];
  return getmntent_r(fp, &mnt, buf, (int)sizeof(buf));
}
