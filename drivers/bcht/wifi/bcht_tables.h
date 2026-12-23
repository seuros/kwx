/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _BCHT_TABLES_H_
#define	_BCHT_TABLES_H_

#include <sys/types.h>
#include <sys/endian.h>
#ifndef _KERNEL
#include <stdbool.h>
#endif

#include "bcht_reg.h"

/* bcm4331_htphy v1: little-endian fields, records padded to four bytes. */
#define	HTPHY_MAGIC		0x59485442U
#define	HTPHY_VERSION		1
#define	HTPHY_CHAN_LEN		54
#define	BCHT_NPHYTBL		32
#define	BCHT_NRADIOINIT		32
#define	BCHT_NCHANINFO		128
#define	BCHT_TXGAIN_LEN		128	/* 32-bit entries per band */

static inline bool
bcht_phytbl_valid(uint32_t id, uint32_t offset, uint32_t width, uint32_t len)
{
	/* The address register packs a 6-bit ID and a 10-bit entry offset. */
	return (id < 64 && offset < 1024 && len != 0 && len <= 1024 - offset &&
	    (width == 8 || width == 16 || width == 32));
}

/* Only for validated firmware payloads, not native calibration arrays. */
static inline uint32_t
bcht_phytbl_word(const uint8_t *p, unsigned int width)
{
	if (width == 32)
		return (le32dec(p));
	if (width == 16)
		return (le16dec(p));
	return (*p);
}

struct bcht_phytbl {
	uint8_t		 id;
	uint16_t	 offset;
	uint8_t		 width;
	uint16_t	 len;
	const uint8_t	*data;
};

struct bcht_radioreg {
	uint16_t	addr;
	uint8_t		val;
};

struct bcht_chaninfo {
	uint16_t	chan;
	uint16_t	freq;
	uint8_t		common[13];
	uint8_t		core[BCHT_NCORES][8];
	uint16_t	phy[6];
};

/* Payload pointers borrow storage from the loaded firmware image. */
struct bcht_tables {
	struct bcht_phytbl	 phytbl[BCHT_NPHYTBL];
	size_t			 nphytbl;
	struct bcht_radioreg	 radio[BCHT_NRADIOINIT];
	size_t			 nradio;
	struct bcht_chaninfo	 chan[BCHT_NCHANINFO];
	size_t			 nchan;
	const uint8_t		*txgain_2g;
	const uint8_t		*txgain_5g;
};

extern const uint8_t bcht_chans_5g[];
extern const size_t bcht_nchans_5g;
const struct bcht_chaninfo *bcht_chan_lookup(const struct bcht_tables *, u_int);
int	bcht_tables_parse(struct bcht_tables *, const uint8_t *, size_t);

#endif
