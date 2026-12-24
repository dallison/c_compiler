#ifndef davecc_ttyent_h
#define davecc_ttyent_h

struct ttyent {
  char* ty_name;
  char* ty_getty;
  char* ty_type;
  int ty_status;
  char* ty_window;
  char* ty_comment;
};

#define TTY_ON 0x01
#define TTY_SECURE 0x02

#ifdef __cplusplus
extern "C" {
#endif

struct ttyent* getttyent(void);
struct ttyent* getttynam(const char* name);
int setttyent(void);
int endttyent(void);

#ifdef __cplusplus
}
#endif

#endif
