#ifndef davecc_daveos_syscalls_h
#define davecc_daveos_syscalls_h

/*
 * DaveOS native SVC ABI: number in x8 (Linux aarch64 convention).
 * Linux-shaped calls use __NR_* from davecc/linux/aarch64/syscall_numbers.h.
 * DaveOS-only / guest-shaped extensions use DAVEOS_SYS_BASE + N (still x8).
 * Keep in sync with daveos/kernel/daveos_syscalls.h.
 */

#define DAVEOS_SYS_BASE 0x1000

#define DAVEOS_SYS_SENDFD (DAVEOS_SYS_BASE + 0)
#define DAVEOS_SYS_RECVFD (DAVEOS_SYS_BASE + 1)
#define DAVEOS_SYS_GETPROCS (DAVEOS_SYS_BASE + 2)
#define DAVEOS_SYS_GETMOUNTS (DAVEOS_SYS_BASE + 3)
#define DAVEOS_SYS_GETMEMINFO (DAVEOS_SYS_BASE + 4)
#define DAVEOS_SYS_SYSLIMIT (DAVEOS_SYS_BASE + 5)
#define DAVEOS_SYS_DLOPEN (DAVEOS_SYS_BASE + 6)
#define DAVEOS_SYS_DLSYM (DAVEOS_SYS_BASE + 7)
/* DLCLOSE x1 is this struct, or 0 to finish an unload that already reported
 * fini addresses. A last reference with x1 non-zero fills the struct and
 * returns 1; the caller runs the array in reverse, then DT_FINI, then calls
 * again with x1 = 0. Layout matches DaveOsDlcloseInfo in the kernel. */
#define DAVEOS_SYS_DLCLOSE (DAVEOS_SYS_BASE + 8)

struct daveos_dlclose_info {
  unsigned long long fini;
  unsigned long long fini_array;
  unsigned long long fini_count;
};
#define DAVEOS_SYS_NETIF (DAVEOS_SYS_BASE + 9)
#define DAVEOS_SYS_PING (DAVEOS_SYS_BASE + 10)
#define DAVEOS_SYS_NETSTAT (DAVEOS_SYS_BASE + 11)
#define DAVEOS_SYS_SUBSPACE_OPEN (DAVEOS_SYS_BASE + 12)
#define DAVEOS_SYS_SUBSPACE_CALL (DAVEOS_SYS_BASE + 13)
#define DAVEOS_SYS_SUBSPACE_CLOSE (DAVEOS_SYS_BASE + 14)
#define DAVEOS_SYS_SELECT (DAVEOS_SYS_BASE + 15)
#define DAVEOS_SYS_FS_STATUS (DAVEOS_SYS_BASE + 16)
#define DAVEOS_SYS_FS_DESCRIPTOR_STATUS (DAVEOS_SYS_BASE + 17)
#define DAVEOS_SYS_FS_OPEN_DIRECTORY (DAVEOS_SYS_BASE + 18)
#define DAVEOS_SYS_FS_READ_DIRECTORY (DAVEOS_SYS_BASE + 19)
#define DAVEOS_SYS_FS_CLOSE_DIRECTORY (DAVEOS_SYS_BASE + 20)
#define DAVEOS_SYS_FS_CANONICAL (DAVEOS_SYS_BASE + 21)
#define DAVEOS_SYS_FS_SET_MODIFICATION_TIME (DAVEOS_SYS_BASE + 22)
#define DAVEOS_SYS_SHM_OPEN (DAVEOS_SYS_BASE + 23)
#define DAVEOS_SYS_SHM_UNLINK (DAVEOS_SYS_BASE + 24)
/* THREAD_CREATE x4 is this struct, or 0 for a 256 KiB joinable stack with no
 * guard. Pass 0 explicitly. Keep the layout identical to DaveOsThreadCreate
 * in daveos/kernel/daveos_syscalls.h. */
#define DAVEOS_SYS_THREAD_CREATE (DAVEOS_SYS_BASE + 25)
#define DAVEOS_THREAD_DETACHED 1u
#define DAVEOS_THREAD_STACK_MIN (16u * 1024u)

struct daveos_thread_create {
  unsigned long long stack_base;
  unsigned long long stack_size;
  unsigned long long guard_size;
  unsigned flags;
  unsigned reserved;
};
#define DAVEOS_SYS_THREAD_JOIN (DAVEOS_SYS_BASE + 26)
#define DAVEOS_SYS_THREAD_DETACH (DAVEOS_SYS_BASE + 27)
#define DAVEOS_SYS_THREAD_EXIT (DAVEOS_SYS_BASE + 28)
#define DAVEOS_SYS_THREAD_SELF (DAVEOS_SYS_BASE + 29)
#define DAVEOS_SYS_THREAD_SLEEP (DAVEOS_SYS_BASE + 30)
#define DAVEOS_SYS_HEAP_LOCK (DAVEOS_SYS_BASE + 31)
#define DAVEOS_SYS_HEAP_UNLOCK (DAVEOS_SYS_BASE + 32)
#define DAVEOS_SYS_ADDR_WAIT (DAVEOS_SYS_BASE + 33)
#define DAVEOS_SYS_ADDR_WAKE (DAVEOS_SYS_BASE + 34)
#define DAVEOS_SYS_HARDWARE_CONCURRENCY (DAVEOS_SYS_BASE + 35)
#define DAVEOS_SYS_GET_TP (DAVEOS_SYS_BASE + 36)
#define DAVEOS_SYS_SET_TP (DAVEOS_SYS_BASE + 54)
#define DAVEOS_SYS_PING6 (DAVEOS_SYS_BASE + 55)
#define DAVEOS_SYS_NETIF6 (DAVEOS_SYS_BASE + 56)
/* x0 = user pointer to daveos_aio_req. Queues a positioned read or write. */
#define DAVEOS_SYS_AIO (DAVEOS_SYS_BASE + 57)
/* x0 = tid in this process. Wake that thread out of a blocking wait. */
#define DAVEOS_SYS_THREAD_KICK (DAVEOS_SYS_BASE + 58)
/* x0 = path, x1 = bias, x2 = map_start, x3 = map_end. Used by ld-daveos to
 * publish userland-mapped DT_NEEDED DSOs onto the kernel link map for dlsym. */
#define DAVEOS_SYS_DLREGISTER (DAVEOS_SYS_BASE + 59)
/* x0 = pipe write fd, x1 = size (0 = default), x2 = uint64_t* capacity or 0.
 * Returns a user pointer to a reliable subspace pipe slot. */
#define DAVEOS_SYS_PIPE_BUF (DAVEOS_SYS_BASE + 60)
/* x0 = pipe fd, x1 = buffer, x2 = capacity. Copies the NUL-terminated
 * subspace channel name and returns its length, excluding the NUL. */
#define DAVEOS_SYS_PIPE_CHAN (DAVEOS_SYS_BASE + 61)
/* x0 = pipe fd. Returns a new read fd with its own cursor. ENOTSUP for a ring. */
#define DAVEOS_SYS_PIPE_READER (DAVEOS_SYS_BASE + 62)
/* x0 = pipe read fd, x1 = struct pipe_msg*. Returns the length, 0 at EOF.
 * data stays valid until the next pipe_msg or read on this fd, or close. */
#define DAVEOS_SYS_PIPE_MSG (DAVEOS_SYS_BASE + 63)
/* x0 = pidfd, x1 = int* fds, x2 = count, x3 = flags. Overwrites |fds| with
 * local dups of those target descriptors. Returns 0 or -errno. */
#define DAVEOS_SYS_PIDFD_GETFDS (DAVEOS_SYS_BASE + 64)
/* x0 = pipe or unix-socket fd, x1 = pointer to two int32 fields
 * (num_slots, slot_size), x2 = 0 query, 1 set. Set rebuilds the channel
 * and recreates its publisher. A socket updates both directions. The
 * struct comes back with the applied values. */
#define DAVEOS_SYS_PIPE_GEOMETRY (DAVEOS_SYS_BASE + 65)
/* x0 = size, x1 = flags. Contiguous pinned DMA buffer fd. */
#define DAVEOS_SYS_PMEM_CREATE (DAVEOS_SYS_BASE + 66)
/* x0 = fd, x1 = DaveOsPmemInfo*. */
#define DAVEOS_SYS_PMEM_INFO (DAVEOS_SYS_BASE + 67)
/* x0 = fd, x1 = op, x2 = offset, x3 = length. */
#define DAVEOS_SYS_PMEM_SYNC (DAVEOS_SYS_BASE + 68)
/* x0 = ssid user pointer, x1 = psk user pointer. WPA2-PSK join on wlan0. */
#define DAVEOS_SYS_WLAN_JOIN (DAVEOS_SYS_BASE + 69)
/* x0 = link-map index, x1 = DaveOsDlPhdr*. Returns 1 when an object was
 * written, 0 when index is past the last object, or -errno. */
#define DAVEOS_SYS_DL_ITERATE (DAVEOS_SYS_BASE + 72)
/* tid, struct daveos_thread_create*: usable stack excludes the guard. */
#define DAVEOS_SYS_THREAD_GETATTR (DAVEOS_SYS_BASE + 73)

#ifndef DAVEOS_DL_PHDR_STRUCT
#define DAVEOS_DL_PHDR_STRUCT
struct DaveOsDlPhdr {
  unsigned long long load_bias;
  unsigned long long map_start;
  unsigned long long map_end;
  char name[64];
};
#endif

#ifndef DAVEOS_PMEM_INFO_STRUCT
#define DAVEOS_PMEM_INFO_STRUCT
struct DaveOsPmemInfo {
  unsigned long long phys;
  unsigned long long size;
  unsigned long long flags;
};
#endif

#ifndef DAVEOS_PMEM_CLOEXEC
#define DAVEOS_PMEM_CLOEXEC 0x80000u
#endif
#ifndef DAVEOS_PMEM_SYNC_CLEAN
#define DAVEOS_PMEM_SYNC_CLEAN 1
#endif
#ifndef DAVEOS_PMEM_SYNC_INVAL
#define DAVEOS_PMEM_SYNC_INVAL 2
#endif
#ifndef DAVEOS_PMEM_SYNC_FLUSH
#define DAVEOS_PMEM_SYNC_FLUSH 3
#endif

#define DAVEOS_SYS_MONOTONIC_TIME (DAVEOS_SYS_BASE + 37)
#define DAVEOS_SYS_REALTIME_TIME (DAVEOS_SYS_BASE + 38)
#define DAVEOS_SYS_STATFS (DAVEOS_SYS_BASE + 39)
#define DAVEOS_SYS_TZDB_VERSION (DAVEOS_SYS_BASE + 40)
#define DAVEOS_SYS_TZDB_GENERATION (DAVEOS_SYS_BASE + 41)
#define DAVEOS_SYS_TZDB_RELOAD (DAVEOS_SYS_BASE + 42)
#define DAVEOS_SYS_TZDB_CURRENT_ZONE (DAVEOS_SYS_BASE + 43)
#define DAVEOS_SYS_TZDB_ZONE_COUNT (DAVEOS_SYS_BASE + 44)
#define DAVEOS_SYS_TZDB_ZONE_NAME (DAVEOS_SYS_BASE + 45)
#define DAVEOS_SYS_TZDB_LOCATE_ZONE (DAVEOS_SYS_BASE + 46)
#define DAVEOS_SYS_TZDB_SYS_INFO (DAVEOS_SYS_BASE + 47)
#define DAVEOS_SYS_TZDB_LOCAL_INFO (DAVEOS_SYS_BASE + 48)
#define DAVEOS_SYS_TZDB_LEAP_COUNT (DAVEOS_SYS_BASE + 49)
#define DAVEOS_SYS_TZDB_LEAP_INFO (DAVEOS_SYS_BASE + 50)
#define DAVEOS_SYS_GETHOSTNAME (DAVEOS_SYS_BASE + 51)
#define DAVEOS_SYS_SETEUID (DAVEOS_SYS_BASE + 52)
#define DAVEOS_SYS_SETEGID (DAVEOS_SYS_BASE + 53)

#define DAVEOS_AT_FDCWD (-100)

/* mlockall(2) flags — Linux values. */
#define DAVEOS_MCL_CURRENT 1
#define DAVEOS_MCL_FUTURE 2
#define DAVEOS_MCL_ONFAULT 4

/* reboot(2) magic / commands — Linux values. */
#define DAVEOS_LINUX_REBOOT_MAGIC1 0xfee1dead
#define DAVEOS_LINUX_REBOOT_MAGIC2 672274793
#define DAVEOS_LINUX_REBOOT_CMD_RESTART 0x01234567
#define DAVEOS_LINUX_REBOOT_CMD_HALT 0xcdef0123
#define DAVEOS_LINUX_REBOOT_CMD_POWER_OFF 0x4321fedc

#define DAVEOS_NETIF_GET 0
#define DAVEOS_NETIF_SET 1
/* x1 = array of daveos_iflist, x2 = capacity. Returns the interface count. */
#define DAVEOS_NETIF_LIST 2

/* Linux-compatible clone / pidfd bits (DaveOS subset). */
#ifndef CLONE_PIDFD
#define CLONE_PIDFD 0x1000
#endif
#ifndef PIDFD_NONBLOCK
#define PIDFD_NONBLOCK 0x800
#endif

#define DAVEOS_NETSTAT_TCP 6
#define DAVEOS_NETSTAT_UDP 17

struct daveos_netif {
  char name[16];
  unsigned addr;
  unsigned netmask;
  unsigned gateway;
  unsigned flags; /* IFF_* values from net/if.h */
};

/* One interface for DAVEOS_NETIF_LIST. Matches DaveOsIfList. */
struct daveos_iflist {
  char name[16];
  int index;
  unsigned flags;
  unsigned addr;
  unsigned netmask;
  unsigned char addr6[16];
  unsigned prefix6;
  unsigned v6_on;
};

/* DAVEOS_SYS_AIO. state/error/result are user addresses of the aiocb words.
 * writing is the opcode: 0 read, 1 write, 2 fsync, 3 fdatasync.
 * reqprio is aio_reqprio; a lower value is served first. */
struct daveos_aio_req {
  int fd;
  int writing;
  unsigned long long buf;
  unsigned long long len;
  unsigned long long off;
  unsigned long long state;
  unsigned long long error;
  unsigned long long result;
  int reqprio;
  int pad;
};

/* Network-order IPv6. prefix_len is in bits. flags bit0 = configured. */
struct daveos_netif6 {
  char name[16];
  unsigned char addr[16];
  unsigned char gateway[16];
  unsigned prefix_len;
  unsigned flags;
};

/* Host-endian; TCP state matches kernel TcpSock::State; UDP 0=bound 1=connected. */
struct daveos_sockinfo {
  unsigned proto;
  unsigned state;
  unsigned local_addr;
  unsigned remote_addr;
  unsigned short local_port;
  unsigned short remote_port;
};

#ifdef __cplusplus
extern "C" {
#endif
int init_module(const char* path);
int delete_module(const char* name);
int daveos_netif(int op, struct daveos_netif* nif);
int daveos_netif6(int op, struct daveos_netif6* nif);
int daveos_wlan_join(const char* ssid, const char* psk);
int daveos_ping(unsigned addr, unsigned timeout_ms);
int daveos_ping6(const unsigned char addr[16], unsigned timeout_ms);
/* Copy up to |max| AF_INET socket rows; returns count or -1. */
int daveos_netstat(struct daveos_sockinfo* buf, int max);
/*
 * Linux clone(2) syscall ABI (aarch64 argument order). With CLONE_PIDFD,
 * *parent_tid receives the new pidfd. Returns child pid to the parent, 0
 * in the child.
 */
long daveos_clone(unsigned long flags, void* child_stack, int* parent_tid,
                  void* tls, int* child_tid);
#ifdef __cplusplus
}
#endif

/* TTY ioctls (Linux aarch64 / asm-generic values). */
#define DAVEOS_TIOCSCTTY 0x540E
#define DAVEOS_TIOCGPGRP 0x540F
#define DAVEOS_TIOCSPGRP 0x5410
#define DAVEOS_TIOCGWINSZ 0x5413
#define DAVEOS_TIOCGSID 0x5429
#define DAVEOS_TIOCSWINSZ 0x5414
/* Master fd: nonzero claims keyboard job-control. Zero releases it. */
#define DAVEOS_TIOCFOCUS 0x5422
/* termios ioctls (Linux request numbers). struct DaveOsTermios is the libc
 * struct termios on DaveOS: four flag words, then 32 control characters. */
#define DAVEOS_TCGETS 0x5401
#define DAVEOS_TCSETS 0x5402
#define DAVEOS_TCSETSW 0x5403
#define DAVEOS_TCSETSF 0x5404
#define DAVEOS_TCSBRK 0x5409
#define DAVEOS_TCXONC 0x540A
#define DAVEOS_TCFLSH 0x540B
/* pty master only: slave index (TIOCGPTN) and slave lock (TIOCSPTLCK). */
#define DAVEOS_TIOCGPTN 0x80045430UL
#define DAVEOS_TIOCSPTLCK 0x40045431UL
/* Loop-device ioctls (Linux numbers). SET_FD takes a backing file fd. */
#define DAVEOS_LOOP_SET_FD 0x4C00u
#define DAVEOS_LOOP_CLR_FD 0x4C01u
#define DAVEOS_LOOP_SET_PATH 0x4C10u /* arg: user path of the backing file */
#define DAVEOS_LOOP_GET_PATH 0x4C11u /* arg: user buffer, 64 bytes */

#ifndef DAVEOS_TERMIOS_STRUCT
#define DAVEOS_TERMIOS_STRUCT
struct DaveOsTermios {
  unsigned int c_iflag;
  unsigned int c_oflag;
  unsigned int c_cflag;
  unsigned int c_lflag;
  unsigned char c_line;
  unsigned char c_cc[32];
  unsigned int c_ispeed;
  unsigned int c_ospeed;
};
#endif

/* mount(2) flags (Linux values). */
#define DAVEOS_MS_BIND 4096

#define DAVEOS_LIMIT_PID_MAX 1
#define DAVEOS_LIMIT_THREADS_MAX 2
#define DAVEOS_LIMIT_NR_OPEN 3
#define DAVEOS_PID_CAP 4194304
#define DAVEOS_THREADS_CAP 4194304
#define DAVEOS_PID_MAX_DEFAULT 32768
#ifndef DAVEOS_THREADS_MAX_DEFAULT
#define DAVEOS_THREADS_MAX_DEFAULT 16384 /* floor for the RAM-derived default */
#endif
#define DAVEOS_NOFILE_SOFT_DEFAULT 1024
#define DAVEOS_NR_OPEN_DEFAULT 65536
#define DAVEOS_NR_OPEN_MAX 1048576

/* Negated in x0 when a blocking syscall is interrupted by a signal. */
#define DAVEOS_EINTR 12

/* RLIMIT_* ids — keep in sync with <sys/resource.h>. */
#define DAVEOS_RLIMIT_CPU 0
#define DAVEOS_RLIMIT_FSIZE 1
#define DAVEOS_RLIMIT_DATA 2
#define DAVEOS_RLIMIT_STACK 3
#define DAVEOS_RLIMIT_CORE 4
#define DAVEOS_RLIMIT_AS 5
#define DAVEOS_RLIMIT_MEMLOCK 6
#define DAVEOS_RLIMIT_NPROC 7
#define DAVEOS_RLIMIT_NOFILE 8
#define DAVEOS_RLIMIT_SIGPENDING 9
#define DAVEOS_RLIMIT_NLIMITS 10
#define DAVEOS_POSIX_TIMER_MAX 32767
#define DAVEOS_RLIM_INFINITY (~(unsigned long long)0)

struct daveos_rlimit {
  unsigned long long soft;
  unsigned long long hard;
};

struct daveos_meminfo {
  unsigned long long page_size;
  unsigned long long total_pages;
  unsigned long long free_pages;
};
#ifndef MS_BIND
#define MS_BIND DAVEOS_MS_BIND
#endif

/* Kernel select bitmap — fds 0..FD_SETSIZE-1 (matches libc <sys/select.h>). */
#define DAVEOS_FD_SETSIZE 1024

struct daveos_proc_info {
  unsigned pid;
  unsigned ppid;
  unsigned state; /* 0=live, 1=zombie, 2=stopped */
  char name[16];
};

struct daveos_mount_info {
  char source[64];
  char target[64];
  char fstype[16];
};

struct daveos_statfs {
  unsigned long long bsize;
  unsigned long long blocks;
  unsigned long long bfree;
  unsigned long long bavail;
  unsigned long long files;
  unsigned long long ffree;
  char fstype[16];
};

struct daveos_fd_set {
  unsigned long long bits[DAVEOS_FD_SETSIZE / 64];
};

/* Kernel sigaction matches libc/glibc AArch64: sa_flags at offset 136.
 * sa_mask is 128 bytes; the kernel uses the first 64-bit word. */
struct daveos_sigaction {
  unsigned long long sa_handler;
  unsigned long sa_mask[16];
  int sa_flags;
  int __pad;
  void (*sa_restorer)(void);
};

#ifdef __cplusplus
extern "C" {
#endif

/* Exec ELF at VFS |path|; argv becomes {path, NULL}, env is environ. */
int daveos_exec(const char* path);

/* Pass / receive an open file over a pipe (SCM_RIGHTS-style). */
int sendfd(int pipe_fd, int fd);
int recvfd(int pipe_fd);

/* Copy the NUL-terminated subspace channel name of a pipe into |buf|.
 * Returns the length excluding the NUL, or -1 with errno set.
 * ENOTSUP when the pipe is a plain ring. */
int pipe_chan(int fd, char* buf, unsigned long cap);

/* New read fd on the same subspace pipe. read() on it receives every write
 * that happens after this call. Returns the fd, or -1 with errno set. */
int pipe_reader(int fd);

/* Publisher slot. Fill it, then write() that same pointer to publish with
 * no copy. size 0 selects the default. cap may be NULL. Returns the slot,
 * or NULL with errno set. */
void* pipe_buf(int fd, unsigned long size, unsigned long* cap);

/* One pipe message, no copy. Layout is three 8-byte fields: data, len,
 * ordinal. data is the subspace slot and stays valid until the next
 * pipe_msg or read on this fd, or until close. Returns the length, 0 at
 * EOF, or -1 with errno set. */
struct pipe_msg {
  const void* data;
  unsigned long len;
  unsigned long long ordinal;
};
long pipe_msg(int fd, struct pipe_msg* msg);

/* Copy up to |max| process rows; returns count or -1. */
int daveos_getprocs(struct daveos_proc_info* buf, int max);

/* Copy up to |max| mount-table rows; returns count or -1. */
int daveos_getmounts(struct daveos_mount_info* buf, int max);

/* Filesystem capacity for |path|; returns 0 or -1. */
int daveos_statfs(const char* path, struct daveos_statfs* buf);

/* Linux-like mount(2) / umount2(2); flags and data ignored by DaveOS. */
int mount(const char* source, const char* target, const char* filesystemtype,
          unsigned long mountflags, const void* data);
int umount2(const char* target, int flags);

/*
 * Linux-like reboot(2). magic1/magic2 must be DAVEOS_LINUX_REBOOT_MAGIC*;
 * cmd is RESTART / HALT / POWER_OFF. Does not return on success. Root only.
 */
int reboot(int magic1, int magic2, int cmd);

void* sbrk(long increment);

/*
 * Query/set system-wide pid_max / threads_max.
 * which: DAVEOS_LIMIT_PID_MAX or DAVEOS_LIMIT_THREADS_MAX.
 * new_limit may be NULL (query only); old_limit may be NULL.
 */
int daveos_syslimit(int which, unsigned long long* new_limit,
                    unsigned long long* old_limit);

#ifdef __cplusplus
}
#endif

#endif /* davecc_daveos_syscalls_h */
