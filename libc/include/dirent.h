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

/* Linux dirent64 layout: 64-bit ino/off so d_name is at offset 19 on every
 * target, including 32-bit ones where unsigned long is 4 bytes. */
struct dirent {
  unsigned long long d_ino;
  long long d_off;
  unsigned short d_reclen;
  unsigned char d_type;
  char d_name[256];
};

struct dirent64 {
  unsigned long long d_ino;
  long long d_off;
  unsigned short d_reclen;
  unsigned char d_type;
  char d_name[256];
};

typedef char daveos_dirent_name_at_19
    [((unsigned long)&((struct dirent*)0)->d_name) == 19 ? 1 : -1];
typedef char daveos_dirent64_name_at_19
    [((unsigned long)&((struct dirent64*)0)->d_name) == 19 ? 1 : -1];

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
