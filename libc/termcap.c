#include <termcap.h>

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

enum {
  kEntryMax = 2048,
  kFileMax = 64 * 1024,
  kTcDepth = 8
};

char PC;
char* BC;
char* UP;
short ospeed;

static char termcap_entry[kEntryMax];
static char termcap_bc[8];
static char termcap_up[32];

static int is_space(int c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int is_digit(int c) {
  return c >= '0' && c <= '9';
}

static const char* skip_space(const char* p) {
  while (*p != '\0' && is_space((unsigned char)*p)) {
    p++;
  }
  return p;
}

static int cap_id_eq(const char* field, const char* id) {
  return field[0] == id[0] && field[1] == id[1];
}

/* Walk colon-separated fields after the name list.  |fn| is called with a
 * pointer at the two-character id.  Return 1 from |fn| to stop. */
static int foreach_cap(const char* entry,
                       int (*fn)(const char* field, void* ctx), void* ctx) {
  const char* p;

  if (entry == NULL) {
    return 0;
  }
  p = strchr(entry, ':');
  if (p == NULL) {
    return 0;
  }
  while (*p != '\0') {
    if (*p == ':') {
      p++;
      continue;
    }
    if (p[0] != '\0' && p[1] != '\0') {
      if (fn(p, ctx)) {
        return 1;
      }
    }
    while (*p != '\0' && *p != ':') {
      if (*p == '\\' && p[1] != '\0') {
        p += 2;
      } else {
        p++;
      }
    }
  }
  return 0;
}

struct find_cap_ctx {
  const char* id;
  const char* field;
};

static int find_cap_fn(const char* field, void* ctx) {
  struct find_cap_ctx* c = (struct find_cap_ctx*)ctx;
  if (cap_id_eq(field, c->id)) {
    c->field = field;
    return 1;
  }
  return 0;
}

static const char* find_cap(const char* entry, const char* id) {
  struct find_cap_ctx ctx;
  if (id == NULL || id[0] == '\0' || id[1] == '\0') {
    return NULL;
  }
  ctx.id = id;
  ctx.field = NULL;
  foreach_cap(entry, find_cap_fn, &ctx);
  return ctx.field;
}

static int cap_cancelled(const char* field) {
  return field != NULL && field[2] == '@';
}

static int decode_string(const char* src, char* dst, size_t dst_size) {
  size_t n = 0;

  while (*src != '\0' && *src != ':') {
    unsigned char out;
    if (*src == '\\') {
      src++;
      if (*src == '\0') {
        break;
      }
      switch (*src) {
        case 'E':
        case 'e':
          out = 033;
          break;
        case 'n':
          out = '\n';
          break;
        case 'r':
          out = '\r';
          break;
        case 't':
          out = '\t';
          break;
        case 'b':
          out = '\b';
          break;
        case 'f':
          out = '\f';
          break;
        case '^':
          out = '^';
          break;
        case '\\':
          out = '\\';
          break;
        case ':':
          out = ':';
          break;
        default:
          if (*src >= '0' && *src <= '7') {
            int v = 0;
            int i;
            for (i = 0; i < 3 && *src >= '0' && *src <= '7'; i++) {
              v = (v << 3) + (*src - '0');
              src++;
            }
            src--;
            out = (unsigned char)v;
          } else {
            out = (unsigned char)*src;
          }
          break;
      }
      src++;
    } else if (*src == '^' && src[1] != '\0' && src[1] != ':') {
      src++;
      out = (unsigned char)(*src == '?' ? 0177 : (*src & 037));
      src++;
    } else {
      out = (unsigned char)*src++;
    }
    if (n + 1 >= dst_size) {
      return -1;
    }
    dst[n++] = (char)out;
  }
  if (n >= dst_size) {
    return -1;
  }
  dst[n] = '\0';
  return (int)n;
}

static char* read_file(const char* path, size_t* out_len) {
  int fd;
  char* buf;
  size_t cap = 1024;
  size_t len = 0;

  fd = open(path, O_RDONLY);
  if (fd < 0) {
    return NULL;
  }
  buf = (char*)malloc(cap);
  if (buf == NULL) {
    close(fd);
    return NULL;
  }
  for (;;) {
    ssize_t n;
    if (len + 256 >= cap) {
      char* grown;
      size_t ncap = cap * 2;
      if (ncap > kFileMax) {
        ncap = kFileMax;
      }
      if (ncap <= cap) {
        break;
      }
      grown = (char*)realloc(buf, ncap);
      if (grown == NULL) {
        free(buf);
        close(fd);
        return NULL;
      }
      buf = grown;
      cap = ncap;
    }
    n = read(fd, buf + len, cap - len - 1);
    if (n < 0) {
      free(buf);
      close(fd);
      return NULL;
    }
    if (n == 0) {
      break;
    }
    len += (size_t)n;
  }
  close(fd);
  buf[len] = '\0';
  if (out_len != NULL) {
    *out_len = len;
  }
  return buf;
}

/* Copy one logical termcap entry starting at |p| into |dst|.  Returns the
 * next unread position, or NULL if this is not an entry. */
static const char* copy_logical_entry(const char* p, char* dst, size_t dst_size) {
  size_t n = 0;
  int started = 0;

  p = skip_space(p);
  while (*p != '\0') {
    const char* line = p;
    const char* eol = strchr(p, '\n');
    size_t linelen;
    int continued;
    const char* body;
    size_t bodylen;

    if (eol == NULL) {
      eol = p + strlen(p);
    }
    linelen = (size_t)(eol - line);
    continued = 0;
    if (linelen > 0 && line[linelen - 1] == '\r') {
      linelen--;
    }
    if (linelen > 0 && line[linelen - 1] == '\\') {
      continued = 1;
      linelen--;
    }
    body = line;
    bodylen = linelen;
    if (!started) {
      while (bodylen > 0 && is_space((unsigned char)*body)) {
        body++;
        bodylen--;
      }
      if (bodylen == 0 || *body == '#') {
        p = (*eol == '\0') ? eol : eol + 1;
        continue;
      }
      started = 1;
    } else {
      /* Continuation lines are indented; keep a single space if the
       * previous piece did not already end with whitespace. */
      while (bodylen > 0 && (*body == ' ' || *body == '\t')) {
        body++;
        bodylen--;
      }
    }
    if (n + bodylen + 1 >= dst_size) {
      return NULL;
    }
    memcpy(dst + n, body, bodylen);
    n += bodylen;
    p = (*eol == '\0') ? eol : eol + 1;
    if (!continued) {
      /* An indented following line also continues a termcap entry. */
      const char* next = p;
      if (*next == ' ' || *next == '\t') {
        continue;
      }
      break;
    }
  }
  if (!started) {
    return NULL;
  }
  dst[n] = '\0';
  return p;
}

static int name_matches(const char* entry, const char* name) {
  const char* p = entry;
  size_t namelen = strlen(name);

  while (*p != '\0' && *p != ':') {
    const char* start = p;
    size_t len;
    while (*p != '\0' && *p != ':' && *p != '|') {
      p++;
    }
    len = (size_t)(p - start);
    while (len > 0 && is_space((unsigned char)start[len - 1])) {
      len--;
    }
    if (len == namelen && strncmp(start, name, namelen) == 0) {
      return 1;
    }
    /* Last field may be "dec vt100"; match the first word too. */
    if (*p == ':' || *p == '\0') {
      size_t i;
      for (i = 0; i < len; i++) {
        if (start[i] == ' ') {
          if (i == namelen && strncmp(start, name, namelen) == 0) {
            return 1;
          }
          break;
        }
      }
    }
    if (*p == '|') {
      p++;
    }
  }
  return 0;
}

static int find_named_entry(const char* db, const char* name, char* dst,
                            size_t dst_size) {
  const char* p = db;
  char tmp[kEntryMax];

  while (p != NULL && *p != '\0') {
    const char* next = copy_logical_entry(p, tmp, sizeof(tmp));
    if (next == NULL) {
      break;
    }
    if (name_matches(tmp, name)) {
      if (strlen(tmp) + 1 > dst_size) {
        return 0;
      }
      strcpy(dst, tmp);
      return 1;
    }
    if (next == p) {
      break;
    }
    p = next;
  }
  return 0;
}

struct has_cap_ctx {
  const char* id;
  int found;
};

static int has_cap_fn(const char* field, void* ctx) {
  struct has_cap_ctx* c = (struct has_cap_ctx*)ctx;
  if (cap_id_eq(field, c->id)) {
    c->found = 1;
    return 1;
  }
  return 0;
}

static int entry_has_cap(const char* entry, const char* id) {
  struct has_cap_ctx ctx;
  ctx.id = id;
  ctx.found = 0;
  foreach_cap(entry, has_cap_fn, &ctx);
  return ctx.found;
}

static int append_missing_caps(char* dst, size_t dst_size, const char* parent) {
  const char* p = strchr(parent, ':');
  size_t n = strlen(dst);

  if (p == NULL) {
    return 1;
  }
  while (*p != '\0') {
    const char* field;
    const char* end;
    size_t flen;
    char id[3];

    if (*p == ':') {
      p++;
      continue;
    }
    field = p;
    end = p;
    while (*end != '\0' && *end != ':') {
      if (*end == '\\' && end[1] != '\0') {
        end += 2;
      } else {
        end++;
      }
    }
    flen = (size_t)(end - field);
    if (flen >= 2) {
      id[0] = field[0];
      id[1] = field[1];
      id[2] = '\0';
      if (!(id[0] == 't' && id[1] == 'c') && !entry_has_cap(dst, id)) {
        if (n + 1 + flen + 1 > dst_size) {
          return 0;
        }
        dst[n++] = ':';
        memcpy(dst + n, field, flen);
        n += flen;
        dst[n] = '\0';
      }
    }
    p = end;
  }
  if (n + 1 < dst_size && (n == 0 || dst[n - 1] != ':')) {
    dst[n++] = ':';
    dst[n] = '\0';
  }
  return 1;
}

static int load_from_db(const char* db, const char* name, char* dst,
                        size_t dst_size, int depth);

static int expand_tc(const char* db, char* entry, size_t entry_size, int depth) {
  const char* tc;
  char parent[kEntryMax];
  char decoded[128];
  const char* value;

  if (depth >= kTcDepth) {
    return 1;
  }
  tc = find_cap(entry, "tc");
  if (tc == NULL || cap_cancelled(tc) || tc[2] != '=') {
    return 1;
  }
  value = tc + 3;
  if (decode_string(value, decoded, sizeof(decoded)) < 0) {
    return 0;
  }
  if (!load_from_db(db, decoded, parent, sizeof(parent), depth + 1)) {
    return 0;
  }
  return append_missing_caps(entry, entry_size, parent);
}

static int load_from_db(const char* db, const char* name, char* dst,
                        size_t dst_size, int depth) {
  if (!find_named_entry(db, name, dst, dst_size)) {
    return 0;
  }
  return expand_tc(db, dst, dst_size, depth);
}

static int looks_like_entry(const char* s) {
  return strchr(s, ':') != NULL;
}

static void set_ospeed(void) {
  struct termios tio;
  speed_t speed;

  ospeed = 0;
  if (!isatty(1)) {
    return;
  }
  if (tcgetattr(1, &tio) != 0) {
    return;
  }
  speed = cfgetospeed(&tio);
  /* Traditional ospeed indices; tputs only needs a non-zero value to pad. */
  if (speed >= 38400) {
    ospeed = 15;
  } else if (speed >= 19200) {
    ospeed = 14;
  } else if (speed >= 9600) {
    ospeed = 13;
  } else if (speed >= 4800) {
    ospeed = 12;
  } else if (speed >= 2400) {
    ospeed = 11;
  } else if (speed >= 1800) {
    ospeed = 10;
  } else if (speed >= 1200) {
    ospeed = 9;
  } else if (speed > 0) {
    ospeed = 8;
  }
}

static void set_pad_vars(void) {
  char* area_bc = termcap_bc;
  char* area_up = termcap_up;
  char* pc;
  char* bc;
  char* up;

  PC = '\0';
  BC = NULL;
  UP = NULL;
  pc = tgetstr("pc", &area_bc);
  if (pc != NULL && pc[0] != '\0') {
    PC = pc[0];
  }
  /* tgetstr advanced area_bc; reset for bc/up copies. */
  area_bc = termcap_bc;
  bc = tgetstr("bc", &area_bc);
  if (bc != NULL) {
    BC = bc;
  }
  up = tgetstr("up", &area_up);
  if (up != NULL) {
    UP = up;
  }
}

int tgetent(char* bp, const char* name) {
  const char* termcap;
  const char* term;
  char* file = NULL;
  int found = 0;
  int opened = 0;

  if (bp == NULL) {
    return -1;
  }
  term = name;
  if (term == NULL || term[0] == '\0') {
    term = getenv("TERM");
  }
  if (term == NULL || term[0] == '\0') {
    return 0;
  }

  termcap_entry[0] = '\0';
  termcap = getenv("TERMCAP");
  if (termcap != NULL && termcap[0] != '\0') {
    if (termcap[0] == '/') {
      file = read_file(termcap, NULL);
      if (file == NULL) {
        return -1;
      }
      opened = 1;
      found = load_from_db(file, term, termcap_entry, sizeof(termcap_entry), 0);
    } else if (looks_like_entry(termcap)) {
      const char* env_term = getenv("TERM");
      if (env_term == NULL || strcmp(env_term, term) == 0 ||
          name_matches(termcap, term)) {
        if (strlen(termcap) + 1 > sizeof(termcap_entry)) {
          return 0;
        }
        strcpy(termcap_entry, termcap);
        found = 1;
        /* Inline TERMCAP may still inherit via tc= from /etc/termcap. */
        file = read_file("/etc/termcap", NULL);
        if (file != NULL) {
          opened = 1;
          expand_tc(file, termcap_entry, sizeof(termcap_entry), 0);
        }
      }
    }
  }

  if (!found) {
    if (file != NULL) {
      free(file);
      file = NULL;
    }
    file = read_file("/etc/termcap", NULL);
    if (file == NULL) {
      return opened ? 0 : -1;
    }
    opened = 1;
    found = load_from_db(file, term, termcap_entry, sizeof(termcap_entry), 0);
  }

  if (file != NULL) {
    free(file);
  }
  if (!found) {
    return opened ? 0 : -1;
  }
  strcpy(bp, termcap_entry);
  set_ospeed();
  set_pad_vars();
  return 1;
}

int tgetflag(const char* id) {
  const char* field = find_cap(termcap_entry, id);
  if (field == NULL || cap_cancelled(field)) {
    return 0;
  }
  return field[2] == '\0' || field[2] == ':';
}

int tgetnum(const char* id) {
  const char* field = find_cap(termcap_entry, id);
  int n = 0;

  if (field == NULL || cap_cancelled(field) || field[2] != '#') {
    return -1;
  }
  field += 3;
  if (!is_digit((unsigned char)*field)) {
    return -1;
  }
  while (is_digit((unsigned char)*field)) {
    n = n * 10 + (*field - '0');
    field++;
  }
  return n;
}

char* tgetstr(const char* id, char** area) {
  const char* field = find_cap(termcap_entry, id);
  char decoded[kEntryMax];
  int n;
  char* out;

  if (field == NULL || cap_cancelled(field) || field[2] != '=') {
    return NULL;
  }
  n = decode_string(field + 3, decoded, sizeof(decoded));
  if (n < 0) {
    return NULL;
  }
  if (area == NULL || *area == NULL) {
    return NULL;
  }
  out = *area;
  memcpy(out, decoded, (size_t)n + 1);
  *area += n + 1;
  return out;
}

char* tgoto(const char* cm, int destcol, int destline) {
  static char result[64];
  char* dp = result;
  int oncol = 0;
  int which = destline;
  int c;

  if (cm == NULL) {
    result[0] = '\0';
    return result;
  }
  while ((c = (unsigned char)*cm++) != 0) {
    if (c != '%') {
      if (dp + 1 >= result + sizeof(result)) {
        break;
      }
      *dp++ = (char)c;
      continue;
    }
    c = (unsigned char)*cm++;
    switch (c) {
      case 'n':
        destcol ^= 0140;
        destline ^= 0140;
        which = oncol ? destcol : destline;
        continue;
      case 'd':
        if (which >= 100) {
          *dp++ = (char)((which / 100) + '0');
          which %= 100;
          *dp++ = (char)((which / 10) + '0');
        } else if (which >= 10) {
          *dp++ = (char)((which / 10) + '0');
        }
        *dp++ = (char)((which % 10) + '0');
        oncol = 1 - oncol;
        which = oncol ? destcol : destline;
        continue;
      case '3':
        *dp++ = (char)((which / 100) + '0');
        which %= 100;
        *dp++ = (char)((which / 10) + '0');
        *dp++ = (char)((which % 10) + '0');
        oncol = 1 - oncol;
        which = oncol ? destcol : destline;
        continue;
      case '2':
        *dp++ = (char)((which / 10) + '0');
        *dp++ = (char)((which % 10) + '0');
        oncol = 1 - oncol;
        which = oncol ? destcol : destline;
        continue;
      case '>':
        if (which > (unsigned char)*cm) {
          which += (unsigned char)cm[1];
        }
        cm += 2;
        continue;
      case '+':
        which += (unsigned char)*cm++;
        /* Fall through. */
      case '.':
        *dp++ = (char)which;
        oncol = 1 - oncol;
        which = oncol ? destcol : destline;
        continue;
      case 'r':
        oncol = 1;
        which = destcol;
        continue;
      case 'i':
        destcol++;
        destline++;
        which++;
        continue;
      case '%':
        *dp++ = '%';
        continue;
      case 'B':
        which = ((which / 10) << 4) + (which % 10);
        continue;
      case 'D':
        which = which - 2 * (which % 16);
        continue;
      default:
        result[0] = '\0';
        return result;
    }
  }
  *dp = '\0';
  return result;
}

static int put_pad_chars(int tenths, int affcnt, int (*outc)(int)) {
  /* tenths is padding in tenths of a millisecond per affected line. */
  long usec;
  long nchars;
  int i;

  if (tenths <= 0 || ospeed <= 0) {
    return 0;
  }
  if (affcnt < 1) {
    affcnt = 1;
  }
  usec = (long)tenths * 100L * affcnt;
  /* Baud estimate from the traditional ospeed index. */
  {
    static const short baud[] = {0,    50,   75,   110,  134,  150,  200,
                                 300,  600,  1200, 1800, 2400, 4800, 9600,
                                 19200, 38400};
    int idx = ospeed;
    int b;
    if (idx < 0) {
      idx = 0;
    }
    if (idx > 15) {
      idx = 15;
    }
    b = baud[idx];
    if (b <= 0) {
      return 0;
    }
    nchars = (usec * b) / 10000000L;
  }
  for (i = 0; i < nchars; i++) {
    outc((unsigned char)PC);
  }
  return 0;
}

int tputs(const char* str, int affcnt, int (*outc)(int)) {
  int pad = 0;
  int frac = 0;
  int seen_digit = 0;

  if (str == NULL || outc == NULL) {
    return -1;
  }
  while (is_digit((unsigned char)*str)) {
    pad = pad * 10 + (*str - '0');
    seen_digit = 1;
    str++;
  }
  if (*str == '.' && is_digit((unsigned char)str[1])) {
    str++;
    frac = *str - '0';
    str++;
    seen_digit = 1;
  }
  if (*str == '*') {
    str++;
  }
  if (!seen_digit) {
    pad = 0;
    frac = 0;
  }
  while (*str != '\0') {
    outc((unsigned char)*str++);
  }
  return put_pad_chars(pad * 10 + frac, affcnt, outc);
}
