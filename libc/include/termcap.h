#ifndef davecc_termcap_h
#define davecc_termcap_h

#ifdef __cplusplus
extern "C" {
#endif

/* BSD termcap.  tgetent() fills bp with the resolved entry (at least 2048
 * bytes).  Lookup is TERMCAP (path or inline entry), then /etc/termcap.
 * tc= inheritance is expanded; the leftmost capability wins. */

extern char PC;
extern char* BC;
extern char* UP;
extern short ospeed;

int tgetent(char* bp, const char* name);
int tgetflag(const char* id);
int tgetnum(const char* id);
char* tgetstr(const char* id, char** area);
char* tgoto(const char* cm, int destcol, int destline);
int tputs(const char* str, int affcnt, int (*putc)(int));

#ifdef __cplusplus
}
#endif

#endif
