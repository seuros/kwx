/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _MTHM_TX_H_
#define	_MTHM_TX_H_

#define	MTHM_TXD_BUF_SIZE	64
#define	MTHM_TX_FRAME_MIN	15

#define	MTHM_TXF_FIXED_RATE	0x1
#define	MTHM_TXF_PROTECT	0x2
#define	MTHM_TXF_NO_ACK		0x4

struct mthm_txd_req {
	const uint8_t	*hdr;
	size_t		 hdr_avail;
	size_t		 len;
	uint32_t	 flags;
	uint32_t	 paddr;
	uint16_t	 token;
	uint16_t	 wcid;
	uint8_t		 omac_idx;
	uint8_t		 wmm_idx;
	uint8_t		 band_idx;
	uint8_t		 ac;
	uint8_t		 pid;
	uint8_t		 rate_idx;
};

struct mthm_txd_info {
	uint8_t		qidx;
	uint8_t		tid;
	uint8_t		type;
	uint8_t		subtype;
	uint8_t		hdrlen;
	bool		fixed;
	bool		mcast;
};

enum mthm_txfree_err {
	MTHM_TXFREE_OK,
	MTHM_TXFREE_SHORT,
	MTHM_TXFREE_VERSION,
	MTHM_TXFREE_LENGTH,
	MTHM_TXFREE_TRUNC,
	MTHM_TXFREE_EXTRA,
};

typedef void	mthm_txfree_cb(void *, u_int, u_int, bool, u_int);

bool			mthm_txd_build(const struct mthm_txd_req *, uint8_t *,
			    struct mthm_txd_info *);
enum mthm_txfree_err	mthm_txfree_parse(const uint8_t *, size_t,
			    mthm_txfree_cb *, void *, u_int *);

#endif
