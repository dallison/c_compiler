#ifndef _LINUX_AUDIT_H
#define _LINUX_AUDIT_H

#include <linux/elf-em.h>

#define __AUDIT_ARCH_64BIT 0x80000000U
#define __AUDIT_ARCH_LE    0x40000000U
#define AUDIT_ARCH_AARCH64 (EM_AARCH64 | __AUDIT_ARCH_64BIT | __AUDIT_ARCH_LE)

#endif
