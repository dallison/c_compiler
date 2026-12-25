//
//  errno.h
//  c_compiler
//
//  Created by David Allison on 1/19/20.
//  Copyright © 2020 David Allison. All rights reserved.
//

#ifndef errno_h
#define errno_h
#ifdef __DAVECC__

#include <syscall.h>

#if defined(__DAVECC_NATIVE_LINUX__) || defined(__DAVECC_DAVEOS__)
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ECHILD 10
#define EAGAIN 11
#define EWOULDBLOCK EAGAIN
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define ETXTBSY 26
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EMLINK 31
#define EPIPE 32
#define EDOM 33
#define ERANGE 34
#define EDEADLK 35
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
#define ELOOP 40
#define EOVERFLOW 75
#define EILSEQ 84
#define ENOTSOCK 88
#define EDESTADDRREQ 89
#define EPROTOTYPE 91
#define ENOPROTOOPT 92
#define EPROTONOSUPPORT 93
#define ENOTSUP 95
#define EOPNOTSUPP ENOTSUP
#define EPFNOSUPPORT 96
#define EAFNOSUPPORT 97
#define EADDRINUSE 98
#define EADDRNOTAVAIL 99
#define ENETDOWN 100
#define ENETUNREACH 101
#define ENETRESET 102
#define ECONNABORTED 103
#define ECONNRESET 104
#define ENOBUFS 105
#define EISCONN 106
#define ENOTCONN 107
#define ETIMEDOUT 110
#define ECONNREFUSED 111
#define EHOSTUNREACH 113
#define EALREADY 114
#define ECANCELED 125
#define EOWNERDEAD 130
#define ENOTRECOVERABLE 131
#define ENOLCK 37
#define ENOMSG 42
#define EIDRM 43
#define ENOSTR 60
#define ETIME 62
#define ENOSR 63
#define ENOLINK 67
#define EPROTO 71
#define EBADMSG 74
#define EBADFD 77
#define ESTRPIPE 86
#define EUNKNOWN 4095
#define ENOTBLK 15
#define ECHRNG 44
#define EL2NSYNC 45
#define EL3HLT 46
#define EL3RST 47
#define ELNRNG 48
#define EUNATCH 49
#define ENOCSI 50
#define EL2HLT 51
#define EBADE 52
#define EBADR 53
#define EXFULL 54
#define ENOANO 55
#define EBADRQC 56
#define EBADSLT 57
#define EBFONT 59
#define ENODATA 61
#define ENONET 64
#define ENOPKG 65
#define EREMOTE 66
#define EADV 68
#define ESRMNT 69
#define ECOMM 70
#define EMULTIHOP 72
#define EDOTDOT 73
#define ENOTUNIQ 76
#define EREMCHG 78
#define ELIBACC 79
#define ELIBBAD 80
#define ELIBSCN 81
#define ELIBMAX 82
#define ELIBEXEC 83
#define ERESTART 85
#define EUSERS 87
#define EMSGSIZE 90
#define ESOCKTNOSUPPORT 94
#define ESHUTDOWN 108
#define ETOOMANYREFS 109
#define EHOSTDOWN 112
#define EINPROGRESS 115
#define ESTALE 116
#define EUCLEAN 117
#define ENOTNAM 118
#define ENAVAIL 119
#define EISNAM 120
#define EREMOTEIO 121
#define EDQUOT 122
#define ENOMEDIUM 123
#define EMEDIUMTYPE 124
#define ENOKEY 126
#define EKEYEXPIRED 127
#define EKEYREVOKED 128
#define EKEYREJECTED 129
#define ERFKILL 132
#define EHWPOISON 133
#elif defined(__DAVECC_NATIVE_DARWIN__)
/* Values match Darwin's <sys/errno.h>.  Native code sees libSystem's errno. */
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ECHILD 10
#define EDEADLK 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define ENOTBLK 15
#define EBUSY 16
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define ETXTBSY 26
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EMLINK 31
#define EPIPE 32
#define EDOM 33
#define ERANGE 34
#define EAGAIN 35
#define EWOULDBLOCK EAGAIN
#define EINPROGRESS 36
#define EALREADY 37
#define ENOTSOCK 38
#define EDESTADDRREQ 39
#define EMSGSIZE 40
#define EPROTOTYPE 41
#define ENOPROTOOPT 42
#define EPROTONOSUPPORT 43
#define ESOCKTNOSUPPORT 44
#define ENOTSUP 45
#define EOPNOTSUPP ENOTSUP
#define EPFNOSUPPORT 46
#define EAFNOSUPPORT 47
#define EADDRINUSE 48
#define EADDRNOTAVAIL 49
#define ENETDOWN 50
#define ENETUNREACH 51
#define ENETRESET 52
#define ECONNABORTED 53
#define ECONNRESET 54
#define ENOBUFS 55
#define EISCONN 56
#define ENOTCONN 57
#define ESHUTDOWN 58
#define ETOOMANYREFS 59
#define ETIMEDOUT 60
#define ECONNREFUSED 61
#define ELOOP 62
#define ENAMETOOLONG 63
#define EHOSTDOWN 64
#define EHOSTUNREACH 65
#define ENOTEMPTY 66
#define EPROCLIM 67
#define EUSERS 68
#define EDQUOT 69
#define ESTALE 70
#define EREMOTE 71
#define EBADRPC 72
#define ERPCMISMATCH 73
#define EPROGUNAVAIL 74
#define EPROGMISMATCH 75
#define EPROCUNAVAIL 76
#define ENOLCK 77
#define ENOSYS 78
#define EFTYPE 79
#define EAUTH 80
#define ENEEDAUTH 81
#define EPWROFF 82
#define EDEVERR 83
#define EOVERFLOW 84
#define EBADEXEC 85
#define EBADARCH 86
#define ESHLIBVERS 87
#define EBADMACHO 88
#define ECANCELED 89
#define EIDRM 90
#define ENOMSG 91
#define EILSEQ 92
#define ENOATTR 93
#define EBADMSG 94
#define EMULTIHOP 95
#define ENODATA 96
#define ENOLINK 97
#define ENOSR 98
#define ENOSTR 99
#define EPROTO 100
#define ETIME 101
#define EBADFD 102
#define ENOTRECOVERABLE 104
#define EOWNERDEAD 105
#define ESTRPIPE 103
#define EUNKNOWN 4095
#else
#define EDOM 200
#define EILSEQ 201
#define ENOENT          1       /* No such file or directory */
#define ENOMEM          2       /* Out of memory */
#define EACCES          3       /* Permission denied */
#define ENODEV          4       /* No such device */
#define EMFILE          5       /* Too many open files */
#define EBUSY           6       /* Device or resource busy */
#define EINVAL          7       /* Invalid argument */
#define ENOSPC          8       /* No space left on device */
#define EEXIST          9       /* File exists */
#define EAGAIN          10      /* Try again */
#define EWOULDBLOCK     EAGAIN
#define EIO             11      /* I/O error */
#define EINTR           12      /* Interrupted system call */
#define ENOSYS          13      /* Function not implemented */
#define ESPIPE          14      /* Illegal seek */
#define ERANGE          15      /* Range error */
#define EBADF           16      /* Bad file number */
#define ENOEXEC         17      /* Exec format error */
#define EUNKNOWN        18      /* Unknown OS specific error */
#define EPERM           19      /* Operation not permitted */
#define ESRCH           20      /* No such process */
#define EDEADLK         21      /* Resource deadlock would occur */
#define ENOTDIR         22      /* Not a directory */
#define EISDIR          23      /* Is a directory */
#define ENAMETOOLONG    24      /* File name too long */
#define ENOTEMPTY       25      /* Directory not empty */
#define ELOOP           26      /* Too many symbolic links */
#define EROFS           27      /* Read-only file system */
#define EXDEV           28      /* Cross-device link */
#define ENOTSUP         29      /* Operation not supported */
#define EOPNOTSUPP      ENOTSUP
#define EFBIG           30      /* File too large */
#define ENFILE          31      /* Too many open files in system */
#define EOVERFLOW       32      /* Value too large for defined data type */
#define ENOTTY          33      /* Inappropriate ioctl for device */
#define ENXIO           34
#define E2BIG           35
#define ECHILD          36
#define EFAULT          37
#define ETXTBSY         38
#define EMLINK          39
#define EPIPE           40
#define ENOTSOCK        41
#define EDESTADDRREQ    42
#define EPROTOTYPE      43
#define ENOPROTOOPT     44
#define EPROTONOSUPPORT 45
#define EPFNOSUPPORT    96
#define EAFNOSUPPORT    46
#define EADDRINUSE      47
#define EADDRNOTAVAIL   48
#define ENOBUFS         49
#define EISCONN         50
#define ENOTCONN        51
#define ETIMEDOUT       52
#define ECONNREFUSED    53
#define EALREADY        54
#define ECONNABORTED    55
#define ECONNRESET      56
#define EHOSTUNREACH    57
#define ENETDOWN        58
#define ENETRESET       59
#define ENETUNREACH     60
#define ENOLCK          61
#define ENOLINK         62
#define ECANCELED       63
#define EINPROGRESS     64      /* Operation now in progress */
#define EMSGSIZE        65      /* Message too long */
#define EOWNERDEAD      66      /* Robust mutex owner died */
#define ENOTRECOVERABLE 67      /* Robust mutex is unusable */
#define EBADFD          68      /* File descriptor in bad state */
#define ESTRPIPE        69      /* Streams pipe error */
#define EHOSTDOWN       70      /* Host is down */
#define ENODATA         71      /* No data available */
#define EIDRM           72      /* Identifier removed */
#define ENOMSG          73      /* No message of desired type */
#define EBADMSG         74      /* Bad message */
#define ENOSR           75      /* Out of streams resources */
#define ENOSTR          76      /* Not a stream */
#define EPROTO          77      /* Protocol error */
#define ETIME           78      /* Timer expired */
#define ENOTBLK         79      /* Block device required */
#define ECHRNG          80      /* Channel number out of range */
#define EL2NSYNC        81      /* Level 2 not synchronized */
#define EL3HLT          82      /* Level 3 halted */
#define EL3RST          83      /* Level 3 reset */
#define ELNRNG          84      /* Link number out of range */
#define EUNATCH         85      /* Protocol driver not attached */
#define ENOCSI          86      /* No CSI structure available */
#define EL2HLT          87      /* Level 2 halted */
#define EBADE           88      /* Invalid exchange */
#define EBADR           89      /* Invalid request descriptor */
#define EXFULL          90      /* Exchange full */
#define ENOANO          91      /* No anode */
#define EBADRQC         92      /* Invalid request code */
#define EBADSLT         93      /* Invalid slot */
#define EBFONT          94      /* Bad font file format */
#define ENONET          95      /* Machine is not on the network */
#define ENOPKG          97      /* Package not installed */
#define EREMOTE         98      /* Object is remote */
#define EADV            99      /* Advertise error */
#define ESRMNT          100     /* Srmount error */
#define ECOMM           101     /* Communication error on send */
#define EMULTIHOP       102     /* Multihop attempted */
#define EDOTDOT         103     /* RFS specific error */
#define ENOTUNIQ        104     /* Name not unique on network */
#define EREMCHG         105     /* Remote address changed */
#define ELIBACC         106     /* Can not access a needed shared library */
#define ELIBBAD         107     /* Accessing a corrupted shared library */
#define ELIBSCN         108     /* .lib section in a.out corrupted */
#define ELIBMAX         109     /* Attempting to link in too many shared libraries */
#define ELIBEXEC        110     /* Cannot exec a shared library directly */
#define ERESTART        111     /* Interrupted system call should be restarted */
#define EUSERS          112     /* Too many users */
#define ESOCKTNOSUPPORT 113     /* Socket type not supported */
#define ESHUTDOWN       114     /* Cannot send after transport endpoint shutdown */
#define ETOOMANYREFS    115     /* Too many references: cannot splice */
#define ESTALE          116     /* Stale file handle */
#define EUCLEAN         117     /* Structure needs cleaning */
#define ENOTNAM         118     /* Not a XENIX named type file */
#define ENAVAIL         119     /* No XENIX semaphores available */
#define EISNAM          120     /* Is a named type file */
#define EREMOTEIO       121     /* Remote I/O error */
#define EDQUOT          122     /* Disk quota exceeded */
#define ENOMEDIUM       123     /* No medium found */
#define EMEDIUMTYPE     124     /* Wrong medium type */
#define ENOKEY          125     /* Required key not available */
#define EKEYEXPIRED     126     /* Key has expired */
#define EKEYREVOKED     127     /* Key has been revoked */
#define EKEYREJECTED    128     /* Key was rejected by service */
#define ERFKILL         129     /* Operation not possible due to RF-kill */
#define EHWPOISON       130     /* Memory page has hardware error */
#endif

#if defined(__6502__)
#define ERRNO_ADDRESS 0x3d6
#define errno (*(int*)ERRNO_ADDRESS)
#elif defined(__DAVECC_DYNAMIC_LIBC__) || \
    defined(__DAVECC_SHARED_LIBC_ERRNO_INDIRECT__)
/* Shared-libc DSO objects: route errno through the main binary's CRT TLS
 * (see guest_libc.bzl).  CRT sources that define errno itself must not set
 * __DAVECC_SHARED_LIBC_ERRNO_INDIRECT__. */
#ifdef __cplusplus
extern "C" {
#endif
int* __davecc_errno_location(void);
#ifdef __cplusplus
}
#endif
#define errno (*__davecc_errno_location())
#elif defined(__DAVECC_NATIVE_DARWIN__)
#ifdef __cplusplus
extern "C" {
#endif
int* __error(void);
#ifdef __cplusplus
}
#endif
#define errno (*__error())
#elif defined(__DAVECC_HAS_TLS_THREAD_ERRNO__)
extern __thread int errno;
#else
extern int errno;
#endif

#endif /* __DAVECC__ */
#endif /* errno_h */
