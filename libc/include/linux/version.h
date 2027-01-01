#ifndef _LINUX_VERSION_H
#define _LINUX_VERSION_H

// DaveOS presents a Linux-like userspace with pidfd, clone3, memfd_secret,
// namespaces, and cgroup v2 support.
#define KERNEL_VERSION(a, b, c) (((a) << 16) + ((b) << 8) + (c))
#define LINUX_VERSION_CODE KERNEL_VERSION(6, 6, 0)

#endif
