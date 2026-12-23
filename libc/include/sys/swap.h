#ifndef davecc_sys_swap_h
#define davecc_sys_swap_h

#define SWAP_FLAG_PREFER 0x8000
#define SWAP_FLAG_PRIO_MASK 0x7fff
#define SWAP_FLAG_PRIO_SHIFT 0
#define SWAP_FLAG_DISCARD 0x10000

#ifdef __cplusplus
extern "C" {
#endif

int swapon(const char* path, int swapflags);
int swapoff(const char* path);

#ifdef __cplusplus
}
#endif

#endif /* davecc_sys_swap_h */
