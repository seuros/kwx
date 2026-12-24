/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef KWX_FILC_COMPAT_H
#define KWX_FILC_COMPAT_H

#ifndef __FILC__
#error "These tests require the Fil-C compiler, not a native C compiler."
#endif

/* FreeBSD userland conveniences not provided by Fil-C's libc. */
#include <stdint.h>
#include <sys/types.h>
#define	nitems(a)	(sizeof(a) / sizeof((a)[0]))
#define	roundup2(x, y)	(((x) + ((y) - 1)) & ~((y) - 1))
#define	__packed	__attribute__((__packed__))
#define	__aligned(n)	__attribute__((__aligned__(n)))
#define	__printflike(f, a)	__attribute__((__format__(__printf__, f, a)))

#endif
