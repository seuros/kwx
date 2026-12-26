/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _KWX_CHIP_OS_H_
#define	_KWX_CHIP_OS_H_

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/sbuf.h>

typedef struct mtx kwx_chip_lock_t;

MALLOC_DECLARE(M_KWX_CHIP);

#define	KWX_CHIP_LOCK_INIT(l, n)	mtx_init((l), (n), NULL, MTX_DEF)
#define	KWX_CHIP_LOCK_DESTROY(l)	mtx_destroy(l)
#define	KWX_CHIP_LOCK(l)		mtx_lock(l)
#define	KWX_CHIP_UNLOCK(l)		mtx_unlock(l)
#define	KWX_CHIP_ASSERT_OWNED(l)	mtx_assert((l), MA_OWNED)
#define	KWX_CHIP_ASSERT_UNOWNED(l)	mtx_assert((l), MA_NOTOWNED)
#define	KWX_CHIP_ALLOC(sz)		malloc((sz), M_KWX_CHIP, \
					    M_WAITOK | M_ZERO)
#define	KWX_CHIP_FREE(p)		free((p), M_KWX_CHIP)
#else
#include <sys/param.h>
#include <sys/sbuf.h>

#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	bool	owned;
} kwx_chip_lock_t;

#define	KWX_CHIP_LOCK_INIT(l, n)	((l)->owned = false)
#define	KWX_CHIP_LOCK_DESTROY(l)	assert(!(l)->owned)
#define	KWX_CHIP_LOCK(l)		do { assert(!(l)->owned);	\
					    (l)->owned = true; } while (0)
#define	KWX_CHIP_UNLOCK(l)		do { assert((l)->owned);	\
					    (l)->owned = false; } while (0)
#define	KWX_CHIP_ASSERT_OWNED(l)	assert((l)->owned)
#define	KWX_CHIP_ASSERT_UNOWNED(l)	assert(!(l)->owned)
#define	KWX_CHIP_ALLOC(sz)		calloc(1, (sz))
#define	KWX_CHIP_FREE(p)		free(p)
#endif

#endif
