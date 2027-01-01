/*
 * /etc/passwd and /etc/group lookups (no authentication / login yet).
 */
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PWD_LINE_MAX 256
#define PWD_FIELDS 7
#define GRP_FIELDS 4
#define GRP_MEM_MAX 8

/* Buffered line reading. The databases are small, but a 1-byte read()
 * per character turns one lookup into ~1k syscalls — each of them a
 * round-trip to ext4d in microkernel mode, which is how `ps -ef`
 * (one getpwuid per process) acquired a half-second startup lag.
 * ReadLine refills in chunks and serves bytes out of the buffer.
 * State is per stream: passwd, group and shells iterate independently. */
#define PWD_IO_CHUNK 512
typedef struct {
  int fd;
  char buf[PWD_IO_CHUNK];
  size_t pos;
  size_t len;
} LineReader;

static void ReaderOpen(LineReader* r, const char* path) {
  if (r->fd >= 0) {
    close(r->fd);
  }
  r->fd = open(path, O_RDONLY);
  r->pos = 0;
  r->len = 0;
}

static void ReaderClose(LineReader* r) {
  if (r->fd >= 0) {
    close(r->fd);
  }
  r->fd = -1;
  r->pos = 0;
  r->len = 0;
}

static int ReadLine(LineReader* r, char* buf, size_t cap) {
  size_t n = 0;
  while (n + 1 < cap) {
    if (r->pos >= r->len) {
      ssize_t got = read(r->fd, r->buf, sizeof(r->buf));
      if (got < 0) {
        return -1;
      }
      if (got == 0) {
        break;
      }
      r->len = (size_t)got;
      r->pos = 0;
    }
    char c = r->buf[r->pos++];
    if (c == '\n') {
      break;
    }
    buf[n++] = c;
  }
  buf[n] = '\0';
    return (int)n;
}

static int SplitColon(char* line, char** fields, int max_fields) {
  int n = 0;
  char* p = line;
  fields[n++] = p;
  while (*p != '\0' && n < max_fields) {
    if (*p == ':') {
      *p = '\0';
      fields[n++] = p + 1;
    }
    p++;
  }
  return n;
}

/* ---- passwd ---- */

static LineReader g_pw_reader = {-1, {0}, 0, 0};
static struct passwd g_pw;
static char g_pw_buf[PWD_LINE_MAX];
static char* g_pw_fields[PWD_FIELDS];

static void ClearPasswd(void) {
  memset(&g_pw, 0, sizeof(g_pw));
}

static struct passwd* ParsePasswdLine(char* line) {
  if (line[0] == '\0' || line[0] == '#') {
    return NULL;
  }
  size_t len = strlen(line);
  if (len >= sizeof(g_pw_buf)) {
    return NULL;
  }
  memcpy(g_pw_buf, line, len + 1);
  int n = SplitColon(g_pw_buf, g_pw_fields, PWD_FIELDS);
  if (n < PWD_FIELDS) {
    return NULL;
  }
  ClearPasswd();
  g_pw.pw_name = g_pw_fields[0];
  g_pw.pw_passwd = g_pw_fields[1];
  g_pw.pw_uid = (uid_t)atoi(g_pw_fields[2]);
  g_pw.pw_gid = (gid_t)atoi(g_pw_fields[3]);
  g_pw.pw_gecos = g_pw_fields[4];
  g_pw.pw_dir = g_pw_fields[5];
  g_pw.pw_shell = g_pw_fields[6];
  return &g_pw;
}

void setpwent(void) {
  ReaderOpen(&g_pw_reader, "/etc/passwd");
}

void endpwent(void) {
  ReaderClose(&g_pw_reader);
}

struct passwd* getpwent(void) {
  if (g_pw_reader.fd < 0) {
    setpwent();
    if (g_pw_reader.fd < 0) {
      errno = ENOENT;
      return NULL;
    }
  }
  for (;;) {
    char line[PWD_LINE_MAX];
    int n = ReadLine(&g_pw_reader, line, sizeof(line));
    if (n < 0) {
      return NULL;
    }
    if (n == 0) {
      return NULL;
    }
    struct passwd* pw = ParsePasswdLine(line);
    if (pw != NULL) {
      return pw;
    }
  }
}

struct passwd* getpwnam(const char* name) {
  if (name == NULL) {
    errno = EINVAL;
    return NULL;
  }
  setpwent();
  for (;;) {
    struct passwd* pw = getpwent();
    if (pw == NULL) {
      endpwent();
      return NULL;
    }
    if (strcmp(pw->pw_name, name) == 0) {
      endpwent();
      return pw;
    }
  }
}

struct passwd* getpwuid(uid_t uid) {
  setpwent();
  for (;;) {
    struct passwd* pw = getpwent();
    if (pw == NULL) {
      endpwent();
      return NULL;
    }
    if (pw->pw_uid == uid) {
      endpwent();
      return pw;
    }
  }
}

/* ---- group ---- */

static LineReader g_gr_reader = {-1, {0}, 0, 0};
static struct group g_gr;
static char g_gr_buf[PWD_LINE_MAX];
static char* g_gr_fields[GRP_FIELDS];
static char* g_gr_mem[GRP_MEM_MAX + 1];
static char g_gr_mem_buf[PWD_LINE_MAX];

static void ClearGroup(void) {
  memset(&g_gr, 0, sizeof(g_gr));
  memset(g_gr_mem, 0, sizeof(g_gr_mem));
}

static struct group* ParseGroupLine(char* line) {
  if (line[0] == '\0' || line[0] == '#') {
    return NULL;
  }
  size_t len = strlen(line);
  if (len >= sizeof(g_gr_buf)) {
    return NULL;
  }
  memcpy(g_gr_buf, line, len + 1);
  int n = SplitColon(g_gr_buf, g_gr_fields, GRP_FIELDS);
  if (n < 3) {
    return NULL;
  }
  ClearGroup();
  g_gr.gr_name = g_gr_fields[0];
  g_gr.gr_passwd = g_gr_fields[1];
  g_gr.gr_gid = (gid_t)atoi(g_gr_fields[2]);
  g_gr_mem[0] = NULL;
  if (n >= 4 && g_gr_fields[3] != NULL && g_gr_fields[3][0] != '\0') {
    size_t mlen = strlen(g_gr_fields[3]);
    if (mlen >= sizeof(g_gr_mem_buf)) {
      return NULL;
    }
    memcpy(g_gr_mem_buf, g_gr_fields[3], mlen + 1);
    int mi = 0;
    char* p = g_gr_mem_buf;
    g_gr_mem[mi++] = p;
    while (*p != '\0' && mi < GRP_MEM_MAX) {
      if (*p == ',') {
        *p = '\0';
        g_gr_mem[mi++] = p + 1;
      }
      p++;
    }
    g_gr_mem[mi] = NULL;
  }
  g_gr.gr_mem = g_gr_mem;
  return &g_gr;
}

void setgrent(void) {
  ReaderOpen(&g_gr_reader, "/etc/group");
}

void endgrent(void) {
  ReaderClose(&g_gr_reader);
}

struct group* getgrent(void) {
  if (g_gr_reader.fd < 0) {
    setgrent();
    if (g_gr_reader.fd < 0) {
      errno = ENOENT;
      return NULL;
    }
  }
  for (;;) {
    char line[PWD_LINE_MAX];
    int n = ReadLine(&g_gr_reader, line, sizeof(line));
    if (n < 0) {
      return NULL;
    }
    if (n == 0) {
      return NULL;
    }
    struct group* gr = ParseGroupLine(line);
    if (gr != NULL) {
      return gr;
    }
  }
}

struct group* getgrnam(const char* name) {
  if (name == NULL) {
    errno = EINVAL;
    return NULL;
  }
  setgrent();
  for (;;) {
    struct group* gr = getgrent();
    if (gr == NULL) {
      endgrent();
      return NULL;
    }
    if (strcmp(gr->gr_name, name) == 0) {
      endgrent();
      return gr;
    }
  }
}

struct group* getgrgid(gid_t gid) {
  setgrent();
  for (;;) {
    struct group* gr = getgrent();
    if (gr == NULL) {
      endgrent();
      return NULL;
    }
    if (gr->gr_gid == gid) {
      endgrent();
      return gr;
    }
  }
}

#define GROUPLIST_MAX 64

static int GroupListContains(const gid_t* groups, int n, gid_t gid) {
  int i;
  for (i = 0; i < n; i++) {
    if (groups[i] == gid) {
      return 1;
    }
  }
  return 0;
}

/* As in glibc, a buffer that is absent or too small yields -1 with *ngroups
 * set to the number of entries needed. */
int getgrouplist(const char* user, gid_t group, gid_t* groups, int* ngroups) {
  gid_t tmp[GROUPLIST_MAX];
  int n = 0;
  int i;

  if (user == NULL || ngroups == NULL) {
    errno = EINVAL;
    return -1;
  }
  tmp[n++] = group;
  setgrent();
  for (;;) {
    struct group* gr = getgrent();
    char** mem;
    if (gr == NULL) {
      break;
    }
    if (GroupListContains(tmp, n, gr->gr_gid) || gr->gr_mem == NULL) {
      continue;
    }
    for (mem = gr->gr_mem; *mem != NULL; mem++) {
      if (strcmp(*mem, user) == 0) {
        if (n < GROUPLIST_MAX) {
          tmp[n++] = gr->gr_gid;
        }
        break;
      }
    }
  }
  endgrent();
  if (groups == NULL || *ngroups < n) {
    *ngroups = n;
    return -1;
  }
  for (i = 0; i < n; i++) {
    groups[i] = tmp[i];
  }
  *ngroups = n;
  return n;
}

int initgroups(const char* user, gid_t group) {
  gid_t groups[GROUPLIST_MAX];
  int ngroups = GROUPLIST_MAX;
  if (user == NULL) {
    errno = EINVAL;
    return -1;
  }
  if (getgrouplist(user, group, groups, &ngroups) < 0) {
    groups[0] = group;
    ngroups = 1;
  }
  return setgroups(ngroups, groups);
}

static LineReader g_shells_reader = {-1, {0}, 0, 0};
static int g_shells_default;
static char g_shell_line[PWD_LINE_MAX];

void setusershell(void) {
  ReaderOpen(&g_shells_reader, "/etc/shells");
  g_shells_default = 0;
}

void endusershell(void) {
  ReaderClose(&g_shells_reader);
  g_shells_default = 0;
}

char* getusershell(void) {
  if (g_shells_reader.fd < 0 && g_shells_default == 0) {
    setusershell();
  }
  if (g_shells_reader.fd < 0) {
    if (g_shells_default == 0) {
      g_shells_default = 1;
      return "/bin/sh";
    }
    return NULL;
  }
  for (;;) {
    int n = ReadLine(&g_shells_reader, g_shell_line, sizeof(g_shell_line));
    char* p;
    char* end;
    if (n <= 0) {
      return NULL;
    }
    p = g_shell_line;
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    if (*p == '\0' || *p == '#') {
      continue;
    }
    end = p;
    while (*end != '\0' && *end != ' ' && *end != '\t' && *end != '#') {
      end++;
    }
    *end = '\0';
    if (p != g_shell_line) {
      memmove(g_shell_line, p, (size_t)(end - p) + 1);
    }
    return g_shell_line;
  }
}

static int CopyPasswd(struct passwd* dst, const struct passwd* src, char* buf,
                      size_t buflen) {
  size_t n0 = strlen(src->pw_name) + 1;
  size_t n1 = strlen(src->pw_passwd) + 1;
  size_t n2 = strlen(src->pw_gecos) + 1;
  size_t n3 = strlen(src->pw_dir) + 1;
  size_t n4 = strlen(src->pw_shell) + 1;
  if (n0 + n1 + n2 + n3 + n4 > buflen) {
    return ERANGE;
  }
  char* p = buf;
  memcpy(p, src->pw_name, n0);
  dst->pw_name = p;
  p += n0;
  memcpy(p, src->pw_passwd, n1);
  dst->pw_passwd = p;
  p += n1;
  dst->pw_uid = src->pw_uid;
  dst->pw_gid = src->pw_gid;
  memcpy(p, src->pw_gecos, n2);
  dst->pw_gecos = p;
  p += n2;
  memcpy(p, src->pw_dir, n3);
  dst->pw_dir = p;
  p += n3;
  memcpy(p, src->pw_shell, n4);
  dst->pw_shell = p;
  return 0;
}

int getpwnam_r(const char* name, struct passwd* pwd, char* buf, size_t buflen,
               struct passwd** result) {
  if (result != NULL) *result = NULL;
  if (name == NULL || pwd == NULL || buf == NULL) return EINVAL;
  struct passwd* found = getpwnam(name);
  if (found == NULL) return 0;
  int err = CopyPasswd(pwd, found, buf, buflen);
  if (err != 0) return err;
  if (result != NULL) *result = pwd;
  return 0;
}

int getpwuid_r(uid_t uid, struct passwd* pwd, char* buf, size_t buflen,
               struct passwd** result) {
  if (result != NULL) *result = NULL;
  if (pwd == NULL || buf == NULL) return EINVAL;
  struct passwd* found = getpwuid(uid);
  if (found == NULL) return 0;
  int err = CopyPasswd(pwd, found, buf, buflen);
  if (err != 0) return err;
  if (result != NULL) *result = pwd;
  return 0;
}

static int CopyGroup(struct group* dst, const struct group* src, char* buf,
                     size_t buflen) {
  size_t n0 = strlen(src->gr_name) + 1;
  size_t n1 = strlen(src->gr_passwd) + 1;
  int nmem = 0;
  size_t names = 0;
  if (src->gr_mem != NULL) {
    while (src->gr_mem[nmem] != NULL) {
      names += strlen(src->gr_mem[nmem]) + 1;
      nmem++;
    }
  }
  size_t ptrs = (size_t)(nmem + 1) * sizeof(char*);
  if (n0 + n1 + names + ptrs > buflen) return ERANGE;
  char* p = buf;
  memcpy(p, src->gr_name, n0);
  dst->gr_name = p;
  p += n0;
  memcpy(p, src->gr_passwd, n1);
  dst->gr_passwd = p;
  p += n1;
  dst->gr_gid = src->gr_gid;
  char** mem = (char**)p;
  p += ptrs;
  for (int i = 0; i < nmem; i++) {
    size_t n = strlen(src->gr_mem[i]) + 1;
    memcpy(p, src->gr_mem[i], n);
    mem[i] = p;
    p += n;
  }
  mem[nmem] = NULL;
  dst->gr_mem = mem;
  return 0;
}

int getgrnam_r(const char* name, struct group* grp, char* buf, size_t buflen,
               struct group** result) {
  if (result != NULL) *result = NULL;
  if (name == NULL || grp == NULL || buf == NULL) return EINVAL;
  struct group* found = getgrnam(name);
  if (found == NULL) return 0;
  int err = CopyGroup(grp, found, buf, buflen);
  if (err != 0) return err;
  if (result != NULL) *result = grp;
  return 0;
}

int getgrgid_r(gid_t gid, struct group* grp, char* buf, size_t buflen,
               struct group** result) {
  if (result != NULL) *result = NULL;
  if (grp == NULL || buf == NULL) return EINVAL;
  struct group* found = getgrgid(gid);
  if (found == NULL) return 0;
  int err = CopyGroup(grp, found, buf, buflen);
  if (err != 0) return err;
  if (result != NULL) *result = grp;
  return 0;
}
