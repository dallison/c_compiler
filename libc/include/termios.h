#ifndef davecc_termios_h
#define davecc_termios_h

typedef unsigned tcflag_t;
typedef unsigned cc_t;
typedef unsigned speed_t;

#define NCCS 32

struct termios {
  tcflag_t c_iflag;
  tcflag_t c_oflag;
  tcflag_t c_cflag;
  tcflag_t c_lflag;
  cc_t c_cc[NCCS];
};

#define ECHO 0000010
#define ICANON 0000002
#define ISIG 0000001
#define ECHOE 0000020
#define ECHOK 0000040
#define ECHONL 0000100
#define ECHOCTL 0001000
#define ECHOPRT 0002000
#define ECHOKE 0004000
#define IEXTEN 0100000
#define XCASE 0000004
#define ICRNL 0000400
#define IGNCR 0000200
#define INLCR 0000100
#define OLCUC 0000002
#define OCRNL 0000010
#define ONLRET 0000040
#define XTABS 0014000
#define VMIN 6
#define VTIME 5

/* tcsetattr() optional_actions (Linux UAPI). */
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2

#ifdef __cplusplus
extern "C" {
#endif

int tcgetattr(int fd, struct termios* termios);
int tcsetattr(int fd, int actions, const struct termios* termios);

#ifdef __cplusplus
}
#endif

#endif
