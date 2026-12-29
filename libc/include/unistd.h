//
//  unistd.h
//  c_compiler
//
//  Created by David Allison on 5/8/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef unistd_h
#define unistd_h

/* POSIX.1-2008. DaveOS sysconf(_SC_VERSION) returns the same value. */
#if !defined(__DAVECC_NATIVE_DARWIN__) && !defined(_POSIX_VERSION)
#define _POSIX_VERSION 200809L
#endif
#if !defined(__DAVECC_NATIVE_DARWIN__) && !defined(_POSIX_THREADS)
#define _POSIX_THREADS 200809L
#endif
#if !defined(__DAVECC_NATIVE_DARWIN__) && !defined(_POSIX_THREAD_SAFE_FUNCTIONS)
#define _POSIX_THREAD_SAFE_FUNCTIONS 200809L
#endif
#if !defined(__DAVECC_NATIVE_DARWIN__) && !defined(_POSIX_SEMAPHORES)
#define _POSIX_SEMAPHORES 200809L
#endif

#define STDIN_FILENO    0       /* Standard input.  */
#define STDOUT_FILENO   1       /* Standard output.  */
#define STDERR_FILENO   2       /* Standard error output.  */

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

#ifndef __pid_t
#define __pid_t
typedef int pid_t;
#endif

#ifndef __uid_t
#define __uid_t
#if defined(__DAVECC_NATIVE_DARWIN__)
typedef unsigned int uid_t;
#else
typedef int uid_t;
#endif
#endif

#ifndef __gid_t
#define __gid_t
#if defined(__DAVECC_NATIVE_DARWIN__)
typedef unsigned int gid_t;
#else
typedef int gid_t;
#endif
#endif

#ifndef __OFF_T
#define __OFF_T
#if defined(__DAVECC_NATIVE_DARWIN__)
typedef long long off_t;
#else
typedef long off_t;
#endif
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

#ifndef _USECONDS_T
#define _USECONDS_T
typedef unsigned int useconds_t;
#endif


#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif

#if defined(__DAVECC_NATIVE_DARWIN__)
/* sysconf is libSystem's, which numbers its names unlike glibc. */
#define _SC_ARG_MAX                       1
#define _SC_CHILD_MAX                     2
#define _SC_CLK_TCK                       3
#define _SC_NGROUPS_MAX                   4
#define _SC_OPEN_MAX                      5
#define _SC_JOB_CONTROL                   6
#define _SC_SAVED_IDS                     7
#define _SC_VERSION                       8
#define _SC_BC_BASE_MAX                   9
#define _SC_BC_DIM_MAX                    10
#define _SC_BC_SCALE_MAX                  11
#define _SC_BC_STRING_MAX                 12
#define _SC_COLL_WEIGHTS_MAX              13
#define _SC_EXPR_NEST_MAX                 14
#define _SC_LINE_MAX                      15
#define _SC_RE_DUP_MAX                    16
#define _SC_2_VERSION                     17
#define _SC_2_C_BIND                      18
#define _SC_2_C_DEV                       19
#define _SC_2_CHAR_TERM                   20
#define _SC_2_FORT_DEV                    21
#define _SC_2_FORT_RUN                    22
#define _SC_2_LOCALEDEF                   23
#define _SC_2_SW_DEV                      24
#define _SC_2_UPE                         25
#define _SC_STREAM_MAX                    26
#define _SC_TZNAME_MAX                    27
#define _SC_ASYNCHRONOUS_IO               28
#define _SC_PAGESIZE                      29
#define _SC_MEMLOCK                       30
#define _SC_MEMLOCK_RANGE                 31
#define _SC_MEMORY_PROTECTION             32
#define _SC_MESSAGE_PASSING               33
#define _SC_PRIORITIZED_IO                34
#define _SC_PRIORITY_SCHEDULING           35
#define _SC_REALTIME_SIGNALS              36
#define _SC_SEMAPHORES                    37
#define _SC_FSYNC                         38
#define _SC_SHARED_MEMORY_OBJECTS         39
#define _SC_SYNCHRONIZED_IO               40
#define _SC_TIMERS                        41
#define _SC_AIO_LISTIO_MAX                42
#define _SC_AIO_MAX                       43
#define _SC_AIO_PRIO_DELTA_MAX            44
#define _SC_DELAYTIMER_MAX                45
#define _SC_MQ_OPEN_MAX                   46
#define _SC_MAPPED_FILES                  47
#define _SC_RTSIG_MAX                     48
#define _SC_SEM_NSEMS_MAX                 49
#define _SC_SEM_VALUE_MAX                 50
#define _SC_SIGQUEUE_MAX                  51
#define _SC_TIMER_MAX                     52
#define _SC_IOV_MAX                       56
#define _SC_NPROCESSORS_CONF              57
#define _SC_NPROCESSORS_ONLN              58
#define _SC_2_PBS                         59
#define _SC_2_PBS_ACCOUNTING              60
#define _SC_2_PBS_CHECKPOINT              61
#define _SC_2_PBS_LOCATE                  62
#define _SC_2_PBS_MESSAGE                 63
#define _SC_2_PBS_TRACK                   64
#define _SC_ADVISORY_INFO                 65
#define _SC_BARRIERS                      66
#define _SC_CLOCK_SELECTION               67
#define _SC_CPUTIME                       68
#define _SC_FILE_LOCKING                  69
#define _SC_GETGR_R_SIZE_MAX              70
#define _SC_GETPW_R_SIZE_MAX              71
#define _SC_HOST_NAME_MAX                 72
#define _SC_LOGIN_NAME_MAX                73
#define _SC_MONOTONIC_CLOCK               74
#define _SC_MQ_PRIO_MAX                   75
#define _SC_READER_WRITER_LOCKS           76
#define _SC_REGEXP                        77
#define _SC_SHELL                         78
#define _SC_SPAWN                         79
#define _SC_SPIN_LOCKS                    80
#define _SC_SPORADIC_SERVER               81
#define _SC_THREAD_ATTR_STACKADDR         82
#define _SC_THREAD_ATTR_STACKSIZE         83
#define _SC_THREAD_CPUTIME                84
#define _SC_THREAD_DESTRUCTOR_ITERATIONS  85
#define _SC_THREAD_KEYS_MAX               86
#define _SC_THREAD_PRIO_INHERIT           87
#define _SC_THREAD_PRIO_PROTECT           88
#define _SC_THREAD_PRIORITY_SCHEDULING    89
#define _SC_THREAD_PROCESS_SHARED         90
#define _SC_THREAD_SAFE_FUNCTIONS         91
#define _SC_THREAD_SPORADIC_SERVER        92
#define _SC_THREAD_STACK_MIN              93
#define _SC_THREAD_THREADS_MAX            94
#define _SC_TIMEOUTS                      95
#define _SC_THREADS                       96
#define _SC_TRACE                         97
#define _SC_TRACE_EVENT_FILTER            98
#define _SC_TRACE_INHERIT                 99
#define _SC_TRACE_LOG                     100
#define _SC_TTY_NAME_MAX                  101
#define _SC_TYPED_MEMORY_OBJECTS          102
#define _SC_V6_ILP32_OFF32                103
#define _SC_V6_ILP32_OFFBIG               104
#define _SC_V6_LP64_OFF64                 105
#define _SC_V6_LPBIG_OFFBIG               106
#define _SC_ATEXIT_MAX                    107
#define _SC_XOPEN_CRYPT                   108
#define _SC_XOPEN_ENH_I18N                109
#define _SC_XOPEN_LEGACY                  110
#define _SC_XOPEN_REALTIME                111
#define _SC_XOPEN_REALTIME_THREADS        112
#define _SC_XOPEN_SHM                     113
#define _SC_XOPEN_STREAMS                 114
#define _SC_XOPEN_UNIX                    115
#define _SC_XOPEN_VERSION                 116
#define _SC_IPV6                          118
#define _SC_RAW_SOCKETS                   119
#define _SC_SYMLOOP_MAX                   120
#define _SC_XOPEN_XCU_VERSION             121
#define _SC_XBS5_ILP32_OFF32              122
#define _SC_XBS5_ILP32_OFFBIG             123
#define _SC_XBS5_LP64_OFF64               124
#define _SC_XBS5_LPBIG_OFFBIG             125
#define _SC_SS_REPL_MAX                   126
#define _SC_TRACE_EVENT_NAME_MAX          127
#define _SC_TRACE_NAME_MAX                128
#define _SC_TRACE_SYS_MAX                 129
#define _SC_TRACE_USER_EVENT_MAX          130
#define _SC_PASS_MAX                      131
#define _SC_PHYS_PAGES                    200
#define _SC_PAGE_SIZE                     _SC_PAGESIZE
#elif !defined(__SC_NAMES)
enum __SC_NAMES
  {
    _SC_ARG_MAX,
#define  _SC_ARG_MAX      _SC_ARG_MAX
    _SC_CHILD_MAX,
#define  _SC_CHILD_MAX      _SC_CHILD_MAX
    _SC_CLK_TCK,
#define  _SC_CLK_TCK      _SC_CLK_TCK
    _SC_NGROUPS_MAX,
#define  _SC_NGROUPS_MAX      _SC_NGROUPS_MAX
    _SC_OPEN_MAX,
#define  _SC_OPEN_MAX      _SC_OPEN_MAX
    _SC_STREAM_MAX,
#define  _SC_STREAM_MAX      _SC_STREAM_MAX
    _SC_TZNAME_MAX,
#define  _SC_TZNAME_MAX      _SC_TZNAME_MAX
    _SC_JOB_CONTROL,
#define  _SC_JOB_CONTROL      _SC_JOB_CONTROL
    _SC_SAVED_IDS,
#define  _SC_SAVED_IDS      _SC_SAVED_IDS
    _SC_REALTIME_SIGNALS,
#define  _SC_REALTIME_SIGNALS    _SC_REALTIME_SIGNALS
    _SC_PRIORITY_SCHEDULING,
#define  _SC_PRIORITY_SCHEDULING    _SC_PRIORITY_SCHEDULING
    _SC_TIMERS,
#define  _SC_TIMERS      _SC_TIMERS
    _SC_ASYNCHRONOUS_IO,
#define  _SC_ASYNCHRONOUS_IO    _SC_ASYNCHRONOUS_IO
    _SC_PRIORITIZED_IO,
#define  _SC_PRIORITIZED_IO    _SC_PRIORITIZED_IO
    _SC_SYNCHRONIZED_IO,
#define  _SC_SYNCHRONIZED_IO    _SC_SYNCHRONIZED_IO
    _SC_FSYNC,
#define  _SC_FSYNC      _SC_FSYNC
    _SC_MAPPED_FILES,
#define  _SC_MAPPED_FILES    _SC_MAPPED_FILES
    _SC_MEMLOCK,
#define  _SC_MEMLOCK      _SC_MEMLOCK
    _SC_MEMLOCK_RANGE,
#define  _SC_MEMLOCK_RANGE    _SC_MEMLOCK_RANGE
    _SC_MEMORY_PROTECTION,
#define  _SC_MEMORY_PROTECTION    _SC_MEMORY_PROTECTION
    _SC_MESSAGE_PASSING,
#define  _SC_MESSAGE_PASSING    _SC_MESSAGE_PASSING
    _SC_SEMAPHORES,
#define  _SC_SEMAPHORES      _SC_SEMAPHORES
    _SC_SHARED_MEMORY_OBJECTS,
#define  _SC_SHARED_MEMORY_OBJECTS  _SC_SHARED_MEMORY_OBJECTS
    _SC_AIO_LISTIO_MAX,
#define  _SC_AIO_LISTIO_MAX    _SC_AIO_LISTIO_MAX
    _SC_AIO_MAX,
#define  _SC_AIO_MAX      _SC_AIO_MAX
    _SC_AIO_PRIO_DELTA_MAX,
#define  _SC_AIO_PRIO_DELTA_MAX    _SC_AIO_PRIO_DELTA_MAX
    _SC_DELAYTIMER_MAX,
#define  _SC_DELAYTIMER_MAX    _SC_DELAYTIMER_MAX
    _SC_MQ_OPEN_MAX,
#define  _SC_MQ_OPEN_MAX      _SC_MQ_OPEN_MAX
    _SC_MQ_PRIO_MAX,
#define  _SC_MQ_PRIO_MAX      _SC_MQ_PRIO_MAX
    _SC_VERSION,
#define  _SC_VERSION      _SC_VERSION
    _SC_PAGESIZE,
#define  _SC_PAGESIZE      _SC_PAGESIZE
#define  _SC_PAGE_SIZE      _SC_PAGESIZE
    _SC_RTSIG_MAX,
#define  _SC_RTSIG_MAX      _SC_RTSIG_MAX
    _SC_SEM_NSEMS_MAX,
#define  _SC_SEM_NSEMS_MAX    _SC_SEM_NSEMS_MAX
    _SC_SEM_VALUE_MAX,
#define  _SC_SEM_VALUE_MAX    _SC_SEM_VALUE_MAX
    _SC_SIGQUEUE_MAX,
#define  _SC_SIGQUEUE_MAX    _SC_SIGQUEUE_MAX
    _SC_TIMER_MAX,
#define  _SC_TIMER_MAX      _SC_TIMER_MAX

    /* Values for the argument to `sysconf'
       corresponding to _POSIX2_* symbols.  */
    _SC_BC_BASE_MAX,
#define  _SC_BC_BASE_MAX      _SC_BC_BASE_MAX
    _SC_BC_DIM_MAX,
#define  _SC_BC_DIM_MAX      _SC_BC_DIM_MAX
    _SC_BC_SCALE_MAX,
#define  _SC_BC_SCALE_MAX    _SC_BC_SCALE_MAX
    _SC_BC_STRING_MAX,
#define  _SC_BC_STRING_MAX    _SC_BC_STRING_MAX
    _SC_COLL_WEIGHTS_MAX,
#define  _SC_COLL_WEIGHTS_MAX    _SC_COLL_WEIGHTS_MAX
    _SC_EQUIV_CLASS_MAX,
#define  _SC_EQUIV_CLASS_MAX    _SC_EQUIV_CLASS_MAX
    _SC_EXPR_NEST_MAX,
#define  _SC_EXPR_NEST_MAX    _SC_EXPR_NEST_MAX
    _SC_LINE_MAX,
#define  _SC_LINE_MAX      _SC_LINE_MAX
    _SC_RE_DUP_MAX,
#define  _SC_RE_DUP_MAX      _SC_RE_DUP_MAX
    _SC_CHARCLASS_NAME_MAX,
#define  _SC_CHARCLASS_NAME_MAX    _SC_CHARCLASS_NAME_MAX

    _SC_2_VERSION,
#define  _SC_2_VERSION      _SC_2_VERSION
    _SC_2_C_BIND,
#define  _SC_2_C_BIND      _SC_2_C_BIND
    _SC_2_C_DEV,
#define  _SC_2_C_DEV      _SC_2_C_DEV
    _SC_2_FORT_DEV,
#define  _SC_2_FORT_DEV      _SC_2_FORT_DEV
    _SC_2_FORT_RUN,
#define  _SC_2_FORT_RUN      _SC_2_FORT_RUN
    _SC_2_SW_DEV,
#define  _SC_2_SW_DEV      _SC_2_SW_DEV
    _SC_2_LOCALEDEF,
#define  _SC_2_LOCALEDEF      _SC_2_LOCALEDEF

    _SC_PII,
#define  _SC_PII        _SC_PII
    _SC_PII_XTI,
#define  _SC_PII_XTI      _SC_PII_XTI
    _SC_PII_SOCKET,
#define  _SC_PII_SOCKET      _SC_PII_SOCKET
    _SC_PII_INTERNET,
#define  _SC_PII_INTERNET    _SC_PII_INTERNET
    _SC_PII_OSI,
#define  _SC_PII_OSI      _SC_PII_OSI
    _SC_POLL,
#define  _SC_POLL      _SC_POLL
    _SC_SELECT,
#define  _SC_SELECT      _SC_SELECT
    _SC_UIO_MAXIOV,
#define  _SC_UIO_MAXIOV      _SC_UIO_MAXIOV
    _SC_IOV_MAX = _SC_UIO_MAXIOV,
#define _SC_IOV_MAX      _SC_IOV_MAX
    _SC_PII_INTERNET_STREAM,
#define  _SC_PII_INTERNET_STREAM    _SC_PII_INTERNET_STREAM
    _SC_PII_INTERNET_DGRAM,
#define  _SC_PII_INTERNET_DGRAM    _SC_PII_INTERNET_DGRAM
    _SC_PII_OSI_COTS,
#define  _SC_PII_OSI_COTS    _SC_PII_OSI_COTS
    _SC_PII_OSI_CLTS,
#define  _SC_PII_OSI_CLTS    _SC_PII_OSI_CLTS
    _SC_PII_OSI_M,
#define  _SC_PII_OSI_M      _SC_PII_OSI_M
    _SC_T_IOV_MAX,
#define  _SC_T_IOV_MAX      _SC_T_IOV_MAX

    /* Values according to POSIX 1003.1c (POSIX threads).  */
    _SC_THREADS,
#define  _SC_THREADS      _SC_THREADS
    _SC_THREAD_SAFE_FUNCTIONS,
#define _SC_THREAD_SAFE_FUNCTIONS  _SC_THREAD_SAFE_FUNCTIONS
    _SC_GETGR_R_SIZE_MAX,
#define  _SC_GETGR_R_SIZE_MAX    _SC_GETGR_R_SIZE_MAX
    _SC_GETPW_R_SIZE_MAX,
#define  _SC_GETPW_R_SIZE_MAX    _SC_GETPW_R_SIZE_MAX
    _SC_LOGIN_NAME_MAX,
#define  _SC_LOGIN_NAME_MAX    _SC_LOGIN_NAME_MAX
    _SC_TTY_NAME_MAX,
#define  _SC_TTY_NAME_MAX    _SC_TTY_NAME_MAX
    _SC_THREAD_DESTRUCTOR_ITERATIONS,
#define  _SC_THREAD_DESTRUCTOR_ITERATIONS _SC_THREAD_DESTRUCTOR_ITERATIONS
    _SC_THREAD_KEYS_MAX,
#define  _SC_THREAD_KEYS_MAX    _SC_THREAD_KEYS_MAX
    _SC_THREAD_STACK_MIN,
#define  _SC_THREAD_STACK_MIN    _SC_THREAD_STACK_MIN
    _SC_THREAD_THREADS_MAX,
#define  _SC_THREAD_THREADS_MAX    _SC_THREAD_THREADS_MAX
    _SC_THREAD_ATTR_STACKADDR,
#define  _SC_THREAD_ATTR_STACKADDR  _SC_THREAD_ATTR_STACKADDR
    _SC_THREAD_ATTR_STACKSIZE,
#define  _SC_THREAD_ATTR_STACKSIZE  _SC_THREAD_ATTR_STACKSIZE
    _SC_THREAD_PRIORITY_SCHEDULING,
#define  _SC_THREAD_PRIORITY_SCHEDULING  _SC_THREAD_PRIORITY_SCHEDULING
    _SC_THREAD_PRIO_INHERIT,
#define  _SC_THREAD_PRIO_INHERIT    _SC_THREAD_PRIO_INHERIT
    _SC_THREAD_PRIO_PROTECT,
#define  _SC_THREAD_PRIO_PROTECT    _SC_THREAD_PRIO_PROTECT
    _SC_THREAD_PROCESS_SHARED,
#define  _SC_THREAD_PROCESS_SHARED  _SC_THREAD_PROCESS_SHARED

    _SC_NPROCESSORS_CONF,
#define _SC_NPROCESSORS_CONF    _SC_NPROCESSORS_CONF
    _SC_NPROCESSORS_ONLN,
#define _SC_NPROCESSORS_ONLN    _SC_NPROCESSORS_ONLN
    _SC_PHYS_PAGES,
#define _SC_PHYS_PAGES      _SC_PHYS_PAGES
    _SC_AVPHYS_PAGES,
#define _SC_AVPHYS_PAGES    _SC_AVPHYS_PAGES
    _SC_ATEXIT_MAX,
#define _SC_ATEXIT_MAX      _SC_ATEXIT_MAX
    _SC_PASS_MAX,
#define _SC_PASS_MAX      _SC_PASS_MAX

    _SC_XOPEN_VERSION,
#define _SC_XOPEN_VERSION    _SC_XOPEN_VERSION
    _SC_XOPEN_XCU_VERSION,
#define _SC_XOPEN_XCU_VERSION    _SC_XOPEN_XCU_VERSION
    _SC_XOPEN_UNIX,
#define _SC_XOPEN_UNIX      _SC_XOPEN_UNIX
    _SC_XOPEN_CRYPT,
#define _SC_XOPEN_CRYPT      _SC_XOPEN_CRYPT
    _SC_XOPEN_ENH_I18N,
#define _SC_XOPEN_ENH_I18N    _SC_XOPEN_ENH_I18N
    _SC_XOPEN_SHM,
#define _SC_XOPEN_SHM      _SC_XOPEN_SHM

    _SC_2_CHAR_TERM,
#define _SC_2_CHAR_TERM      _SC_2_CHAR_TERM
    _SC_2_C_VERSION,
#define _SC_2_C_VERSION      _SC_2_C_VERSION
    _SC_2_UPE,
#define _SC_2_UPE      _SC_2_UPE

    _SC_XOPEN_XPG2,
#define _SC_XOPEN_XPG2      _SC_XOPEN_XPG2
    _SC_XOPEN_XPG3,
#define _SC_XOPEN_XPG3      _SC_XOPEN_XPG3
    _SC_XOPEN_XPG4,
#define _SC_XOPEN_XPG4      _SC_XOPEN_XPG4

    _SC_CHAR_BIT,
#define  _SC_CHAR_BIT      _SC_CHAR_BIT
    _SC_CHAR_MAX,
#define  _SC_CHAR_MAX      _SC_CHAR_MAX
    _SC_CHAR_MIN,
#define  _SC_CHAR_MIN      _SC_CHAR_MIN
    _SC_INT_MAX,
#define  _SC_INT_MAX      _SC_INT_MAX
    _SC_INT_MIN,
#define  _SC_INT_MIN      _SC_INT_MIN
    _SC_LONG_BIT,
#define  _SC_LONG_BIT      _SC_LONG_BIT
    _SC_WORD_BIT,
#define  _SC_WORD_BIT      _SC_WORD_BIT
    _SC_MB_LEN_MAX,
#define  _SC_MB_LEN_MAX      _SC_MB_LEN_MAX
    _SC_NZERO,
#define  _SC_NZERO      _SC_NZERO
    _SC_SSIZE_MAX,
#define  _SC_SSIZE_MAX      _SC_SSIZE_MAX
    _SC_SCHAR_MAX,
#define  _SC_SCHAR_MAX      _SC_SCHAR_MAX
    _SC_SCHAR_MIN,
#define  _SC_SCHAR_MIN      _SC_SCHAR_MIN
    _SC_SHRT_MAX,
#define  _SC_SHRT_MAX      _SC_SHRT_MAX
    _SC_SHRT_MIN,
#define  _SC_SHRT_MIN      _SC_SHRT_MIN
    _SC_UCHAR_MAX,
#define  _SC_UCHAR_MAX      _SC_UCHAR_MAX
    _SC_UINT_MAX,
#define  _SC_UINT_MAX      _SC_UINT_MAX
    _SC_ULONG_MAX,
#define  _SC_ULONG_MAX      _SC_ULONG_MAX
    _SC_USHRT_MAX,
#define  _SC_USHRT_MAX      _SC_USHRT_MAX

    _SC_NL_ARGMAX,
#define  _SC_NL_ARGMAX      _SC_NL_ARGMAX
    _SC_NL_LANGMAX,
#define  _SC_NL_LANGMAX      _SC_NL_LANGMAX
    _SC_NL_MSGMAX,
#define  _SC_NL_MSGMAX      _SC_NL_MSGMAX
    _SC_NL_NMAX,
#define  _SC_NL_NMAX      _SC_NL_NMAX
    _SC_NL_SETMAX,
#define  _SC_NL_SETMAX      _SC_NL_SETMAX
    _SC_NL_TEXTMAX,
#define  _SC_NL_TEXTMAX      _SC_NL_TEXTMAX

    _SC_XBS5_ILP32_OFF32,
#define _SC_XBS5_ILP32_OFF32    _SC_XBS5_ILP32_OFF32
    _SC_XBS5_ILP32_OFFBIG,
#define _SC_XBS5_ILP32_OFFBIG    _SC_XBS5_ILP32_OFFBIG
    _SC_XBS5_LP64_OFF64,
#define _SC_XBS5_LP64_OFF64    _SC_XBS5_LP64_OFF64
    _SC_XBS5_LPBIG_OFFBIG,
#define _SC_XBS5_LPBIG_OFFBIG    _SC_XBS5_LPBIG_OFFBIG

    _SC_XOPEN_LEGACY,
#define _SC_XOPEN_LEGACY    _SC_XOPEN_LEGACY
    _SC_XOPEN_REALTIME,
#define _SC_XOPEN_REALTIME    _SC_XOPEN_REALTIME
    _SC_XOPEN_REALTIME_THREADS,
#define _SC_XOPEN_REALTIME_THREADS  _SC_XOPEN_REALTIME_THREADS

    _SC_ADVISORY_INFO,
#define _SC_ADVISORY_INFO    _SC_ADVISORY_INFO
    _SC_BARRIERS,
#define _SC_BARRIERS      _SC_BARRIERS
    _SC_BASE,
#define _SC_BASE      _SC_BASE
    _SC_C_LANG_SUPPORT,
#define _SC_C_LANG_SUPPORT    _SC_C_LANG_SUPPORT
    _SC_C_LANG_SUPPORT_R,
#define _SC_C_LANG_SUPPORT_R    _SC_C_LANG_SUPPORT_R
    _SC_CLOCK_SELECTION,
#define _SC_CLOCK_SELECTION    _SC_CLOCK_SELECTION
    _SC_CPUTIME,
#define _SC_CPUTIME      _SC_CPUTIME
    _SC_THREAD_CPUTIME,
#define _SC_THREAD_CPUTIME    _SC_THREAD_CPUTIME
    _SC_DEVICE_IO,
#define _SC_DEVICE_IO      _SC_DEVICE_IO
    _SC_DEVICE_SPECIFIC,
#define _SC_DEVICE_SPECIFIC    _SC_DEVICE_SPECIFIC
    _SC_DEVICE_SPECIFIC_R,
#define _SC_DEVICE_SPECIFIC_R    _SC_DEVICE_SPECIFIC_R
    _SC_FD_MGMT,
#define _SC_FD_MGMT      _SC_FD_MGMT
    _SC_FIFO,
#define _SC_FIFO      _SC_FIFO
    _SC_PIPE,
#define _SC_PIPE      _SC_PIPE
    _SC_FILE_ATTRIBUTES,
#define _SC_FILE_ATTRIBUTES    _SC_FILE_ATTRIBUTES
    _SC_FILE_LOCKING,
#define _SC_FILE_LOCKING    _SC_FILE_LOCKING
    _SC_FILE_SYSTEM,
#define _SC_FILE_SYSTEM      _SC_FILE_SYSTEM
    _SC_MONOTONIC_CLOCK,
#define _SC_MONOTONIC_CLOCK    _SC_MONOTONIC_CLOCK
    _SC_MULTI_PROCESS,
#define _SC_MULTI_PROCESS    _SC_MULTI_PROCESS
    _SC_SINGLE_PROCESS,
#define _SC_SINGLE_PROCESS    _SC_SINGLE_PROCESS
    _SC_NETWORKING,
#define _SC_NETWORKING      _SC_NETWORKING
    _SC_READER_WRITER_LOCKS,
#define _SC_READER_WRITER_LOCKS    _SC_READER_WRITER_LOCKS
    _SC_SPIN_LOCKS,
#define _SC_SPIN_LOCKS      _SC_SPIN_LOCKS
    _SC_REGEXP,
#define _SC_REGEXP      _SC_REGEXP
    _SC_REGEX_VERSION,
#define _SC_REGEX_VERSION    _SC_REGEX_VERSION
    _SC_SHELL,
#define _SC_SHELL      _SC_SHELL
    _SC_SIGNALS,
#define _SC_SIGNALS      _SC_SIGNALS
    _SC_SPAWN,
#define _SC_SPAWN      _SC_SPAWN
    _SC_SPORADIC_SERVER,
#define _SC_SPORADIC_SERVER    _SC_SPORADIC_SERVER
    _SC_THREAD_SPORADIC_SERVER,
#define _SC_THREAD_SPORADIC_SERVER  _SC_THREAD_SPORADIC_SERVER
    _SC_SYSTEM_DATABASE,
#define _SC_SYSTEM_DATABASE    _SC_SYSTEM_DATABASE
    _SC_SYSTEM_DATABASE_R,
#define _SC_SYSTEM_DATABASE_R    _SC_SYSTEM_DATABASE_R
    _SC_TIMEOUTS,
#define _SC_TIMEOUTS      _SC_TIMEOUTS
    _SC_TYPED_MEMORY_OBJECTS,
#define _SC_TYPED_MEMORY_OBJECTS  _SC_TYPED_MEMORY_OBJECTS
    _SC_USER_GROUPS,
#define _SC_USER_GROUPS      _SC_USER_GROUPS
    _SC_USER_GROUPS_R,
#define _SC_USER_GROUPS_R    _SC_USER_GROUPS_R
    _SC_2_PBS,
#define _SC_2_PBS      _SC_2_PBS
    _SC_2_PBS_ACCOUNTING,
#define _SC_2_PBS_ACCOUNTING    _SC_2_PBS_ACCOUNTING
    _SC_2_PBS_LOCATE,
#define _SC_2_PBS_LOCATE    _SC_2_PBS_LOCATE
    _SC_2_PBS_MESSAGE,
#define _SC_2_PBS_MESSAGE    _SC_2_PBS_MESSAGE
    _SC_2_PBS_TRACK,
#define _SC_2_PBS_TRACK      _SC_2_PBS_TRACK
    _SC_SYMLOOP_MAX,
#define _SC_SYMLOOP_MAX      _SC_SYMLOOP_MAX
    _SC_STREAMS,
#define _SC_STREAMS      _SC_STREAMS
    _SC_2_PBS_CHECKPOINT,
#define _SC_2_PBS_CHECKPOINT    _SC_2_PBS_CHECKPOINT

    _SC_V6_ILP32_OFF32,
#define _SC_V6_ILP32_OFF32    _SC_V6_ILP32_OFF32
    _SC_V6_ILP32_OFFBIG,
#define _SC_V6_ILP32_OFFBIG    _SC_V6_ILP32_OFFBIG
    _SC_V6_LP64_OFF64,
#define _SC_V6_LP64_OFF64    _SC_V6_LP64_OFF64
    _SC_V6_LPBIG_OFFBIG,
#define _SC_V6_LPBIG_OFFBIG    _SC_V6_LPBIG_OFFBIG

    _SC_HOST_NAME_MAX,
#define _SC_HOST_NAME_MAX    _SC_HOST_NAME_MAX
    _SC_TRACE,
#define _SC_TRACE      _SC_TRACE
    _SC_TRACE_EVENT_FILTER,
#define _SC_TRACE_EVENT_FILTER    _SC_TRACE_EVENT_FILTER
    _SC_TRACE_INHERIT,
#define _SC_TRACE_INHERIT    _SC_TRACE_INHERIT
    _SC_TRACE_LOG,
#define _SC_TRACE_LOG      _SC_TRACE_LOG

    _SC_LEVEL1_ICACHE_SIZE,
#define _SC_LEVEL1_ICACHE_SIZE    _SC_LEVEL1_ICACHE_SIZE
    _SC_LEVEL1_ICACHE_ASSOC,
#define _SC_LEVEL1_ICACHE_ASSOC    _SC_LEVEL1_ICACHE_ASSOC
    _SC_LEVEL1_ICACHE_LINESIZE,
#define _SC_LEVEL1_ICACHE_LINESIZE  _SC_LEVEL1_ICACHE_LINESIZE
    _SC_LEVEL1_DCACHE_SIZE,
#define _SC_LEVEL1_DCACHE_SIZE    _SC_LEVEL1_DCACHE_SIZE
    _SC_LEVEL1_DCACHE_ASSOC,
#define _SC_LEVEL1_DCACHE_ASSOC    _SC_LEVEL1_DCACHE_ASSOC
    _SC_LEVEL1_DCACHE_LINESIZE,
#define _SC_LEVEL1_DCACHE_LINESIZE  _SC_LEVEL1_DCACHE_LINESIZE
    _SC_LEVEL2_CACHE_SIZE,
#define _SC_LEVEL2_CACHE_SIZE    _SC_LEVEL2_CACHE_SIZE
    _SC_LEVEL2_CACHE_ASSOC,
#define _SC_LEVEL2_CACHE_ASSOC    _SC_LEVEL2_CACHE_ASSOC
    _SC_LEVEL2_CACHE_LINESIZE,
#define _SC_LEVEL2_CACHE_LINESIZE  _SC_LEVEL2_CACHE_LINESIZE
    _SC_LEVEL3_CACHE_SIZE,
#define _SC_LEVEL3_CACHE_SIZE    _SC_LEVEL3_CACHE_SIZE
    _SC_LEVEL3_CACHE_ASSOC,
#define _SC_LEVEL3_CACHE_ASSOC    _SC_LEVEL3_CACHE_ASSOC
    _SC_LEVEL3_CACHE_LINESIZE,
#define _SC_LEVEL3_CACHE_LINESIZE  _SC_LEVEL3_CACHE_LINESIZE
    _SC_LEVEL4_CACHE_SIZE,
#define _SC_LEVEL4_CACHE_SIZE    _SC_LEVEL4_CACHE_SIZE
    _SC_LEVEL4_CACHE_ASSOC,
#define _SC_LEVEL4_CACHE_ASSOC    _SC_LEVEL4_CACHE_ASSOC
    _SC_LEVEL4_CACHE_LINESIZE,
#define _SC_LEVEL4_CACHE_LINESIZE  _SC_LEVEL4_CACHE_LINESIZE
    /* Leave room here, maybe we need a few more cache levels some day.  */

    _SC_IPV6 = _SC_LEVEL1_ICACHE_SIZE + 50,
#define _SC_IPV6      _SC_IPV6
    _SC_RAW_SOCKETS,
#define _SC_RAW_SOCKETS      _SC_RAW_SOCKETS

    _SC_V7_ILP32_OFF32,
#define _SC_V7_ILP32_OFF32    _SC_V7_ILP32_OFF32
    _SC_V7_ILP32_OFFBIG,
#define _SC_V7_ILP32_OFFBIG    _SC_V7_ILP32_OFFBIG
    _SC_V7_LP64_OFF64,
#define _SC_V7_LP64_OFF64    _SC_V7_LP64_OFF64
    _SC_V7_LPBIG_OFFBIG,
#define _SC_V7_LPBIG_OFFBIG    _SC_V7_LPBIG_OFFBIG

    _SC_SS_REPL_MAX,
#define _SC_SS_REPL_MAX      _SC_SS_REPL_MAX

    _SC_TRACE_EVENT_NAME_MAX,
#define _SC_TRACE_EVENT_NAME_MAX  _SC_TRACE_EVENT_NAME_MAX
    _SC_TRACE_NAME_MAX,
#define _SC_TRACE_NAME_MAX    _SC_TRACE_NAME_MAX
    _SC_TRACE_SYS_MAX,
#define _SC_TRACE_SYS_MAX    _SC_TRACE_SYS_MAX
    _SC_TRACE_USER_EVENT_MAX,
#define _SC_TRACE_USER_EVENT_MAX  _SC_TRACE_USER_EVENT_MAX

    _SC_XOPEN_STREAMS,
#define _SC_XOPEN_STREAMS    _SC_XOPEN_STREAMS

    _SC_THREAD_ROBUST_PRIO_INHERIT,
#define _SC_THREAD_ROBUST_PRIO_INHERIT  _SC_THREAD_ROBUST_PRIO_INHERIT
    _SC_THREAD_ROBUST_PRIO_PROTECT,
#define _SC_THREAD_ROBUST_PRIO_PROTECT  _SC_THREAD_ROBUST_PRIO_PROTECT
    _SC_MINSIGSTKSZ = 249,
#define _SC_MINSIGSTKSZ _SC_MINSIGSTKSZ
    _SC_SIGSTKSZ
#define _SC_SIGSTKSZ _SC_SIGSTKSZ
  };
#define __SC_NAMES
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __cplusplus
[[noreturn]] void _exit(int status);
#else
void __attribute__((noreturn)) _exit(int status);
#endif
extern int    access(const char *path, int mode);
extern int    faccessat(int dirfd, const char *path, int mode, int flags);
extern int    chdir(const char *path);
extern int    fchdir(int fd);
extern int    chroot(const char *path);
extern int    chown(const char *path, uid_t owner, gid_t group);
extern int    lchown(const char *path, uid_t owner, gid_t group);
extern int    fchown(int fd, uid_t owner, gid_t group);
extern int    fchownat(int dirfd, const char *path, uid_t owner, gid_t group,
                       int flags);
extern int    close(int fd);
extern int    dup(int oldfd);
extern int    dup2(int oldfd, int newfd);
extern int    dup3(int oldfd, int newfd, int flags);
extern int    execl(const char *path, ...);
extern int    execle(const char *path, ...);
extern int    execlp(const char *file, ...);
extern int    execv(const char *path, char **argv);
extern int    execve(const char *path, char **argv, char **envp);
#if defined(__DAVECC_DAVEOS__)
extern int    execveat(int dirfd, const char* path, char** argv, char** envp,
                       int flags);
#endif
extern int    execvp(const char *file, char **argv);
extern int    execvpw(const char *file, char **argv);
extern pid_t    fork(void);
#if !defined(__DAVECC_NATIVE_DARWIN__)
extern pid_t    vfork(void);
#endif
extern pid_t    setsid(void);
extern int    setpgid(pid_t pid, pid_t pgid);
extern pid_t    getpgid(pid_t pid);
extern pid_t    getsid(pid_t pid);
extern pid_t    getpgrp(void);
extern pid_t    getppid(void);
extern pid_t    tcgetpgrp(int fd);
extern int      tcsetpgrp(int fd, pid_t pgrp);
extern char *    getcwd(char *buf, size_t size);
extern gid_t    getegid(void);
extern uid_t    geteuid(void);
extern gid_t    getgid(void);
extern int    getgroups(int size, gid_t *list);
extern pid_t    getpid(void);
extern int      kill(pid_t pid, int signal_number);
extern int      clone(int (*function)(void*), void* child_stack, int flags,
                      void* argument, ...);
extern uid_t    getuid(void);
extern int    isatty(int fd);
extern long    lseek(int fd, long offset, int whence);
extern long    lseek64(int fd, long offset, int whence);
extern int    pipe(int *fildes);
extern int    pipe2(int *fildes, int flags);
extern ssize_t pread(int fd, void *buf, size_t size, off_t offset);
extern ssize_t pwrite(int fd, const void *buf, size_t size, off_t offset);
extern ssize_t pread64(int fd, void *buf, size_t size, off_t offset);
extern ssize_t pwrite64(int fd, const void *buf, size_t size, off_t offset);
struct iovec;
extern ssize_t preadv(int fd, const struct iovec *iov, int iovcnt, off_t offset);
extern ssize_t pwritev(int fd, const struct iovec *iov, int iovcnt, off_t offset);
extern ssize_t read(int fd, void *buf, size_t size);
extern ssize_t readlink(const char* path, char* buffer, size_t size);
extern ssize_t readlinkat(int dirfd, const char* path, char* buffer, size_t size);
extern int    link(const char* target, const char* linkpath);
extern int    linkat(int olddirfd, const char* target, int newdirfd,
                     const char* linkpath, int flags);
extern int    symlink(const char* target, const char* linkpath);
extern int    symlinkat(const char* target, int dirfd, const char* linkpath);
extern int    unlinkat(int dirfd, const char* path, int flags);
extern int    renameat(int olddirfd, const char* oldpath, int newdirfd,
                       const char* newpath);
extern int    ftruncate(int fd, off_t length);
extern int    truncate(const char* path, off_t length);
extern int    ftruncate64(int fd, off_t length);
extern int    truncate64(const char* path, off_t length);
extern int    fsync(int fd);
extern int    fdatasync(int fd);
extern void   sync(void);
extern int    getpagesize(void);
extern int    setgid(gid_t group);
extern int    setegid(gid_t group);
extern int    setuid(uid_t user);
extern int    seteuid(uid_t user);
extern int    setresuid(uid_t ruid, uid_t euid, uid_t suid);
extern int    setresgid(gid_t rgid, gid_t egid, gid_t sgid);
extern int    setgroups(int size, const gid_t *list);
extern int    daemon(int nochdir, int noclose);
extern char * getusershell(void);
extern void   setusershell(void);
extern void   endusershell(void);
extern unsigned    sleep(unsigned seconds);
extern int    usleep(useconds_t microseconds);
extern unsigned    alarm(unsigned seconds);
extern char *    ttyname(int fd);
extern int    ttyname_r(int fd, char *buf, size_t buflen);
extern int    rmdir(const char *path);
extern int    unlink(const char *path);
extern int    getlogin_r(char *buf, size_t bufsize);
extern char * getlogin(void);
extern char * ctermid(char *s);
extern int    nice(int incr);
extern int    killpg(pid_t pgrp, int sig);
extern long   pathconf(const char *path, int name);
extern long   fpathconf(int fd, int name);
extern int    lockf(int fd, int cmd, off_t len);
#if defined(__DAVECC_DAVEOS__)
extern int    lockf64(int fd, int cmd, long len);
#endif
extern int    getresuid(uid_t *ruid, uid_t *euid, uid_t *suid);
extern int    getresgid(gid_t *rgid, gid_t *egid, gid_t *sgid);
extern int    sethostname(const char *name, size_t len);

#define F_ULOCK 0
#define F_LOCK 1
#define F_TLOCK 2
#define F_TEST 3

#ifndef L_ctermid
#define L_ctermid 32
#endif
extern ssize_t write(int fd, const void *buf, size_t size);
extern long   sysconf(int name);
#if !defined(__DAVECC_NATIVE_DARWIN__)
#ifndef _CS_PATH
#define _CS_PATH 0
#define _CS_GNU_LIBC_VERSION 2
#define _CS_GNU_LIBPTHREAD_VERSION 3
#endif
extern size_t confstr(int name, char *buf, size_t len);
#endif
#ifndef _PC_LINK_MAX
#define _PC_LINK_MAX 0
#define _PC_MAX_CANON 1
#define _PC_MAX_INPUT 2
#define _PC_NAME_MAX 3
#define _PC_PATH_MAX 4
#define _PC_PIPE_BUF 5
#define _PC_CHOWN_RESTRICTED 6
#define _PC_NO_TRUNC 7
#define _PC_VDISABLE 8
#define _PC_SYNC_IO 9
#define _PC_ASYNC_IO 10
#define _PC_PRIO_IO 11
#define _PC_SOCK_MAXBUF 12
#define _PC_FILESIZEBITS 13
#endif
extern char **environ;

extern char *optarg;
extern int optind, opterr, optopt;
int getopt(int argc, char *const argv[], const char *optstring);
extern int    gethostname(char *name, size_t size);
extern char * getpass(const char *prompt);
int unshare(int flags);
int setns(int fd, int nstype);

#ifdef __cplusplus
}
#endif

#endif /* unistd_h */
