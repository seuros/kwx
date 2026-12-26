/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _KWX_CHIP_H_
#define	_KWX_CHIP_H_

#include "kwx/coex.h"

enum kwx_func {
	KWX_FUNC_WIFI,
	KWX_FUNC_BT,
	KWX_FUNC_COUNT
};

struct kwx_chip;

struct kwx_chip	*kwx_chip_get(const char *, u_int);
void		 kwx_chip_put(struct kwx_chip *);
struct kwx_coex	*kwx_chip_coex(struct kwx_chip *);
int		 kwx_chip_register(struct kwx_chip *, enum kwx_func, void *);
void		 kwx_chip_unregister(struct kwx_chip *, enum kwx_func,
		    void *);

#endif
