#ifndef davecc_aliases_h
#define davecc_aliases_h

#include <stddef.h>

struct aliasent {
  char* alias_name;
  size_t alias_members_len;
  char** alias_members;
  int alias_local;
};

#ifdef __cplusplus
extern "C" {
#endif

void setaliasent(void);
void endaliasent(void);
struct aliasent* getaliasent(void);
struct aliasent* getaliasbyname(const char* name);

#ifdef __cplusplus
}
#endif

#endif
