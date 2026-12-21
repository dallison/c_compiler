#ifndef sys_times_h
#define sys_times_h

#include <time.h>

struct tms {
  clock_t tms_utime;
  clock_t tms_stime;
  clock_t tms_cutime;
  clock_t tms_cstime;
};

#ifdef __cplusplus
extern "C" {
#endif

clock_t times(struct tms* buf);

#ifdef __cplusplus
}
#endif

#endif /* sys_times_h */
