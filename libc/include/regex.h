#ifndef davecc_regex_h
#define davecc_regex_h

#include <stddef.h>
#include <sys/types.h>

/* Layout matches glibc's struct re_pattern_buffer so prebuilt Linux
 * binaries and native DaveOS programs share one regex_t. */
typedef unsigned long int reg_syntax_t;

typedef struct re_pattern_buffer {
  unsigned char* buffer;
  unsigned long int allocated;
  unsigned long int used;
  reg_syntax_t syntax;
  char* fastmap;
  unsigned char* translate;
  size_t re_nsub;
  unsigned int can_be_null : 1;
  unsigned int regs_allocated : 2;
  unsigned int fastmap_accurate : 1;
  unsigned int no_sub : 1;
  unsigned int not_bol : 1;
  unsigned int not_eol : 1;
  unsigned int newline_anchor : 1;
} regex_t;

/* glibc aarch64 keeps the default 32-bit regoff_t. */
typedef int regoff_t;

typedef struct {
  regoff_t rm_so;
  regoff_t rm_eo;
} regmatch_t;

#define REG_EXTENDED 1
#define REG_ICASE 2
#define REG_NEWLINE 4
#define REG_NOSUB 8

#define REG_NOTBOL 1
#define REG_NOTEOL 2

#define REG_NOMATCH 1
#define REG_BADPAT 2
#define REG_ECOLLATE 3
#define REG_ECTYPE 4
#define REG_EESCAPE 5
#define REG_ESUBREG 6
#define REG_EBRACK 7
#define REG_EPAREN 8
#define REG_EBRACE 9
#define REG_BADBR 10
#define REG_ERANGE 11
#define REG_ESPACE 12
#define REG_BADRPT 13

#define RE_BACKSLASH_ESCAPE_IN_LISTS ((unsigned long int)1)
#define RE_BK_PLUS_QM (RE_BACKSLASH_ESCAPE_IN_LISTS << 1)
#define RE_CHAR_CLASSES (RE_BK_PLUS_QM << 1)
#define RE_CONTEXT_INDEP_ANCHORS (RE_CHAR_CLASSES << 1)
#define RE_CONTEXT_INDEP_OPS (RE_CONTEXT_INDEP_ANCHORS << 1)
#define RE_CONTEXT_INVALID_OPS (RE_CONTEXT_INDEP_OPS << 1)
#define RE_DOT_NEWLINE (RE_CONTEXT_INVALID_OPS << 1)
#define RE_DOT_NOT_NULL (RE_DOT_NEWLINE << 1)
#define RE_HAT_LISTS_NOT_NEWLINE (RE_DOT_NOT_NULL << 1)
#define RE_INTERVALS (RE_HAT_LISTS_NOT_NEWLINE << 1)
#define RE_LIMITED_OPS (RE_INTERVALS << 1)
#define RE_NEWLINE_ALT (RE_LIMITED_OPS << 1)
#define RE_NO_BK_BRACES (RE_NEWLINE_ALT << 1)
#define RE_NO_BK_PARENS (RE_NO_BK_BRACES << 1)
#define RE_NO_BK_REFS (RE_NO_BK_PARENS << 1)
#define RE_NO_BK_VBAR (RE_NO_BK_REFS << 1)
#define RE_NO_EMPTY_RANGES (RE_NO_BK_VBAR << 1)
#define RE_UNMATCHED_RIGHT_PAREN_ORD (RE_NO_EMPTY_RANGES << 1)
#define RE_NO_POSIX_BACKTRACKING (RE_UNMATCHED_RIGHT_PAREN_ORD << 1)
#define RE_NO_GNU_OPS (RE_NO_POSIX_BACKTRACKING << 1)
#define RE_DEBUG (RE_NO_GNU_OPS << 1)
#define RE_INVALID_INTERVAL_ORD (RE_DEBUG << 1)
#define RE_ICASE (RE_INVALID_INTERVAL_ORD << 1)
#define RE_CARET_ANCHORS_HERE (RE_ICASE << 1)
#define RE_CONTEXT_INVALID_DUP (RE_CARET_ANCHORS_HERE << 1)
#define RE_NO_SUB (RE_CONTEXT_INVALID_DUP << 1)

#define RE_SYNTAX_EMACS 0
#define RE_SYNTAX_POSIX_BASIC 16843462UL
#define RE_SYNTAX_POSIX_EXTENDED 242428UL
#define RE_SYNTAX_GREP 68166UL
#define RE_SYNTAX_EGREP 2341468UL
#define RE_SYNTAX_SED RE_SYNTAX_POSIX_BASIC

#define REGS_UNALLOCATED 0
#define REGS_REALLOCATE 1
#define REGS_FIXED 2

struct re_registers {
  unsigned num_regs;
  regoff_t* start;
  regoff_t* end;
};

#ifdef __cplusplus
extern "C" {
#endif

int regcomp(regex_t* preg, const char* pattern, int cflags);
int regexec(const regex_t* preg, const char* string, size_t nmatch,
            regmatch_t* pmatch, int eflags);
size_t regerror(int errcode, const regex_t* preg, char* errbuf, size_t errbuf_size);
void regfree(regex_t* preg);

extern reg_syntax_t re_syntax_options;
reg_syntax_t re_set_syntax(reg_syntax_t syntax);
const char* re_compile_pattern(const char* pattern, size_t length,
                               struct re_pattern_buffer* buffer);
int re_search(struct re_pattern_buffer* buffer, const char* string, int length,
              int start, int range, struct re_registers* regs);
int re_match(struct re_pattern_buffer* buffer, const char* string, int length,
             int start, struct re_registers* regs);
char* re_comp(const char* pattern);
int re_exec(const char* string);

#ifdef __cplusplus
}
#endif

#endif
