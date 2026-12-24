#ifndef davecc_netinet_ether_h
#define davecc_netinet_ether_h

#include <netinet/if_ether.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ether_addr {
  unsigned char ether_addr_octet[6];
};

char* ether_ntoa(const struct ether_addr* addr);
struct ether_addr* ether_aton(const char* asc);
int ether_ntohost(char* hostname, const struct ether_addr* addr);
int ether_hostton(const char* hostname, struct ether_addr* addr);

#ifdef __cplusplus
}
#endif

#endif
