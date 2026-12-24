#ifndef sys_time_h
#define sys_time_h

#include <time.h>

#ifndef _DAVECC_SUSECONDS_T_DEFINED
#define _DAVECC_SUSECONDS_T_DEFINED
typedef long suseconds_t;
#endif

struct timeval {
  time_t tv_sec;
  suseconds_t tv_usec;
};

#define timerisset(tvp) ((tvp)->tv_sec || (tvp)->tv_usec)
#define timerclear(tvp) ((tvp)->tv_sec = (tvp)->tv_usec = 0)
#define timercmp(a, b, CMP)                          \
  (((a)->tv_sec == (b)->tv_sec)                      \
       ? ((a)->tv_usec CMP(b)->tv_usec)              \
       : ((a)->tv_sec CMP(b)->tv_sec))
#define timeradd(a, b, result)                       \
  do {                                               \
    (result)->tv_sec = (a)->tv_sec + (b)->tv_sec;    \
    (result)->tv_usec = (a)->tv_usec + (b)->tv_usec; \
    if ((result)->tv_usec >= 1000000) {              \
      ++(result)->tv_sec;                            \
      (result)->tv_usec -= 1000000;                  \
    }                                                \
  } while (0)
#define timersub(a, b, result)                       \
  do {                                               \
    (result)->tv_sec = (a)->tv_sec - (b)->tv_sec;    \
    (result)->tv_usec = (a)->tv_usec - (b)->tv_usec; \
    if ((result)->tv_usec < 0) {                     \
      --(result)->tv_sec;                            \
      (result)->tv_usec += 1000000;                  \
    }                                                \
  } while (0)

/* Obsolete: the second argument of gettimeofday().  Time zones come from
   the TZ database. */
struct timezone {
  int tz_minuteswest;
  int tz_dsttime;
};

#ifdef __cplusplus
extern "C" {
#endif

int gettimeofday(struct timeval* tv, void* tz);
int settimeofday(const struct timeval* tv, const void* tz);
int utimes(const char* path, const struct timeval times[2]);

#if defined(__DAVECC_DAVEOS__)
#define ITIMER_REAL 0
#define ITIMER_VIRTUAL 1
#define ITIMER_PROF 2
struct itimerval {
  struct timeval it_interval;
  struct timeval it_value;
};
int getitimer(int which, struct itimerval* value);
int setitimer(int which, const struct itimerval* neu, struct itimerval* old);
#endif

#ifdef __cplusplus
}
#endif

#include <sys/select.h>

#endif
