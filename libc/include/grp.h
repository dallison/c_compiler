#ifndef davecc_grp_h
#define davecc_grp_h

#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

struct group {
  char* gr_name;
  char* gr_passwd;
  gid_t gr_gid;
  char** gr_mem;
};

struct group* getgrnam(const char* name);
struct group* getgrgid(gid_t gid);
int getgrnam_r(const char* name, struct group* grp, char* buf, size_t buflen,
               struct group** result);
int getgrgid_r(gid_t gid, struct group* grp, char* buf, size_t buflen,
               struct group** result);
struct group* getgrent(void);
void setgrent(void);
void endgrent(void);
// Darwin's getgrouplist takes int, not gid_t.  The groups pointer is int*
// even though gid_t is unsigned (a long-standing BSD signature).
#if defined(__APPLE__)
int getgrouplist(const char* user, int group, int* groups, int* ngroups);
#else
int getgrouplist(const char* user, gid_t group, gid_t* groups, int* ngroups);
#endif
int initgroups(const char* user, gid_t group);

#ifdef __cplusplus
}
#endif

#endif
