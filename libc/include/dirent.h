#ifndef davecc_dirent_h
#define davecc_dirent_h

#if defined(__DAVECC_NATIVE_DARWIN__)
// libSystem's readdir fills the SDK's struct dirent.  The guest layout below
// puts d_name at a different offset, so native code would skip every entry.
#include_next <dirent.h>
#else

#ifndef NAME_MAX
#define NAME_MAX 255
#endif

struct dirent {
  unsigned long d_ino;
  unsigned char d_type;
  char d_name[NAME_MAX + 1];
};

struct dirent64 {
  unsigned long d_ino;
  unsigned char d_type;
  char d_name[NAME_MAX + 1];
};

#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12

typedef struct DaveccDir DIR;

#ifdef __cplusplus
extern "C" {
#endif

DIR* opendir(const char* name);
DIR* fdopendir(int fd);
struct dirent* readdir(DIR* directory);
struct dirent64* readdir64(DIR* directory);
int closedir(DIR* directory);
int dirfd(DIR* directory);
void rewinddir(DIR* directory);
void seekdir(DIR* directory, long loc);
long telldir(DIR* directory);
int scandir(const char* dir, struct dirent*** namelist,
            int (*filter)(const struct dirent*),
            int (*compar)(const struct dirent**, const struct dirent**));
int alphasort(const struct dirent** a, const struct dirent** b);
int versionsort(const struct dirent** a, const struct dirent** b);
int scandir64(const char* dir, struct dirent64*** namelist,
              int (*filter)(const struct dirent64*),
              int (*compar)(const struct dirent64**, const struct dirent64**));
int alphasort64(const struct dirent64** a, const struct dirent64** b);
int versionsort64(const struct dirent64** a, const struct dirent64** b);

#ifdef __cplusplus
}
#endif

#endif /* !__DAVECC_NATIVE_DARWIN__ */

#endif
