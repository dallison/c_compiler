#ifndef sys_ipc_h
#define sys_ipc_h

#include <sys/types.h>

typedef int key_t;

#define IPC_PRIVATE ((key_t)0)
#define IPC_CREAT 01000
#define IPC_EXCL 02000
#define IPC_NOWAIT 04000
#define IPC_RMID 0
#define IPC_SET 1
#define IPC_STAT 2

/* glibc aarch64 ipc_perm is 48 bytes. */
struct ipc_perm {
  key_t key;
  uid_t uid;
  gid_t gid;
  uid_t cuid;
  gid_t cgid;
  unsigned int mode;
  unsigned short __seq;
  unsigned short __pad1;
  unsigned long __unused1;
  unsigned long __unused2;
};

#ifdef __cplusplus
extern "C" {
#endif

key_t ftok(const char* path, int id);

#ifdef __cplusplus
}
#endif

#endif
