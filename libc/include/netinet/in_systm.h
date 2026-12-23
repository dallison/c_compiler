#ifndef davecc_netinet_in_systm_h
#define davecc_netinet_in_systm_h

#if defined(__DAVECC_NATIVE_DARWIN__)
#include_next <netinet/in_systm.h>
#else

#include <stdint.h>

typedef uint16_t n_short;
typedef uint32_t n_long;
typedef uint32_t n_time;

#endif

#endif
