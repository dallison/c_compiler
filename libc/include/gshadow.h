#ifndef davecc_gshadow_h
#define davecc_gshadow_h

struct sgrp {
  char* sg_namp;
  char* sg_passwd;
  char** sg_adm;
  char** sg_mem;
};

#ifdef __cplusplus
extern "C" {
#endif

void setsgent(void);
void endsgent(void);
struct sgrp* getsgent(void);
struct sgrp* getsgnam(const char* name);
int putsgent(const struct sgrp* g, void* stream);

#ifdef __cplusplus
}
#endif

#endif
