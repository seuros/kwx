/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#ifdef _KERNEL
#include <sys/errno.h>
#include <sys/systm.h>
#else
#include <errno.h>
#include <string.h>
#endif

#include "bcht_tables.h"

const uint8_t bcht_chans_5g[] = { 36, 40, 44, 48, 149, 153, 157, 161 };
const size_t bcht_nchans_5g = nitems(bcht_chans_5g);

const struct bcht_chaninfo *
bcht_chan_lookup(const struct bcht_tables *t, u_int chan)
{
	if (chan == 0)
		return (NULL);
	if (chan > 14) {
		size_t i;

		for (i = 0; i < nitems(bcht_chans_5g); i++)
			if (chan == bcht_chans_5g[i])
				break;
		if (i == nitems(bcht_chans_5g))
			return (NULL);
	}
	for (size_t i = 0; i < t->nchan; i++)
		if (t->chan[i].chan == chan)
			return (&t->chan[i]);
	return (NULL);
}

struct bcht_rd {
	const uint8_t	*p;
	size_t		 left;
};

static const uint8_t *
bcht_rd_take(struct bcht_rd *rd, size_t n)
{
	const uint8_t *p = rd->p;

	if (n > rd->left)
		return (NULL);
	rd->p += n;
	rd->left -= n;
	return (p);
}

static bool
bcht_rd_u32(struct bcht_rd *rd, uint32_t *v)
{
	const uint8_t *p;

	if ((p = bcht_rd_take(rd, 4)) == NULL)
		return (false);
	*v = le32dec(p);
	return (true);
}

static void
bcht_chaninfo_decode(struct bcht_chaninfo *ci, const uint8_t *e)
{
	ci->chan = le16dec(e);
	ci->freq = le16dec(e + 2);
	memcpy(ci->common, e + 4, sizeof(ci->common));
	for (u_int c = 0; c < BCHT_NCORES; c++)
		memcpy(ci->core[c], e + 17 + c * 8, sizeof(ci->core[c]));
	for (u_int i = 0; i < nitems(ci->phy); i++)
		ci->phy[i] = le16dec(e + 42 + i * 2);
}

int
bcht_tables_parse(struct bcht_tables *t, const uint8_t *data, size_t len)
{
	struct bcht_rd rd = { data, len };
	const uint8_t *p;
	uint32_t v, n;

	memset(t, 0, sizeof(*t));
	if (!bcht_rd_u32(&rd, &v) || v != HTPHY_MAGIC ||
	    !bcht_rd_u32(&rd, &v) || v != HTPHY_VERSION)
		return (EINVAL);

	if (!bcht_rd_u32(&rd, &n) || n == 0 || n > BCHT_NPHYTBL)
		return (EINVAL);
	for (uint32_t i = 0; i < n; i++) {
		struct bcht_phytbl *pt = &t->phytbl[i];

		if ((p = bcht_rd_take(&rd, 8)) == NULL)
			return (EINVAL);
		pt->id = p[0];
		pt->width = p[1];
		pt->offset = le16dec(p + 2);
		pt->len = le16dec(p + 4);
		if (!bcht_phytbl_valid(pt->id, pt->offset, pt->width, pt->len))
			return (EINVAL);
		if ((pt->data = bcht_rd_take(&rd,
		    roundup2((size_t)pt->len * pt->width / 8, 4))) == NULL)
			return (EINVAL);
	}
	t->nphytbl = n;

	if (!bcht_rd_u32(&rd, &n) || n == 0 || n > BCHT_NRADIOINIT)
		return (EINVAL);
	for (uint32_t i = 0; i < n; i++) {
		if ((p = bcht_rd_take(&rd, 4)) == NULL)
			return (EINVAL);
		t->radio[i].addr = le16dec(p);
		t->radio[i].val = p[2];
	}
	t->nradio = n;

	if (!bcht_rd_u32(&rd, &n) || n == 0 || n > BCHT_NCHANINFO)
		return (EINVAL);
	for (uint32_t i = 0; i < n; i++) {
		if ((p = bcht_rd_take(&rd, roundup2(HTPHY_CHAN_LEN, 4))) == NULL)
			return (EINVAL);
		bcht_chaninfo_decode(&t->chan[i], p);
	}
	t->nchan = n;

	if ((t->txgain_2g = bcht_rd_take(&rd, BCHT_TXGAIN_LEN * 4)) == NULL)
		return (EINVAL);
	if ((t->txgain_5g = bcht_rd_take(&rd, BCHT_TXGAIN_LEN * 4)) == NULL)
		return (EINVAL);
	if (rd.left != 0)
		return (EINVAL);
	return (0);
}
