#ifndef davecc_term_h
#define davecc_term_h

#ifdef __cplusplus
extern "C" {
#endif

/* X/Open terminfo, answered from the termcap database (/etc/termcap,
 * TERMCAP).  Capability strings use termcap % encoding; tparm expands
 * that and terminfo %p sequences.  Pointers from tigetstr stay valid
 * until the next setupterm. */

#define OK 0
#define ERR (-1)

int setupterm(char* term, int fildes, int* errret);
char* tigetstr(char* capname);
int tigetflag(char* capname);
int tigetnum(char* capname);
char* tparm(const char* str, ...);

#ifdef __cplusplus
}
#endif

#endif
