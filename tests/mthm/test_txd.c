/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/endian.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define	_MTHM_H_
#include "vendors/mediatek/mt792x/mthm_reg.h"
#include "vendors/mediatek/mt792x/mthm_tx.h"
#include "vendors/mediatek/mt792x/txd.c"

#define	GUARD	64
#define	NFREE	64

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("%s:%d: %s\n", __func__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const uint8_t bssid[6] = { 0xd8, 0x0d, 0x17, 0x55, 0x1d, 0x1e };

static void
header(uint8_t *wh, uint8_t fc0, uint8_t fc1, u_int tid)
{
	memset(wh, 0, 40);
	wh[0] = fc0;
	wh[1] = fc1;
	memcpy(wh + 4, bssid, 6);
	wh[(fc1 & 0x03) == 0x03 ? 30 : 24] = tid;
}

static uint32_t
dw(const uint8_t *buf, u_int n)
{
	return (le32dec(buf + 4 * n));
}

static void
test_mgmt(void)
{
	uint8_t wh[40], buf[GUARD + MTHM_TXD_BUF_SIZE + GUARD];
	uint8_t *txd = buf + GUARD;
	struct mthm_txd_info ti;
	struct mthm_txd_req req = {
		.hdr = wh, .hdr_avail = 30, .len = 30, .paddr = 0x12345040,
		.token = 0x155, .wcid = 1, .omac_idx = 0, .band_idx = 0xff,
		.ac = 3, .pid = 5, .rate_idx = 14,
	};

	header(wh, 0xb0, 0, 0);
	memset(buf, 0xa5, sizeof(buf));
	CHECK(mthm_txd_build(&req, txd, &ti));
	CHECK(dw(txd, 0) == (62 | 0x10u << 25));
	CHECK(dw(txd, 1) == (1 | 2u << 14 | 12u << 16 | 1u << 31));
	CHECK(dw(txd, 2) == 0xb);
	CHECK(dw(txd, 3) == (15u << 11 | 1u << 28));
	CHECK(dw(txd, 4) == 0);
	CHECK(dw(txd, 5) == (5 | 1u << 10));
	CHECK(dw(txd, 6) == (1u << 2 | 1u << 3 | 1u << 4 | 14u << 16));
	CHECK(dw(txd, 7) == 0);
	CHECK(le16dec(txd + 32) == (0x155 | 0x8000));
	CHECK(le16dec(txd + 34) == 0 && le32dec(txd + 36) == 0);
	CHECK(le32dec(txd + 40) == 0x12345040);
	CHECK(le16dec(txd + 44) == (30 | 0x8000));
	CHECK(le16dec(txd + 46) == 0 && le32dec(txd + 48) == 0);
	CHECK(le32dec(txd + 52) == 0 && le32dec(txd + 56) == 0 &&
	    le32dec(txd + 60) == 0);
	CHECK(ti.qidx == MTHM_LMAC_ALTX0 && ti.fixed && !ti.mcast &&
	    ti.hdrlen == 24 && ti.type == 0 && ti.subtype == 0xb);
	for (u_int i = 0; i < GUARD; i++)
		CHECK(buf[i] == 0xa5 && txd[MTHM_TXD_BUF_SIZE + i] == 0xa5);

	req.band_idx = 1;
	req.omac_idx = 2;
	req.wcid = 19;
	CHECK(mthm_txd_build(&req, txd, &ti));
	CHECK(dw(txd, 1) == (19 | 1u << 12 | 2u << 14 | 12u << 16 | 2u << 25 |
	    1u << 31));
	req.band_idx = 0;
	CHECK(mthm_txd_build(&req, txd, &ti));
	CHECK((dw(txd, 1) & 3u << 12) == 0);

	header(wh, 0x40, 0, 0);
	memset(wh + 4, 0xff, 6);
	req.pid = MTHM_PID_NO_ACK;
	req.flags = MTHM_TXF_NO_ACK;
	CHECK(mthm_txd_build(&req, txd, &ti));
	CHECK(ti.mcast && ti.fixed);
	CHECK(dw(txd, 3) == (15u << 11 | 1u << 28 | 1u << 4 | 1));
	CHECK(dw(txd, 5) == 0);
}

static void
test_data(void)
{
	static const uint8_t lmac[4] = { 1, 0, 2, 3 };
	uint8_t wh[40], txd[MTHM_TXD_BUF_SIZE];
	struct mthm_txd_info ti;
	struct mthm_txd_req req = {
		.hdr = wh, .hdr_avail = 26, .len = 1534, .paddr = 0x40,
		.token = 1023, .wcid = 1, .band_idx = 0xff,
		.pid = MTHM_PID_NO_STATUS, .rate_idx = 14,
	};

	for (u_int ac = 0; ac < 4; ac++) {
		header(wh, 0x88, 0x01, 5);
		req.ac = ac;
		req.wmm_idx = 0;
		CHECK(mthm_txd_build(&req, txd, &ti));
		CHECK(ti.qidx == lmac[ac] && !ti.fixed && ti.tid == 5 &&
		    ti.hdrlen == 26);
		CHECK(dw(txd, 0) == (1566 | (uint32_t)lmac[ac] << 25));
		CHECK(dw(txd, 1) == (1 | 2u << 14 | 13u << 16 | 5u << 21));
		CHECK(dw(txd, 2) == (2u << 4 | 8));
		CHECK(dw(txd, 3) == 15u << 11);
		CHECK(dw(txd, 5) == MTHM_PID_NO_STATUS);
		CHECK(dw(txd, 6) == (1u << 2 | 1u << 3 | 1u << 4));
		req.wmm_idx = 1;
		CHECK(mthm_txd_build(&req, txd, &ti));
		CHECK(ti.qidx == 4 + lmac[ac]);
	}
	req.wmm_idx = 0;
	req.ac = 0;

	header(wh, 0x88, 0x41, 0);
	req.flags = MTHM_TXF_PROTECT;
	CHECK(mthm_txd_build(&req, txd, &ti));
	CHECK(dw(txd, 3) == (15u << 11 | 1u << 1));
	header(wh, 0x88, 0x01, 6);
	req.flags = MTHM_TXF_FIXED_RATE;
	req.pid = 127;
	req.rate_idx = 18;
	CHECK(mthm_txd_build(&req, txd, &ti));
	CHECK(ti.fixed && ti.qidx == 1);
	CHECK(dw(txd, 1) == (1 | 2u << 14 | 13u << 16 | 6u << 21 | 1u << 31));
	CHECK(dw(txd, 3) == (15u << 11 | 1u << 28));
	CHECK(dw(txd, 5) == (127 | 1u << 10));
	CHECK(dw(txd, 6) == (1u << 2 | 1u << 3 | 1u << 4 | 18u << 16));
	CHECK((dw(txd, 3) & 1u << 31) == 0);

	req.flags = 0;
	req.pid = MTHM_PID_NO_STATUS;
	header(wh, 0x08, 0x01, 0);
	req.hdr_avail = 24;
	CHECK(mthm_txd_build(&req, txd, &ti) && ti.hdrlen == 24 &&
	    ti.tid == 0);
	header(wh, 0x88, 0x03, 7);
	req.hdr_avail = 32;
	CHECK(mthm_txd_build(&req, txd, &ti) && ti.hdrlen == 32 &&
	    ti.tid == 7);
	header(wh, 0x88, 0x83, 3);
	req.hdr_avail = 36;
	CHECK(mthm_txd_build(&req, txd, &ti) && ti.hdrlen == 36 &&
	    ti.tid == 3);
}

static void
test_refused(void)
{
	uint8_t wh[40], txd[MTHM_TXD_BUF_SIZE];
	struct mthm_txd_info ti;
	struct mthm_txd_req req = {
		.hdr = wh, .hdr_avail = 26, .len = 100, .wcid = 1,
	};

	header(wh, 0x88, 0x01, 0);
	CHECK(mthm_txd_build(&req, txd, &ti));
	req.len = MTHM_TX_FRAME_MIN - 1;
	CHECK(!mthm_txd_build(&req, txd, &ti));
	req.len = MTHM_TXP_LEN_MASK + 1;
	CHECK(!mthm_txd_build(&req, txd, &ti));
	req.len = MTHM_TXP_LEN_MASK;
	CHECK(mthm_txd_build(&req, txd, &ti));
	req.len = 100;
	for (size_t avail = 0; avail < 26; avail++) {
		req.hdr_avail = avail;
		CHECK(!mthm_txd_build(&req, txd, &ti));
	}
	req.hdr_avail = 26;
	req.len = 25;
	CHECK(!mthm_txd_build(&req, txd, &ti));
	header(wh, 0xa4, 0, 0);
	req.len = 16;
	req.hdr_avail = 16;
	CHECK(mthm_txd_build(&req, txd, &ti) && ti.hdrlen == 16 &&
	    ti.qidx == MTHM_LMAC_ALTX0);
}

struct freed {
	u_int	n;
	struct {
		u_int	id;
		u_int	wcid;
		bool	failed;
		u_int	tries;
	} tok[NFREE];
};

static void
freed_cb(void *arg, u_int id, u_int wcid, bool failed, u_int tries)
{
	struct freed *f = arg;

	if (f->n < NFREE) {
		f->tok[f->n].id = id;
		f->tok[f->n].wcid = wcid;
		f->tok[f->n].failed = failed;
		f->tok[f->n].tries = tries;
	}
	f->n++;
}

static size_t
notify(uint8_t *buf, u_int count, u_int ver, const uint32_t *info, u_int n)
{
	le32enc(buf, 6u << 27 | count << 16 | (8 + 4 * n));
	le32enc(buf + 4, ver << 16);
	for (u_int i = 0; i < n; i++)
		le32enc(buf + 8 + 4 * i, info[i]);
	return (8 + 4 * n);
}

static void
test_txfree(void)
{
	static const uint32_t good[] = {
		0x80000000 | 1 << 12,
		0x40000000 | 1 << 24,
		5 | 6 << 15,
		0x40000000 | 1 << 28 | 3 << 24,
		7 | 0x7fff << 15,
		0x80000000 | 19 << 12,
		0x7fff | 9 << 15,
	};
	static const uint32_t empty[] = { 0x3fffffff, 0x3fffffff, 0x3fffffff };
	static const uint32_t wild[] = {
		0x7ffe | 0x7ffe << 15, 2000 | 1024 << 15
	};
	uint8_t store[GUARD + 256 + GUARD], *buf = store + GUARD;
	struct freed f;
	size_t len;
	u_int n;

	memset(store, 0xa5, sizeof(store));
	len = notify(buf, 4, 4, good, nitems(good));
	memset(&f, 0, sizeof(f));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_OK);
	CHECK(n == 4 && f.n == 4);
	CHECK(f.tok[0].id == 5 && f.tok[0].wcid == 1 && !f.tok[0].failed &&
	    f.tok[0].tries == 1);
	CHECK(f.tok[1].id == 6 && !f.tok[1].failed);
	CHECK(f.tok[2].id == 7 && f.tok[2].failed && f.tok[2].tries == 3 &&
	    f.tok[2].wcid == 1);
	CHECK(f.tok[3].id == 9 && f.tok[3].wcid == 19 && !f.tok[3].failed);

	len = notify(buf, 2, 4, good, nitems(good));
	memset(&f, 0, sizeof(f));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_EXTRA && n == 0 && f.n == 0);
	len = notify(buf, 4, 4, good, nitems(good));
	for (u_int cut = 1; cut < 4; cut++) {
		le32enc(buf, 6u << 27 | 4u << 16 | (len - cut));
		CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
		    MTHM_TXFREE_LENGTH && n == 0 && f.n == 0);
		le32enc(buf, 6u << 27 | 4u << 16 | (len + cut));
		CHECK(mthm_txfree_parse(buf, len + cut, freed_cb, &f, &n) ==
		    MTHM_TXFREE_LENGTH && n == 0 && f.n == 0);
	}
	len = notify(buf, 4, 4, good, nitems(good) - 1);
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_TRUNC && n == 0 && f.n == 0);

	memset(&f, 0, sizeof(f));
	for (len = 0; len < 8; len++)
		CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
		    MTHM_TXFREE_SHORT && n == 0);
	len = notify(buf, 4, 3, good, nitems(good));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_VERSION && n == 0 && f.n == 0);

	len = notify(buf, 1023, 4, good, nitems(good));
	memset(&f, 0, sizeof(f));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_TRUNC && n == 0 && f.n == 0);
	len = notify(buf, 4, 4, good, nitems(good));
	for (size_t cut = 8; cut < len; cut++) {
		le32enc(buf, 6u << 27 | 4u << 16 | cut);
		memset(&f, 0, sizeof(f));
		CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
		    ((cut - 8) % 4 == 0 ? MTHM_TXFREE_TRUNC :
		    MTHM_TXFREE_LENGTH) && n == 0 && f.n == 0);
		le32enc(buf, 6u << 27 | 4u << 16 | len);
		CHECK(mthm_txfree_parse(buf, cut, freed_cb, &f, &n) ==
		    MTHM_TXFREE_LENGTH && n == 0 && f.n == 0);
	}

	for (u_int rx_byte = 0; rx_byte < 8; rx_byte++) {
		le32enc(buf, 6u << 27 | 4u << 16 | rx_byte);
		CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
		    MTHM_TXFREE_LENGTH && n == 0 && f.n == 0);
	}
	le32enc(buf, 6u << 27 | 4u << 16 | 0xffff);
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_LENGTH && n == 0 && f.n == 0);
	le32enc(buf, 6u << 27 | 4u << 16 | (len - 4));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_TRUNC && n == 0 && f.n == 0);

	len = notify(buf, 1, 4, good, nitems(good));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_EXTRA && n == 0 && f.n == 0);
	len = notify(buf, 3, 4, good, nitems(good));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_EXTRA && n == 0 && f.n == 0);
	{
		static const uint32_t tail[] = {
			0x80000000 | 1 << 12, 5 | 6 << 15,
			0x80000000 | 2 << 12, 0x40000000 | 1 << 24,
			0x3fffffff,
		};

		len = notify(buf, 2, 4, tail, nitems(tail));
		CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
		    MTHM_TXFREE_OK && n == 2 && f.n == 2);
	}
	memset(&f, 0, sizeof(f));
	len = notify(buf, 3, 4, wild, nitems(wild));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_EXTRA && n == 0 && f.n == 0);

	len = notify(buf, 5, 4, empty, nitems(empty));
	memset(&f, 0, sizeof(f));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_TRUNC && n == 0 && f.n == 0);

	len = notify(buf, 4, 4, wild, nitems(wild));
	memset(&f, 0, sizeof(f));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_OK && n == 4);
	CHECK(f.tok[0].id == 0x7ffe && f.tok[2].id == 2000 &&
	    f.tok[3].id == 1024);

	len = notify(buf, 0, 4, good, 0);
	memset(&f, 0, sizeof(f));
	CHECK(mthm_txfree_parse(buf, len, freed_cb, &f, &n) ==
	    MTHM_TXFREE_OK && n == 0 && f.n == 0);
}

static void
test_fuzz(void)
{
	uint8_t buf[512];
	enum mthm_txfree_err e;
	struct freed f;
	size_t len;
	u_int n;

	srandom(7925);
	for (u_int round = 0; round < 200000; round++) {
		len = random() % (sizeof(buf) + 1);
		for (size_t i = 0; i < len; i++)
			buf[i] = random();
		if (len >= 8 && (round & 1) != 0)
			le32enc(buf + 4, 4u << 16);
		if (len >= 8 && (round & 2) != 0)
			le32enc(buf, (le32dec(buf) & 0xffff0000) |
			    (uint32_t)(random() % (len + 1)));
		memset(&f, 0, sizeof(f));
		e = mthm_txfree_parse(buf, len, freed_cb, &f, &n);
		if (f.n != n || (len >= 8 && n > 2 * ((len - 8) / 4)) ||
		    (len < 8 && n != 0) || (e != MTHM_TXFREE_OK && n != 0)) {
			printf("fuzz: %u tokens from %zu bytes\n", n, len);
			failures++;
			return;
		}
	}
}

int
main(void)
{
	test_mgmt();
	test_data();
	test_refused();
	test_txfree();
	test_fuzz();
	if (failures != 0) {
		printf("test_txd: %d failures\n", failures);
		return (1);
	}
	printf("test_txd: ok\n");
	return (0);
}
