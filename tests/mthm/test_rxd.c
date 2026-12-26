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
#include "vendors/mediatek/mt792x/mthm_rx.h"
#include "vendors/mediatek/mt792x/rxd.c"

#define	BUFSZ	2048
#define	GUARD	64

static int failures;

#define	CHECK(cond) do {						\
	if (!(cond)) {							\
		printf("%s:%d: %s\n", __func__, __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

struct rxd {
	uint32_t	groups;
	uint32_t	w1, w2, w3, w4;
	u_int		ch;
	u_int		pad;
	size_t		body;
	int		length;
};

static size_t
build(uint8_t *buf, const struct rxd *d)
{
	size_t off = MTHM_RXD_SIZE;

	memset(buf, 0xa5, BUFSZ);
	memset(buf, 0, MTHM_RXD_SIZE);
	if ((d->groups & MTHM_RXD1_GROUP_4) != 0)
		off += MTHM_RXD_GROUP_SIZE;
	if ((d->groups & MTHM_RXD1_GROUP_1) != 0) {
		for (u_int i = 0; i < 6; i++)
			buf[off + i] = 0x10 + i;
		off += MTHM_RXD_GROUP_SIZE;
	}
	if ((d->groups & MTHM_RXD1_GROUP_2) != 0) {
		le32enc(buf + off, 0x11223344);
		off += MTHM_RXD_GROUP_SIZE;
	}
	if ((d->groups & MTHM_RXD1_GROUP_3) != 0) {
		le32enc(buf + off, 0x0000008b);
		le32enc(buf + off + 4, 0);
		le32enc(buf + off + 8, 1 << 11);
		le32enc(buf + off + 12, 100 | 120 << 8 | 0xff << 16);
		off += MTHM_RXD_GROUP_SIZE;
		if ((d->groups & MTHM_RXD1_GROUP_5) != 0)
			off += MTHM_RXD_GROUP_5_SIZE;
	}
	off += 2 * d->pad;
	for (size_t i = 0; i < d->body; i++)
		buf[off + i] = i;
	off += d->body;
	le32enc(buf, (uint32_t)MTHM_PKT_TYPE_NORMAL << 27 |
	    (d->length >= 0 ? (uint32_t)d->length : off));
	le32enc(buf + 4, d->groups | d->w1 | 19);
	le32enc(buf + 8, d->w2 | d->pad << 13);
	le32enc(buf + 12, d->w3 | d->ch << 8);
	le32enc(buf + 16, d->w4);
	return (off);
}

static enum mthm_rxd_err
parse(const struct rxd *d, struct mthm_rx_info *ri, size_t *lenp)
{
	static uint8_t store[GUARD + BUFSZ + GUARD];
	uint8_t *buf = store + GUARD;
	enum mthm_rxd_err e;
	size_t len;

	len = build(buf, d);
	if (lenp != NULL && *lenp != 0)
		len = *lenp;
	else if (lenp != NULL)
		*lenp = len;
	e = mthm_rxd_parse(buf, len, 2, ri);
	if (e == MTHM_RXE_NONE) {
		CHECK(ri->frame >= buf + MTHM_RXD_SIZE);
		CHECK(ri->frame + ri->len + ri->hole_len <= buf + len);
		CHECK(ri->len >= MTHM_RX_FRAME_MIN);
	}
	return (e);
}

static void
test_plain(void)
{
	struct rxd d = { .ch = 6, .body = 100, .length = -1 };
	struct mthm_rx_info ri;
	size_t len = 0;

	CHECK(parse(&d, &ri, &len) == MTHM_RXE_NONE);
	CHECK(ri.len == 100 && ri.frame[0] == 0 && ri.frame[99] == 99);
	CHECK(ri.chan == 6 && ri.band == MTHM_BAND_2G && ri.wcid == 19);
	CHECK((ri.flags & (MTHM_RXF_RSSI | MTHM_RXF_LEN_DIFF)) == 0);

	d.ch = 149;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_NONE);
	CHECK(ri.chan == 149 && ri.band == MTHM_BAND_5G);
	d.w3 = (uint32_t)MTHM_RXD3_ADDR_U2M << 16;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_NONE);
	CHECK((ri.flags & MTHM_RXF_UNICAST) != 0);
}

static void
test_groups(void)
{
	struct rxd d = { .ch = 36, .body = 64, .length = -1, .pad = 1,
	    .groups = MTHM_RXD1_GROUP_1 | MTHM_RXD1_GROUP_2 |
	    MTHM_RXD1_GROUP_3 | MTHM_RXD1_GROUP_4 | MTHM_RXD1_GROUP_5 };
	struct mthm_rx_info ri;
	size_t len = 0;

	CHECK(parse(&d, &ri, &len) == MTHM_RXE_NONE);
	CHECK(len == 32 + 4 * 16 + 96 + 2 + 64);
	CHECK(ri.len == 64 && ri.frame[1] == 1);
	CHECK((ri.flags & MTHM_RXF_RSSI) != 0 && ri.rssi == -50);
	CHECK(ri.chain_rssi[0] == -60 && ri.chain_rssi[1] == -50);
	CHECK(ri.nchain == 2 && ri.rate_mode == 1 && ri.rate_idx == 11);
	CHECK((ri.flags & MTHM_RXF_PN) != 0 && ri.pn[0] == 0x10 &&
	    ri.pn[5] == 0x15);
	CHECK((ri.flags & MTHM_RXF_TSTAMP) != 0 && ri.tstamp == 0x11223344);

	d.groups = MTHM_RXD1_GROUP_5;
	d.pad = 0;
	len = 0;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_NONE);
	CHECK(ri.len == 64 && len == 32 + 64);
}

static void
test_errors(void)
{
	struct rxd d = { .ch = 1, .body = 40, .length = -1 };
	struct mthm_rx_info ri;

	d.w2 = MTHM_RXD2_AMSDU_ERR;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_AMSDU_ERR);
	d.w2 = MTHM_RXD2_MAX_LEN_ERROR;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_MAXLEN);
	d.w2 = MTHM_RXD2_HDR_TRANS;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_HDRTRANS);
	d.w2 = 0;
	d.w3 = MTHM_RXD3_FCS_ERR;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_FCS);
	d.w3 = 0;
	d.w1 = MTHM_RXD1_ICV_ERR;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_ICV);
	d.w1 = MTHM_RXD1_TKIP_MIC_ERR;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_MIC);
	d.w1 = 0;
	d.w4 = MTHM_RXD4_FIRST_AMSDU;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_AMSDU);
	d.w4 = 0;
	for (u_int ch = 0; ch < 256; ch++) {
		d.ch = ch;
		CHECK((parse(&d, &ri, NULL) == MTHM_RXE_NONE) ==
		    (mthm_chan_known(MTHM_BAND_2G, ch) ||
		    mthm_chan_known(MTHM_BAND_5G, ch)));
	}
	CHECK(mthm_chan_known(MTHM_BAND_2G, 13) &&
	    !mthm_chan_known(MTHM_BAND_2G, 14) &&
	    !mthm_chan_known(MTHM_BAND_5G, 38) &&
	    mthm_chan_known(MTHM_BAND_5G, 144) &&
	    !mthm_chan_known(MTHM_BAND_5G, 169) &&
	    !mthm_chan_known(MTHM_BAND_6G, 1));
	CHECK(mthm_chan_dfs(MTHM_BAND_5G, 52) &&
	    !mthm_chan_dfs(MTHM_BAND_5G, 48) &&
	    !mthm_chan_dfs(MTHM_BAND_5G, 149));

	d.ch = 1;
	d.w2 = 4 << 16;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_NONE);
	CHECK((ri.flags & MTHM_RXF_DECRYPTED) != 0 && ri.sec_mode == 4);
	d.w1 = MTHM_RXD1_CM;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_NONE);
	CHECK((ri.flags & MTHM_RXF_DECRYPTED) == 0);
}

static size_t
amsdu(uint8_t *buf, u_int fmt, uint8_t fc0, uint8_t fc1, uint8_t qos,
    u_int n, u_int extra, bool llc)
{
	static const uint8_t da[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const uint8_t snap[6] = { 0xaa, 0xaa, 0x03, 0, 0, 0 };
	struct rxd d = { .ch = 6, .length = -1, .w4 = fmt };
	size_t hdrlen = 26, len;
	uint8_t *wh, *sub;

	if ((fc1 & 0x03) == 0x03)
		hdrlen += 6;
	if ((fc1 & 0x80) != 0)
		hdrlen += 4;
	d.body = hdrlen + 2 + 14 + n + extra;
	len = build(buf, &d);
	wh = buf + MTHM_RXD_SIZE;
	memset(wh, 0, hdrlen);
	wh[0] = fc0;
	wh[1] = fc1;
	wh[hdrlen - ((fc1 & 0x80) != 0 ? 6 : 2)] = qos;
	if ((fc1 & 0x80) != 0)
		memset(wh + hdrlen - 4, 0x5a, 4);
	wh[hdrlen] = wh[hdrlen + 1] = 0xee;
	sub = wh + hdrlen + 2;
	memcpy(sub, llc ? snap : da, 6);
	be16enc(sub + 12, n);
	return (len);
}

static void
test_amsdu(void)
{
	static uint8_t store[GUARD + BUFSZ + GUARD];
	uint8_t *buf = store + GUARD;
	struct mthm_rx_info ri;
	uint8_t out[BUFSZ];
	size_t len;

	len = amsdu(buf, MTHM_RXD4_FIRST_AMSDU, 0x88, 0, 0x85, 100, 2, false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK((ri.flags & (MTHM_RXF_AMSDU | MTHM_RXF_AMSDU_FIRST |
	    MTHM_RXF_AMSDU_LAST)) == (MTHM_RXF_AMSDU | MTHM_RXF_AMSDU_FIRST));
	CHECK(ri.hole == 26 && ri.hole_len == 2 && ri.len == 26 + 14 + 100);
	CHECK(ri.frame[ri.hole + ri.hole_len] == 0x02);
	CHECK(ri.frame + ri.len + ri.hole_len <= buf + len);
	memset(out, 0xa5, sizeof(out));
	mthm_rx_copy(&ri, out);
	CHECK(memcmp(out, ri.frame, 26) == 0 && out[26] == 0x02 &&
	    be16dec(out + 26 + 12) == 100 && out[ri.len] == 0xa5);
	CHECK(memcmp(out + 26 + 14, ri.frame + 28 + 14, 100) == 0);
	len = amsdu(buf, MTHM_RXD4_MID_AMSDU, 0x88, 0, 0x85, 100, 2, false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK((ri.flags & (MTHM_RXF_AMSDU | MTHM_RXF_AMSDU_FIRST |
	    MTHM_RXF_AMSDU_LAST)) == MTHM_RXF_AMSDU);
	len = amsdu(buf, MTHM_RXD4_LAST_AMSDU, 0x88, 0, 0x80, 8, 0, false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK((ri.flags & MTHM_RXF_AMSDU_LAST) != 0 &&
	    ri.len == 26 + 14 + 8);
	len = amsdu(buf, MTHM_RXD4_LAST_AMSDU, 0x88, 0, 0x80, 7, 0, false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_AMSDU);
	len = amsdu(buf, MTHM_RXD4_MID_AMSDU, 0x88, 0, 0x85, 100, 2, true);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_AMSDU);
	len = amsdu(buf, MTHM_RXD4_LAST_AMSDU, 0x88, 0, 0x85, 100, 0, true);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_AMSDU);

	len = amsdu(buf, MTHM_RXD4_LAST_AMSDU, 0x88, 0x83, 0x80, 60, 0,
	    false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK(ri.hole == 32 && ri.hole_len == 6 && ri.len == 32 + 14 + 60);
	CHECK((ri.flags & MTHM_RXF_HTC_STRIP) != 0);
	mthm_rx_copy(&ri, out);
	CHECK(out[1] == 0x03 && out[30] == 0x80 && out[32] == 0x02 &&
	    be16dec(out + 32 + 12) == 60);
	len = amsdu(buf, MTHM_RXD4_LAST_AMSDU, 0x88, 0x80, 0x80, 60, 0,
	    false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK(ri.hole == 26 && ri.hole_len == 6 && ri.len == 26 + 14 + 60);
	mthm_rx_copy(&ri, out);
	CHECK(out[1] == 0 && out[24] == 0x80 && out[26] == 0x02);

	len = amsdu(buf, MTHM_RXD4_MID_AMSDU, 0x08, 0, 0x80, 40, 0, false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_AMSDU);
	len = amsdu(buf, MTHM_RXD4_MID_AMSDU, 0x88, 0, 0x05, 40, 0, false);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_AMSDU);
	len = amsdu(buf, MTHM_RXD4_FIRST_AMSDU, 0x88, 0, 0x80, 40, 0, true);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_AMSDU);
	len = amsdu(buf, MTHM_RXD4_MID_AMSDU, 0x88, 0, 0x80, 40, 0, false);
	be16enc(buf + MTHM_RXD_SIZE + 26 + 2 + 12, 41);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_AMSDU);
	be16enc(buf + MTHM_RXD_SIZE + 26 + 2 + 12, 40);
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	for (size_t cut = MTHM_RXD_SIZE; cut < len; cut++) {
		le32enc(buf, (le32dec(buf) & 0xffff0000) | cut);
		if (mthm_rxd_parse(buf, cut, 2, &ri) == MTHM_RXE_NONE)
			CHECK(ri.frame + ri.len + ri.hole_len <= buf + cut);
	}
}

static void
test_htc(void)
{
	static uint8_t store[GUARD + BUFSZ + GUARD];
	uint8_t *buf = store + GUARD, *wh, out[BUFSZ];
	struct rxd d = { .ch = 6, .body = 60, .length = -1 };
	struct mthm_rx_info ri;
	size_t len;

	len = build(buf, &d);
	wh = buf + MTHM_RXD_SIZE;
	wh[0] = 0x88;
	wh[1] = 0x80;
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK((ri.flags & MTHM_RXF_HTC_STRIP) != 0 && ri.hole == 26 &&
	    ri.hole_len == 4 && ri.len == 56);
	mthm_rx_copy(&ri, out);
	CHECK(out[1] == 0 && out[25] == 25 && out[26] == 30 && out[55] == 59);
	wh[1] = 0x83;
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK(ri.hole == 32 && ri.len == 56);
	mthm_rx_copy(&ri, out);
	CHECK(out[1] == 0x03 && out[32] == 36);
	wh[0] = 0x80;
	wh[1] = 0x80;
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK(ri.hole == 24 && ri.len == 56);
	wh[0] = 0x08;
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK((ri.flags & MTHM_RXF_HTC_STRIP) == 0 && ri.hole_len == 0 &&
	    ri.len == 60);
	wh[0] = 0xd4;
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_NONE);
	CHECK(ri.hole_len == 0);
	d.body = 27;
	len = build(buf, &d);
	wh[0] = 0x88;
	wh[1] = 0x80;
	CHECK(mthm_rxd_parse(buf, len, 2, &ri) == MTHM_RXE_RUNT);
}

static void
test_lengths(void)
{
	struct rxd d = { .ch = 11, .body = 40, .length = -1,
	    .groups = MTHM_RXD1_GROUP_1 | MTHM_RXD1_GROUP_3 };
	struct mthm_rx_info ri;
	size_t len;

	for (size_t cut = 1; cut <= 32 + 2 * 16 + 40; cut++) {
		len = cut;
		(void)parse(&d, &ri, &len);
	}
	len = 31;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_SHORT);
	len = 32 + 2 * 16 + MTHM_RX_FRAME_MIN;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_LENGTH);
	CHECK((ri.flags & MTHM_RXF_LEN_DIFF) != 0);
	d.length = len = 32 + 16;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_GROUP);
	d.length = len = 32 + 2 * 16;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_GROUP);
	d.length = len = 32 + 2 * 16 + MTHM_RX_FRAME_MIN - 1;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_RUNT);
	d.length = len = 32 + 2 * 16 + MTHM_RX_FRAME_MIN;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_NONE);
	CHECK(ri.len == MTHM_RX_FRAME_MIN &&
	    (ri.flags & MTHM_RXF_LEN_DIFF) == 0);

	d.length = 0;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_LENGTH);
	d.length = 31;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_LENGTH);
	d.length = 32;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_GROUP);
	d.length = 0xffff;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_LENGTH);
	CHECK((ri.flags & MTHM_RXF_LEN_DIFF) != 0);
	d.length = 32 + 2 * 16 + 20;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_NONE);
	CHECK(ri.len == 20 && (ri.flags & MTHM_RXF_LEN_DIFF) != 0);

	d.length = -1;
	d.pad = 7;
	d.body = 0;
	CHECK(parse(&d, &ri, NULL) == MTHM_RXE_RUNT);
	d.length = len = 32 + 2 * 16 + 4;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_RUNT);
	d.groups |= MTHM_RXD1_GROUP_5;
	d.pad = 0;
	d.body = 40;
	d.length = len = 32 + 2 * 16 + 96;
	CHECK(parse(&d, &ri, &len) == MTHM_RXE_GROUP);
}

static void
test_fuzz(void)
{
	static uint8_t store[GUARD + BUFSZ + GUARD];
	uint8_t *buf = store + GUARD;
	struct mthm_rx_info ri;
	size_t len;

	srandom(7925);
	for (u_int n = 0; n < 200000; n++) {
		len = random() % 512;
		for (size_t i = 0; i < MIN(len, 20); i++)
			buf[i] = random();
		if (len >= 4 && (n & 1) != 0)
			le32enc(buf, (le32dec(buf) & 0xffff0000) |
			    (uint32_t)(random() % 600));
		if (len >= 16 && (n & 2) != 0)
			buf[13] = 6;
		if (len >= 20 && (n & 4) != 0)
			buf[16] = (buf[16] & ~3) | (n >> 3 & 3);
		if (mthm_rxd_parse(buf, len, random() % 8, &ri) !=
		    MTHM_RXE_NONE)
			continue;
		if (ri.frame < buf + MTHM_RXD_SIZE ||
		    ri.frame + ri.len + ri.hole_len > buf + len ||
		    ri.len < MTHM_RX_FRAME_MIN) {
			printf("fuzz: frame outside the buffer, len %zu\n", len);
			failures++;
			return;
		}
	}
}

int
main(void)
{
	test_plain();
	test_groups();
	test_errors();
	test_amsdu();
	test_htc();
	test_lengths();
	test_fuzz();
	if (failures != 0) {
		printf("test_rxd: %d failures\n", failures);
		return (1);
	}
	printf("test_rxd: ok\n");
	return (0);
}
