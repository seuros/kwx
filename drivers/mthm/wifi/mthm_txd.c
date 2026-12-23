/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

#define	MTHM_FC0_TYPE(fc0)	(((fc0) >> 2) & 0x3)
#define	MTHM_FC0_SUBTYPE(fc0)	((fc0) >> 4)
#define	MTHM_FC_TYPE_DATA	2
#define	MTHM_FC_TYPE_CTL	1
#define	MTHM_FC_SUBTYPE_QOS	0x8
#define	MTHM_FC1_DIR_DSTODS	0x03
#define	MTHM_FC1_HTC		0x80
#define	MTHM_HDR_LEN		24
#define	MTHM_HDR_CTL_LEN	16
#define	MTHM_QOS_TID		0x0f

static const uint8_t mthm_txd_lmac[MTHM_WMM_SETS] = {
	MTHM_LMAC_AC_BE, MTHM_LMAC_AC_BK, MTHM_LMAC_AC_VI, MTHM_LMAC_AC_VO,
};

bool
mthm_txd_build(const struct mthm_txd_req *req, uint8_t *buf,
    struct mthm_txd_info *ti)
{
	const uint8_t *wh = req->hdr;
	uint32_t w1, w3, w5, w6;
	u_int hdrlen = MTHM_HDR_LEN;
	bool qos = false;

	memset(ti, 0, sizeof(*ti));
	if (req->len < MTHM_TX_FRAME_MIN || req->len > MTHM_TXP_LEN_MASK ||
	    req->hdr_avail < 2)
		return (false);
	ti->type = MTHM_FC0_TYPE(wh[0]);
	ti->subtype = MTHM_FC0_SUBTYPE(wh[0]);
	if (ti->type == MTHM_FC_TYPE_CTL) {
		hdrlen = MTHM_HDR_CTL_LEN;
	} else {
		if (ti->type == MTHM_FC_TYPE_DATA) {
			if ((wh[1] & MTHM_FC1_DIR_DSTODS) ==
			    MTHM_FC1_DIR_DSTODS)
				hdrlen += 6;
			qos = (ti->subtype & MTHM_FC_SUBTYPE_QOS) != 0;
			if (qos)
				hdrlen += 2;
		}
		if ((wh[1] & MTHM_FC1_HTC) != 0 &&
		    (qos || ti->type != MTHM_FC_TYPE_DATA))
			hdrlen += 4;
	}
	if (hdrlen > req->hdr_avail || hdrlen > req->len ||
	    hdrlen / 2 > MTHM_TXD1_HDR_INFO_MAX)
		return (false);
	ti->hdrlen = hdrlen;
	ti->mcast = (wh[4] & 1) != 0;
	if (qos)
		ti->tid = wh[hdrlen - ((wh[1] & MTHM_FC1_HTC) != 0 ? 6 : 2)] &
		    MTHM_QOS_TID;
	ti->fixed = ti->type != MTHM_FC_TYPE_DATA || ti->mcast ||
	    (req->flags & MTHM_TXF_FIXED_RATE) != 0;
	ti->qidx = ti->type != MTHM_FC_TYPE_DATA ? MTHM_LMAC_ALTX0 :
	    (req->wmm_idx % MTHM_WMM_SETS) * MTHM_WMM_SETS +
	    mthm_txd_lmac[req->ac % MTHM_WMM_SETS];

	w1 = (req->wcid & MTHM_TXD1_WLAN_IDX) |
	    (uint32_t)(req->omac_idx & MTHM_TXD1_OWN_MAC_MAX) <<
	    MTHM_TXD1_OWN_MAC_SHIFT | MTHM_TXD1_HDR_FORMAT_80211 |
	    (hdrlen / 2) << MTHM_TXD1_HDR_INFO_SHIFT |
	    (uint32_t)ti->tid << MTHM_TXD1_TID_SHIFT;
	if (req->band_idx != 0 && req->band_idx <= MTHM_TXD1_TGID_MAX)
		w1 |= (uint32_t)req->band_idx << MTHM_TXD1_TGID_SHIFT;
	w3 = MTHM_TXD3_REM_TX_COUNT << MTHM_TXD3_REM_TX_COUNT_SHIFT;
	if ((req->flags & MTHM_TXF_PROTECT) != 0)
		w3 |= MTHM_TXD3_PROTECT_FRAME;
	if ((req->flags & MTHM_TXF_NO_ACK) != 0)
		w3 |= MTHM_TXD3_NO_ACK;
	if (ti->mcast)
		w3 |= MTHM_TXD3_BCM;
	w5 = req->pid & MTHM_TXD5_PID;
	if (req->pid >= MTHM_PID_FIRST) {
		w5 |= MTHM_TXD5_TX_STATUS_HOST;
		w3 |= MTHM_TXD3_BA_DISABLE;
	}
	w6 = MTHM_TXD6_DAS | MTHM_TXD6_DIS_MAT | 1 << MTHM_TXD6_MSDU_CNT_SHIFT;
	if (ti->fixed) {
		w1 |= MTHM_TXD1_FIXED_RATE;
		w3 |= MTHM_TXD3_BA_DISABLE;
		w6 |= (uint32_t)(req->rate_idx & MTHM_TXD6_TX_RATE_MAX) <<
		    MTHM_TXD6_TX_RATE_SHIFT;
	}

	memset(buf, 0, MTHM_TXD_BUF_SIZE);
	le32enc(buf, ((MTHM_TXD_SIZE + req->len) & MTHM_TXD0_TX_BYTES) |
	    MTHM_TXD0_PKT_FMT_CT | (uint32_t)ti->qidx << MTHM_TXD0_Q_IDX_SHIFT);
	le32enc(buf + 4, w1);
	le32enc(buf + 8, (uint32_t)ti->type << MTHM_TXD2_FRAME_TYPE_SHIFT |
	    (uint32_t)ti->subtype << MTHM_TXD2_SUB_TYPE_SHIFT);
	le32enc(buf + 12, w3);
	le32enc(buf + 20, w5);
	le32enc(buf + 24, w6);
	le16enc(buf + MTHM_TXD_SIZE, req->token | MTHM_TXP_MSDU_ID_VALID);
	le32enc(buf + MTHM_TXD_SIZE + 8, req->paddr);
	le16enc(buf + MTHM_TXD_SIZE + 12, req->len | MTHM_TXP_LEN_LAST);
	return (true);
}

static enum mthm_txfree_err
mthm_txfree_walk(const uint8_t *buf, size_t len, u_int total,
    mthm_txfree_cb *cb, void *arg)
{
	uint32_t info;
	u_int count = 0, id, tries = 0, wcid = 0;
	bool failed = false;

	for (size_t off = MTHM_TXFREE_HDR_SIZE; len - off >= 4; off += 4) {
		info = le32dec(buf + off);
		if ((info & MTHM_TXFREE_INFO_PAIR) != 0) {
			wcid = MTHM_TXFREE_INFO_WLAN_ID(info);
			failed = false;
			tries = 0;
			continue;
		}
		if ((info & MTHM_TXFREE_INFO_HEADER) != 0) {
			failed = MTHM_TXFREE_INFO_STAT(info) != 0;
			tries = MTHM_TXFREE_INFO_COUNT(info);
			continue;
		}
		for (u_int i = 0; i < 2; i++) {
			id = (info >> (i * MTHM_TXFREE_INFO_MSDU_SHIFT)) &
			    MTHM_TXFREE_INFO_MSDU_ID;
			if (id == MTHM_TXFREE_INFO_MSDU_ID)
				continue;
			if (count == total)
				return (MTHM_TXFREE_EXTRA);
			count++;
			if (cb != NULL)
				cb(arg, id, wcid, failed, tries);
		}
	}
	return (count == total ? MTHM_TXFREE_OK : MTHM_TXFREE_TRUNC);
}

enum mthm_txfree_err
mthm_txfree_parse(const uint8_t *buf, size_t len, mthm_txfree_cb *cb,
    void *arg, u_int *countp)
{
	enum mthm_txfree_err e;
	size_t rx_byte;
	u_int total;

	*countp = 0;
	if (len < MTHM_TXFREE_HDR_SIZE)
		return (MTHM_TXFREE_SHORT);
	if (MTHM_TXFREE1_VER(le32dec(buf + 4)) < MTHM_TXFREE_VER_MIN)
		return (MTHM_TXFREE_VERSION);
	rx_byte = MTHM_TXFREE0_RX_BYTE(le32dec(buf));
	if (rx_byte < MTHM_TXFREE_HDR_SIZE || rx_byte > len ||
	    (rx_byte - MTHM_TXFREE_HDR_SIZE) % 4 != 0)
		return (MTHM_TXFREE_LENGTH);
	total = MTHM_TXFREE0_MSDU_CNT(le32dec(buf));
	if ((e = mthm_txfree_walk(buf, rx_byte, total, NULL, NULL)) !=
	    MTHM_TXFREE_OK)
		return (e);
	(void)mthm_txfree_walk(buf, rx_byte, total, cb, arg);
	*countp = total;
	return (MTHM_TXFREE_OK);
}
