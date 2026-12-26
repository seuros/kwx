/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef KWX_STATE_MACHINE_PORT_H
#define KWX_STATE_MACHINE_PORT_H

#ifdef _KERNEL
#include <sys/types.h>
#include <sys/errno.h>
#ifdef __FreeBSD__
#include <sys/stdint.h>
#include <sys/stddef.h>
#else
#include <sys/_null.h>
#endif
#else
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#endif

#endif
