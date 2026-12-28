//
//  locale_c.c
//  c_compiler
//

#include <errno.h>
#include <iconv.h>
#include <limits.h>
#include <locale.h>
#include <nl_types.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* k_locale_names[] = {
    "C",           "POSIX",        "C.UTF-8", "C.utf8", "POSIX.UTF-8",
    "POSIX.utf8",  "en_US",        "en_US.UTF-8", "en_US.utf8", NULL,
};

static const char* cat_name[7];
static char all_name[160];

static char decimal_point[] = ".";
static char empty[] = "";
static char thousands_sep[] = ",";
static char grouping_3[] = "\3";
static char int_curr_usd[] = "USD ";
static char currency_usd[] = "$";
static char positive_sign[] = "";
static char negative_sign[] = "-";

static struct lconv c_locale = {
    decimal_point,
    empty,
    empty,
    empty,
    empty,
    empty,
    empty,
    empty,
    empty,
    empty,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
    CHAR_MAX,
};

static struct lconv en_us_locale = {
    decimal_point,
    thousands_sep,
    grouping_3,
    int_curr_usd,
    currency_usd,
    decimal_point,
    thousands_sep,
    grouping_3,
    positive_sign,
    negative_sign,
    2,
    2,
    1,
    0,
    1,
    0,
    1,
    1,
    1,
    0,
    1,
    0,
    1,
    1,
};

static int valid_category(int category) {
  return category >= LC_ALL && category <= LC_MESSAGES;
}

static void locale_init(void) {
  int i;
  if (cat_name[LC_CTYPE] != NULL) return;
  for (i = LC_COLLATE; i <= LC_MESSAGES; i++) cat_name[i] = "C";
}

static int locale_is_en_us(void) {
  int i;
  locale_init();
  for (i = LC_COLLATE; i <= LC_MESSAGES; i++) {
    if (strncmp(cat_name[i], "en_US", 5) == 0) return 1;
  }
  return 0;
}

static const char* locale_canon(const char* locale) {
  int i;
  if (locale[0] == '\0') return "C";
  for (i = 0; k_locale_names[i] != NULL; i++) {
    if (strcmp(locale, k_locale_names[i]) == 0) return k_locale_names[i];
  }
  return NULL;
}

static char* locale_all(void) {
  int i;
  int same = 1;
  size_t used = 0;
  for (i = LC_COLLATE + 1; i <= LC_MESSAGES; i++) {
    if (strcmp(cat_name[i], cat_name[LC_COLLATE]) != 0) same = 0;
  }
  if (same) return (char*)cat_name[LC_COLLATE];
  all_name[0] = '\0';
  for (i = LC_COLLATE; i <= LC_MESSAGES; i++) {
    size_t n = strlen(cat_name[i]);
    if (i != LC_COLLATE) {
      if (used + 1 >= sizeof all_name) break;
      all_name[used++] = ';';
    }
    if (used + n >= sizeof all_name) break;
    memcpy(all_name + used, cat_name[i], n);
    used += n;
    all_name[used] = '\0';
  }
  return all_name;
}

char* setlocale(int category, const char* locale) {
  const char* name;
  int i;
  if (!valid_category(category)) return NULL;
  locale_init();
  if (locale == NULL) {
    if (category == LC_ALL) return locale_all();
    return (char*)cat_name[category];
  }
  name = locale_canon(locale);
  if (name == NULL) return NULL;
  if (category == LC_ALL) {
    for (i = LC_COLLATE; i <= LC_MESSAGES; i++) cat_name[i] = name;
    return (char*)name;
  }
  cat_name[category] = name;
  return (char*)name;
}

struct lconv* localeconv(void) {
  if (locale_is_en_us()) return &en_us_locale;
  return &c_locale;
}

struct __davecc_locale {
  /* glibc locale_t layout: Chromium's libc++ reads __ctype_b at offset 0x68. */
  void* locales[13];
  const unsigned short* ctype_b;
  const int* ctype_tolower;
  const int* ctype_toupper;
  const char* names[13];
  char name[32];
};

static struct __davecc_locale global_locale;

#if defined(__DAVECC_DAVEOS__)
const unsigned short** __ctype_b_loc(void) __attribute__((weak));
const int** __ctype_tolower_loc(void) __attribute__((weak));
const int** __ctype_toupper_loc(void) __attribute__((weak));
#endif

static void locale_fill_ctype(struct __davecc_locale* loc) {
  int i;
  if (loc == NULL) return;
#if defined(__DAVECC_DAVEOS__)
  if (__ctype_b_loc != NULL) loc->ctype_b = *__ctype_b_loc();
  if (__ctype_tolower_loc != NULL) loc->ctype_tolower = *__ctype_tolower_loc();
  if (__ctype_toupper_loc != NULL) loc->ctype_toupper = *__ctype_toupper_loc();
#endif
  for (i = 0; i < 13; i++) {
    if (loc->names[i] == NULL) loc->names[i] = loc->name[0] != '\0' ? loc->name : "C";
  }
}
// These targets have neither threads nor thread-local storage.
#if defined(__6502__) || defined(__W65C02__) || defined(__p_code__) || \
    defined(__wasm32__) || defined(__xtensa__)
static locale_t thread_locale;
#else
static __thread locale_t thread_locale;
#endif

locale_t newlocale(int category_mask, const char* locale, locale_t base) {
  const char* name;
  locale_t loc;
  (void)base;
  /* DaveCC masks occupy bits 1..6. Linux binaries use glibc LC_*_MASK
   * bits 0..12 (Chromium passes 0x1fbf). The object still stores one name. */
  const int k_glibc_locale_mask = 0x1fff;
  if (category_mask == 0 ||
      (category_mask & ~(LC_ALL_MASK | k_glibc_locale_mask)) != 0) {
    errno = EINVAL;
    return NULL;
  }
  if (locale == NULL) {
    errno = EINVAL;
    return NULL;
  }
  name = locale_canon(locale[0] == '\0' ? "C" : locale);
  if (name == NULL) {
    errno = ENOENT;
    return NULL;
  }
  loc = (locale_t)calloc(1, sizeof(*loc));
  if (loc == NULL) {
    errno = ENOMEM;
    return NULL;
  }
  strncpy(loc->name, name, sizeof(loc->name) - 1);
  loc->name[sizeof(loc->name) - 1] = '\0';
  locale_fill_ctype(loc);
  return loc;
}

locale_t duplocale(locale_t locobj) {
  if (locobj == NULL) {
    errno = EINVAL;
    return NULL;
  }
  if (locobj == LC_GLOBAL_LOCALE) {
    return newlocale(LC_ALL_MASK, setlocale(LC_ALL, NULL), NULL);
  }
  return newlocale(LC_ALL_MASK, locobj->name, NULL);
}

void freelocale(locale_t locobj) {
  if (locobj == NULL || locobj == LC_GLOBAL_LOCALE) {
    return;
  }
  free(locobj);
}

locale_t uselocale(locale_t newloc) {
  locale_t prev = thread_locale != NULL ? thread_locale : LC_GLOBAL_LOCALE;
  if (newloc == NULL) {
    return prev;
  }
  if (newloc == LC_GLOBAL_LOCALE) {
    thread_locale = NULL;
    return prev;
  }
  thread_locale = newloc;
  (void)global_locale;
  return prev;
}

/* Message catalog: lines of "set msg text…" (set and msg are positive ints). */
typedef struct {
  int set_id;
  int msg_id;
  char* text;
} CatEntry;

typedef struct {
  CatEntry* entries;
  size_t count;
  size_t cap;
} Catalog;

static int catalog_add(Catalog* cat, int set_id, int msg_id, const char* text) {
  CatEntry* neu;
  char* copy;
  if (cat->count == cat->cap) {
    size_t ncap = cat->cap == 0 ? 8 : cat->cap * 2;
    neu = (CatEntry*)realloc(cat->entries, ncap * sizeof(CatEntry));
    if (neu == NULL) return -1;
    cat->entries = neu;
    cat->cap = ncap;
  }
  copy = strdup(text);
  if (copy == NULL) return -1;
  cat->entries[cat->count].set_id = set_id;
  cat->entries[cat->count].msg_id = msg_id;
  cat->entries[cat->count].text = copy;
  cat->count++;
  return 0;
}

static Catalog* catalog_load(FILE* fp) {
  Catalog* cat = (Catalog*)calloc(1, sizeof(Catalog));
  char line[512];
  if (cat == NULL) return NULL;
  while (fgets(line, sizeof line, fp) != NULL) {
    char* p = line;
    char* end;
    long set_id;
    long msg_id;
    size_t n;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0' || *p == '#' || *p == '\n') continue;
    set_id = strtol(p, &end, 10);
    if (end == p || set_id <= 0) continue;
    p = end;
    while (*p == ' ' || *p == '\t') p++;
    msg_id = strtol(p, &end, 10);
    if (end == p || msg_id <= 0) continue;
    p = end;
    while (*p == ' ' || *p == '\t') p++;
    n = strlen(p);
    while (n > 0 && (p[n - 1] == '\n' || p[n - 1] == '\r')) {
      p[--n] = '\0';
    }
    if (catalog_add(cat, (int)set_id, (int)msg_id, p) < 0) {
      size_t i;
      for (i = 0; i < cat->count; i++) free(cat->entries[i].text);
      free(cat->entries);
      free(cat);
      return NULL;
    }
  }
  return cat;
}

nl_catd catopen(const char* name, int oflag) {
  FILE* fp;
  Catalog* cat;
  char path[256];
  const char* nlspath;
  (void)oflag;
  if (name == NULL || name[0] == '\0') {
    errno = EINVAL;
    return (nl_catd)-1;
  }
  if (strchr(name, '/') != NULL) {
    fp = fopen(name, "r");
  } else {
    nlspath = getenv("NLSPATH");
    if (nlspath == NULL || nlspath[0] == '\0') {
      snprintf(path, sizeof path, "/usr/share/locale/%s", name);
    } else {
      /* One %N substitution; otherwise use the path as a directory prefix. */
      const char* pct = strstr(nlspath, "%N");
      if (pct != NULL) {
        size_t pre = (size_t)(pct - nlspath);
        if (pre >= sizeof path) {
          errno = ENAMETOOLONG;
          return (nl_catd)-1;
        }
        memcpy(path, nlspath, pre);
        path[pre] = '\0';
        strncat(path, name, sizeof path - strlen(path) - 1);
        strncat(path, pct + 2, sizeof path - strlen(path) - 1);
      } else {
        snprintf(path, sizeof path, "%s/%s", nlspath, name);
      }
    }
    fp = fopen(path, "r");
  }
  if (fp == NULL) {
    return (nl_catd)-1;
  }
  cat = catalog_load(fp);
  fclose(fp);
  if (cat == NULL) {
    errno = ENOMEM;
    return (nl_catd)-1;
  }
  return (nl_catd)cat;
}

char* catgets(nl_catd catalog, int set_id, int msg_id, const char* dfault) {
  Catalog* cat;
  size_t i;
  if (catalog == (nl_catd)-1 || catalog == NULL) {
    return (char*)dfault;
  }
  cat = (Catalog*)catalog;
  for (i = 0; i < cat->count; i++) {
    if (cat->entries[i].set_id == set_id && cat->entries[i].msg_id == msg_id) {
      return cat->entries[i].text;
    }
  }
  return (char*)dfault;
}

int catclose(nl_catd catalog) {
  Catalog* cat;
  size_t i;
  if (catalog == (nl_catd)-1 || catalog == NULL) {
    errno = EBADF;
    return -1;
  }
  cat = (Catalog*)catalog;
  for (i = 0; i < cat->count; i++) free(cat->entries[i].text);
  free(cat->entries);
  free(cat);
  return 0;
}

int strcoll(const char* first, const char* second) {
  return strcmp(first, second);
}

size_t strxfrm(char* restrict destination, const char* restrict source, size_t count) {
  size_t length = strlen(source);
  if (count != 0) {
    size_t copied = length < count - 1 ? length : count - 1;
    memcpy(destination, source, copied);
    destination[copied] = '\0';
  }
  return length;
}

enum {
  CV_UTF8 = 1,
  CV_LATIN1,
  CV_ASCII,
  CV_UTF16,
  CV_UTF16LE,
  CV_UTF16BE,
  CV_WCHAR,
  CV_CP1252,
  CV_LATIN9
};

/* Windows-1252 / ISO-8859-15 bytes 0x80–0xFF that differ from Latin-1. */
static const unsigned k_cp1252[128] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
    0x00A0, 0x00A1, 0x00A2, 0x00A3, 0x00A4, 0x00A5, 0x00A6, 0x00A7,
    0x00A8, 0x00A9, 0x00AA, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x00AF,
    0x00B0, 0x00B1, 0x00B2, 0x00B3, 0x00B4, 0x00B5, 0x00B6, 0x00B7,
    0x00B8, 0x00B9, 0x00BA, 0x00BB, 0x00BC, 0x00BD, 0x00BE, 0x00BF,
    0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C4, 0x00C5, 0x00C6, 0x00C7,
    0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF,
    0x00D0, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D6, 0x00D7,
    0x00D8, 0x00D9, 0x00DA, 0x00DB, 0x00DC, 0x00DD, 0x00DE, 0x00DF,
    0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x00E7,
    0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF,
    0x00F0, 0x00F1, 0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F6, 0x00F7,
    0x00F8, 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x00FD, 0x00FE, 0x00FF,
};

static const unsigned k_latin9[128] = {
    0x0080, 0x0081, 0x0082, 0x0083, 0x0084, 0x0085, 0x0086, 0x0087,
    0x0088, 0x0089, 0x008A, 0x008B, 0x008C, 0x008D, 0x008E, 0x008F,
    0x0090, 0x0091, 0x0092, 0x0093, 0x0094, 0x0095, 0x0096, 0x0097,
    0x0098, 0x0099, 0x009A, 0x009B, 0x009C, 0x009D, 0x009E, 0x009F,
    0x00A0, 0x00A1, 0x00A2, 0x00A3, 0x20AC, 0x00A5, 0x0160, 0x00A7,
    0x0161, 0x00A9, 0x00AA, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x00AF,
    0x00B0, 0x00B1, 0x00B2, 0x00B3, 0x017D, 0x00B5, 0x00B6, 0x00B7,
    0x017E, 0x00B9, 0x00BA, 0x00BB, 0x0152, 0x0153, 0x0178, 0x00BF,
    0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C4, 0x00C5, 0x00C6, 0x00C7,
    0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF,
    0x00D0, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D6, 0x00D7,
    0x00D8, 0x00D9, 0x00DA, 0x00DB, 0x00DC, 0x00DD, 0x00DE, 0x00DF,
    0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x00E7,
    0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF,
    0x00F0, 0x00F1, 0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F6, 0x00F7,
    0x00F8, 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x00FD, 0x00FE, 0x00FF,
};

static int map8_encode(const unsigned* table, unsigned cp, unsigned char* d) {
  unsigned i;
  if (cp < 0x80) {
    d[0] = (unsigned char)cp;
    return 1;
  }
  for (i = 0; i < 128; i++) {
    if (table[i] == cp) {
      d[0] = (unsigned char)(0x80 + i);
      return 1;
    }
  }
  return 0;
}

typedef struct {
  int from;
  int to;
  int from_be;
  int to_be;
  int to_bom;
} IconvState;

static int eq_cs(const char* a, const char* b) {
  while (*a != '\0' || *b != '\0') {
    char ca;
    char cb;
    while (*a == '-' || *a == '_' || *a == ' ') a++;
    while (*b == '-' || *b == '_' || *b == ' ') b++;
    if (*a == '\0' && *b == '\0') return 1;
    ca = *a;
    cb = *b;
    if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
    if (ca == '\0' || cb == '\0' || ca != cb) return 0;
    a++;
    b++;
  }
  return 1;
}

static int charset_id(const char* name) {
  if (name == NULL) return -1;
  if (eq_cs(name, "utf8")) return CV_UTF8;
  if (eq_cs(name, "iso88591") || eq_cs(name, "latin1")) return CV_LATIN1;
  if (eq_cs(name, "iso885915") || eq_cs(name, "latin9")) return CV_LATIN9;
  if (eq_cs(name, "cp1252") || eq_cs(name, "windows1252") ||
      eq_cs(name, "windows-1252")) {
    return CV_CP1252;
  }
  if (eq_cs(name, "ascii") || eq_cs(name, "usascii")) return CV_ASCII;
  if (eq_cs(name, "utf16le")) return CV_UTF16LE;
  if (eq_cs(name, "utf16be")) return CV_UTF16BE;
  if (eq_cs(name, "utf16")) return CV_UTF16;
  if (eq_cs(name, "wchart")) return CV_WCHAR;
  return -1;
}

static int native_le(void) {
  unsigned x = 1;
  return *(unsigned char*)&x == 1;
}

static void put16(unsigned char* d, unsigned u, int be) {
  if (be) {
    d[0] = (unsigned char)(u >> 8);
    d[1] = (unsigned char)u;
  } else {
    d[0] = (unsigned char)u;
    d[1] = (unsigned char)(u >> 8);
  }
}

static int utf8_decode(const unsigned char* s, size_t n, unsigned* cp, size_t* used) {
  unsigned char c0;
  int need = 0;
  unsigned minv = 0;
  unsigned v = 0;
  int i;
  if (n == 0) return -1;
  c0 = s[0];
  if (c0 < 0x80) {
    *cp = c0;
    *used = 1;
    return 0;
  }
  if ((c0 & 0xE0) == 0xC0) {
    need = 2;
    v = c0 & 0x1Fu;
    minv = 0x80;
  } else if ((c0 & 0xF0) == 0xE0) {
    need = 3;
    v = c0 & 0x0Fu;
    minv = 0x800;
  } else if ((c0 & 0xF8) == 0xF0) {
    need = 4;
    v = c0 & 0x07u;
    minv = 0x10000;
  } else {
    return -2;
  }
  if (n < (size_t)need) return -1;
  for (i = 1; i < need; i++) {
    if ((s[i] & 0xC0) != 0x80) return -2;
    v = (v << 6) | (s[i] & 0x3Fu);
  }
  if (v < minv || v > 0x10FFFF) return -2;
  if (v >= 0xD800 && v <= 0xDFFF) return -2;
  *cp = v;
  *used = (size_t)need;
  return 0;
}

static int utf8_encode(unsigned cp, unsigned char* d) {
  if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
  if (cp < 0x80) {
    d[0] = (unsigned char)cp;
    return 1;
  }
  if (cp < 0x800) {
    d[0] = (unsigned char)(0xC0 | (cp >> 6));
    d[1] = (unsigned char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    d[0] = (unsigned char)(0xE0 | (cp >> 12));
    d[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    d[2] = (unsigned char)(0x80 | (cp & 0x3F));
    return 3;
  }
  d[0] = (unsigned char)(0xF0 | (cp >> 18));
  d[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
  d[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
  d[3] = (unsigned char)(0x80 | (cp & 0x3F));
  return 4;
}

static int utf16_decode(const unsigned char* s, size_t n, int be, unsigned* cp, size_t* used) {
  unsigned u;
  unsigned v;
  if (n < 2) return -1;
  u = be ? ((unsigned)s[0] << 8) | s[1] : (unsigned)s[0] | ((unsigned)s[1] << 8);
  if (u >= 0xDC00 && u <= 0xDFFF) return -2;
  if (u >= 0xD800 && u <= 0xDBFF) {
    if (n < 4) return -1;
    v = be ? ((unsigned)s[2] << 8) | s[3] : (unsigned)s[2] | ((unsigned)s[3] << 8);
    if (v < 0xDC00 || v > 0xDFFF) return -2;
    *cp = 0x10000 + (((u - 0xD800) << 10) | (v - 0xDC00));
    *used = 4;
    return 0;
  }
  *cp = u;
  *used = 2;
  return 0;
}

static int utf16_encode(unsigned cp, int be, unsigned char* d) {
  unsigned u;
  unsigned hi;
  unsigned lo;
  if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
  if (cp > 0xFFFF) {
    u = cp - 0x10000;
    hi = 0xD800 + (u >> 10);
    lo = 0xDC00 + (u & 0x3FF);
    put16(d, hi, be);
    put16(d + 2, lo, be);
    return 4;
  }
  put16(d, cp, be);
  return 2;
}

static int wchar_decode(const unsigned char* s, size_t n, unsigned* cp, size_t* used) {
  unsigned v = 0;
  int le = native_le();
  int i;
  if (n < 4) return -1;
  for (i = 0; i < 4; i++) {
    int shift = le ? i * 8 : (3 - i) * 8;
    v |= (unsigned)s[i] << shift;
  }
  if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return -2;
  *cp = v;
  *used = 4;
  return 0;
}

static int wchar_encode(unsigned cp, unsigned char* d) {
  int le = native_le();
  int i;
  if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
  for (i = 0; i < 4; i++) {
    int shift = le ? i * 8 : (3 - i) * 8;
    d[i] = (unsigned char)(cp >> shift);
  }
  return 4;
}

static int decode_cp(IconvState* st, const unsigned char* s, size_t n, unsigned* cp,
                     size_t* used) {
  if (st->from == CV_UTF8) return utf8_decode(s, n, cp, used);
  if (st->from == CV_ASCII) {
    if (n == 0) return -1;
    if (s[0] >= 0x80) return -2;
    *cp = s[0];
    *used = 1;
    return 0;
  }
  if (st->from == CV_LATIN1) {
    if (n == 0) return -1;
    *cp = s[0];
    *used = 1;
    return 0;
  }
  if (st->from == CV_CP1252 || st->from == CV_LATIN9) {
    if (n == 0) return -1;
    if (s[0] < 0x80) {
      *cp = s[0];
    } else {
      const unsigned* table =
          st->from == CV_CP1252 ? k_cp1252 : k_latin9;
      *cp = table[s[0] - 0x80];
    }
    *used = 1;
    return 0;
  }
  if (st->from == CV_WCHAR) return wchar_decode(s, n, cp, used);
  if (st->from == CV_UTF16 && st->from_be < 0) {
    unsigned u;
    if (n < 2) return -1;
    u = ((unsigned)s[0] << 8) | s[1];
    if (u == 0xFEFF) {
      st->from_be = 1;
      *used = 2;
      return 1;
    }
    if (u == 0xFFFE) {
      st->from_be = 0;
      *used = 2;
      return 1;
    }
    st->from_be = 0;
  }
  return utf16_decode(s, n, st->from_be > 0, cp, used);
}

static int encode_cp(IconvState* st, unsigned cp, unsigned char* d) {
  if (st->to == CV_UTF8) return utf8_encode(cp, d);
  if (st->to == CV_ASCII) {
    if (cp >= 0x80) return 0;
    d[0] = (unsigned char)cp;
    return 1;
  }
  if (st->to == CV_LATIN1) {
    if (cp >= 0x100) return 0;
    d[0] = (unsigned char)cp;
    return 1;
  }
  if (st->to == CV_CP1252) return map8_encode(k_cp1252, cp, d);
  if (st->to == CV_LATIN9) return map8_encode(k_latin9, cp, d);
  if (st->to == CV_WCHAR) return wchar_encode(cp, d);
  return utf16_encode(cp, st->to_be > 0, d);
}

static void iconv_reset(IconvState* st) {
  if (st->from == CV_UTF16) st->from_be = -1;
  if (st->to == CV_UTF16) {
    st->to_bom = 1;
    st->to_be = 0;
  }
}

iconv_t iconv_open(const char* tocode, const char* fromcode) {
  int to = charset_id(tocode);
  int from = charset_id(fromcode);
  IconvState* st;
  if (to < 0 || from < 0) {
    errno = EINVAL;
    return (iconv_t)-1;
  }
  st = malloc(sizeof(*st));
  if (st == NULL) {
    errno = ENOMEM;
    return (iconv_t)-1;
  }
  st->from = from;
  st->to = to;
  st->from_be = from == CV_UTF16BE ? 1 : from == CV_UTF16LE ? 0 : -1;
  st->to_be = to == CV_UTF16BE ? 1 : 0;
  st->to_bom = to == CV_UTF16 ? 1 : 0;
  return (iconv_t)st;
}

size_t iconv(iconv_t cd, char** inbuf, size_t* inbytesleft, char** outbuf,
             size_t* outbytesleft) {
  IconvState* st;
  if (cd == (iconv_t)-1 || cd == NULL) {
    errno = EINVAL;
    return (size_t)-1;
  }
  st = (IconvState*)cd;
  if (inbuf == NULL || *inbuf == NULL) {
    iconv_reset(st);
    return 0;
  }
  if (inbytesleft == NULL || outbuf == NULL || *outbuf == NULL || outbytesleft == NULL) {
    errno = EINVAL;
    return (size_t)-1;
  }
  while (*inbytesleft > 0) {
    unsigned cp = 0;
    size_t used = 0;
    unsigned char tmp[4];
    int rc = decode_cp(st, (const unsigned char*)*inbuf, *inbytesleft, &cp, &used);
    int need;
    if (rc == 1) {
      *inbuf += used;
      *inbytesleft -= used;
      continue;
    }
    if (rc == -1) {
      errno = EINVAL;
      return (size_t)-1;
    }
    if (rc != 0) {
      errno = EILSEQ;
      return (size_t)-1;
    }
    if (st->to_bom) {
      if (*outbytesleft < 2) {
        errno = E2BIG;
        return (size_t)-1;
      }
      (*outbuf)[0] = (char)0xFF;
      (*outbuf)[1] = (char)0xFE;
      *outbuf += 2;
      *outbytesleft -= 2;
      st->to_bom = 0;
    }
    need = encode_cp(st, cp, tmp);
    if (need <= 0) {
      errno = EILSEQ;
      return (size_t)-1;
    }
    if (*outbytesleft < (size_t)need) {
      errno = E2BIG;
      return (size_t)-1;
    }
    memcpy(*outbuf, tmp, (size_t)need);
    *inbuf += used;
    *inbytesleft -= used;
    *outbuf += need;
    *outbytesleft -= need;
  }
  return 0;
}

int iconv_close(iconv_t cd) {
  if (cd == (iconv_t)-1 || cd == NULL) {
    errno = EINVAL;
    return -1;
  }
  free(cd);
  return 0;
}
