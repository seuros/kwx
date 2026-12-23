/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

CTASSERT(sizeof(struct mthm_dev_info_req) == 16);
CTASSERT(sizeof(struct mthm_bss_info_req) == 36);
CTASSERT(sizeof(struct mthm_edca_tlv) == 12);
CTASSERT(sizeof(struct mthm_rts_req) == 16);
CTASSERT(sizeof(struct mthm_rxfilter_req) == 72);
CTASSERT(sizeof(struct mthm_domain_req) == 16);
CTASSERT(sizeof(struct mthm_domain_chan) == 8);
CTASSERT(sizeof(struct mthm_scan_req_tlv) == 20);
CTASSERT(sizeof(struct mthm_scan_ssid_tlv) == 368);
CTASSERT(sizeof(struct mthm_scan_bssid_tlv) == 16);
CTASSERT(sizeof(struct mthm_scan_chan_tlv) == 136);
CTASSERT(sizeof(struct mthm_scan_misc_tlv) == 12);
CTASSERT(sizeof(struct mthm_scan_ie_tlv) == 8);
CTASSERT(sizeof(struct mthm_scan_cancel_req) == 12);
CTASSERT(sizeof(struct mthm_bss_basic_tlv) == 32);
CTASSERT(sizeof(struct mthm_bss_sec_tlv) == 8);
CTASSERT(sizeof(struct mthm_bss_rate_tlv) == 16);
CTASSERT(sizeof(struct mthm_bss_qos_tlv) == 8);
CTASSERT(sizeof(struct mthm_bss_mld_tlv) == 20);
CTASSERT(sizeof(struct mthm_bss_ifs_tlv) == 20);
CTASSERT(sizeof(struct mthm_bss_rlm_tlv) == 16);
CTASSERT(sizeof(struct mthm_bss_mbssid_tlv) == 8);
CTASSERT(sizeof(struct mthm_bss_bcnft_tlv) == 12);
CTASSERT(sizeof(struct mthm_sta_hdr) == 8);
CTASSERT(sizeof(struct mthm_sta_basic_tlv) == 20);
CTASSERT(sizeof(struct mthm_sta_phy_tlv) == 12);
CTASSERT(sizeof(struct mthm_sta_ht_tlv) == 8);
CTASSERT(sizeof(struct mthm_sta_ra_tlv) == 16);
CTASSERT(sizeof(struct mthm_sta_state_tlv) == 16);
CTASSERT(sizeof(struct mthm_sta_mld_tlv) == 28);
CTASSERT(sizeof(struct mthm_sta_hdr_trans_tlv) == 8);
CTASSERT(sizeof(struct mthm_sta_remove_tlv) == 8);
CTASSERT(sizeof(struct mthm_sta_key_tlv) == 68);
CTASSERT(sizeof(struct mthm_roc_acquire_req) == 28);
CTASSERT(sizeof(struct mthm_roc_abort_req) == 16);
CTASSERT(sizeof(struct mthm_roc_grant_tlv) == 20);
CTASSERT(sizeof(struct mthm_bcn_loss_event) == 12);

#define	MTHM_DOMAIN_MAX_CHANS	40
#define	MTHM_CHAN_LAST		165
#define	MTHM_REPLY_LOG_BYTES	16
#define	MTHM_EVENT_LOG_BYTES	32
#define	MTHM_BSS_MSG_MAX	160
#define	MTHM_STA_MSG_MAX	128
#define	MTHM_CCMP_KEY_LEN	16
#define	MTHM_QOS_HDR_LEN	26
#define	MTHM_FC0_QOS_DATA	0x88
#define	MTHM_FC0_QOS_MASK	0x8c
#define	MTHM_FC1_DIR_DSTODS	0x03
#define	MTHM_FC1_PROTECTED	0x40
#define	MTHM_SLOT_LONG		20
#define	MTHM_SLOT_SHORT		9
#define	MTHM_REQ_LOG_BYTES	160
#define	MTHM_SCAN_CANCEL_QUIET_MS	500
#define	MTHM_SCAN_WATCHDOG_MIN_MS	1000
#define	MTHM_SCAN_WATCHDOG_MAX_MS	60000

static const uint8_t mthm_basic_rates[] = {
	0, 1, 2, 3,
	MTHM_TX_RATE_MODE_OFDM | 11, MTHM_TX_RATE_MODE_OFDM | 15,
	MTHM_TX_RATE_MODE_OFDM | 10, MTHM_TX_RATE_MODE_OFDM | 14,
	MTHM_TX_RATE_MODE_OFDM | 9, MTHM_TX_RATE_MODE_OFDM | 13,
	MTHM_TX_RATE_MODE_OFDM | 8, MTHM_TX_RATE_MODE_OFDM | 12,
};

static const uint8_t mthm_probe_ies_2g[] = {
	0x01, 0x08, 0x02, 0x04, 0x0b, 0x16, 0x0c, 0x12, 0x18, 0x24,
	0x32, 0x04, 0x30, 0x48, 0x60, 0x6c,
};
static const uint8_t mthm_probe_ies_5g[] = {
	0x01, 0x08, 0x0c, 0x12, 0x18, 0x24, 0x30, 0x48, 0x60, 0x6c,
};

const char *const mthm_join_fail_name[MTHM_JOIN_NFAIL] = {
	[MTHM_JOIN_FAIL_CHIP] = "chip",
	[MTHM_JOIN_FAIL_BSS] = "bss_info",
	[MTHM_JOIN_FAIL_STA] = "sta_rec",
	[MTHM_JOIN_FAIL_ROC_CMD] = "roc_cmd",
	[MTHM_JOIN_FAIL_ROC_GRANT] = "roc_grant",
	[MTHM_JOIN_FAIL_RUN] = "run",
};

static const char *const mthm_scan_cause_name[] = {
	[MTHM_SCAN_NONE] = "none",
	[MTHM_SCAN_EVENT] = "event",
	[MTHM_SCAN_WATCHDOG] = "watchdog",
	[MTHM_SCAN_CANCEL] = "cancel",
	[MTHM_SCAN_STOP] = "stop",
};

static int
mthm_mac_cmd_x(struct mthm_softc *sc, u_int cid, const void *req, size_t len,
    uint32_t *statusp, bool secret)
{
	const uint8_t *p;
	size_t rlen;
	int error;

	if (!secret && len != 0)
		MTHM_DPRINTF(sc, MTHM_DBG_MAC, "mac: cmd 0x%02x request %*D\n",
		    cid, (int)MIN(len, MTHM_REQ_LOG_BYTES),
		    (const uint8_t *)req, "");
	sc->sc_mcu.scrub = secret;
	error = mthm_mcu_send(sc, MTHM_UNI_CMD(cid), req, len, true);
	if (error != 0) {
		sc->sc_stats.mac_fail++;
		return (error);
	}
	p = mthm_mcu_reply(sc, &rlen);
	if (rlen != 0)
		MTHM_DPRINTF(sc, MTHM_DBG_MAC, "mac: cmd 0x%02x, %zu bytes, "
		    "reply %zu bytes: %*D\n", cid, len, rlen,
		    (int)MIN(rlen, MTHM_REPLY_LOG_BYTES), p, " ");
	else
		MTHM_DPRINTF(sc, MTHM_DBG_MAC, "mac: cmd 0x%02x, %zu bytes, "
		    "empty reply\n", cid, len);
	if (statusp == NULL)
		return (0);
	if (rlen < sizeof(struct mthm_uni_event) || p[0] != cid) {
		mthm_bus_log(sc, "mac: cmd 0x%02x: %zu byte reply without a "
		    "status\n", cid, rlen);
		sc->sc_stats.mac_fail++;
		return (EBADMSG);
	}
	*statusp = le32dec(p + offsetof(struct mthm_uni_event, status));
	return (0);
}

static int
mthm_mac_cmd(struct mthm_softc *sc, u_int cid, const void *req, size_t len,
    uint32_t *statusp)
{
	return (mthm_mac_cmd_x(sc, cid, req, len, statusp, false));
}

static int
mthm_mac_cmd_sec(struct mthm_softc *sc, u_int cid, const void *req, size_t len,
    bool secret)
{
	uint32_t status;
	int error;

	if ((error = mthm_mac_cmd_x(sc, cid, req, len, &status, secret)) != 0)
		return (error);
	if (status != 0) {
		mthm_bus_log(sc, "mac: cmd 0x%02x refused, status %#x\n", cid,
		    status);
		sc->sc_stats.mac_fail++;
		return (EIO);
	}
	return (0);
}

static int
mthm_mac_cmd_ok(struct mthm_softc *sc, u_int cid, const void *req, size_t len)
{
	return (mthm_mac_cmd_sec(sc, cid, req, len, false));
}

static int
mthm_mac_cmd_soft(struct mthm_softc *sc, u_int cid, const void *req,
    size_t len)
{
	const uint8_t *p;
	uint32_t status;
	size_t rlen;
	int error;

	if ((error = mthm_mac_cmd(sc, cid, req, len, NULL)) != 0)
		return (error);
	p = mthm_mcu_reply(sc, &rlen);
	if (rlen < sizeof(struct mthm_uni_event) || p[0] != cid)
		return (0);
	status = le32dec(p + offsetof(struct mthm_uni_event, status));
	if (status == 0)
		return (0);
	mthm_bus_log(sc, "mac: cmd 0x%02x refused, status %#x\n", cid, status);
	sc->sc_stats.mac_fail++;
	return (EIO);
}

static void
mthm_rmw(struct mthm_softc *sc, uint32_t addr, uint32_t mask, uint32_t val)
{
	mthm_wr(sc, addr, (mthm_rr(sc, addr) & ~mask) | val);
}

static void
mthm_mac_wtbl_clear(struct mthm_softc *sc, u_int idx)
{
	mthm_rmw(sc, MTHM_WTBL_UPDATE, MTHM_WTBL_UPDATE_WLAN_IDX,
	    idx | MTHM_WTBL_UPDATE_ADM_COUNT_CLEAR);
	if (!mthm_poll(sc, MTHM_WTBL_UPDATE, MTHM_WTBL_UPDATE_BUSY, 0, 5, 1))
		mthm_bus_log(sc, "WTBL entry %u update still busy\n", idx);
}

static void
mthm_mac_init_regs(struct mthm_softc *sc)
{
	mthm_rmw(sc, MTHM_MDP_DCR1, MTHM_MDP_DCR1_MAX_RX_LEN,
	    MTHM_MAX_RX_LEN << MTHM_MAX_RX_LEN_SHIFT);
	mthm_set(sc, MTHM_MDP_DCR0, MTHM_MDP_DCR0_DAMSDU_EN);
	for (u_int i = 0; i < MTHM_WTBL_SIZE; i++)
		mthm_mac_wtbl_clear(sc, i);
	for (u_int b = 0; b < 2; b++) {
		mthm_rmw(sc, MTHM_TMAC_CTCR0(b),
		    MTHM_TMAC_CTCR0_INS_DDLMT_REFTIME,
		    MTHM_TMAC_CTCR0_INS_DDLMT_REFTIME);
		mthm_set(sc, MTHM_TMAC_CTCR0(b),
		    MTHM_TMAC_CTCR0_INS_DDLMT_VHT_SMPDU_EN |
		    MTHM_TMAC_CTCR0_INS_DDLMT_EN);
		mthm_set(sc, MTHM_RMAC_MIB_TIME0(b), MTHM_RMAC_MIB_RXTIME_EN);
		mthm_set(sc, MTHM_RMAC_MIB_AIRTIME0(b),
		    MTHM_RMAC_MIB_RXTIME_EN);
		mthm_set(sc, MTHM_MIB_SCR1(b), MTHM_MIB_TXDUR_EN);
		mthm_set(sc, MTHM_MIB_SCR1(b), MTHM_MIB_RXDUR_EN);
		mthm_rmw(sc, MTHM_DMA_DCR0(b), MTHM_DMA_DCR0_MAX_RX_LEN,
		    MTHM_MAX_RX_LEN << MTHM_MAX_RX_LEN_SHIFT);
		mthm_clear(sc, MTHM_DMA_DCR0(b), MTHM_DMA_DCR0_RXD_G5_EN);
		mthm_rmw(sc, MTHM_WTBLOFF_RSCR(b),
		    MTHM_WTBLOFF_RSCR_RCPI_MODE | MTHM_WTBLOFF_RSCR_RCPI_PARAM,
		    MTHM_WTBLOFF_RSCR_RCPI_PARAM);
	}
	for (u_int i = 0; i < nitems(mthm_basic_rates); i++) {
		mthm_wr(sc, MTHM_WTBL_ITDR0, mthm_basic_rates[i]);
		mthm_wr(sc, MTHM_WTBL_ITDR1, MTHM_WTBL_SPE_IDX_SEL);
		mthm_wr(sc, MTHM_WTBL_ITCR, MTHM_WTBL_ITCR_WR |
		    MTHM_WTBL_ITCR_EXEC | (MTHM_BASIC_RATES_TBL + i));
	}
}

static uint32_t
mthm_mac_chan_flags(struct mthm_softc *sc, u_int band, u_int chan)
{
	if (mthm_chan_dfs(band, chan))
		return (MTHM_CHAN_FLAG_NO_IR | MTHM_CHAN_FLAG_RADAR);
	if (band == MTHM_BAND_2G)
		return (chan >= 12 ? MTHM_CHAN_FLAG_NO_IR : 0);
	return (sc->sc_passive_5g ? MTHM_CHAN_FLAG_NO_IR : 0);
}

static int
mthm_mac_domain(struct mthm_softc *sc)
{
	struct {
		struct mthm_domain_req	hdr;
		struct mthm_domain_chan	chan[MTHM_DOMAIN_MAX_CHANS];
	} __packed req;
	u_int n = 0;

	memset(&req, 0, sizeof(req));
	req.hdr.bw_5g = MTHM_DOMAIN_BW_5G;
	req.hdr.bw_6g = MTHM_DOMAIN_BW_6G;
	for (u_int band = MTHM_BAND_2G; band <= MTHM_BAND_5G; band++) {
		for (u_int c = 1; c <= MTHM_CHAN_LAST; c++) {
			if (!mthm_chan_known(band, c) ||
			    n == MTHM_DOMAIN_MAX_CHANS)
				continue;
			req.chan[n].hw_value = htole16(c);
			req.chan[n].flags = htole32(mthm_mac_chan_flags(sc,
			    band, c));
			n++;
			if (band == MTHM_BAND_2G)
				req.hdr.n_2ch++;
			else
				req.hdr.n_5ch++;
		}
	}
	req.hdr.tlv.tag = htole16(MTHM_UNI_DOMAIN_CHAN_LIST);
	req.hdr.tlv.len = htole16(sizeof(req.hdr) -
	    offsetof(struct mthm_domain_req, tlv) + n * sizeof(req.chan[0]));
	return (mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_SET_DOMAIN_INFO, &req,
	    sizeof(req.hdr) + n * sizeof(req.chan[0]), NULL));
}

static int
mthm_mac_rts(struct mthm_softc *sc)
{
	struct mthm_rts_req req = {
		.tlv.tag = htole16(MTHM_UNI_BAND_CONFIG_RTS_THRESHOLD),
		.tlv.len = htole16(sizeof(req) -
		    offsetof(struct mthm_rts_req, tlv)),
		.len_thresh = htole32(MTHM_RTS_LEN_THRESH),
		.pkt_thresh = htole32(MTHM_RTS_PKT_THRESH),
	};

	return (mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_BAND_CONFIG, &req,
	    sizeof(req), NULL));
}

int
mthm_mac_start(struct mthm_softc *sc)
{
	int error;

	MTHM_SX_ASSERT(sc);
	mthm_mac_init_regs(sc);
	if ((error = mthm_mac_domain(sc)) != 0 ||
	    (error = mthm_mac_rts(sc)) != 0)
		return (error);
	mthm_bus_log(sc, "device started, 5 GHz %s\n", sc->sc_passive_5g ?
	    "listen-only" : "active outside the radar channels");
	return (0);
}

static int
mthm_mac_dev_info(struct mthm_softc *sc, bool active)
{
	struct mthm_vif *vif = &sc->sc_vif;
	struct mthm_dev_info_req req = {
		.omac_idx = vif->omac_idx,
		.band_idx = vif->band_idx,
		.tlv.tag = htole16(MTHM_UNI_DEV_INFO_ACTIVE),
		.tlv.len = htole16(sizeof(req) -
		    offsetof(struct mthm_dev_info_req, tlv)),
		.active = active,
	};

	memcpy(req.omac_addr, vif->addr, sizeof(req.omac_addr));
	return (mthm_mac_cmd_ok(sc, MTHM_MCU_UNI_CMD_DEV_INFO_UPDATE, &req,
	    sizeof(req)));
}

static int
mthm_mac_bss_info(struct mthm_softc *sc, bool active)
{
	struct mthm_vif *vif = &sc->sc_vif;
	struct mthm_bss_info_req req = {
		.bss_idx = vif->bss_idx,
		.tlv.tag = htole16(MTHM_UNI_BSS_INFO_BASIC),
		.tlv.len = htole16(sizeof(req) -
		    offsetof(struct mthm_bss_info_req, tlv)),
		.active = active,
		.omac_idx = vif->omac_idx,
		.hw_bss_idx = vif->omac_idx,
		.band_idx = vif->band_idx,
		.conn_type = htole32(MTHM_CONN_INFRA_STA),
		.conn_state = MTHM_CONN_STATE_DISCONNECTED,
		.wmm_idx = vif->wmm_idx,
		.bmc_tx_wlan_idx = htole16(vif->wcid),
		.sta_idx = htole16(vif->wcid),
	};
	uint32_t status;
	int error;

	error = mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_BSS_INFO_UPDATE, &req,
	    sizeof(req), &status);
	if (error != 0)
		return (error);
	if (status == 0 || (!active && status == MTHM_MCU_STATUS_WLAN_FAILURE))
		return (0);
	mthm_bus_log(sc, "mac: BSS %s refused, status %#x\n", active ?
	    "activation" : "deactivation", status);
	sc->sc_stats.mac_fail++;
	return (EIO);
}

static int
mthm_mac_edca(struct mthm_softc *sc, const struct mthm_edca *e)
{
	struct {
		uint8_t			bss_idx;
		uint8_t			rsv[3];
		struct mthm_edca_tlv	q[MTHM_EDCA_NQUEUES];
	} __packed req = {
		.bss_idx = sc->sc_vif.bss_idx,
		.rsv[1] = MTHM_EDCA_NQUEUES,
	};

	for (u_int i = 0; i < MTHM_EDCA_NQUEUES; i++) {
		req.q[i].tlv.tag = htole16(MTHM_UNI_EDCA_AC_PARAM);
		req.q[i].tlv.len = htole16(sizeof(req.q[i]));
		req.q[i].queue = i;
		req.q[i].set = MTHM_EDCA_SET_ALL;
		req.q[i].cw_min = e != NULL ? e[i].logcwmin : 4;
		req.q[i].cw_max = e != NULL ? e[i].logcwmax : 10;
		req.q[i].txop = htole16(e != NULL ? e[i].txop : 0);
		req.q[i].aifs = e != NULL ? e[i].aifsn : 2;
	}
	return (mthm_mac_cmd_soft(sc, MTHM_MCU_UNI_CMD_EDCA_UPDATE, &req,
	    sizeof(req)));
}

int
mthm_edca_update(struct mthm_softc *sc, const struct mthm_edca *e)
{
	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP || !sc->sc_vif.active)
		return (ENXIO);
	return (mthm_mac_edca(sc, e));
}

static int
mthm_mac_rxfilter(struct mthm_softc *sc)
{
	struct mthm_rxfilter_req req = {
		.tlv.tag = htole16(MTHM_UNI_BAND_CONFIG_RX_FILTER),
		.tlv.len = htole16(sizeof(req) -
		    offsetof(struct mthm_rxfilter_req, tlv)),
		.fif = htole32(MTHM_FIF_ENABLE),
	};

	return (mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_BAND_CONFIG, &req,
	    sizeof(req), NULL));
}

static int
mthm_mac_rxfilter_beacon(struct mthm_softc *sc, bool drop)
{
	struct mthm_rxfilter_req req = {
		.tlv.tag = htole16(MTHM_UNI_BAND_CONFIG_RX_FILTER),
		.tlv.len = htole16(sizeof(req) -
		    offsetof(struct mthm_rxfilter_req, tlv)),
		.mode = MTHM_RXFILTER_MODE_BITMAP,
		.bit_map = htole32(MTHM_RFCR_DROP_OTHER_BEACON),
		.bit_op = drop ? MTHM_RXFILTER_BIT_SET : MTHM_RXFILTER_BIT_CLR,
	};

	return (mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_BAND_CONFIG, &req,
	    sizeof(req), NULL));
}

int
mthm_mac_vif_up(struct mthm_softc *sc, const uint8_t *addr)
{
	struct mthm_vif *vif = &sc->sc_vif;
	int error;

	MTHM_SX_ASSERT(sc);
	memset(vif, 0, sizeof(*vif));
	memcpy(vif->addr, addr, sizeof(vif->addr));
	vif->band_idx = MTHM_BAND_IDX_AUTO;
	vif->wcid = MTHM_WTBL_RESERVED - vif->bss_idx;
	mthm_mac_wtbl_clear(sc, vif->wcid);
	if ((error = mthm_mac_dev_info(sc, true)) != 0 ||
	    (error = mthm_mac_bss_info(sc, true)) != 0 ||
	    (error = mthm_mac_edca(sc, NULL)) != 0 ||
	    (error = mthm_mac_rxfilter(sc)) != 0)
		return (error);
	MTHM_LOCK(sc);
	vif->active = true;
	MTHM_UNLOCK(sc);
	mthm_bus_log(sc, "interface %6D up: bss %u omac %u wcid %u\n",
	    vif->addr, ":", vif->bss_idx, vif->omac_idx, vif->wcid);
	return (0);
}

int
mthm_vif_add(struct mthm_softc *sc, const uint8_t *addr)
{
	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP)
		return (ENXIO);
	if (sc->sc_vif.active) {
		if (memcmp(sc->sc_vif.addr, addr, sizeof(sc->sc_vif.addr)) == 0)
			return (0);
		mthm_vif_remove(sc);
	}
	return (mthm_mac_vif_up(sc, addr));
}

void
mthm_vif_remove(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	if (!sc->sc_vif.active)
		return;
	mthm_leave(sc, "interface down");
	MTHM_LOCK(sc);
	sc->sc_vif.active = false;
	MTHM_UNLOCK(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP)
		return;
	if (mthm_mac_bss_info(sc, false) == 0 &&
	    mthm_mac_dev_info(sc, false) == 0)
		mthm_bus_log(sc, "interface down\n");
}

static void *
mthm_tlv_add(uint8_t **pp, u_int tag, size_t len)
{
	struct mthm_tlv *tlv = (struct mthm_tlv *)*pp;

	tlv->tag = htole16(tag);
	tlv->len = htole16(len);
	*pp += len;
	return (tlv);
}

static void
mthm_scan_ies(uint8_t **pp, u_int band, const uint8_t *ies, size_t len)
{
	struct mthm_scan_ie_tlv *ie;

	ie = mthm_tlv_add(pp, MTHM_UNI_SCAN_IE, sizeof(*ie) + len);
	ie->ies_len = htole16(len);
	ie->band = band;
	memcpy(ie + 1, ies, len);
}

static size_t
mthm_scan_build(struct mthm_softc *sc, const struct mthm_scan_req *sr,
    uint8_t seq, uint8_t *buf)
{
	struct mthm_scan_hdr *hdr = (struct mthm_scan_hdr *)buf;
	struct mthm_scan_req_tlv *req;
	struct mthm_scan_ssid_tlv *ssid;
	struct mthm_scan_bssid_tlv *bssid;
	struct mthm_scan_chan_tlv *chan;
	uint8_t *p = buf + sizeof(*hdr);
	u_int n = 0;
	bool has_2g = false, has_5g = false;

	hdr->seq_num = seq | (sc->sc_vif.band_idx == MTHM_BAND_IDX_AUTO ?
	    MTHM_SCAN_SEQ_BAND_AUTO : sc->sc_vif.band_idx << 7);
	hdr->bss_idx = sc->sc_vif.bss_idx;

	req = mthm_tlv_add(&p, MTHM_UNI_SCAN_REQ, sizeof(*req));
	if (sr->active) {
		req->scan_type = MTHM_SCAN_TYPE_ACTIVE;
		req->probe_req_num = MTHM_SCAN_PROBE_REQ_NUM;
	}
	req->scan_func = MTHM_SCAN_FUNC_SPLIT_SCAN;

	ssid = mthm_tlv_add(&p, MTHM_UNI_SCAN_SSID, sizeof(*ssid));
	for (u_int i = 0; i < sr->nssid && i < MTHM_SCAN_REQ_SSIDS; i++) {
		if (sr->ssid[i].len == 0 ||
		    sr->ssid[i].len > sizeof(sr->ssid[i].ssid))
			continue;
		ssid->ssids[n].ssid_len = htole32(sr->ssid[i].len);
		memcpy(ssid->ssids[n].ssid, sr->ssid[i].ssid, sr->ssid[i].len);
		n++;
	}
	ssid->ssid_type = n != 0 ? MTHM_SCAN_SSID_LISTED :
	    MTHM_SCAN_SSID_WILDCARD;
	ssid->ssids_num = n;

	bssid = mthm_tlv_add(&p, MTHM_UNI_SCAN_BSSID, sizeof(*bssid));
	memset(bssid->bssid, 0xff, sizeof(bssid->bssid));

	chan = mthm_tlv_add(&p, MTHM_UNI_SCAN_CHANNEL, sizeof(*chan));
	chan->channels_num = MIN(sr->nchan, MTHM_SCAN_MAX_CHANS);
	chan->channel_type = MTHM_SCAN_CHAN_LISTED;
	for (u_int i = 0; i < chan->channels_num; i++) {
		chan->channels[i].band = sr->chan[i].band;
		chan->channels[i].channel_num = sr->chan[i].chan;
		if (sr->chan[i].band == MTHM_BAND_2G)
			has_2g = true;
		else
			has_5g = true;
	}

	(void)mthm_tlv_add(&p, MTHM_UNI_SCAN_MISC,
	    sizeof(struct mthm_scan_misc_tlv));
	if (has_2g)
		mthm_scan_ies(&p, MTHM_BAND_2G, mthm_probe_ies_2g,
		    sizeof(mthm_probe_ies_2g));
	if (has_5g)
		mthm_scan_ies(&p, MTHM_BAND_5G, mthm_probe_ies_5g,
		    sizeof(mthm_probe_ies_5g));
	return (p - buf);
}

#define	MTHM_SCAN_MSG_MAX						\
	(sizeof(struct mthm_scan_hdr) + sizeof(struct mthm_scan_req_tlv) + \
	sizeof(struct mthm_scan_ssid_tlv) +				\
	sizeof(struct mthm_scan_bssid_tlv) +				\
	sizeof(struct mthm_scan_chan_tlv) +				\
	sizeof(struct mthm_scan_misc_tlv) +				\
	2 * sizeof(struct mthm_scan_ie_tlv) + sizeof(mthm_probe_ies_2g) + \
	sizeof(mthm_probe_ies_5g))

static void
mthm_scan_finish(struct mthm_softc *sc, enum mthm_scan_cause cause)
{
	struct mthm_scan *scan = &sc->sc_scan;

	MTHM_ASSERT_LOCKED(sc);
	scan->last_cause = cause;
	scan->last_raw = scan->raw;
	scan->last_ms = sbttoms(sbinuptime() - scan->t0);
	scan->state = MTHM_SCAN_IDLE;
	switch (cause) {
	case MTHM_SCAN_EVENT:
		sc->sc_stats.scan_event++;
		break;
	case MTHM_SCAN_WATCHDOG:
		sc->sc_stats.scan_watchdog++;
		break;
	default:
		sc->sc_stats.scan_cancel++;
		break;
	}
}

void
mthm_scan_all(struct mthm_scan_req *sr)
{
	memset(sr, 0, sizeof(*sr));
	sr->active = true;
	sr->raw = true;
	for (u_int band = MTHM_BAND_2G; band <= MTHM_BAND_5G; band++) {
		for (u_int c = 1; c <= MTHM_CHAN_LAST; c++) {
			if (!mthm_chan_known(band, c) ||
			    sr->nchan == MTHM_SCAN_MAX_CHANS)
				continue;
			sr->chan[sr->nchan].band = band;
			sr->chan[sr->nchan++].chan = c;
		}
	}
}

static void
mthm_scan_settle(struct mthm_softc *sc)
{
	struct mthm_scan *scan = &sc->sc_scan;
	sbintime_t left;

	MTHM_LOCK(sc);
	while (scan->cancel_wait) {
		left = scan->cancel_until - sbinuptime();
		if (left <= 0) {
			scan->cancel_wait = false;
			break;
		}
		(void)msleep_sbt(&scan->cancel_wait, &sc->sc_mtx, 0, "mthmsc",
		    left, 0, 0);
	}
	MTHM_UNLOCK(sc);
}

static int
mthm_scan_reply(struct mthm_softc *sc, u_int seq)
{
	struct mthm_scan *scan = &sc->sc_scan;
	const uint8_t *p;
	uint32_t status;
	size_t rlen;

	p = mthm_mcu_reply(sc, &rlen);
	if (!scan->reply_logged && rlen == 0) {
		scan->reply_logged = true;
		mthm_bus_log(sc, "scan %u: request answered empty\n", seq);
	} else if (!scan->reply_logged) {
		scan->reply_logged = true;
		mthm_bus_log(sc, "scan %u: request answered with %zu bytes: "
		    "%*D\n", seq, rlen, (int)MIN(rlen, MTHM_REPLY_LOG_BYTES),
		    p, " ");
	}
	if (rlen < sizeof(struct mthm_uni_event) ||
	    p[0] != MTHM_MCU_UNI_CMD_SCAN_REQ)
		return (0);
	status = le32dec(p + offsetof(struct mthm_uni_event, status));
	if (status == 0)
		return (0);
	mthm_bus_log(sc, "scan %u refused, status %#x\n", seq, status);
	sc->sc_stats.mac_fail++;
	return (EIO);
}

int
mthm_scan_start(struct mthm_softc *sc, const struct mthm_scan_req *sr)
{
	struct mthm_scan *scan = &sc->sc_scan;
	u_int watchdog;
	uint8_t *buf, seq;
	size_t len;
	int error;

	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP || !sc->sc_vif.active)
		return (ENXIO);
	if (sr->nchan == 0)
		return (EINVAL);
	if (scan->state != MTHM_SCAN_IDLE)
		return (EBUSY);
	watchdog = MIN(MAX(sc->sc_scan_watchdog_ms, MTHM_SCAN_WATCHDOG_MIN_MS),
	    MTHM_SCAN_WATCHDOG_MAX_MS);
	mthm_scan_settle(sc);
	seq = (scan->seq + 1) & MTHM_SCAN_SEQ_MASK;
	buf = malloc(MTHM_SCAN_MSG_MAX, M_MTHM, M_WAITOK | M_ZERO);
	len = mthm_scan_build(sc, sr, seq, buf);

	MTHM_LOCK(sc);
	scan->state = MTHM_SCAN_RUNNING;
	scan->raw = sr->raw;
	scan->seq = seq;
	scan->t0 = sbinuptime();
	scan->deadline = scan->t0 + mstosbt(watchdog);
	memset(scan->last_alpha2, 0, sizeof(scan->last_alpha2));
	sc->sc_evpend &= ~MTHM_EV_SCAN_DONE;
	sc->sc_stats.scan_start++;
	MTHM_UNLOCK(sc);

	error = mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_SCAN_REQ, buf, len, NULL);
	free(buf, M_MTHM);
	if (error == 0)
		error = mthm_scan_reply(sc, seq);
	if (error != 0) {
		MTHM_LOCK(sc);
		if (scan->state != MTHM_SCAN_IDLE)
			mthm_scan_finish(sc, MTHM_SCAN_CANCEL);
		sc->sc_evpend &= ~MTHM_EV_SCAN_ABORT;
		MTHM_UNLOCK(sc);
		return (error);
	}
	mthm_bus_scan_timer(sc, watchdog);
	MTHM_DPRINTF(sc, MTHM_DBG_SCAN, "scan %u started: %s, %u channels, "
	    "%u ssids, %zu bytes\n", seq, sr->active ? "active" : "passive",
	    sr->nchan, sr->nssid, len);
	return (0);
}

static int
mthm_scan_cancel_cmd(struct mthm_softc *sc)
{
	struct mthm_scan *scan = &sc->sc_scan;
	struct mthm_scan_cancel_req req = {
		.hdr.seq_num = scan->seq,
		.hdr.bss_idx = sc->sc_vif.bss_idx,
		.tlv.tag = htole16(MTHM_UNI_SCAN_CANCEL),
		.tlv.len = htole16(sizeof(req) - sizeof(req.hdr)),
	};
	int error;

	if (mthm_chip_state(sc) != MTHM_CHIP_UP || !sc->sc_vif.active)
		return (0);
	MTHM_LOCK(sc);
	scan->cancel_wait = true;
	scan->cancel_until = sbinuptime() +
	    mstosbt(MTHM_MCU_TIMEOUT_MS + MTHM_SCAN_CANCEL_QUIET_MS);
	MTHM_UNLOCK(sc);
	error = mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_SCAN_REQ, &req, sizeof(req),
	    NULL);
	MTHM_LOCK(sc);
	if (scan->cancel_wait)
		scan->cancel_until = sbinuptime() +
		    mstosbt(MTHM_SCAN_CANCEL_QUIET_MS);
	MTHM_UNLOCK(sc);
	return (error);
}

int
mthm_scan_cancel(struct mthm_softc *sc, enum mthm_scan_owner owner)
{
	enum mthm_scan_state was;

	MTHM_SX_ASSERT(sc);
	MTHM_LOCK(sc);
	was = sc->sc_scan.state;
	if (was != MTHM_SCAN_IDLE && owner != MTHM_SCAN_OWNER_ANY &&
	    sc->sc_scan.raw != (owner == MTHM_SCAN_OWNER_RAW))
		was = MTHM_SCAN_IDLE;
	if (was != MTHM_SCAN_IDLE)
		mthm_scan_finish(sc, MTHM_SCAN_CANCEL);
	MTHM_UNLOCK(sc);
	if (was == MTHM_SCAN_IDLE)
		return (0);
	mthm_bus_scan_timer(sc, 0);
	MTHM_DPRINTF(sc, MTHM_DBG_SCAN, "scan %u cancelled\n", sc->sc_scan.seq);
	return (was == MTHM_SCAN_RUNNING ? mthm_scan_cancel_cmd(sc) : 0);
}

void
mthm_scan_timeout(struct mthm_softc *sc)
{
	struct mthm_scan *scan = &sc->sc_scan;
	enum mthm_scan_state was;
	sbintime_t now;
	bool raw;

	MTHM_SX_LOCK(sc);
	MTHM_LOCK(sc);
	was = scan->state;
	raw = scan->raw;
	now = sbinuptime();
	if (was == MTHM_SCAN_IDLE || now < scan->deadline) {
		now = scan->deadline - now;
		MTHM_UNLOCK(sc);
		if (was != MTHM_SCAN_IDLE)
			mthm_bus_scan_timer(sc, sbttoms(now) + 1);
		MTHM_SX_UNLOCK(sc);
		return;
	}
	mthm_scan_finish(sc, was == MTHM_SCAN_RUNNING ? MTHM_SCAN_WATCHDOG :
	    MTHM_SCAN_EVENT);
	MTHM_UNLOCK(sc);
	if (was == MTHM_SCAN_RUNNING) {
		mthm_bus_log(sc, "scan %u: no done event in %u ms, cancelled\n",
		    scan->seq, scan->last_ms);
		(void)mthm_scan_cancel_cmd(sc);
	} else {
		MTHM_DPRINTF(sc, MTHM_DBG_SCAN, "scan %u done in %u ms\n",
		    scan->seq, scan->last_ms);
	}
	if (raw)
		mthm_bus_log(sc, "scan %u: done in %u ms\n", scan->seq,
		    scan->last_ms);
	MTHM_SX_UNLOCK(sc);
	mthm_bus_scan_done(sc, raw);
}

static void
mthm_join_failed(struct mthm_softc *sc, enum mthm_join_fail why, int error)
{
	sc->sc_stats.join_fail[why]++;
	mthm_bus_log(sc, "join: %s failed: %d\n", mthm_join_fail_name[why],
	    error);
}

static int
mthm_bss_update(struct mthm_softc *sc, bool enable)
{
	struct mthm_vif *vif = &sc->sc_vif;
	struct mthm_bss *bss = &sc->sc_bss;
	struct mthm_bss_conf *c = &bss->conf;
	struct mthm_bss_hdr *hdr;
	struct mthm_bss_basic_tlv *basic;
	struct mthm_bss_sec_tlv *sec;
	struct mthm_bss_rate_tlv *rate;
	struct mthm_bss_qos_tlv *qos;
	struct mthm_bss_mld_tlv *mld;
	struct mthm_bss_ifs_tlv *ifs;
	struct mthm_bss_rlm_tlv *rlm;
	struct mthm_bss_mbssid_tlv *mbssid;
	uint8_t buf[MTHM_BSS_MSG_MAX], *p = buf + sizeof(*hdr);
	uint32_t status;
	bool is_2g = c->band == MTHM_BAND_2G;
	int error;

	memset(buf, 0, sizeof(buf));
	hdr = (struct mthm_bss_hdr *)buf;
	hdr->bss_idx = vif->bss_idx;

	basic = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_BASIC, sizeof(*basic));
	basic->active = 1;
	basic->omac_idx = vif->omac_idx;
	basic->hw_bss_idx = vif->omac_idx;
	basic->band_idx = vif->band_idx;
	basic->conn_type = htole32(MTHM_CONN_INFRA_STA);
	basic->conn_state = enable ? MTHM_CONN_STATE_CONNECTED :
	    MTHM_CONN_STATE_DISCONNECTED;
	basic->wmm_idx = vif->wmm_idx;
	memcpy(basic->bssid, c->bssid, sizeof(basic->bssid));
	basic->bmc_tx_wlan_idx = htole16(vif->wcid);
	basic->bcn_interval = htole16(c->bintval);
	basic->dtim_period = enable ? c->dtim : 0;
	if (is_2g)
		basic->phymode = MTHM_PHY_MODE_B | MTHM_PHY_MODE_G |
		    (c->ht ? MTHM_PHY_MODE_GN : 0);
	else
		basic->phymode = MTHM_PHY_MODE_A |
		    (c->ht ? MTHM_PHY_MODE_AN : 0);
	basic->sta_idx = htole16(bss->wcid);
	basic->nonht_basic_phy = htole16(is_2g ? MTHM_PHY_TYPE_ERP_INDEX :
	    MTHM_PHY_TYPE_OFDM_INDEX);
	basic->link_idx = vif->bss_idx;

	sec = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_SEC, sizeof(*sec));
	if (bss->cipher == MTHM_CIPHER_AES_CCMP) {
		sec->mode = MTHM_BSS_SEC_MODE_WPA2_PSK;
		sec->status = MTHM_BSS_SEC_STATUS_CCMP;
	} else {
		sec->mode = MTHM_BSS_SEC_MODE_OPEN;
		sec->status = MTHM_BSS_SEC_STATUS_OPEN;
	}
	sec->cipher = bss->cipher;

	rate = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_RATE, sizeof(*rate));
	rate->basic_rate = htole16(is_2g ? MTHM_BSS_RATE_HR_DSSS_ERP :
	    MTHM_BSS_RATE_OFDM);
	rate->short_preamble = is_2g;
	rate->bc_fixed_rate = bss->rate_idx;
	rate->mc_fixed_rate = bss->rate_idx;

	qos = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_QBSS, sizeof(*qos));
	qos->qos = c->qos;

	mld = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_MLD, sizeof(*mld));
	mld->group_mld_id = MTHM_BSS_MLD_NONE;
	mld->own_mld_id = vif->bss_idx + MTHM_BSS_MLD_OWN_BASE;
	memcpy(mld->mac_addr, vif->addr, sizeof(mld->mac_addr));
	mld->remap_idx = MTHM_BSS_MLD_NONE;
	mld->link_id = MTHM_BSS_MLD_NONE;

	ifs = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_IFS_TIME, sizeof(*ifs));
	ifs->slot_valid = 1;
	ifs->slot_time = htole16(MTHM_SLOT_LONG);

	if (enable) {
		rlm = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_RLM, sizeof(*rlm));
		rlm->control_channel = c->chan;
		rlm->center_chan = c->chan;
		rlm->tx_streams = sc->sc_caps.phy.nss;
		rlm->rx_streams = sc->sc_caps.phy.nss;
		rlm->band = c->band;
		mbssid = mthm_tlv_add(&p, MTHM_UNI_BSS_INFO_11V_MBSSID,
		    sizeof(*mbssid));
		mbssid->max_indicator = c->mbssid_max;
		mbssid->mbss_idx = c->mbssid_idx;
	}

	hdr->pad[1] = enable ? 8 : 6;
	error = mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_BSS_INFO_UPDATE, buf,
	    p - buf, &status);
	if (error != 0)
		return (error);
	if (status == 0 || (!enable && status == MTHM_MCU_STATUS_WLAN_FAILURE))
		return (0);
	mthm_bus_log(sc, "mac: BSS %s refused, status %#x\n", enable ?
	    "connect" : "disconnect", status);
	sc->sc_stats.mac_fail++;
	return (EIO);
}

static int
mthm_bss_tlv(struct mthm_softc *sc, u_int tag)
{
	struct mthm_bss_conf *c = &sc->sc_bss.conf;
	struct {
		struct mthm_bss_hdr		hdr;
		struct mthm_bss_bcnft_tlv	bcnft;
	} __packed req = {
		.hdr.bss_idx = sc->sc_vif.bss_idx,
		.bcnft.tlv.tag = htole16(tag),
		.bcnft.tlv.len = htole16(sizeof(struct mthm_tlv)),
	};
	size_t len = sizeof(req.hdr) + sizeof(struct mthm_tlv);

	if (tag == MTHM_UNI_BSS_INFO_BCNFT) {
		req.bcnft.tlv.len = htole16(sizeof(req.bcnft));
		req.bcnft.bcn_interval = htole16(c->bintval);
		req.bcnft.dtim_period = c->dtim;
		len = sizeof(req);
	}
	return (mthm_mac_cmd_ok(sc, MTHM_MCU_UNI_CMD_BSS_INFO_UPDATE, &req,
	    len));
}

static int
mthm_bss_ifs(struct mthm_softc *sc)
{
	struct {
		struct mthm_bss_hdr	hdr;
		struct mthm_bss_ifs_tlv	ifs;
	} __packed req = {
		.hdr.bss_idx = sc->sc_vif.bss_idx,
		.ifs.tlv.tag = htole16(MTHM_UNI_BSS_INFO_IFS_TIME),
		.ifs.tlv.len = htole16(sizeof(req.ifs)),
		.ifs.slot_valid = 1,
		.ifs.slot_time = htole16(sc->sc_bss.conf.short_slot ?
		    MTHM_SLOT_SHORT : MTHM_SLOT_LONG),
	};

	return (mthm_mac_cmd_ok(sc, MTHM_MCU_UNI_CMD_BSS_INFO_UPDATE, &req,
	    sizeof(req)));
}

int
mthm_slot_update(struct mthm_softc *sc, bool short_slot)
{
	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP ||
	    sc->sc_bss.state != MTHM_JOIN_RUN ||
	    sc->sc_bss.conf.short_slot == short_slot)
		return (0);
	sc->sc_bss.conf.short_slot = short_slot;
	return (mthm_bss_ifs(sc));
}

static void
mthm_sta_hdr(struct mthm_softc *sc, uint8_t *buf, u_int wcid, u_int ntlv)
{
	struct mthm_sta_hdr *hdr = (struct mthm_sta_hdr *)buf;

	hdr->bss_idx = sc->sc_vif.bss_idx;
	hdr->wlan_idx_lo = wcid & 0xff;
	hdr->wlan_idx_hi = wcid >> 8;
	hdr->tlv_num = htole16(ntlv);
	hdr->is_tlv_append = 1;
	hdr->muar_idx = wcid == sc->sc_vif.wcid ? MTHM_STA_MUAR_SELF :
	    sc->sc_vif.omac_idx;
}

static void
mthm_sta_hdr_trans_tlv(uint8_t **pp)
{
	struct mthm_sta_hdr_trans_tlv *ht;

	ht = mthm_tlv_add(pp, MTHM_STA_REC_HDR_TRANS, sizeof(*ht));
	ht->to_ds = 1;
	ht->dis_rx_hdr_tran = 1;
}

static int
mthm_sta_update(struct mthm_softc *sc, u_int state)
{
	struct mthm_bss *bss = &sc->sc_bss;
	struct mthm_bss_conf *c = &bss->conf;
	struct mthm_sta_basic_tlv *basic;
	struct mthm_sta_phy_tlv *phy;
	struct mthm_sta_ht_tlv *ht;
	struct mthm_sta_ra_tlv *ra;
	struct mthm_sta_state_tlv *st;
	struct mthm_sta_mld_tlv *mld;
	uint8_t buf[MTHM_STA_MSG_MAX], *p = buf + sizeof(struct mthm_sta_hdr);
	u_int ntlv = 5;
	bool is_2g = c->band == MTHM_BAND_2G;

	memset(buf, 0, sizeof(buf));
	basic = mthm_tlv_add(&p, MTHM_STA_REC_BASIC, sizeof(*basic));
	basic->conn_type = htole32(MTHM_CONN_INFRA_AP);
	basic->conn_state = MTHM_STA_CONN_STATE_PORT_SECURE;
	basic->qos = c->qos;
	basic->aid = htole16(c->aid);
	memcpy(basic->peer_addr, c->bssid, sizeof(basic->peer_addr));
	basic->extra_info = htole16(MTHM_STA_EXTRA_INFO_VER |
	    (state != MTHM_STA_STATE_ASSOC ? MTHM_STA_EXTRA_INFO_NEW : 0));

	phy = mthm_tlv_add(&p, MTHM_STA_REC_PHY, sizeof(*phy));
	phy->basic_rate = htole16(is_2g ? c->basic : c->basic >> 4);
	phy->phy_type = (is_2g ? MTHM_PHY_TYPE_BIT_HR_DSSS |
	    MTHM_PHY_TYPE_BIT_ERP : MTHM_PHY_TYPE_BIT_OFDM) |
	    (c->ht ? MTHM_PHY_TYPE_BIT_HT : 0);
	if (c->ht) {
		phy->ampdu = c->htparam & 0x1f;
		phy->max_ampdu_len = c->htparam & 0x3;
		ht = mthm_tlv_add(&p, MTHM_STA_REC_HT, sizeof(*ht));
		ht->ht_cap = htole16(c->htcap);
		ntlv++;
	}

	ra = mthm_tlv_add(&p, MTHM_STA_REC_RA, sizeof(*ra));
	ra->legacy = htole16((is_2g ? c->rates & MTHM_RA_LEGACY_CCK : 0) |
	    (c->rates >> 4) << MTHM_RA_LEGACY_OFDM_SHIFT);
	if (c->ht)
		memcpy(ra->rx_mcs_bitmask, c->mcs, sizeof(ra->rx_mcs_bitmask));

	st = mthm_tlv_add(&p, MTHM_STA_REC_STATE, sizeof(*st));
	st->state = state;

	if (state != MTHM_STA_STATE_NONE) {
		mld = mthm_tlv_add(&p, MTHM_STA_REC_MLD, sizeof(*mld));
		memcpy(mld->mac_addr, c->bssid, sizeof(mld->mac_addr));
		mld->primary_id = htole16(bss->wcid);
		mld->wlan_id = htole16(bss->wcid);
		mld->link_num = 1;
		mld->link[0].wlan_id = htole16(bss->wcid);
		mld->link[0].bss_idx = sc->sc_vif.bss_idx;
		ntlv++;
	}
	mthm_sta_hdr_trans_tlv(&p);
	mthm_sta_hdr(sc, buf, bss->wcid, ntlv);
	return (mthm_mac_cmd_ok(sc, MTHM_MCU_UNI_CMD_STA_REC_UPDATE, buf,
	    p - buf));
}

static int
mthm_sta_self(struct mthm_softc *sc)
{
	uint8_t buf[sizeof(struct mthm_sta_hdr) +
	    sizeof(struct mthm_sta_hdr_trans_tlv)];
	uint8_t *p = buf + sizeof(struct mthm_sta_hdr);

	memset(buf, 0, sizeof(buf));
	mthm_sta_hdr_trans_tlv(&p);
	mthm_sta_hdr(sc, buf, sc->sc_vif.wcid, 1);
	return (mthm_mac_cmd_ok(sc, MTHM_MCU_UNI_CMD_STA_REC_UPDATE, buf,
	    sizeof(buf)));
}

static int
mthm_sta_remove(struct mthm_softc *sc)
{
	struct mthm_sta_remove_tlv *rem;
	uint8_t buf[sizeof(struct mthm_sta_hdr) + sizeof(*rem) +
	    sizeof(struct mthm_tlv)];
	uint8_t *p = buf + sizeof(struct mthm_sta_hdr);
	uint32_t status;
	int error;

	memset(buf, 0, sizeof(buf));
	rem = mthm_tlv_add(&p, MTHM_STA_REC_REMOVE, sizeof(*rem));
	(void)mthm_tlv_add(&p, MTHM_STA_REC_MLD_OFF, sizeof(struct mthm_tlv));
	mthm_sta_hdr(sc, buf, sc->sc_bss.wcid, 2);
	error = mthm_mac_cmd(sc, MTHM_MCU_UNI_CMD_STA_REC_UPDATE, buf,
	    sizeof(buf), &status);
	if (error == 0 && status != 0)
		MTHM_DPRINTF(sc, MTHM_DBG_MAC, "mac: peer removal status "
		    "%#x\n", status);
	return (error);
}

static int
mthm_sta_key(struct mthm_softc *sc, bool group, u_int keyix,
    const uint8_t *key, size_t len)
{
	struct mthm_bss *bss = &sc->sc_bss;
	struct mthm_sta_key_tlv *sec;
	uint8_t buf[sizeof(struct mthm_sta_hdr) + sizeof(*sec)];
	uint8_t *p = buf + sizeof(struct mthm_sta_hdr);
	u_int wcid = group ? sc->sc_vif.wcid : bss->wcid;
	int error;

	memset(buf, 0, sizeof(buf));
	sec = mthm_tlv_add(&p, MTHM_STA_REC_KEY_V3, sizeof(*sec));
	sec->tx_key = !group;
	sec->key_type = !group;
	memcpy(sec->peer_addr, bss->conf.bssid, sizeof(sec->peer_addr));
	sec->bss_idx = sc->sc_vif.bss_idx;
	sec->wlan_idx = wcid;
	sec->mgmt_prot = 1;
	if (key != NULL) {
		sec->add = 1;
		sec->cipher_id = MTHM_CIPHER_AES_CCMP;
		sec->key_id = keyix;
		sec->key_len = len;
		memcpy(sec->key, key, len);
	}
	mthm_sta_hdr(sc, buf, wcid, 1);
	error = mthm_mac_cmd_sec(sc, MTHM_MCU_UNI_CMD_STA_REC_UPDATE, buf,
	    sizeof(buf), true);
	explicit_bzero(buf, sizeof(buf));
	MTHM_DPRINTF(sc, MTHM_DBG_KEY, "key: %s key %u on wcid %u %s: %d\n",
	    group ? "group" : "pairwise", keyix, wcid, key != NULL ?
	    "installed" : "removed", error);
	return (error);
}

static int
mthm_roc_abort_cmd(struct mthm_softc *sc, u_int token)
{
	struct mthm_roc_abort_req req = {
		.tlv.tag = htole16(MTHM_UNI_ROC_ABORT),
		.tlv.len = htole16(sizeof(req) -
		    offsetof(struct mthm_roc_abort_req, tlv)),
		.bss_idx = sc->sc_vif.bss_idx,
		.tokenid = token,
		.dbdcband = MTHM_BAND_IDX_AUTO,
	};

	return (mthm_mac_cmd_soft(sc, MTHM_MCU_UNI_CMD_ROC, &req,
	    sizeof(req)));
}

int
mthm_roc_release(struct mthm_softc *sc, const char *why)
{
	struct mthm_roc *roc = &sc->sc_roc;
	enum mthm_roc_state was;
	u_int token;
	int error = 0;
	bool owed;

	MTHM_SX_ASSERT(sc);
	MTHM_LOCK(sc);
	was = roc->state;
	token = roc->token;
	MTHM_UNLOCK(sc);
	if (was == MTHM_ROC_IDLE)
		return (0);
	mthm_bus_roc_timer(sc, 0);
	sc->sc_stats.roc_abort++;
	if (mthm_chip_state(sc) == MTHM_CHIP_UP)
		error = mthm_roc_abort_cmd(sc, token);
	owed = error != 0 && mthm_chip_state(sc) == MTHM_CHIP_UP;
	MTHM_LOCK(sc);
	roc->state = owed ? MTHM_ROC_ABORT : MTHM_ROC_IDLE;
	MTHM_UNLOCK(sc);
	if (owed)
		mthm_bus_roc_timer(sc, MTHM_ROC_RETRY_MS);
	MTHM_DPRINTF(sc, MTHM_DBG_ROC, "roc aborted, token %u: %s: %d\n",
	    token, why, error);
	return (error);
}

static int
mthm_roc_acquire(struct mthm_softc *sc)
{
	struct mthm_roc *roc = &sc->sc_roc;
	struct mthm_bss_conf *c = &sc->sc_bss.conf;
	struct mthm_roc_grant_tlv *g = &roc->grant;
	struct mthm_roc_acquire_req req = {
		.tlv.tag = htole16(MTHM_UNI_ROC_ACQUIRE),
		.tlv.len = htole16(sizeof(req) -
		    offsetof(struct mthm_roc_acquire_req, tlv)),
		.bss_idx = sc->sc_vif.bss_idx,
		.control_channel = c->chan,
		.band = c->band,
		.center_chan = c->chan,
		.center_chan_from_ap = c->chan,
		.reqtype = MTHM_ROC_REQ_JOIN,
		.maxinterval = htole32(MTHM_ROC_JOIN_MS),
		.dbdcband = MTHM_BAND_IDX_AUTO,
	};
	int deadline, error, left;
	bool granted;

	MTHM_SX_ASSERT(sc);
	if ((error = mthm_roc_release(sc, "asked for again")) != 0) {
		mthm_join_failed(sc, MTHM_JOIN_FAIL_ROC_CMD, error);
		return (error);
	}
	MTHM_LOCK(sc);
	if (++roc->token == 0)
		roc->token = 1;
	req.tokenid = roc->token;
	roc->state = MTHM_ROC_WAIT;
	roc->t0 = sbinuptime();
	MTHM_UNLOCK(sc);

	error = mthm_mac_cmd_soft(sc, MTHM_MCU_UNI_CMD_ROC, &req, sizeof(req));
	MTHM_LOCK(sc);
	deadline = ticks + howmany(MTHM_ROC_GRANT_MS * hz, 1000);
	while (error == 0 && roc->state == MTHM_ROC_WAIT) {
		if ((left = deadline - ticks) <= 0)
			break;
		(void)mtx_sleep(roc, &sc->sc_mtx, 0, "mthmroc", left);
	}
	granted = roc->state == MTHM_ROC_GRANTED;
	MTHM_UNLOCK(sc);
	if (error != 0) {
		MTHM_LOCK(sc);
		roc->state = MTHM_ROC_IDLE;
		MTHM_UNLOCK(sc);
		mthm_join_failed(sc, MTHM_JOIN_FAIL_ROC_CMD, error);
		return (error);
	}
	if (!granted) {
		sc->sc_stats.roc_timeout++;
		mthm_join_failed(sc, MTHM_JOIN_FAIL_ROC_GRANT, ETIMEDOUT);
		mthm_bus_log(sc, "roc: no grant for token %u, channel %u band "
		    "%u, in %u ms\n", req.tokenid, c->chan, c->band,
		    MTHM_ROC_GRANT_MS);
		(void)mthm_roc_release(sc, "no grant");
		return (ETIMEDOUT);
	}
	mthm_bus_log(sc, "roc granted in %u ms: channel %u band %u, dbdcband "
	    "%u, status %u, token %u, for %u ms\n", roc->grant_ms,
	    g->primarychannel, g->rfband, g->dbdcband, g->status, g->tokenid,
	    le32toh(g->max_interval));
	return (0);
}

void
mthm_roc_timeout(struct mthm_softc *sc)
{
	struct mthm_roc *roc = &sc->sc_roc;
	sbintime_t left = 0;
	bool expired = false, owed;

	MTHM_SX_LOCK(sc);
	MTHM_LOCK(sc);
	owed = roc->state == MTHM_ROC_ABORT;
	if (roc->state == MTHM_ROC_GRANTED) {
		left = roc->deadline - sbinuptime();
		expired = left <= 0;
	}
	if (left > 0)
		mthm_bus_roc_timer(sc, sbttoms(left) + 1);
	if (expired)
		sc->sc_stats.roc_expire++;
	MTHM_UNLOCK(sc);
	if (expired)
		mthm_bus_log(sc, "roc: grant ran out before the port was "
		    "secured\n");
	if (expired || owed)
		(void)mthm_roc_release(sc, owed ? "abort owed" : "expired");
	MTHM_SX_UNLOCK(sc);
}

int
mthm_join(struct mthm_softc *sc, const struct mthm_bss_conf *conf)
{
	struct mthm_bss *bss = &sc->sc_bss;
	int error;

	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP || !sc->sc_vif.active) {
		mthm_join_failed(sc, MTHM_JOIN_FAIL_CHIP, ENXIO);
		return (ENXIO);
	}
	mthm_leave(sc, "joining another");
	sc->sc_stats.join++;
	MTHM_LOCK(sc);
	bss->conf = *conf;
	bss->conf.aid = 0;
	bss->conf.ht = false;
	bss->wcid = MTHM_WCID_PEER_FIRST;
	bss->cipher = MTHM_CIPHER_NONE;
	bss->rate_idx = conf->band == MTHM_BAND_2G ? MTHM_BASIC_RATES_TBL :
	    MTHM_BASIC_RATES_TBL_OFDM;
	bss->state = MTHM_JOIN_PEER;
	bss->tx_closed = true;
	bss->gen++;
	MTHM_UNLOCK(sc);
	mthm_bus_log(sc, "join: bss %6D chan %u band %u, wcid %u, rates %#x "
	    "basic %#x\n", conf->bssid, ":", conf->chan, conf->band,
	    bss->wcid, conf->rates, conf->basic);
	mthm_mac_wtbl_clear(sc, bss->wcid);
	if ((error = mthm_bss_update(sc, false)) != 0)
		mthm_join_failed(sc, MTHM_JOIN_FAIL_BSS, error);
	else if ((error = mthm_sta_update(sc, MTHM_STA_STATE_NONE)) != 0)
		mthm_join_failed(sc, MTHM_JOIN_FAIL_STA, error);
	else
		error = mthm_roc_acquire(sc);
	if (error != 0) {
		mthm_leave(sc, "join failed");
		return (error);
	}
	MTHM_LOCK(sc);
	if (bss->state == MTHM_JOIN_PEER) {
		bss->tx_closed = false;
		bss->gen++;
	}
	MTHM_UNLOCK(sc);
	return (0);
}

void
mthm_tx_close(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	MTHM_ASSERT_LOCKED(sc);
	if (sc->sc_bss.state == MTHM_JOIN_RUN)
		sc->sc_bss.state = MTHM_JOIN_UNDO;
	sc->sc_bss.tx_closed = true;
	sc->sc_bss.gen++;
}

int
mthm_join_roc(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP ||
	    sc->sc_bss.state == MTHM_JOIN_NONE) {
		mthm_join_failed(sc, MTHM_JOIN_FAIL_CHIP, ENXIO);
		return (ENXIO);
	}
	return (mthm_roc_acquire(sc));
}

static int
mthm_run_check(struct mthm_softc *sc)
{
	if (mthm_chip_state(sc) != MTHM_CHIP_UP ||
	    sc->sc_bss.state == MTHM_JOIN_NONE)
		return (ENXIO);
	return (0);
}

int
mthm_run(struct mthm_softc *sc, const struct mthm_bss_conf *conf,
    const struct mthm_edca *edca, bool keep_roc)
{
	struct mthm_bss *bss = &sc->sc_bss;
	int error;

	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP ||
	    bss->state == MTHM_JOIN_NONE ||
	    memcmp(conf->bssid, bss->conf.bssid, sizeof(conf->bssid)) != 0) {
		MTHM_LOCK(sc);
		if (bss->state != MTHM_JOIN_NONE)
			mthm_tx_close(sc);
		MTHM_UNLOCK(sc);
		mthm_join_failed(sc, MTHM_JOIN_FAIL_RUN, ENXIO);
		return (ENXIO);
	}
	MTHM_LOCK(sc);
	bss->conf = *conf;
	MTHM_UNLOCK(sc);
	if ((error = mthm_bss_update(sc, true)) != 0 ||
	    (error = mthm_sta_update(sc, MTHM_STA_STATE_ASSOC)) != 0 ||
	    (error = mthm_sta_self(sc)) != 0 ||
	    (error = mthm_bss_tlv(sc, MTHM_UNI_BSS_INFO_BCNFT)) != 0 ||
	    (error = mthm_mac_rxfilter_beacon(sc, true)) != 0 ||
	    (error = mthm_mac_edca(sc, edca)) != 0 ||
	    (error = mthm_bss_ifs(sc)) != 0 ||
	    (!keep_roc && (error = mthm_roc_release(sc, "associated")) != 0) ||
	    (error = mthm_run_check(sc)) != 0) {
		mthm_join_failed(sc, MTHM_JOIN_FAIL_RUN, error);
		MTHM_LOCK(sc);
		if (bss->state != MTHM_JOIN_NONE)
			bss->state = MTHM_JOIN_UNDO;
		MTHM_UNLOCK(sc);
		mthm_leave(sc, "association not completed");
		return (error);
	}
	MTHM_LOCK(sc);
	bss->state = MTHM_JOIN_RUN;
	bss->gen++;
	sc->sc_tx.dbg_data = MTHM_TX_DBG_DATA;
	sc->sc_rx_dbg_data = MTHM_RX_DBG_DATA;
	MTHM_UNLOCK(sc);
	sc->sc_stats.join_run++;
	mthm_bus_log(sc, "associated, aid %u\n", conf->aid);
	mthm_bus_log(sc, "run: wcid %u, band %u, %s%s, beacon %u dtim %u, "
	    "multiple BSSID max %u index %u\n", bss->wcid, sc->sc_vif.band_idx,
	    conf->ht ? "HT20" : "legacy", conf->qos ? " qos" : "",
	    conf->bintval, conf->dtim, conf->mbssid_max, conf->mbssid_idx);
	return (0);
}

void
mthm_leave(struct mthm_softc *sc, const char *why)
{
	struct mthm_bss *bss = &sc->sc_bss;
	enum mthm_join_state was;
	uint8_t keyix[MTHM_NKEYS];
	bool installed[MTHM_NKEYS], up;

	MTHM_SX_ASSERT(sc);
	MTHM_LOCK(sc);
	was = bss->state;
	if (was != MTHM_JOIN_NONE)
		bss->gen++;
	bss->state = MTHM_JOIN_NONE;
	bss->tx_closed = false;
	for (u_int i = 0; i < MTHM_NKEYS; i++) {
		installed[i] = sc->sc_key[i].installed;
		keyix[i] = sc->sc_key[i].keyix;
		sc->sc_key[i].installed = false;
		sc->sc_key[i].del_pending = false;
	}
	MTHM_UNLOCK(sc);
	if (was == MTHM_JOIN_NONE)
		return;
	mthm_coex_wifi_leave(&sc->sc_coex);
	up = mthm_chip_state(sc) == MTHM_CHIP_UP && sc->sc_vif.active;
	sc->sc_stats.join_leave++;
	mthm_bus_log(sc, "leave: %s, bss %6D\n", why, bss->conf.bssid, ":");
	if (up && mthm_tx_drain(sc, MTHM_TX_DRAIN_MS) != 0) {
		mthm_bus_log(sc, "leave: %u frames not released, chip "
		    "stopped\n", sc->sc_tx.inuse);
		if (sc->sc_dispatching)
			sc->sc_fail_deferred = true;
		else
			(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
		up = false;
	}
	for (u_int i = 0; up && i < MTHM_NKEYS; i++) {
		if (installed[i])
			(void)mthm_sta_key(sc, i != MTHM_KEY_PAIRWISE,
			    keyix[i], NULL, 0);
	}
	if (up && was != MTHM_JOIN_PEER) {
		(void)mthm_sta_self(sc);
		(void)mthm_bss_tlv(sc, MTHM_UNI_BSS_INFO_PM_DISABLE);
		(void)mthm_mac_rxfilter_beacon(sc, false);
	}
	(void)mthm_roc_release(sc, why);
	up = up && mthm_chip_state(sc) == MTHM_CHIP_UP;
	if (!up)
		return;
	(void)mthm_sta_remove(sc);
	mthm_mac_wtbl_clear(sc, bss->wcid);
	bss->cipher = MTHM_CIPHER_NONE;
	(void)mthm_bss_update(sc, false);
}

int
mthm_key_set(struct mthm_softc *sc, const struct mthm_key_req *kr)
{
	struct mthm_bss *bss = &sc->sc_bss;
	struct mthm_key *key;
	u_int slot;
	int error;

	MTHM_SX_ASSERT(sc);
	if (kr->len != MTHM_CCMP_KEY_LEN ||
	    kr->keyix >= MTHM_NKEYS - MTHM_KEY_GROUP)
		return (EINVAL);
	slot = kr->group ? MTHM_KEY_GROUP + kr->keyix : MTHM_KEY_PAIRWISE;
	key = &sc->sc_key[slot];
	MTHM_LOCK(sc);
	key->held = true;
	MTHM_UNLOCK(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP ||
	    bss->state == MTHM_JOIN_NONE)
		return (ENXIO);
	if (bss->cipher == MTHM_CIPHER_NONE) {
		bss->cipher = MTHM_CIPHER_AES_CCMP;
		error = mthm_bss_update(sc, bss->state == MTHM_JOIN_RUN);
		if (error != 0) {
			bss->cipher = MTHM_CIPHER_NONE;
			return (error);
		}
	}
	MTHM_LOCK(sc);
	key->installed = false;
	memset(key->pn, 0, sizeof(key->pn));
	MTHM_UNLOCK(sc);
	error = mthm_sta_key(sc, kr->group, kr->keyix, kr->key, kr->len);
	if (error != 0)
		return (error);
	MTHM_LOCK(sc);
	key->installed = true;
	key->del_pending = false;
	key->keyix = kr->keyix;
	key->gen++;
	MTHM_UNLOCK(sc);
	sc->sc_stats.key_set++;
	return (0);
}

void
mthm_key_delete(struct mthm_softc *sc, bool group, u_int keyix)
{
	struct mthm_key *key;

	if (keyix >= MTHM_NKEYS - MTHM_KEY_GROUP)
		return;
	MTHM_LOCK(sc);
	key = &sc->sc_key[group ? MTHM_KEY_GROUP + keyix : MTHM_KEY_PAIRWISE];
	key->held = false;
	if (key->installed && key->keyix == keyix) {
		key->del_pending = true;
		key->del_gen = key->gen;
		sc->sc_evpend |= MTHM_EV_KEY_DEL;
		mthm_bus_event_kick(sc);
	}
	MTHM_UNLOCK(sc);
}

static void
mthm_key_delete_event(struct mthm_softc *sc)
{
	enum mthm_join_state was;
	struct mthm_key *key;
	uint8_t keyix;
	bool closed, del;

	for (u_int i = 0; i < MTHM_NKEYS; i++) {
		key = &sc->sc_key[i];
		MTHM_LOCK(sc);
		del = key->installed && key->del_pending &&
		    key->del_gen == key->gen;
		key->del_pending = false;
		if (del)
			key->installed = false;
		keyix = key->keyix;
		MTHM_UNLOCK(sc);
		if (!del)
			continue;
		sc->sc_stats.key_del++;
		if (sc->sc_bss.state == MTHM_JOIN_NONE)
			continue;
		if (i != MTHM_KEY_PAIRWISE) {
			(void)mthm_sta_key(sc, true, keyix, NULL, 0);
			continue;
		}
		MTHM_LOCK(sc);
		was = sc->sc_bss.state;
		closed = sc->sc_bss.tx_closed;
		mthm_tx_close(sc);
		MTHM_UNLOCK(sc);
		if (mthm_tx_drain(sc, MTHM_TX_DRAIN_MS) != 0) {
			mthm_bus_log(sc, "key: %u frames not released before "
			    "the pairwise key went, chip stopped\n",
			    sc->sc_tx.inuse);
			(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
			return;
		}
		(void)mthm_sta_key(sc, false, keyix, NULL, 0);
		if (mthm_chip_state(sc) != MTHM_CHIP_UP)
			return;
		MTHM_LOCK(sc);
		sc->sc_bss.state = was;
		sc->sc_bss.tx_closed = closed;
		sc->sc_bss.gen++;
		MTHM_UNLOCK(sc);
	}
}

bool
mthm_key_rx(struct mthm_softc *sc, struct mthm_rx_info *ri)
{
	const uint8_t *wh = ri->frame;
	struct mthm_key *key = sc->sc_key;
	struct mthm_rx_amsdu *am = &sc->sc_rx_amsdu;
	uint64_t pn;
	u_int off, slot, tid = MTHM_PN_SPACES - 1;
	bool data, decrypted, held = false, mcast = (wh[4] & 1) != 0;

	MTHM_ASSERT_LOCKED(sc);
	decrypted = (ri->flags & MTHM_RXF_DECRYPTED) != 0;
	data = ri->len >= MTHM_QOS_HDR_LEN - 2 &&
	    (wh[0] & MTHM_FC0_TYPE_MASK) == MTHM_FC0_TYPE_DATA;
	if (!decrypted && (!data || (wh[1] & MTHM_FC1_PROTECTED) == 0))
		return (true);
	if (!sc->sc_hwcrypto) {
		if (decrypted)
			sc->sc_stats.rx_dec_nokey++;
		else
			sc->sc_stats.rx_sw_protected++;
		ri->flags &= ~MTHM_RXF_DECRYPTED;
		return (true);
	}
	for (u_int i = MTHM_KEY_GROUP; mcast && i < MTHM_NKEYS; i++)
		held = held || key[i].held;
	if (!mcast)
		held = key[MTHM_KEY_PAIRWISE].held;
	key += mcast ? MTHM_KEY_GROUP + ri->key_id : MTHM_KEY_PAIRWISE;
	if (!decrypted || !key->installed ||
	    ri->sec_mode != MTHM_CIPHER_AES_CCMP) {
		if (decrypted)
			sc->sc_stats.rx_dec_nokey++;
		if (held)
			sc->sc_stats.rx_undecrypted++;
		ri->flags &= ~MTHM_RXF_DECRYPTED;
		return (!held);
	}
	sc->sc_stats.rx_decrypted++;
	if ((wh[0] & MTHM_FC0_QOS_MASK) == MTHM_FC0_QOS_DATA) {
		off = (wh[1] & MTHM_FC1_DIR_DSTODS) == MTHM_FC1_DIR_DSTODS ?
		    MTHM_QOS_HDR_LEN + 6 : MTHM_QOS_HDR_LEN;
		if (ri->len >= off)
			tid = wh[off - 2] & 0xf;
	}
	slot = key - sc->sc_key;
	if ((ri->flags & (MTHM_RXF_AMSDU | MTHM_RXF_AMSDU_FIRST)) ==
	    MTHM_RXF_AMSDU) {
		pn = (ri->flags & MTHM_RXF_PN) == 0 ? am->pn :
		    le32dec(ri->pn) | (uint64_t)le16dec(ri->pn + 4) << 32;
		if (!am->open || am->slot != slot || am->tid != tid ||
		    am->gen != key->gen || am->pn != pn) {
			am->open = false;
			sc->sc_stats.rx_replay++;
			return (false);
		}
		am->open = (ri->flags & MTHM_RXF_AMSDU_LAST) == 0;
		ri->flags |= MTHM_RXF_PN_OK;
		return (true);
	}
	am->open = false;
	if ((ri->flags & MTHM_RXF_PN) == 0) {
		sc->sc_stats.rx_nopn++;
		return (false);
	}
	pn = le32dec(ri->pn) | (uint64_t)le16dec(ri->pn + 4) << 32;
	if (pn <= key->pn[tid]) {
		sc->sc_stats.rx_replay++;
		return (false);
	}
	key->pn[tid] = pn;
	if ((ri->flags & MTHM_RXF_AMSDU) != 0) {
		am->open = true;
		am->slot = slot;
		am->tid = tid;
		am->gen = key->gen;
		am->pn = pn;
	}
	ri->flags |= MTHM_RXF_PN_OK;
	return (true);
}

void
mthm_mac_reset(struct mthm_softc *sc, bool failed)
{
	struct mthm_scan *scan = &sc->sc_scan;
	bool joined;

	MTHM_SX_ASSERT(sc);
	MTHM_LOCK(sc);
	sc->sc_evpend = 0;
	sc->sc_vif.active = false;
	if (scan->state != MTHM_SCAN_IDLE) {
		mthm_scan_finish(sc, MTHM_SCAN_STOP);
		if (failed)
			sc->sc_evpend = MTHM_EV_SCAN_ABORT;
	}
	scan->cancel_wait = false;
	scan->basic_logged = scan->reply_logged = false;
	wakeup(&scan->cancel_wait);
	joined = sc->sc_bss.state != MTHM_JOIN_NONE;
	if (joined)
		sc->sc_bss.gen++;
	sc->sc_bss.state = MTHM_JOIN_NONE;
	sc->sc_bss.tx_closed = false;
	sc->sc_bss.cipher = MTHM_CIPHER_NONE;
	if (failed && joined) {
		sc->sc_evpend |= MTHM_EV_LINK_LOST;
		sc->sc_lost_gen = sc->sc_bss.gen;
	}
	sc->sc_roc.state = MTHM_ROC_IDLE;
	wakeup(&sc->sc_roc);
	for (u_int i = 0; i < MTHM_NKEYS; i++) {
		sc->sc_key[i].installed = false;
		sc->sc_key[i].del_pending = false;
	}
	memset(&sc->sc_rx_amsdu, 0, sizeof(sc->sc_rx_amsdu));
	if (sc->sc_rx_unit.open) {
		sc->sc_rx_unit.open = false;
		mthm_bus_rx_unit_drop(sc);
	}
	mthm_tx_reset(sc);
	MTHM_UNLOCK(sc);
	mthm_bus_scan_timer(sc, 0);
	mthm_bus_roc_timer(sc, 0);
	if (joined) {
		mthm_coex_wifi_leave(&sc->sc_coex);
		mthm_bus_log(sc, "leave: chip %s\n", failed ? "failed" :
		    "stopped");
	}
	mthm_bus_event_kick(sc);
}

static void
mthm_scan_done_event(struct mthm_softc *sc)
{
	struct mthm_scan *scan = &sc->sc_scan;
	bool arm = false;

	MTHM_LOCK(sc);
	if (scan->state == MTHM_SCAN_RUNNING && scan->done_seq == scan->seq) {
		scan->state = MTHM_SCAN_DONE_WAIT;
		scan->deadline = sbinuptime() +
		    mstosbt(MTHM_SCAN_DONE_DELAY_MS);
		arm = true;
	} else {
		sc->sc_stats.scan_stale++;
	}
	MTHM_UNLOCK(sc);
	if (arm)
		mthm_bus_scan_timer(sc, MTHM_SCAN_DONE_DELAY_MS);
}

void
mthm_event_task(struct mthm_softc *sc)
{
	uint32_t ev;
	bool raw;

	MTHM_SX_LOCK(sc);
	MTHM_LOCK(sc);
	ev = sc->sc_evpend;
	sc->sc_evpend = 0;
	MTHM_UNLOCK(sc);
	if (mthm_chip_state(sc) == MTHM_CHIP_UP) {
		if ((ev & MTHM_EV_SCAN_DONE) != 0)
			mthm_scan_done_event(sc);
		if ((ev & MTHM_EV_KEY_DEL) != 0)
			mthm_key_delete_event(sc);
		if ((ev & MTHM_EV_FW_ASSERT) != 0) {
			mthm_bus_log(sc, "firmware assert, chip stopped\n");
			mthm_diag_log(sc);
			(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
		}
	}
	if ((ev & MTHM_EV_TX_STUCK) != 0 &&
	    mthm_chip_state(sc) == MTHM_CHIP_UP) {
		mthm_bus_log(sc, "tx: %u tokens never released, chip "
		    "stopped\n", sc->sc_tx.late);
		mthm_diag_log(sc);
		(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
	}
	MTHM_LOCK(sc);
	ev |= sc->sc_evpend & MTHM_EV_AFTER_RESET;
	sc->sc_evpend &= ~MTHM_EV_AFTER_RESET;
	raw = sc->sc_scan.last_raw;
	if (sc->sc_bss.state != MTHM_JOIN_RUN)
		ev &= ~MTHM_EV_BEACON_LOSS;
	MTHM_UNLOCK(sc);
	MTHM_SX_UNLOCK(sc);
	if ((ev & MTHM_EV_SCAN_ABORT) != 0)
		mthm_bus_scan_done(sc, raw);
	if ((ev & MTHM_EV_BEACON_LOSS) != 0)
		mthm_bus_beacon_loss(sc);
	if ((ev & MTHM_EV_LINK_LOST) != 0)
		mthm_bus_link_lost(sc);
}

static void
mthm_mac_scan_done(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	struct mthm_scan *scan = &sc->sc_scan;
	const uint8_t *p = buf + MTHM_MCU_EVT_TLV_OFF;
	size_t rem = len - MTHM_MCU_EVT_TLV_OFF, tlen;
	bool done = false;

	for (; rem >= sizeof(struct mthm_tlv); p += tlen, rem -= tlen) {
		tlen = le16dec(p + 2);
		if (tlen < sizeof(struct mthm_tlv) || tlen > rem)
			break;
		switch (le16dec(p)) {
		case MTHM_UNI_SCAN_DONE_BASIC:
			done = true;
			if (scan->basic_logged)
				break;
			scan->basic_logged = true;
			if (tlen == sizeof(struct mthm_tlv)) {
				mthm_bus_log(sc, "scan %u: done event BASIC "
				    "empty\n", scan->seq);
				break;
			}
			mthm_bus_log(sc, "scan %u: done event BASIC body, %zu "
			    "bytes: %*D\n", scan->seq,
			    tlen - sizeof(struct mthm_tlv),
			    (int)MIN(tlen - sizeof(struct mthm_tlv),
			    MTHM_EVENT_LOG_BYTES), p + sizeof(struct mthm_tlv),
			    " ");
			break;
		case MTHM_UNI_SCAN_DONE_CHNLINFO:
			if (tlen >= sizeof(struct mthm_tlv) + 4) {
				scan->last_alpha2[0] = p[5];
				scan->last_alpha2[1] = p[6];
			}
			break;
		}
	}
	MTHM_DPRINTF(sc, MTHM_DBG_SCAN, "scan done event, %zu bytes%s, scan "
	    "state %u\n", len, done ? "" : ", no BASIC", scan->state);
	if (!done)
		return;
	sc->sc_stats.ev_scan_done++;
	if (scan->cancel_wait) {
		scan->cancel_wait = false;
		sc->sc_stats.scan_stale++;
		wakeup(&scan->cancel_wait);
		return;
	}
	scan->done_seq = scan->seq;
	sc->sc_evpend |= MTHM_EV_SCAN_DONE;
	mthm_bus_event_kick(sc);
}

static void
mthm_mac_roc_event(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	struct mthm_roc *roc = &sc->sc_roc;
	struct mthm_roc_grant_tlv *g = &roc->grant;
	const uint8_t *p = buf + MTHM_MCU_EVT_TLV_OFF;
	size_t rem = len - MTHM_MCU_EVT_TLV_OFF, tlen;
	u_int ms;

	for (; rem >= sizeof(struct mthm_tlv); p += tlen, rem -= tlen) {
		tlen = le16dec(p + 2);
		if (tlen < sizeof(struct mthm_tlv) || tlen > rem)
			break;
		MTHM_DPRINTF(sc, MTHM_DBG_ROC, "roc: event tag %u, %zu bytes: "
		    "%*D\n", le16dec(p), tlen,
		    (int)MIN(tlen, MTHM_EVENT_LOG_BYTES), p, " ");
		if (le16dec(p) != MTHM_UNI_EVENT_ROC_GRANT ||
		    tlen < sizeof(*g))
			continue;
		memcpy(g, p, sizeof(*g));
		roc->seen = true;
		if (roc->state != MTHM_ROC_WAIT ||
		    g->bss_idx != sc->sc_vif.bss_idx ||
		    g->reqtype != MTHM_ROC_REQ_JOIN || g->status != 0 ||
		    (g->tokenid != 0 && g->tokenid != roc->token)) {
			sc->sc_stats.roc_stale++;
			mthm_bus_log(sc, "roc: grant not taken: bss %u token "
			    "%u type %u status %u, state %u token %u\n",
			    g->bss_idx, g->tokenid, g->reqtype, g->status,
			    roc->state, roc->token);
			continue;
		}
		roc->grant_ms = sbttoms(sbinuptime() - roc->t0);
		ms = MIN(MAX(le32toh(g->max_interval), 1),
		    MTHM_ROC_INTERVAL_MAX_MS);
		roc->deadline = sbinuptime() + mstosbt(ms);
		roc->state = MTHM_ROC_GRANTED;
		if (g->dbdcband <= 1 || g->dbdcband == MTHM_BAND_IDX_AUTO)
			sc->sc_vif.band_idx = g->dbdcband;
		else
			mthm_bus_log(sc, "roc: dbdcband %u of the grant not "
			    "taken, band index stays %u\n", g->dbdcband,
			    sc->sc_vif.band_idx);
		sc->sc_stats.roc_grant++;
		mthm_bus_roc_timer(sc, ms);
		wakeup(roc);
	}
}

static void
mthm_mac_bcn_loss(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	const struct mthm_bcn_loss_event *ev;

	if (len < MTHM_MCU_EVT_BODY_OFF + sizeof(*ev))
		return;
	ev = (const struct mthm_bcn_loss_event *)(buf + MTHM_MCU_EVT_BODY_OFF);
	sc->sc_stats.ev_bcn_loss++;
	mthm_bus_log(sc, "beacon loss: bss %u reason %u%s\n", ev->bss_idx,
	    ev->reason, ev->bss_idx == sc->sc_vif.bss_idx &&
	    sc->sc_bss.state == MTHM_JOIN_RUN ? "" : ", not associated");
	if (ev->bss_idx != sc->sc_vif.bss_idx ||
	    sc->sc_bss.state != MTHM_JOIN_RUN)
		return;
	sc->sc_evpend |= MTHM_EV_BEACON_LOSS;
	mthm_bus_event_kick(sc);
}

static void
mthm_mac_tx_done(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	const uint8_t *p = buf + MTHM_MCU_EVT_TLV_OFF;
	size_t rem = len - MTHM_MCU_EVT_TLV_OFF, tlen;
	const size_t hdr = sizeof(struct mthm_tlv) + MTHM_TX_DONE_RAW_HDR;

	for (; rem >= sizeof(struct mthm_tlv); p += tlen, rem -= tlen) {
		tlen = le16dec(p + 2);
		if (tlen < sizeof(struct mthm_tlv) || tlen > rem)
			break;
		if (le16dec(p) == MTHM_UNI_EVENT_TX_DONE_RAW &&
		    tlen >= hdr + MTHM_TXS_MIN_SIZE)
			mthm_tx_status(sc, p + hdr, tlen - hdr);
	}
}

void
mthm_mac_event(struct mthm_softc *sc, u_int eid, const uint8_t *buf,
    size_t len)
{
	MTHM_ASSERT_LOCKED(sc);
	sc->sc_ev_last = eid;
	sc->sc_ev_count++;
	if (len < MTHM_MCU_EVT_TLV_OFF)
		return;
	switch (eid) {
	case MTHM_MCU_UNI_EVENT_SCAN_DONE:
		mthm_mac_scan_done(sc, buf, len);
		break;
	case MTHM_MCU_UNI_EVENT_ROC:
		mthm_mac_roc_event(sc, buf, len);
		break;
	case MTHM_MCU_UNI_EVENT_BSS_BEACON_LOSS:
		mthm_mac_bcn_loss(sc, buf, len);
		break;
	case MTHM_MCU_UNI_EVENT_TX_DONE:
		mthm_mac_tx_done(sc, buf, len);
		break;
	case MTHM_MCU_UNI_EVENT_FW_LOG:
		sc->sc_stats.ev_fwlog++;
		break;
	case MTHM_MCU_UNI_EVENT_COREDUMP:
		sc->sc_stats.ev_assert++;
		if (sc->sc_assert_logged)
			break;
		sc->sc_assert_logged = true;
		sc->sc_evpend |= MTHM_EV_FW_ASSERT;
		mthm_bus_event_kick(sc);
		break;
	default:
		sc->sc_stats.ev_other++;
		MTHM_DPRINTF(sc, MTHM_DBG_MCU, "event 0x%02x, %zu bytes, not "
		    "handled\n", eid, len);
		break;
	}
}

void
mthm_scan_last(struct mthm_softc *sc, struct sbuf *sb)
{
	struct mthm_scan *scan = &sc->sc_scan;

	MTHM_ASSERT_LOCKED(sc);
	sbuf_printf(sb, "%s scan %u: cause %s, %u ms", scan->last_raw ? "raw" :
	    "net80211", scan->seq, mthm_scan_cause_name[scan->last_cause],
	    scan->last_ms);
	if (scan->last_alpha2[0] != '\0')
		sbuf_printf(sb, ", firmware country %c%c",
		    scan->last_alpha2[0] >= ' ' && scan->last_alpha2[0] <= '~' ?
		    scan->last_alpha2[0] : '?',
		    scan->last_alpha2[1] >= ' ' && scan->last_alpha2[1] <= '~' ?
		    scan->last_alpha2[1] : '?');
	if (scan->state != MTHM_SCAN_IDLE)
		sbuf_cat(sb, ", another running");
}

static const char *const mthm_roc_state_name[] = {
	[MTHM_ROC_IDLE] = "idle",
	[MTHM_ROC_WAIT] = "waiting",
	[MTHM_ROC_GRANTED] = "granted",
	[MTHM_ROC_ABORT] = "abort owed",
};

static const char *const mthm_join_state_name[] = {
	[MTHM_JOIN_NONE] = "none",
	[MTHM_JOIN_PEER] = "peer",
	[MTHM_JOIN_UNDO] = "undo",
	[MTHM_JOIN_RUN] = "run",
};

void
mthm_mac_diag(struct mthm_softc *sc, struct sbuf *sb)
{
	struct mthm_bss *bss = &sc->sc_bss;
	struct mthm_roc *roc = &sc->sc_roc;
	struct mthm_roc_grant_tlv *g = &roc->grant;

	MTHM_ASSERT_LOCKED(sc);
	sbuf_printf(sb, "join %s bss %6D chan %u band %u, peer wcid %u self "
	    "%u, band_idx %u, cipher %u, %s crypto\n",
	    mthm_join_state_name[bss->state], bss->conf.bssid, ":",
	    bss->conf.chan, bss->conf.band, bss->wcid, sc->sc_vif.wcid,
	    sc->sc_vif.band_idx, bss->cipher, sc->sc_hwcrypto ? "hardware" :
	    "software");
	sbuf_printf(sb, "roc %s token %u", mthm_roc_state_name[roc->state],
	    roc->token);
	if (roc->seen)
		sbuf_printf(sb, ", last grant in %u ms: bss %u token %u "
		    "status %u chan %u sco %u band %u width %u type %u "
		    "dbdcband %u for %u ms", roc->grant_ms, g->bss_idx,
		    g->tokenid, g->status, g->primarychannel, g->rfsco,
		    g->rfband, g->channelwidth, g->reqtype, g->dbdcband,
		    le32toh(g->max_interval));
	sbuf_putc(sb, '\n');
}
