#ifndef davecc_sys_ioctl_h
#define davecc_sys_ioctl_h

// Native Darwin already provides winsize and the ioctl request numbers in the
// SDK header.  Defining them here as well collides with <sys/ttycom.h> (pulled
// in by <util.h>) and the Linux request numbers are wrong on macOS.
#if defined(__APPLE__)
#include_next <sys/ioctl.h>
#else

struct winsize {
  unsigned short ws_row;
  unsigned short ws_col;
  unsigned short ws_xpixel;
  unsigned short ws_ypixel;
};

#define TIOCSCTTY 0x540E
#define TIOCGPGRP 0x540F
#define TIOCSPGRP 0x5410
#define TIOCGWINSZ 0x5413
#define TIOCGSID 0x5429
#define TIOCSWINSZ 0x5414
/* DaveOS: the focused terminal's pty master. Nonzero claims it. */
#define TIOCFOCUS 0x5422
#ifndef FIONREAD
#define FIONREAD 0x541B
#endif
#ifndef FIONBIO
#define FIONBIO 0x5421
#endif
#ifndef BLKRRPART
#define BLKRRPART 0x125f
#endif
#ifndef BLKFLSBUF
#define BLKFLSBUF 0x1261
#endif
#ifndef BLKSSZGET
#define BLKSSZGET 0x1268
#endif
#ifndef BLKGETSIZE64
#define BLKGETSIZE64 0x80081272
#endif

#ifdef __cplusplus
extern "C" {
#endif

int ioctl(int fd, unsigned long request, ...);

#ifdef __cplusplus
}
#endif

#endif  // !__APPLE__
#endif
