/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef KWX_FILC_SYS_ENDIAN_H
#define KWX_FILC_SYS_ENDIAN_H

#include <endian.h>
#include <stdint.h>
#include <string.h>

/* FreeBSD's unaligned accessors, built on the Fil-C libc conversions. */
#define	ENDIAN_ACCESSORS(order, bits)					\
static inline uint##bits##_t						\
order##bits##dec(const void *p)						\
{									\
	uint##bits##_t v;						\
	memcpy(&v, p, sizeof(v));					\
	return (order##bits##toh(v));					\
}									\
static inline void							\
order##bits##enc(void *p, uint##bits##_t v)				\
{									\
	v = hto##order##bits(v);					\
	memcpy(p, &v, sizeof(v));					\
}

ENDIAN_ACCESSORS(le, 16)
ENDIAN_ACCESSORS(le, 32)
ENDIAN_ACCESSORS(be, 16)
#undef ENDIAN_ACCESSORS

#endif
