/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

#define	MTHM_RXA_FC0_TYPE_MASK	0x0c
#define	MTHM_RXA_FC0_MGMT	0x00
#define	MTHM_RXA_MGMT_HDR_LEN	24
#define	MTHM_RXA_FC0_QOS_MASK	0x8c
#define	MTHM_RXA_FC0_QOS_DATA	0x88
#define	MTHM_RXA_FC1_DSTODS	0x03
#define	MTHM_RXA_FC1_ORDER	0x80
#define	MTHM_RXA_QOS_HDR_LEN	26
#define	MTHM_RXA_QOS_AMSDU	0x80
#define	MTHM_RXA_PAD		2
#define	MTHM_RXA_SUB_HDR	14
#define	MTHM_RXA_LLC		8
#define	MTHM_RXA_HTC		4

static const uint8_t mthm_rfc1042[6] = { 0xaa, 0xaa, 0x03, 0, 0, 0 };

bool
mthm_chan_known(u_int band, u_int chan)
{
	switch (band) {
	case MTHM_BAND_2G:
		return (chan >= 1 && chan <= 13);
	case MTHM_BAND_5G:
		return ((chan >= 36 && chan <= 64 && chan % 4 == 0) ||
		    (chan >= 100 && chan <= 144 && chan % 4 == 0) ||
		    (chan >= 149 && chan <= 165 && chan % 4 == 1));
	default:
		return (false);
	}
}

bool
mthm_chan_dfs(u_int band, u_int chan)
{
	return (band == MTHM_BAND_5G && chan >= 52 && chan <= 144);
}

static void
mthm_rxd_prxv(const uint8_t *rxv, u_int nchain, struct mthm_rx_info *ri)
{
	uint32_t v0 = le32dec(rxv), v2 = le32dec(rxv + 8);
	uint32_t v3 = le32dec(rxv + 12);
	int rssi;

	ri->rate_idx = MTHM_PRXV0_TX_RATE(v0);
	ri->rate_nsts = MTHM_PRXV0_NSTS(v0);
	ri->rate_bw = MTHM_PRXV2_FRAME_MODE(v2);
	ri->rate_mode = MTHM_PRXV2_TX_MODE(v2);
	ri->nchain = nchain < 1 ? 1 : nchain > MTHM_RX_CHAINS ?
	    MTHM_RX_CHAINS : nchain;
	ri->rssi = INT8_MIN;
	for (u_int c = 0; c < ri->nchain; c++) {
		rssi = ((int)MTHM_PRXV3_RCPI(v3, c) - MTHM_RCPI_ZERO_DBM) / 2;
		ri->chain_rssi[c] = rssi;
		if (rssi > ri->rssi)
			ri->rssi = rssi;
	}
	ri->flags |= MTHM_RXF_RSSI | MTHM_RXF_RATE;
}

static enum mthm_rxd_err
mthm_rxd_amsdu(struct mthm_rx_info *ri, u_int fmt)
{
	const uint8_t *wh = ri->frame, *sub;
	size_t hdrlen = MTHM_RXA_QOS_HDR_LEN, htc = 0, n;

	if (ri->len < MTHM_RXA_QOS_HDR_LEN ||
	    (wh[0] & MTHM_RXA_FC0_QOS_MASK) != MTHM_RXA_FC0_QOS_DATA)
		return (MTHM_RXE_AMSDU);
	if ((wh[1] & MTHM_RXA_FC1_DSTODS) == MTHM_RXA_FC1_DSTODS)
		hdrlen += 6;
	if ((wh[1] & MTHM_RXA_FC1_ORDER) != 0)
		htc = MTHM_RXA_HTC;
	if (ri->len < hdrlen + htc + MTHM_RXA_PAD + MTHM_RXA_SUB_HDR ||
	    (wh[hdrlen - 2] & MTHM_RXA_QOS_AMSDU) == 0)
		return (MTHM_RXE_AMSDU);
	sub = wh + hdrlen + htc + MTHM_RXA_PAD;
	n = be16dec(sub + 12);
	if (n < MTHM_RXA_LLC ||
	    n > ri->len - hdrlen - htc - MTHM_RXA_PAD - MTHM_RXA_SUB_HDR)
		return (MTHM_RXE_AMSDU);
	if (memcmp(sub, mthm_rfc1042, sizeof(mthm_rfc1042)) == 0)
		return (MTHM_RXE_AMSDU);
	ri->flags |= MTHM_RXF_AMSDU;
	if (fmt == MTHM_RXD4_FIRST_AMSDU)
		ri->flags |= MTHM_RXF_AMSDU_FIRST;
	else if (fmt == MTHM_RXD4_LAST_AMSDU)
		ri->flags |= MTHM_RXF_AMSDU_LAST;
	if (htc != 0)
		ri->flags |= MTHM_RXF_HTC_STRIP;
	ri->hole = hdrlen;
	ri->hole_len = htc + MTHM_RXA_PAD;
	ri->len = hdrlen + MTHM_RXA_SUB_HDR + n;
	return (MTHM_RXE_NONE);
}

static enum mthm_rxd_err
mthm_rxd_htc(struct mthm_rx_info *ri)
{
	const uint8_t *wh = ri->frame;
	size_t hdrlen;

	if ((wh[1] & MTHM_RXA_FC1_ORDER) == 0)
		return (MTHM_RXE_NONE);
	if ((wh[0] & MTHM_RXA_FC0_TYPE_MASK) == MTHM_RXA_FC0_MGMT)
		hdrlen = MTHM_RXA_MGMT_HDR_LEN;
	else if ((wh[0] & MTHM_RXA_FC0_QOS_MASK) == MTHM_RXA_FC0_QOS_DATA)
		hdrlen = MTHM_RXA_QOS_HDR_LEN +
		    ((wh[1] & MTHM_RXA_FC1_DSTODS) == MTHM_RXA_FC1_DSTODS ?
		    6 : 0);
	else
		return (MTHM_RXE_NONE);
	if (ri->len < hdrlen + MTHM_RXA_HTC)
		return (MTHM_RXE_RUNT);
	ri->flags |= MTHM_RXF_HTC_STRIP;
	ri->hole = hdrlen;
	ri->hole_len = MTHM_RXA_HTC;
	ri->len -= MTHM_RXA_HTC;
	return (MTHM_RXE_NONE);
}

void
mthm_rx_copy(const struct mthm_rx_info *ri, uint8_t *dst)
{
	memcpy(dst, ri->frame, MIN(ri->hole, ri->len));
	if (ri->len > ri->hole)
		memcpy(dst + ri->hole, ri->frame + ri->hole + ri->hole_len,
		    ri->len - ri->hole);
	if ((ri->flags & MTHM_RXF_HTC_STRIP) != 0)
		dst[1] &= ~MTHM_RXA_FC1_ORDER;
}

enum mthm_rxd_err
mthm_rxd_parse(const uint8_t *buf, size_t len, u_int nchain,
    struct mthm_rx_info *ri)
{
	uint32_t w0, w1, w2, w3, w4;
	size_t off = MTHM_RXD_SIZE, total;
	u_int ch;

	memset(ri, 0, sizeof(*ri));
	if (len < MTHM_RXD_SIZE)
		return (MTHM_RXE_SHORT);
	w0 = le32dec(buf);
	w1 = le32dec(buf + 4);
	w2 = le32dec(buf + 8);
	w3 = le32dec(buf + 12);
	w4 = le32dec(buf + 16);
	total = MTHM_RXD0_LENGTH(w0);
	if (total != len)
		ri->flags |= MTHM_RXF_LEN_DIFF;
	if (total < MTHM_RXD_SIZE || total > len)
		return (MTHM_RXE_LENGTH);
	if ((w2 & MTHM_RXD2_AMSDU_ERR) != 0)
		return (MTHM_RXE_AMSDU_ERR);
	if ((w2 & MTHM_RXD2_MAX_LEN_ERROR) != 0)
		return (MTHM_RXE_MAXLEN);
	if ((w2 & MTHM_RXD2_HDR_TRANS) != 0)
		return (MTHM_RXE_HDRTRANS);

	if ((w1 & MTHM_RXD1_GROUP_4) != 0) {
		if (total - off <= MTHM_RXD_GROUP_SIZE)
			return (MTHM_RXE_GROUP);
		off += MTHM_RXD_GROUP_SIZE;
	}
	if ((w1 & MTHM_RXD1_GROUP_1) != 0) {
		if (total - off <= MTHM_RXD_GROUP_SIZE)
			return (MTHM_RXE_GROUP);
		memcpy(ri->pn, buf + off, sizeof(ri->pn));
		ri->flags |= MTHM_RXF_PN;
		off += MTHM_RXD_GROUP_SIZE;
	}
	if ((w1 & MTHM_RXD1_GROUP_2) != 0) {
		if (total - off <= MTHM_RXD_GROUP_SIZE)
			return (MTHM_RXE_GROUP);
		ri->tstamp = le32dec(buf + off);
		ri->flags |= MTHM_RXF_TSTAMP;
		off += MTHM_RXD_GROUP_SIZE;
	}
	if ((w1 & MTHM_RXD1_GROUP_3) != 0) {
		if (total - off <= MTHM_RXD_GROUP_SIZE)
			return (MTHM_RXE_GROUP);
		mthm_rxd_prxv(buf + off, nchain, ri);
		off += MTHM_RXD_GROUP_SIZE;
		if ((w1 & MTHM_RXD1_GROUP_5) != 0) {
			if (total - off <= MTHM_RXD_GROUP_5_SIZE)
				return (MTHM_RXE_GROUP);
			off += MTHM_RXD_GROUP_5_SIZE;
		}
	}
	off += 2 * MTHM_RXD2_HDR_OFFSET(w2);
	if (off > total || total - off < MTHM_RX_FRAME_MIN)
		return (MTHM_RXE_RUNT);

	ch = MTHM_RXD3_CH_FREQ(w3);
	if (ch >= MTHM_CH_FREQ_6G_BASE) {
		ri->band = MTHM_BAND_6G;
		ri->chan = (ch - MTHM_CH_FREQ_6G_BASE) * 4 + 1;
	} else {
		ri->band = ch > 14 ? MTHM_BAND_5G : MTHM_BAND_2G;
		ri->chan = ch;
	}
	if (!mthm_chan_known(ri->band, ri->chan))
		return (MTHM_RXE_CHAN);
	if ((w3 & MTHM_RXD3_FCS_ERR) != 0)
		return (MTHM_RXE_FCS);
	if ((w1 & MTHM_RXD1_ICV_ERR) != 0)
		return (MTHM_RXE_ICV);
	if ((w1 & MTHM_RXD1_TKIP_MIC_ERR) != 0)
		return (MTHM_RXE_MIC);

	ri->wcid = w1 & MTHM_RXD1_WLAN_IDX;
	ri->key_id = MTHM_RXD1_KEY_ID(w1);
	ri->sec_mode = MTHM_RXD2_SEC_MODE(w2);
	if (ri->sec_mode != 0 && (w1 & (MTHM_RXD1_CM | MTHM_RXD1_CLM)) == 0)
		ri->flags |= MTHM_RXF_DECRYPTED;
	if ((w2 & MTHM_RXD2_FRAG) != 0)
		ri->flags |= MTHM_RXF_FRAG;
	if (MTHM_RXD3_ADDR_TYPE(w3) == MTHM_RXD3_ADDR_U2M)
		ri->flags |= MTHM_RXF_UNICAST;
	ri->frame = buf + off;
	ri->len = total - off;
	if (MTHM_RXD4_PAYLOAD_FORMAT(w4) != MTHM_RXD4_MSDU)
		return (mthm_rxd_amsdu(ri, MTHM_RXD4_PAYLOAD_FORMAT(w4)));
	return (mthm_rxd_htc(ri));
}
