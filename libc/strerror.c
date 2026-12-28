//
//  strerror.c
//  c_compiler
//
//  Created by David Allison on 6/20/22.
//  Copyright © 2022 David Allison. All rights reserved.
//

#include <string.h>
#include <errno.h>

char* strerror(int errnum) {
  switch (errnum) {
    case EDOM: return "Domain error";
    case EILSEQ: return "Illegal sequence";

    case ENOENT: return "No such file or directory";
    case ENOMEM: return "Out of memory";
    case EACCES: return "Permission denied";
    case ENODEV: return "No such device";
    case EMFILE: return "Too many open files";
    case EBUSY: return  "Device or resource busy";
    case EINVAL: return "Invalid argument";
    case ENOSPC: return "No space left on device";
    case EEXIST: return "File exists";
    case EAGAIN: return "Try again";
    case EIO: return "I/O error";
    case EINTR: return  "Interrupted system call";
    case ENOSYS: return "Function not implemented";
    case ESPIPE: return "Illegal seek";
    case ERANGE: return  "Range error";
    case EBADF: return  "Bad file number";
    case ENOEXEC: return  "Exec format error";
    case EUNKNOWN: return  "Unknown OS specific error";
    case EPERM: return "Operation not permitted";
    case ESRCH: return "No such process";
    case EDEADLK: return "Resource deadlock would occur";
    case ENOTDIR: return "Not a directory";
    case EISDIR: return "Is a directory";
    case ENAMETOOLONG: return "File name too long";
    case ENOTEMPTY: return "Directory not empty";
    case ELOOP: return "Too many symbolic links";
    case EROFS: return "Read-only file system";
    case EXDEV: return "Cross-device link";
    case ENOTSUP: return "Operation not supported";
    case EFBIG: return "File too large";
    case ENFILE: return "Too many open files in system";
    case EOVERFLOW: return "Value too large for defined data type";
    case EBADFD: return "File descriptor in bad state";
    case ESTRPIPE: return "Streams pipe error";
    case EIDRM: return "Identifier removed";
    case ENOMSG: return "No message of desired type";
    case EBADMSG: return "Bad message";
    case ENOSR: return "Out of streams resources";
    case ENOSTR: return "Not a stream";
    case EPROTO: return "Protocol error";
    case ETIME: return "Timer expired";
#if !defined(__6502__)
#ifdef ENOTBLK
    case ENOTBLK: return "Block device required";
#endif
#ifdef ENOTTY
    case ENOTTY: return "Inappropriate ioctl for device";
#endif
#ifdef ENXIO
    case ENXIO: return "No such device or address";
#endif
#ifdef E2BIG
    case E2BIG: return "Argument list too long";
#endif
#ifdef ECHILD
    case ECHILD: return "No child processes";
#endif
#ifdef EFAULT
    case EFAULT: return "Bad address";
#endif
#ifdef ETXTBSY
    case ETXTBSY: return "Text file busy";
#endif
#ifdef EMLINK
    case EMLINK: return "Too many links";
#endif
#ifdef EPIPE
    case EPIPE: return "Broken pipe";
#endif
#ifdef ENOLCK
    case ENOLCK: return "No locks available";
#endif
#ifdef ECHRNG
    case ECHRNG: return "Channel number out of range";
#endif
#ifdef EL2NSYNC
    case EL2NSYNC: return "Level 2 not synchronized";
#endif
#ifdef EL3HLT
    case EL3HLT: return "Level 3 halted";
#endif
#ifdef EL3RST
    case EL3RST: return "Level 3 reset";
#endif
#ifdef ELNRNG
    case ELNRNG: return "Link number out of range";
#endif
#ifdef EUNATCH
    case EUNATCH: return "Protocol driver not attached";
#endif
#ifdef ENOCSI
    case ENOCSI: return "No CSI structure available";
#endif
#ifdef EL2HLT
    case EL2HLT: return "Level 2 halted";
#endif
#ifdef EBADE
    case EBADE: return "Invalid exchange";
#endif
#ifdef EBADR
    case EBADR: return "Invalid request descriptor";
#endif
#ifdef EXFULL
    case EXFULL: return "Exchange full";
#endif
#ifdef ENOANO
    case ENOANO: return "No anode";
#endif
#ifdef EBADRQC
    case EBADRQC: return "Invalid request code";
#endif
#ifdef EBADSLT
    case EBADSLT: return "Invalid slot";
#endif
#ifdef EBFONT
    case EBFONT: return "Bad font file format";
#endif
#ifdef ENODATA
    case ENODATA: return "No data available";
#endif
#ifdef ENONET
    case ENONET: return "Machine is not on the network";
#endif
#ifdef ENOPKG
    case ENOPKG: return "Package not installed";
#endif
#ifdef EREMOTE
    case EREMOTE: return "Object is remote";
#endif
#ifdef ENOLINK
    case ENOLINK: return "Link has been severed";
#endif
#ifdef EADV
    case EADV: return "Advertise error";
#endif
#ifdef ESRMNT
    case ESRMNT: return "Srmount error";
#endif
#ifdef ECOMM
    case ECOMM: return "Communication error on send";
#endif
#ifdef EMULTIHOP
    case EMULTIHOP: return "Multihop attempted";
#endif
#ifdef EDOTDOT
    case EDOTDOT: return "RFS specific error";
#endif
#ifdef ENOTUNIQ
    case ENOTUNIQ: return "Name not unique on network";
#endif
#ifdef EREMCHG
    case EREMCHG: return "Remote address changed";
#endif
#ifdef ELIBACC
    case ELIBACC: return "Can not access a needed shared library";
#endif
#ifdef ELIBBAD
    case ELIBBAD: return "Accessing a corrupted shared library";
#endif
#ifdef ELIBSCN
    case ELIBSCN: return ".lib section in a.out corrupted";
#endif
#ifdef ELIBMAX
    case ELIBMAX: return "Attempting to link in too many shared libraries";
#endif
#ifdef ELIBEXEC
    case ELIBEXEC: return "Cannot exec a shared library directly";
#endif
#ifdef ERESTART
    case ERESTART: return "Interrupted system call should be restarted";
#endif
#ifdef EUSERS
    case EUSERS: return "Too many users";
#endif
#ifdef ENOTSOCK
    case ENOTSOCK: return "Socket operation on non-socket";
#endif
#ifdef EDESTADDRREQ
    case EDESTADDRREQ: return "Destination address required";
#endif
#ifdef EMSGSIZE
    case EMSGSIZE: return "Message too long";
#endif
#ifdef EPROTOTYPE
    case EPROTOTYPE: return "Protocol wrong type for socket";
#endif
#ifdef ENOPROTOOPT
    case ENOPROTOOPT: return "Protocol not available";
#endif
#ifdef EPROTONOSUPPORT
    case EPROTONOSUPPORT: return "Protocol not supported";
#endif
#ifdef ESOCKTNOSUPPORT
    case ESOCKTNOSUPPORT: return "Socket type not supported";
#endif
#ifdef EPFNOSUPPORT
    case EPFNOSUPPORT: return "Protocol family not supported";
#endif
#ifdef EAFNOSUPPORT
    case EAFNOSUPPORT: return "Address family not supported by protocol";
#endif
#ifdef EADDRINUSE
    case EADDRINUSE: return "Address already in use";
#endif
#ifdef EADDRNOTAVAIL
    case EADDRNOTAVAIL: return "Cannot assign requested address";
#endif
#ifdef ENETDOWN
    case ENETDOWN: return "Network is down";
#endif
#ifdef ENETUNREACH
    case ENETUNREACH: return "Network is unreachable";
#endif
#ifdef ENETRESET
    case ENETRESET: return "Network dropped connection on reset";
#endif
#ifdef ECONNABORTED
    case ECONNABORTED: return "Software caused connection abort";
#endif
#ifdef ECONNRESET
    case ECONNRESET: return "Connection reset by peer";
#endif
#ifdef ENOBUFS
    case ENOBUFS: return "No buffer space available";
#endif
#ifdef EISCONN
    case EISCONN: return "Transport endpoint is already connected";
#endif
#ifdef ENOTCONN
    case ENOTCONN: return "Transport endpoint is not connected";
#endif
#ifdef ESHUTDOWN
    case ESHUTDOWN: return "Cannot send after transport endpoint shutdown";
#endif
#ifdef ETOOMANYREFS
    case ETOOMANYREFS: return "Too many references: cannot splice";
#endif
#ifdef ETIMEDOUT
    case ETIMEDOUT: return "Connection timed out";
#endif
#ifdef ECONNREFUSED
    case ECONNREFUSED: return "Connection refused";
#endif
#ifdef EHOSTDOWN
    case EHOSTDOWN: return "Host is down";
#endif
#ifdef EHOSTUNREACH
    case EHOSTUNREACH: return "No route to host";
#endif
#ifdef EALREADY
    case EALREADY: return "Operation already in progress";
#endif
#ifdef EINPROGRESS
    case EINPROGRESS: return "Operation now in progress";
#endif
#ifdef ESTALE
    case ESTALE: return "Stale file handle";
#endif
#ifdef EUCLEAN
    case EUCLEAN: return "Structure needs cleaning";
#endif
#ifdef ENOTNAM
    case ENOTNAM: return "Not a XENIX named type file";
#endif
#ifdef ENAVAIL
    case ENAVAIL: return "No XENIX semaphores available";
#endif
#ifdef EISNAM
    case EISNAM: return "Is a named type file";
#endif
#ifdef EREMOTEIO
    case EREMOTEIO: return "Remote I/O error";
#endif
#ifdef EDQUOT
    case EDQUOT: return "Disk quota exceeded";
#endif
#ifdef ENOMEDIUM
    case ENOMEDIUM: return "No medium found";
#endif
#ifdef EMEDIUMTYPE
    case EMEDIUMTYPE: return "Wrong medium type";
#endif
#ifdef ECANCELED
    case ECANCELED: return "Operation canceled";
#endif
#ifdef ENOKEY
    case ENOKEY: return "Required key not available";
#endif
#ifdef EKEYEXPIRED
    case EKEYEXPIRED: return "Key has expired";
#endif
#ifdef EKEYREVOKED
    case EKEYREVOKED: return "Key has been revoked";
#endif
#ifdef EKEYREJECTED
    case EKEYREJECTED: return "Key was rejected by service";
#endif
#ifdef EOWNERDEAD
    case EOWNERDEAD: return "Owner died";
#endif
#ifdef ENOTRECOVERABLE
    case ENOTRECOVERABLE: return "State not recoverable";
#endif
#ifdef ERFKILL
    case ERFKILL: return "Operation not possible due to RF-kill";
#endif
#ifdef EHWPOISON
    case EHWPOISON: return "Memory page has hardware error";
#endif
#endif
    default: {
#if defined(__DAVECC_HAS_TLS_THREAD_ERRNO__)
      static __thread char buf[32];
#else
      static char buf[32];
#endif
      char* s = "Unknown error: ";
      char* p = buf;
      while (*s != '\0') {
        *p++ = *s++;
      }
      char buf2[10];
      s = &buf2[sizeof(buf2) - 1];
      *s-- = '\0';
      if (errnum == 0) {
        *s = '0';
      } else {
        while (errnum != 0) {
          char ch = (errnum % 10) + '0';
          *s-- = ch;
          errnum /= 10;
        }
        // We've gone one too far.
        s++;
      }
      // Append the number in decimal to the end of the buffer.
      while (*s != '\0') {
        *p++ = *s++;
      }
      *p++ = '\0';
      return buf;
    }
  }
}

#if !defined(__DAVECC_NATIVE_DARWIN__)
/* XSI strerror_r: used by __xpg_strerror_r and by DaveCC programs that
 * still compile against the historical int prototype. */
int __xpg_strerror_r(int errnum, char* buf, size_t buflen) {
  if (buf == NULL || buflen == 0) {
    return ERANGE;
  }
  const char* message = strerror(errnum);
  size_t length = strlen(message);
  if (length >= buflen) {
    memcpy(buf, message, buflen - 1);
    buf[buflen - 1] = '\0';
    return ERANGE;
  }
  memcpy(buf, message, length + 1);
  return 0;
}

/* GNU strerror_r: Linux binaries, including Chromium, expect a char*. */
char* strerror_r(int errnum, char* buf, size_t buflen) {
  const char* message = strerror(errnum);
  if (buf == NULL || buflen == 0) {
    return (char*)message;
  }
  size_t length = strlen(message);
  if (length >= buflen) {
    memcpy(buf, message, buflen - 1);
    buf[buflen - 1] = '\0';
    return buf;
  }
  memcpy(buf, message, length + 1);
  return buf;
}
#endif
