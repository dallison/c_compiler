#ifndef _LINUX_VERSION_H
#define _LINUX_VERSION_H

// DaveOS presents a Linux-like userspace. It does not have pidfd, so the
// reported version stays below 5.3 and callers that gate pidfd on
// LINUX_VERSION_CODE leave that path out.
#define KERNEL_VERSION(a, b, c) (((a) << 16) + ((b) << 8) + (c))
#define LINUX_VERSION_CODE KERNEL_VERSION(4, 19, 0)

#endif
