//
//  time.h
//  c_compiler
//
//  Created by David Allison on 5/11/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef time_h
#define time_h

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L
#define __STDC_VERSION_TIME_H__ 202311L
#endif

#if defined(__DAVECC_NATIVE_DARWIN__)
// libSystem's clock ids differ (CLOCK_MONOTONIC is 6), and SDK headers such
// as <sys/stat.h> already define struct timespec.
#include_next <time.h>
#define tm_gmtoff tm_gmtoff
#define tm_zone tm_zone
#define TM_ZONE tm_zone
#else

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __SIZE_T
#if defined(__LP64__)
typedef unsigned long size_t;
#else
typedef unsigned int size_t;
#endif
#define __SIZE_T
#endif

#ifndef __SSIZE_T
#if defined(__LP64__)
typedef long ssize_t;
#else
typedef int ssize_t;
#endif
#define __SSIZE_T
#endif

#ifndef __OFF_T
#define __OFF_T
typedef unsigned long off_t;
#endif

typedef long time_t;
typedef long clock_t;
typedef int clockid_t;

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3
#if defined(__DAVECC_DAVEOS__)
#define CLOCK_MONOTONIC_RAW 4
#define CLOCK_REALTIME_COARSE 5
#define CLOCK_MONOTONIC_COARSE 6
#define CLOCK_BOOTTIME 7
#endif

struct timespec {
   time_t tv_sec;
   long tv_nsec;
};

#define TIME_UTC 1

extern int timespec_get(struct timespec *ts, int base);
extern int timespec_getres(struct timespec *ts, int base);
extern int clock_gettime(clockid_t clock_id, struct timespec *tp);
extern int clock_settime(clockid_t clock_id, const struct timespec *tp);
extern int clock_getres(clockid_t clock_id, struct timespec *res);
extern int nanosleep(const struct timespec *requested, struct timespec *remaining);
#ifndef TIMER_ABSTIME
#define TIMER_ABSTIME 1
#endif
extern int clock_nanosleep(clockid_t clock_id, int flags,
                           const struct timespec* requested,
                           struct timespec* remaining);
#if defined(__DAVECC_DAVEOS__)
typedef int timer_t;
#ifndef __DAVECC_ITIMERSPEC__
#define __DAVECC_ITIMERSPEC__ 1
struct itimerspec {
  struct timespec it_interval;
  struct timespec it_value;
};
#endif
struct sigevent;
int timer_create(clockid_t clockid, struct sigevent* sevp, timer_t* timerid);
int timer_settime(timer_t timerid, int flags, const struct itimerspec* neu,
                  struct itimerspec* old);
int timer_gettime(timer_t timerid, struct itimerspec* curr);
int timer_delete(timer_t timerid);
int timer_getoverrun(timer_t timerid);
#endif
extern time_t   time(time_t *);

struct tm {
   int     tm_sec;         /* seconds */
   int     tm_min;         /* minutes */
   int     tm_hour;        /* hours */
   int     tm_mday;        /* day of the month */
   int     tm_mon;         /* month */
   int     tm_year;        /* year */
   int     tm_wday;        /* day of the week */
   int     tm_yday;        /* day in the year */
   int     tm_isdst;       /* daylight saving time */

   long int tm_gmtoff;     /* Seconds east of UTC.  */
   const char *tm_zone;    /* Timezone abbreviation.  */

};

/* glibc-style feature tests.  The macros expand to the field names, so
 * `tm.tm_gmtoff` still names the member, and `#if defined(tm_gmtoff)` is
 * true on targets that have the extension. */
#define tm_gmtoff tm_gmtoff
#define tm_zone tm_zone

/* defining TM_ZONE indicates that we have a "timezone abbreviation" field in
 * struct tm, the value should be the field name
 */
#define   TM_ZONE   tm_zone

extern char* asctime(const struct tm* a);
extern char* asctime_r(const struct tm* a, char* buf);

/* Return the difference between TIME1 and TIME0.  */
extern double difftime (time_t __time1, time_t __time0);
extern time_t mktime (struct tm *a);
extern time_t timegm(struct tm *a);

extern struct tm*  localtime(const time_t *t);
extern struct tm*  localtime_r(const time_t *timep, struct tm *result);

extern struct tm*  gmtime(const time_t *timep);
extern struct tm*  gmtime_r(const time_t *timep, struct tm *result);

extern char*       strptime(const char *buf, const char *fmt, struct tm *tm);
extern size_t      strftime(char *s, size_t max, const char *format, const struct tm *tm);

extern char *ctime(const time_t *timep);
extern char *ctime_r(const time_t *timep, char *buf);

extern void  tzset(void);

/* global includes */
extern char*     tzname[];
extern long      timezone;
extern int       daylight;

#define CLOCKS_PER_SEC     1000000

extern clock_t   clock(void);

#ifdef __cplusplus
}
#endif

#endif  // __DAVECC_NATIVE_DARWIN__

#endif /* time_h */
