//
//  nl_types.h
//  c_compiler
//
//  Message catalogs (catopen / catgets / catclose).
//

#ifndef __davecc_nl_types_h__
#define __davecc_nl_types_h__

#ifdef __cplusplus
extern "C" {
#endif

typedef void* nl_catd;
typedef int nl_item;

#define NL_SETD 1
#define NL_CAT_LOCALE 1

nl_catd catopen(const char* name, int oflag);
char* catgets(nl_catd catalog, int set_id, int msg_id, const char* dfault);
int catclose(nl_catd catalog);

#ifdef __cplusplus
}
#endif

#endif /* __davecc_nl_types_h__ */
