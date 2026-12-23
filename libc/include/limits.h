//
//  limits.h
//  c_compiler
//
//  Created by David Allison on 5/9/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef limits_h
#define limits_h

#  define CHAR_BIT  8

/* Minimum and maximum values a `signed char' can hold.  */
#  define SCHAR_MIN  (-128)
#  define SCHAR_MAX  127

/* Maximum value an `unsigned char' can hold.  (Minimum is 0.)  */
#  define UCHAR_MAX  255

/* Minimum and maximum values a `char' can hold.  */
#  ifdef __CHAR_UNSIGNED__
#   define CHAR_MIN  0
#   define CHAR_MAX  UCHAR_MAX
#  else
#   define CHAR_MIN  SCHAR_MIN
#   define CHAR_MAX  SCHAR_MAX
#  endif

/* Minimum and maximum values a `signed short int' can hold.  */
#  define SHRT_MIN  (-32768)
#  define SHRT_MAX  32767

/* Maximum value an `unsigned short int' can hold.  (Minimum is 0.)  */
#  define USHRT_MAX  65535

#if defined(__6502__)
// 6502 uses 16-bit ints.  Longs are 32-bit.  Long long is 64 bit.
/* Minimum and maximum values a `signed int' can hold.  */
#  define INT_MIN  (-INT_MAX - 1)
#  define INT_MAX  32767

/* Maximum value an `unsigned int' can hold.  (Minimum is 0.)  */
#  define UINT_MAX  65535U

/* Minimum and maximum values a `signed long int' can hold.  */
#   define LONG_MAX  2147483647L
#  define LONG_MIN  (-LONG_MAX - 1L)

/* Maximum value an `unsigned long int' can hold.  (Minimum is 0.)  */
#   define ULONG_MAX  4294967295UL


#else
#  define INT_MIN  (-INT_MAX - 1)
#  define INT_MAX  2147483647
/* Maximum value an `unsigned int' can hold.  (Minimum is 0.)  */
#  define UINT_MAX  4294967295U

/* Minimum and maximum values a `signed long int' can hold.  */
#  if __WORDSIZE == 64
#   define LONG_MAX  9223372036854775807L
#  else
#   define LONG_MAX  2147483647L
#  endif
#  define LONG_MIN  (-LONG_MAX - 1L)

/* Maximum value an `unsigned long int' can hold.  (Minimum is 0.)  */
#  if __WORDSIZE == 64
#   define ULONG_MAX  18446744073709551615UL
#  else
#   define ULONG_MAX  4294967295UL
#  endif
#endif


/* Minimum and maximum values a `signed long long int' can hold.  */
#   define LLONG_MAX  9223372036854775807LL
#   define LLONG_MIN  (-LLONG_MAX - 1LL)

/* Maximum value an `unsigned long long int' can hold.  (Minimum is 0.)  */
#   define ULLONG_MAX  18446744073709551615ULL

#ifndef NAME_MAX
#define NAME_MAX 255
#endif
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* POSIX.1 and XSI limits. Values match sysconf() and pathconf(). */
#ifndef ARG_MAX
#define ARG_MAX 2097152
#endif
#ifndef LINK_MAX
#define LINK_MAX 127
#endif
#ifndef MAX_CANON
#define MAX_CANON 255
#endif
#ifndef MAX_INPUT
#define MAX_INPUT 255
#endif
#ifndef PIPE_BUF
#define PIPE_BUF 4096
#endif
#ifndef IOV_MAX
#define IOV_MAX 1024
#endif
#ifndef UIO_MAXIOV
#define UIO_MAXIOV IOV_MAX
#endif
#ifndef LOGIN_NAME_MAX
#define LOGIN_NAME_MAX 256
#endif
#ifndef TTY_NAME_MAX
#define TTY_NAME_MAX 32
#endif
#ifndef HOST_NAME_MAX
#define HOST_NAME_MAX 64
#endif
#ifndef TZNAME_MAX
#define TZNAME_MAX 6
#endif
#ifndef LINE_MAX
#define LINE_MAX 2048
#endif
#ifndef RE_DUP_MAX
#define RE_DUP_MAX 255
#endif
#ifndef ATEXIT_MAX
#define ATEXIT_MAX 32
#endif
/* The DaveOS kernel names its page size PAGE_SIZE and includes these
 * headers through <cstddef>.  Userspace still sees the POSIX macro. */
#ifndef DAVEOS_KERNEL
#ifndef PAGE_SIZE
#define PAGE_SIZE 4096
#endif
#ifndef PAGESIZE
#define PAGESIZE PAGE_SIZE
#endif
#endif
#ifndef OPEN_MAX
#define OPEN_MAX 1024
#endif
#ifndef STREAM_MAX
#define STREAM_MAX OPEN_MAX
#endif
#ifndef CHILD_MAX
#define CHILD_MAX 32768
#endif

#ifndef _POSIX_ARG_MAX
#define _POSIX_ARG_MAX 4096
#endif
#ifndef _POSIX_CHILD_MAX
#define _POSIX_CHILD_MAX 25
#endif
#ifndef _POSIX_LINK_MAX
#define _POSIX_LINK_MAX 8
#endif
#ifndef _POSIX_MAX_CANON
#define _POSIX_MAX_CANON 255
#endif
#ifndef _POSIX_MAX_INPUT
#define _POSIX_MAX_INPUT 255
#endif
#ifndef _POSIX_NAME_MAX
#define _POSIX_NAME_MAX 14
#endif
#ifndef _POSIX_NGROUPS_MAX
#define _POSIX_NGROUPS_MAX 8
#endif
#ifndef _POSIX_OPEN_MAX
#define _POSIX_OPEN_MAX 20
#endif
#ifndef _POSIX_PATH_MAX
#define _POSIX_PATH_MAX 256
#endif
#ifndef _POSIX_PIPE_BUF
#define _POSIX_PIPE_BUF 512
#endif
#ifndef _POSIX_SSIZE_MAX
#define _POSIX_SSIZE_MAX 32767
#endif
#ifndef _POSIX_STREAM_MAX
#define _POSIX_STREAM_MAX 8
#endif
#ifndef _POSIX_TZNAME_MAX
#define _POSIX_TZNAME_MAX 6
#endif
#ifndef _POSIX_LOGIN_NAME_MAX
#define _POSIX_LOGIN_NAME_MAX 9
#endif
#ifndef _POSIX_TTY_NAME_MAX
#define _POSIX_TTY_NAME_MAX 9
#endif
#ifndef _POSIX_HOST_NAME_MAX
#define _POSIX_HOST_NAME_MAX 255
#endif
#ifndef _POSIX_RE_DUP_MAX
#define _POSIX_RE_DUP_MAX 255
#endif
#ifndef _POSIX_CLOCKRES_MIN
#define _POSIX_CLOCKRES_MIN 20000000
#endif
#ifndef _POSIX_SYMLINK_MAX
#define _POSIX_SYMLINK_MAX 255
#endif
#ifndef _POSIX_SYMLOOP_MAX
#define _POSIX_SYMLOOP_MAX 8
#endif
#ifndef _XOPEN_IOV_MAX
#define _XOPEN_IOV_MAX 16
#endif
#ifndef _XOPEN_NAME_MAX
#define _XOPEN_NAME_MAX 255
#endif
#ifndef _XOPEN_PATH_MAX
#define _XOPEN_PATH_MAX 1024
#endif

/* POSIX.1: maximum value of a ssize_t. */
#ifndef SSIZE_MAX
#if defined(__6502__) || defined(__W65C02__)
#define SSIZE_MAX 32767
#elif __WORDSIZE == 64
#define SSIZE_MAX LONG_MAX
#else
#define SSIZE_MAX INT_MAX
#endif
#endif

#if defined(__6502__) || defined(__W65C02__)
#define WCHAR_MIN (-32767 - 1)
#define WCHAR_MAX 32767
#else
#define WCHAR_MIN (-2147483647 - 1)
#define WCHAR_MAX 2147483647
#endif

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L
#  define BOOL_WIDTH 1
#  define CHAR_WIDTH CHAR_BIT
#  define SCHAR_WIDTH CHAR_BIT
#  define UCHAR_WIDTH CHAR_BIT
#  define SHRT_WIDTH 16
#  define USHRT_WIDTH 16
#  if defined(__6502__)
#    define INT_WIDTH 16
#    define UINT_WIDTH 16
#    define LONG_WIDTH 32
#    define ULONG_WIDTH 32
#  else
#    define INT_WIDTH 32
#    define UINT_WIDTH 32
#    if __WORDSIZE == 64
#      define LONG_WIDTH 64
#      define ULONG_WIDTH 64
#    else
#      define LONG_WIDTH 32
#      define ULONG_WIDTH 32
#    endif
#  endif
#  define LLONG_WIDTH 64
#  define ULLONG_WIDTH 64
#  define BITINT_MAXWIDTH 64
#endif

#endif /* limits_h */
