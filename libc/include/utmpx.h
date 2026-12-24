#ifndef utmpx_h
#define utmpx_h

#include <sys/time.h>
#include <sys/types.h>

#define EMPTY 0
#define RUN_LVL 1
#define BOOT_TIME 2
#define NEW_TIME 3
#define OLD_TIME 4
#define INIT_PROCESS 5
#define LOGIN_PROCESS 6
#define USER_PROCESS 7
#define DEAD_PROCESS 8

#define UT_LINESIZE 32
#define UT_NAMESIZE 32
#define UT_HOSTSIZE 256

struct utmpx {
  short ut_type;
  pid_t ut_pid;
  char ut_line[UT_LINESIZE];
  char ut_id[4];
  char ut_user[UT_NAMESIZE];
  char ut_host[UT_HOSTSIZE];
  struct {
    short e_termination;
    short e_exit;
  } ut_exit;
  long ut_session;
  struct timeval ut_tv;
  unsigned int ut_addr_v6[4];
  char __unused[20];
};

#ifdef __cplusplus
extern "C" {
#endif

void setutxent(void);
void endutxent(void);
struct utmpx* getutxent(void);
int utmpxname(const char* file);
struct utmpx* pututxline(const struct utmpx* ut);
void updwtmpx(const char* file, const struct utmpx* ut);

#ifdef __cplusplus
}
#endif

#endif
