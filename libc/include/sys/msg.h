#ifndef davecc_sys_msg_h
#define davecc_sys_msg_h

#include <sys/ipc.h>
#include <sys/types.h>
#include <time.h>

#define MSG_NOERROR 010000

struct msqid_ds {
  struct ipc_perm msg_perm;
  time_t msg_stime;
  time_t msg_rtime;
  time_t msg_ctime;
  unsigned long msg_cbytes;
  unsigned long msg_qnum;
  unsigned long msg_qbytes;
  pid_t msg_lspid;
  pid_t msg_lrpid;
  unsigned long __unused[2];
};

#ifdef __cplusplus
extern "C" {
#endif

int msgget(key_t key, int msgflg);
int msgsnd(int msqid, const void* msgp, size_t msgsz, int msgflg);
ssize_t msgrcv(int msqid, void* msgp, size_t msgsz, long msgtyp, int msgflg);
int msgctl(int msqid, int cmd, struct msqid_ds* buf);

#ifdef __cplusplus
}
#endif

#endif
