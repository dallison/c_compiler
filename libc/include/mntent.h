#ifndef mntent_h
#define mntent_h

#include <stdio.h>

#define MOUNTED "/proc/mounts"

struct mntent {
  char* mnt_fsname;
  char* mnt_dir;
  char* mnt_type;
  char* mnt_opts;
  int mnt_freq;
  int mnt_passno;
};

#ifdef __cplusplus
extern "C" {
#endif

FILE* setmntent(const char* file, const char* mode);
struct mntent* getmntent(FILE* fp);
struct mntent* getmntent_r(FILE* fp, struct mntent* mnt, char* buf, int buflen);
int endmntent(FILE* fp);
char* hasmntopt(const struct mntent* mnt, const char* opt);

#ifdef __cplusplus
}
#endif

#endif
