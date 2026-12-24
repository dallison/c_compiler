// GNU regex ABI used by prebuilt Linux utilities. Compiled only into
// libcdaveos.so. Matching is the POSIX engine in regex.c.

#include <regex.h>
#include <stdlib.h>
#include <string.h>

reg_syntax_t re_syntax_options = RE_SYNTAX_EMACS;

static regex_t re_compat_buf;

reg_syntax_t re_set_syntax(reg_syntax_t syntax) {
  reg_syntax_t previous = re_syntax_options;
  re_syntax_options = syntax;
  return previous;
}

static int syntax_cflags(reg_syntax_t syntax) {
  int cflags = 0;
  if ((syntax & RE_NO_BK_PARENS) != 0 || (syntax & RE_CONTEXT_INDEP_OPS) != 0) {
    cflags |= REG_EXTENDED;
  }
  if ((syntax & RE_ICASE) != 0) cflags |= REG_ICASE;
  if ((syntax & RE_DOT_NEWLINE) == 0) cflags |= REG_NEWLINE;
  if ((syntax & RE_NO_SUB) != 0) cflags |= REG_NOSUB;
  return cflags;
}

static char* copy_bytes(const char* src, size_t length) {
  char* out = (char*)malloc(length + 1);
  if (out == NULL) return NULL;
  if (length != 0 && src != NULL) memcpy(out, src, length);
  out[length] = '\0';
  return out;
}

static void fill_fastmap(struct re_pattern_buffer* buf) {
  if (buf->fastmap == NULL) return;
  memset(buf->fastmap, 1, 256);
  buf->fastmap_accurate = 1;
}

const char* re_compile_pattern(const char* pattern, size_t length,
                               struct re_pattern_buffer* buffer) {
  char* text;
  int err;
  if (buffer == NULL || pattern == NULL) return "invalid argument";
  if (buffer->buffer != NULL) {
    free(buffer->buffer);
    buffer->buffer = NULL;
  }
  text = copy_bytes(pattern, length);
  if (text == NULL) return "out of memory";
  buffer->syntax = re_syntax_options;
  err = regcomp(buffer, text, syntax_cflags(re_syntax_options));
  free(text);
  if (err != 0) {
    static char msg[64];
    (void)regerror(err, buffer, msg, sizeof msg);
    return msg;
  }
  fill_fastmap(buffer);
  return NULL;
}

static void store_regs(struct re_registers* regs, regex_t* preg,
                       const char* string, int start_off) {
  regmatch_t match[10];
  unsigned i;
  unsigned n;
  if (regs == NULL) return;
  n = (unsigned)preg->re_nsub + 1;
  if (n > 10) n = 10;
  if (regs->num_regs < n || regs->start == NULL || regs->end == NULL) {
    regoff_t* start = (regoff_t*)realloc(regs->start, n * sizeof(regoff_t));
    regoff_t* end = (regoff_t*)realloc(regs->end, n * sizeof(regoff_t));
    if (start == NULL || end == NULL) {
      free(start);
      return;
    }
    regs->start = start;
    regs->end = end;
    regs->num_regs = n;
  }
  if (regexec(preg, string, n, match, 0) != 0) return;
  for (i = 0; i < n; i++) {
    regs->start[i] = match[i].rm_so < 0 ? -1 : match[i].rm_so + start_off;
    regs->end[i] = match[i].rm_eo < 0 ? -1 : match[i].rm_eo + start_off;
  }
  (void)string;
}

int re_match(struct re_pattern_buffer* buffer, const char* string, int length,
             int start, struct re_registers* regs) {
  char* text;
  regmatch_t match;
  int eflags = 0;
  if (buffer == NULL || string == NULL || start < 0 || start > length) return -2;
  text = copy_bytes(string, (size_t)length);
  if (text == NULL) return -2;
  if (start > 0) eflags |= REG_NOTBOL;
  if (regexec(buffer, text + start, 1, &match, eflags) != 0 || match.rm_so != 0) {
    free(text);
    return -1;
  }
  store_regs(regs, buffer, text + start, start);
  free(text);
  return match.rm_eo;
}

int re_search(struct re_pattern_buffer* buffer, const char* string, int length,
              int start, int range, struct re_registers* regs) {
  char* text;
  int pos;
  int stop;
  int step;
  if (buffer == NULL || string == NULL || length < 0) return -2;
  if (start < 0) start = 0;
  if (start > length) return -1;
  text = copy_bytes(string, (size_t)length);
  if (text == NULL) return -2;
  step = range < 0 ? -1 : 1;
  stop = start + range;
  if (stop < 0) stop = 0;
  if (stop > length) stop = length;
  pos = start;
  for (;;) {
    regmatch_t match;
    int eflags = pos > 0 ? REG_NOTBOL : 0;
    if (regexec(buffer, text + pos, 1, &match, eflags) == 0) {
      int found = pos + match.rm_so;
      store_regs(regs, buffer, text + pos, pos);
      free(text);
      return found;
    }
    if (pos == stop) break;
    pos += step;
    if ((step > 0 && pos > stop) || (step < 0 && pos < stop)) break;
  }
  free(text);
  return -1;
}

char* re_comp(const char* pattern) {
  if (pattern == NULL) return "invalid argument";
  re_syntax_options = RE_SYNTAX_EMACS;
  return (char*)re_compile_pattern(pattern, strlen(pattern), &re_compat_buf);
}

int re_exec(const char* string) {
  if (string == NULL) return 0;
  return re_search(&re_compat_buf, string, (int)strlen(string), 0,
                   (int)strlen(string), NULL) >= 0;
}
