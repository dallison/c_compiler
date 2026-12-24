#include <ctype.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>

/* Backtracking matcher for a POSIX subset.
 * Basic and extended patterns: concatenation, alternation, groups,
 * ., *, +, ?, {n,m}, ^, $, character classes, and backreferences \1
 * through \9. A backreference names a group that has already closed.
 * REG_ICASE folds ASCII letters. REG_NEWLINE makes . miss a newline and
 * lets ^ and $ match at line edges. A quantifier takes at most 128
 * repetitions, and a match that nests more than 800 calls fails as a
 * non-match. */

enum {
  RE_CHAR = 1,
  RE_ANY,
  RE_CLASS,
  RE_BOL,
  RE_EOL,
  RE_ALT,
  RE_REP,
  RE_CAT,
  RE_CAP,
  RE_CAPEND,
  RE_BACK
};

enum { RE_FOLLOW_REP = -2, RE_REP_MAX = 128, RE_DEPTH_MAX = 800, RE_CAPS = 10 };

typedef struct {
  unsigned char op;
  unsigned char ch;
  unsigned char cap;
  unsigned char nmin;
  unsigned char nmax;
  unsigned char bits[32];
  short a;
  short b;
  short next;
} ReNode;

typedef struct {
  int root;
  int nsub;
  int cflags;
  int nnodes;
  ReNode* nodes;
} Prog;

typedef struct {
  int self;
  int atom;
  int follow;
  int taken;
  int nmin;
  int nmax;
  const char* last_sp;
} RepFrame;

typedef struct {
  const ReNode* ns;
  const char* base;
  const char* end;
  int eflags;
  int cflags;
  int depth;
  int nrep;
  RepFrame reps[16];
  regoff_t caps[RE_CAPS * 2];
} Exec;

typedef struct {
  ReNode* nodes;
  int used;
  int cap;
  int nsub;
  int err;
  unsigned closed;
  int extended;
  int icase;
  const char* p;
} Comp;

static int match_node(Exec* e, int idx, const char* s, const char** out);
static int follow(Exec* e, int nxt, const char* s, const char** out);
static int rep_after(Exec* e, RepFrame* f, const char* s, const char** out);

static unsigned char fold_byte(unsigned char ch) {
  if (ch >= 'A' && ch <= 'Z') return (unsigned char)(ch - 'A' + 'a');
  return ch;
}

static int new_node(Comp* c, int op) {
  if (c->err) return -1;
  if (c->used >= c->cap) {
    int ncap = c->cap == 0 ? 32 : c->cap * 2;
    ReNode* grown;
    if (ncap > 256) {
      c->err = REG_ESPACE;
      return -1;
    }
    grown = realloc(c->nodes, (size_t)ncap * sizeof(ReNode));
    if (grown == NULL) {
      c->err = REG_ESPACE;
      return -1;
    }
    c->nodes = grown;
    c->cap = ncap;
  }
  {
    int idx = c->used++;
    ReNode* node = &c->nodes[idx];
    memset(node, 0, sizeof(*node));
    node->op = (unsigned char)op;
    node->a = -1;
    node->b = -1;
    node->next = -1;
    return idx;
  }
}

static int append_node(Comp* c, int chain, int atom) {
  int cat;
  if (c->err) return -1;
  if (atom < 0) return chain;
  if (chain < 0) return atom;
  cat = new_node(c, RE_CAT);
  if (cat < 0) return -1;
  c->nodes[cat].a = (short)chain;
  c->nodes[cat].b = (short)atom;
  return cat;
}

static void set_bit(Comp* c, int node, unsigned char ch) {
  c->nodes[node].bits[ch >> 3] =
      (unsigned char)(c->nodes[node].bits[ch >> 3] | (unsigned char)(1u << (ch & 7)));
  if (c->icase) {
    unsigned char other = ch;
    if (ch >= 'A' && ch <= 'Z') other = (unsigned char)(ch - 'A' + 'a');
    else if (ch >= 'a' && ch <= 'z') other = (unsigned char)(ch - 'a' + 'A');
    c->nodes[node].bits[other >> 3] =
        (unsigned char)(c->nodes[node].bits[other >> 3] |
                        (unsigned char)(1u << (other & 7)));
  }
}

static int at_end(Comp* c, int in_group) {
  char ch = *c->p;
  if (ch == '\0') return 1;
  if (c->extended && ch == '|') return 1;
  if (!c->extended && ch == '\\' && c->p[1] == '|') return 1;
  if (in_group && c->extended && ch == ')') return 1;
  if (in_group && !c->extended && ch == '\\' && c->p[1] == ')') return 1;
  return 0;
}

static int dollar_anchor(Comp* c) {
  const char* p = c->p + 1;
  if (*p == '\0') return 1;
  if (c->extended && (*p == '|' || *p == ')')) return 1;
  if (!c->extended && *p == '\\' && (p[1] == '|' || p[1] == ')')) return 1;
  return 0;
}

static int ctype_named(const char* name, int ch) {
  if (strcmp(name, "alnum") == 0) return isalnum(ch);
  if (strcmp(name, "alpha") == 0) return isalpha(ch);
  if (strcmp(name, "blank") == 0) return isblank(ch);
  if (strcmp(name, "cntrl") == 0) return iscntrl(ch);
  if (strcmp(name, "digit") == 0) return isdigit(ch);
  if (strcmp(name, "graph") == 0) return isgraph(ch);
  if (strcmp(name, "lower") == 0) return islower(ch);
  if (strcmp(name, "print") == 0) return isprint(ch);
  if (strcmp(name, "punct") == 0) return ispunct(ch);
  if (strcmp(name, "space") == 0) return isspace(ch);
  if (strcmp(name, "upper") == 0) return isupper(ch);
  if (strcmp(name, "xdigit") == 0) return isxdigit(ch);
  return -1;
}

static int fill_named_class(Comp* c, int node, const char* name) {
  int ch;
  int hit = 0;
  for (ch = 0; ch < 256; ch++) {
    int m = ctype_named(name, ch);
    if (m < 0) {
      c->err = REG_ECTYPE;
      return -1;
    }
    if (m) {
      set_bit(c, node, (unsigned char)ch);
      hit = 1;
    }
  }
  (void)hit;
  return 0;
}

static int parse_class(Comp* c) {
  int node;
  int neg = 0;
  int have = 0;
  unsigned char last = 0;
  c->p++;
  node = new_node(c, RE_CLASS);
  if (node < 0) return -1;
  if (*c->p == '^') {
    neg = 1;
    c->p++;
  }
  c->nodes[node].ch = (unsigned char)neg;
  if (*c->p == ']') {
    set_bit(c, node, ']');
    c->p++;
  }
  while (*c->p != '\0' && *c->p != ']') {
    unsigned char a;
    if (c->p[0] == '[' && c->p[1] == ':') {
      char name[16];
      size_t n = 0;
      const char* start = c->p + 2;
      const char* q = start;
      while (*q != '\0' && !(q[0] == ':' && q[1] == ']')) {
        if (n + 1 >= sizeof name) {
          c->err = REG_ECTYPE;
          return -1;
        }
        name[n++] = *q++;
      }
      if (q[0] != ':' || q[1] != ']') {
        c->err = REG_ECTYPE;
        return -1;
      }
      name[n] = '\0';
      if (fill_named_class(c, node, name) < 0) return -1;
      c->p = q + 2;
      have = 0;
      continue;
    }
    if (c->p[0] == '[' && (c->p[1] == '.' || c->p[1] == '=')) {
      /* Collating elements and equivalence classes need locale data. */
      c->err = REG_ECOLLATE;
      return -1;
    }
    if (*c->p == '\\') {
      c->p++;
      if (*c->p == '\0') {
        c->err = REG_EESCAPE;
        return -1;
      }
      a = (unsigned char)*c->p;
      c->p++;
      set_bit(c, node, a);
      last = a;
      have = 1;
      continue;
    }
    if (*c->p == '-' && have && c->p[1] != '\0' && c->p[1] != ']') {
      unsigned char b = (unsigned char)c->p[1];
      int k;
      if (b == '\\') {
        if (c->p[2] == '\0') {
          c->err = REG_EESCAPE;
          return -1;
        }
        b = (unsigned char)c->p[2];
        c->p += 3;
      } else {
        c->p += 2;
      }
      if (last > b) {
        c->err = REG_ERANGE;
        return -1;
      }
      for (k = last; k <= (int)b; k++) set_bit(c, node, (unsigned char)k);
      have = 0;
      continue;
    }
    a = (unsigned char)*c->p;
    set_bit(c, node, a);
    last = a;
    have = 1;
    c->p++;
  }
  if (*c->p != ']') {
    c->err = REG_EBRACK;
    return -1;
  }
  c->p++;
  return node;
}

static int parse_alt(Comp* c, int in_group);

static int parse_atom(Comp* c, int at_begin) {
  char ch = *c->p;
  if (ch == '\0') {
    c->err = REG_BADPAT;
    return -1;
  }
  if (c->extended && (ch == '*' || ch == '+' || ch == '?' || ch == '{')) {
    c->err = REG_BADRPT;
    return -1;
  }
  if (!c->extended && ch == '*') {
    c->err = REG_BADRPT;
    return -1;
  }
  if (!c->extended && ch == '\\' &&
      (c->p[1] == '+' || c->p[1] == '?' || c->p[1] == '{')) {
    c->err = REG_BADRPT;
    return -1;
  }
  if (c->extended && ch == ')') {
    c->err = REG_EPAREN;
    return -1;
  }
  if (!c->extended && ch == '\\' && c->p[1] == ')') {
    c->err = REG_EPAREN;
    return -1;
  }
  if (ch == '^') {
    int node = new_node(c, at_begin ? RE_BOL : RE_CHAR);
    c->p++;
    if (node < 0) return -1;
    if (!at_begin) c->nodes[node].ch = '^';
    return node;
  }
  if (ch == '$') {
    int node;
    if (dollar_anchor(c)) {
      c->p++;
      return new_node(c, RE_EOL);
    }
    c->p++;
    node = new_node(c, RE_CHAR);
    if (node < 0) return -1;
    c->nodes[node].ch = '$';
    return node;
  }
  if (ch == '.') {
    c->p++;
    return new_node(c, RE_ANY);
  }
  if (ch == '[') return parse_class(c);
  if (c->extended && ch == '(') {
    int capn;
    int body;
    int open;
    int end;
    c->p++;
    if (c->nsub >= 9) {
      c->err = REG_EPAREN;
      return -1;
    }
    capn = ++c->nsub;
    body = parse_alt(c, 1);
    if (c->err) return -1;
    if (*c->p != ')') {
      c->err = REG_EPAREN;
      return -1;
    }
    c->p++;
    open = new_node(c, RE_CAP);
    end = new_node(c, RE_CAPEND);
    if (open < 0 || end < 0) return -1;
    c->nodes[open].cap = (unsigned char)capn;
    c->nodes[end].cap = (unsigned char)capn;
    c->closed |= 1u << capn;
    return append_node(c, append_node(c, open, body), end);
  }
  if (!c->extended && ch == '\\' && c->p[1] == '(') {
    int capn;
    int body;
    int open;
    int end;
    c->p += 2;
    if (c->nsub >= 9) {
      c->err = REG_EPAREN;
      return -1;
    }
    capn = ++c->nsub;
    body = parse_alt(c, 1);
    if (c->err) return -1;
    if (!(c->p[0] == '\\' && c->p[1] == ')')) {
      c->err = REG_EPAREN;
      return -1;
    }
    c->p += 2;
    open = new_node(c, RE_CAP);
    end = new_node(c, RE_CAPEND);
    if (open < 0 || end < 0) return -1;
    c->nodes[open].cap = (unsigned char)capn;
    c->nodes[end].cap = (unsigned char)capn;
    c->closed |= 1u << capn;
    return append_node(c, append_node(c, open, body), end);
  }
  if (ch == '\\') {
    int node;
    c->p++;
    if (*c->p == '\0') {
      c->err = REG_EESCAPE;
      return -1;
    }
    if (*c->p >= '1' && *c->p <= '9') {
      int n = *c->p - '0';
      if (n > c->nsub || (c->closed & (1u << n)) == 0) {
        c->err = REG_ESUBREG;
        return -1;
      }
      c->p++;
      node = new_node(c, RE_BACK);
      if (node < 0) return -1;
      c->nodes[node].cap = (unsigned char)n;
      return node;
    }
    node = new_node(c, RE_CHAR);
    if (node < 0) return -1;
    c->nodes[node].ch = (unsigned char)*c->p;
    c->p++;
    return node;
  }
  {
    int node = new_node(c, RE_CHAR);
    if (node < 0) return -1;
    c->nodes[node].ch = (unsigned char)ch;
    c->p++;
    return node;
  }
}

static int take_brace(Comp* c, int* nmin, int* nmax) {
  int n = 0;
  int m = 0;
  int unbounded = 0;
  int any = 0;
  if (c->extended) {
    if (*c->p != '{') return 0;
    c->p++;
  } else {
    if (!(c->p[0] == '\\' && c->p[1] == '{')) return 0;
    c->p += 2;
  }
  while (*c->p >= '0' && *c->p <= '9') {
    n = n * 10 + (*c->p - '0');
    any = 1;
    if (n > RE_REP_MAX) {
      c->err = REG_BADBR;
      return -1;
    }
    c->p++;
  }
  if (!any) {
    c->err = REG_BADBR;
    return -1;
  }
  m = n;
  if (*c->p == ',') {
    c->p++;
    if (*c->p == '}' || (!c->extended && c->p[0] == '\\' && c->p[1] == '}')) {
      unbounded = 1;
      m = 255;
    } else {
      m = 0;
      any = 0;
      while (*c->p >= '0' && *c->p <= '9') {
        m = m * 10 + (*c->p - '0');
        any = 1;
        if (m > RE_REP_MAX) {
          c->err = REG_BADBR;
          return -1;
        }
        c->p++;
      }
      if (!any) {
        c->err = REG_BADBR;
        return -1;
      }
    }
  }
  if (c->extended) {
    if (*c->p != '}') {
      c->err = REG_BADBR;
      return -1;
    }
    c->p++;
  } else {
    if (!(c->p[0] == '\\' && c->p[1] == '}')) {
      c->err = REG_BADBR;
      return -1;
    }
    c->p += 2;
  }
  if (!unbounded && m < n) {
    c->err = REG_BADBR;
    return -1;
  }
  *nmin = n;
  *nmax = m;
  return 1;
}

static int wrap_rep(Comp* c, int atom, int nmin, int nmax) {
  int rep;
  if (c->err) return -1;
  if (nmax == 0) return -1;
  if (nmin == 1 && nmax == 1) return atom;
  rep = new_node(c, RE_REP);
  if (rep < 0) return -1;
  c->nodes[rep].a = (short)atom;
  c->nodes[rep].nmin = (unsigned char)nmin;
  c->nodes[rep].nmax = (unsigned char)nmax;
  return rep;
}

static int parse_dup(Comp* c, int at_begin) {
  int atom = parse_atom(c, at_begin);
  int nmin = 0;
  int nmax = 0;
  int kind;
  if (c->err || atom < 0) return atom;
  if (c->extended && *c->p == '*') {
    c->p++;
    return wrap_rep(c, atom, 0, 255);
  }
  if (c->extended && *c->p == '+') {
    c->p++;
    return wrap_rep(c, atom, 1, 255);
  }
  if (c->extended && *c->p == '?') {
    c->p++;
    return wrap_rep(c, atom, 0, 1);
  }
  if (!c->extended && *c->p == '*') {
    c->p++;
    return wrap_rep(c, atom, 0, 255);
  }
  if (!c->extended && c->p[0] == '\\' && c->p[1] == '+') {
    c->p += 2;
    return wrap_rep(c, atom, 1, 255);
  }
  if (!c->extended && c->p[0] == '\\' && c->p[1] == '?') {
    c->p += 2;
    return wrap_rep(c, atom, 0, 1);
  }
  kind = take_brace(c, &nmin, &nmax);
  if (kind < 0) return -1;
  if (kind == 0) return atom;
  return wrap_rep(c, atom, nmin, nmax);
}

static int parse_concat(Comp* c, int in_group) {
  int chain = -1;
  int at_begin = 1;
  while (!at_end(c, in_group)) {
    int atom = parse_dup(c, at_begin);
    at_begin = 0;
    if (c->err) return -1;
    chain = append_node(c, chain, atom);
    if (c->err) return -1;
  }
  return chain;
}

static int parse_alt(Comp* c, int in_group) {
  int left = parse_concat(c, in_group);
  if (c->err) return -1;
  for (;;) {
    int bre = !c->extended && c->p[0] == '\\' && c->p[1] == '|';
    int ere = c->extended && c->p[0] == '|';
    int right;
    int alt;
    if (!bre && !ere) break;
    c->p += bre ? 2 : 1;
    right = parse_concat(c, in_group);
    if (c->err) return -1;
    alt = new_node(c, RE_ALT);
    if (alt < 0) return -1;
    c->nodes[alt].a = (short)left;
    c->nodes[alt].b = (short)right;
    left = alt;
  }
  return left;
}

static void thread_node(Comp* c, int idx, int cont) {
  ReNode* n;
  if (idx < 0) return;
  n = &c->nodes[idx];
  if (n->op == RE_CAT) {
    if (n->b < 0) {
      thread_node(c, n->a, cont);
    } else {
      thread_node(c, n->b, cont);
      thread_node(c, n->a, n->b);
    }
    n->next = (short)cont;
    return;
  }
  if (n->op == RE_ALT) {
    n->next = (short)cont;
    thread_node(c, n->a, cont);
    thread_node(c, n->b, cont);
    return;
  }
  if (n->op == RE_REP) {
    n->next = (short)cont;
    thread_node(c, n->a, RE_FOLLOW_REP);
    return;
  }
  n->next = (short)cont;
}

static int follow(Exec* e, int nxt, const char* s, const char** out) {
  if (nxt >= 0) return match_node(e, nxt, s, out);
  if (nxt == RE_FOLLOW_REP) {
    if (e->nrep <= 0) return 0;
    return rep_after(e, &e->reps[e->nrep - 1], s, out);
  }
  *out = s;
  return 1;
}

static int rep_after(Exec* e, RepFrame* f, const char* s, const char** out) {
  int result = 0;
  int can;
  if (e->depth >= RE_DEPTH_MAX) return 0;
  e->depth++;
  can = f->taken < f->nmax && f->atom >= 0;
  if (can && f->last_sp == s && f->taken >= f->nmin) can = 0;
  if (can) {
    int prev = f->taken;
    const char* prev_sp = f->last_sp;
    regoff_t saved[RE_CAPS * 2];
    int atom = f->atom;
    memcpy(saved, e->caps, sizeof saved);
    f->taken = prev + 1;
    f->last_sp = s;
    if (match_node(e, atom, s, out)) {
      result = 1;
    } else {
      memcpy(e->caps, saved, sizeof saved);
      f->taken = prev;
      f->last_sp = prev_sp;
    }
  }
  if (!result && f->taken >= f->nmin) {
    int follow_to = f->follow;
    int self = f->self;
    int top = e->nrep;
    e->nrep = self;
    result = follow(e, follow_to, s, out);
    e->nrep = top;
  }
  e->depth--;
  return result;
}

static int match_node(Exec* e, int idx, const char* s, const char** out) {
  const ReNode* n;
  int result = 0;
  if (idx < 0) {
    *out = s;
    return 1;
  }
  if (e->depth >= RE_DEPTH_MAX) return 0;
  e->depth++;
  n = &e->ns[idx];
  if (n->op == RE_CHAR) {
    unsigned char got;
    unsigned char want;
    if (s >= e->end) {
      result = 0;
    } else {
      got = (unsigned char)*s;
      want = n->ch;
      if (e->cflags & REG_ICASE) {
        got = fold_byte(got);
        want = fold_byte(want);
      }
      if (got != want) result = 0;
      else result = follow(e, n->next, s + 1, out);
    }
  } else if (n->op == RE_ANY) {
    if (s >= e->end) result = 0;
    else if ((e->cflags & REG_NEWLINE) && *s == '\n') result = 0;
    else result = follow(e, n->next, s + 1, out);
  } else if (n->op == RE_CLASS) {
    unsigned char got;
    int in;
    if (s >= e->end) {
      result = 0;
    } else {
      got = (unsigned char)*s;
      if ((e->cflags & REG_NEWLINE) && got == '\n' && n->ch) {
        result = 0;
      } else {
        in = (n->bits[got >> 3] >> (got & 7)) & 1;
        if (n->ch) in = !in;
        if (!in) result = 0;
        else result = follow(e, n->next, s + 1, out);
      }
    }
  } else if (n->op == RE_BOL) {
    int ok = 0;
    if (s == e->base) {
      if ((e->eflags & REG_NOTBOL) == 0) ok = 1;
    } else if ((e->cflags & REG_NEWLINE) && s > e->base && s[-1] == '\n') {
      ok = 1;
    }
    if (!ok) result = 0;
    else result = follow(e, n->next, s, out);
  } else if (n->op == RE_EOL) {
    int ok = 0;
    if (s == e->end) {
      if ((e->eflags & REG_NOTEOL) == 0) ok = 1;
    } else if ((e->cflags & REG_NEWLINE) && s < e->end && *s == '\n') {
      ok = 1;
    }
    if (!ok) result = 0;
    else result = follow(e, n->next, s, out);
  } else if (n->op == RE_ALT) {
    regoff_t saved[RE_CAPS * 2];
    regoff_t caps1[RE_CAPS * 2];
    const char* o1 = NULL;
    const char* o2 = NULL;
    int ok1;
    int ok2;
    memcpy(saved, e->caps, sizeof saved);
    if (n->a < 0) ok1 = follow(e, n->next, s, &o1);
    else ok1 = match_node(e, n->a, s, &o1);
    memcpy(caps1, e->caps, sizeof caps1);
    memcpy(e->caps, saved, sizeof saved);
    if (n->b < 0) ok2 = follow(e, n->next, s, &o2);
    else ok2 = match_node(e, n->b, s, &o2);
    if (ok1 && (!ok2 || o1 >= o2)) {
      memcpy(e->caps, caps1, sizeof caps1);
      *out = o1;
      result = 1;
    } else if (ok2) {
      *out = o2;
      result = 1;
    } else {
      memcpy(e->caps, saved, sizeof saved);
      result = 0;
    }
  } else if (n->op == RE_REP) {
    if (e->nrep >= 16) {
      result = 0;
    } else {
      RepFrame* f = &e->reps[e->nrep];
      int max = n->nmax == 255 ? RE_REP_MAX : n->nmax;
      f->self = e->nrep;
      f->atom = n->a;
      f->follow = n->next;
      f->taken = 0;
      f->nmin = n->nmin;
      f->nmax = max;
      f->last_sp = NULL;
      e->nrep++;
      result = rep_after(e, f, s, out);
      e->nrep--;
    }
  } else if (n->op == RE_CAT) {
    if (n->a >= 0) result = match_node(e, n->a, s, out);
    else result = follow(e, n->next, s, out);
  } else if (n->op == RE_CAP) {
    if (n->cap < RE_CAPS) e->caps[n->cap * 2] = (regoff_t)(s - e->base);
    result = follow(e, n->next, s, out);
  } else if (n->op == RE_CAPEND) {
    if (n->cap < RE_CAPS) e->caps[n->cap * 2 + 1] = (regoff_t)(s - e->base);
    result = follow(e, n->next, s, out);
  } else if (n->op == RE_BACK) {
    int cap = n->cap;
    regoff_t so;
    regoff_t eo;
    regoff_t k;
    if (cap <= 0 || cap >= RE_CAPS) {
      result = 0;
    } else {
      so = e->caps[cap * 2];
      eo = e->caps[cap * 2 + 1];
      if (so < 0 || eo < so || s + (eo - so) > e->end) {
        result = 0;
      } else {
        const char* src = e->base + so;
        result = 1;
        for (k = 0; k < eo - so; k++) {
          unsigned char x = (unsigned char)s[k];
          unsigned char y = (unsigned char)src[k];
          if ((e->cflags & REG_ICASE) != 0) {
            x = fold_byte(x);
            y = fold_byte(y);
          }
          if (x != y) {
            result = 0;
            break;
          }
        }
        if (result) result = follow(e, n->next, s + (eo - so), out);
      }
    }
  }
  e->depth--;
  return result;
}

static const char* re_msg(int errcode) {
  if (errcode == 0) return "success";
  if (errcode == REG_NOMATCH) return "regexec() failed to match";
  if (errcode == REG_BADPAT) return "invalid regular expression";
  if (errcode == REG_ECOLLATE) return "invalid collating element";
  if (errcode == REG_ECTYPE) return "invalid character class";
  if (errcode == REG_EESCAPE) return "trailing backslash";
  if (errcode == REG_ESUBREG) return "invalid backreference";
  if (errcode == REG_EBRACK) return "unmatched bracket";
  if (errcode == REG_EPAREN) return "unmatched parenthesis";
  if (errcode == REG_EBRACE) return "unmatched brace";
  if (errcode == REG_BADBR) return "invalid brace count";
  if (errcode == REG_ERANGE) return "invalid range";
  if (errcode == REG_ESPACE) return "out of memory";
  if (errcode == REG_BADRPT) return "invalid repetition";
  return "unknown regex error";
}

int regcomp(regex_t* preg, const char* pattern, int cflags) {
  Comp comp;
  int body;
  int open;
  int end;
  int root;
  Prog* prog;
  char* block;
  if (preg == NULL || pattern == NULL) return REG_BADPAT;
  memset(preg, 0, sizeof(*preg));
  memset(&comp, 0, sizeof comp);
  comp.extended = (cflags & REG_EXTENDED) != 0;
  comp.icase = (cflags & REG_ICASE) != 0;
  comp.p = pattern;
  body = parse_alt(&comp, 0);
  if (comp.err == 0 && *comp.p != '\0') {
    comp.err = (*comp.p == ')' || (*comp.p == '\\' && comp.p[1] == ')')) ? REG_EPAREN
                                                                         : REG_BADPAT;
  }
  if (comp.err) {
    free(comp.nodes);
    return comp.err;
  }
  open = new_node(&comp, RE_CAP);
  end = new_node(&comp, RE_CAPEND);
  if (open < 0 || end < 0) {
    int err = comp.err ? comp.err : REG_ESPACE;
    free(comp.nodes);
    return err;
  }
  comp.nodes[open].cap = 0;
  comp.nodes[end].cap = 0;
  root = append_node(&comp, append_node(&comp, open, body), end);
  if (comp.err || root < 0) {
    free(comp.nodes);
    return comp.err ? comp.err : REG_ESPACE;
  }
  thread_node(&comp, root, -1);
  block = malloc(sizeof(Prog) + (size_t)comp.used * sizeof(ReNode));
  if (block == NULL) {
    free(comp.nodes);
    return REG_ESPACE;
  }
  prog = (Prog*)block;
  prog->nodes = (ReNode*)(block + sizeof(Prog));
  memcpy(prog->nodes, comp.nodes, (size_t)comp.used * sizeof(ReNode));
  free(comp.nodes);
  prog->root = root;
  prog->nsub = comp.nsub;
  prog->cflags = cflags;
  prog->nnodes = comp.used;
  preg->re_nsub = (size_t)comp.nsub;
  preg->buffer = (unsigned char*)prog;
  preg->allocated = (unsigned long)(sizeof(Prog) + (size_t)comp.used * sizeof(ReNode));
  preg->used = preg->allocated;
  preg->syntax = (reg_syntax_t)cflags;
  preg->no_sub = (cflags & REG_NOSUB) != 0;
  preg->newline_anchor = (cflags & REG_NEWLINE) != 0;
  return 0;
}

int regexec(const regex_t* preg, const char* string, size_t nmatch, regmatch_t* pmatch,
            int eflags) {
  const Prog* prog;
  Exec ex;
  const char* t;
  if (preg == NULL || preg->buffer == NULL || string == NULL) return REG_BADPAT;
  prog = (const Prog*)preg->buffer;
  memset(&ex, 0, sizeof ex);
  ex.ns = prog->nodes;
  ex.base = string;
  ex.end = string;
  while (*ex.end != '\0') ex.end++;
  ex.eflags = eflags;
  ex.cflags = prog->cflags;
  t = string;
  for (;;) {
    int ci;
    const char* out = NULL;
    for (ci = 0; ci < RE_CAPS * 2; ci++) ex.caps[ci] = -1;
    ex.depth = 0;
    ex.nrep = 0;
    if (match_node(&ex, prog->root, t, &out)) {
      if ((prog->cflags & REG_NOSUB) == 0 && pmatch != NULL && nmatch > 0) {
        size_t mi;
        for (mi = 0; mi < nmatch; mi++) {
          if (mi < RE_CAPS && (mi == 0 || mi <= (size_t)prog->nsub)) {
            pmatch[mi].rm_so = ex.caps[mi * 2];
            pmatch[mi].rm_eo = ex.caps[mi * 2 + 1];
          } else {
            pmatch[mi].rm_so = -1;
            pmatch[mi].rm_eo = -1;
          }
        }
      }
      return 0;
    }
    if (*t == '\0') break;
    t++;
  }
  return REG_NOMATCH;
}

size_t regerror(int errcode, const regex_t* preg, char* errbuf, size_t errbuf_size) {
  const char* text = re_msg(errcode);
  size_t length = strlen(text);
  (void)preg;
  if (errbuf != NULL && errbuf_size != 0) {
    size_t copy = length < errbuf_size - 1 ? length : errbuf_size - 1;
    memcpy(errbuf, text, copy);
    errbuf[copy] = '\0';
  }
  return length + 1;
}

void regfree(regex_t* preg) {
  if (preg == NULL) return;
  free(preg->buffer);
  free(preg->fastmap);
  preg->buffer = NULL;
  preg->fastmap = NULL;
  preg->translate = NULL;
  preg->allocated = 0;
  preg->used = 0;
  preg->re_nsub = 0;
  preg->syntax = 0;
}
