#ifndef davecc_sys_capability_h
#define davecc_sys_capability_h

#include <stdint.h>

typedef struct __user_cap_header_struct {
  uint32_t version;
  int pid;
} * cap_user_header_t;

typedef struct __user_cap_data_struct {
  uint32_t effective;
  uint32_t permitted;
  uint32_t inheritable;
} * cap_user_data_t;

#ifdef __cplusplus
extern "C" {
#endif

int capget(cap_user_header_t header, cap_user_data_t data);
int capset(cap_user_header_t header, const cap_user_data_t data);

#ifdef __cplusplus
}
#endif

#endif
