/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

CTASSERT(sizeof(struct mthm_mcu_txd) == 64);
CTASSERT(sizeof(struct mthm_mcu_uni_txd) == 48);
CTASSERT(sizeof(struct mthm_mcu_rxd) == MTHM_MCU_EVT_BODY_OFF);
CTASSERT(offsetof(struct mthm_mcu_rxd, ext_eid) == MTHM_MCU_EVT_STATUS_OFF);
CTASSERT(MTHM_MCU_BUF_SIZE <= MTHM_DMA_CTL_SD_LEN_MAX);
CTASSERT(MTHM_FW_SCATTER_MAX <= MTHM_FWDL_BUF_SIZE);

static uint8_t
mthm_mcu_next_seq(struct mthm_softc *sc)
{
	struct mthm_mcu *mcu = &sc->sc_mcu;

	MTHM_SX_ASSERT(sc);
	mcu->seq = (mcu->seq + 1) & 0xf;
	if (mcu->seq == 0)
		mcu->seq = 1;
	return (mcu->seq);
}

static size_t
mthm_mcu_fill(struct mthm_softc *sc, uint32_t cmd, uint8_t seq,
    const void *req, size_t len)
{
	struct mthm_mcu *mcu = &sc->sc_mcu;
	struct mthm_mcu_uni_txd *uni = (struct mthm_mcu_uni_txd *)mcu->req;
	struct mthm_mcu_txd *txd = (struct mthm_mcu_txd *)mcu->req;
	uint8_t cid = cmd & MTHM_MCU_CMD_FIELD_ID;
	size_t hdr, total;

	hdr = (cmd & MTHM_MCU_CMD_FIELD_UNI) != 0 ? sizeof(*uni) :
	    sizeof(*txd);
	total = hdr + len;
	memset(mcu->req, 0, hdr);
	txd->txd[0] = htole32(MTHM_TXD0_Q_IDX_MCU_RX_Q0 |
	    MTHM_TXD0_PKT_FMT_CMD | (total & MTHM_TXD0_TX_BYTES));
	txd->txd[1] = htole32(MTHM_TXD1_HDR_FORMAT_CMD);
	if ((cmd & MTHM_MCU_CMD_FIELD_UNI) != 0) {
		uni->len = htole16(total - MTHM_TXD_SIZE);
		uni->cid = htole16(cid);
		uni->pkt_type = MTHM_MCU_PKT_ID;
		uni->seq = seq;
		uni->s2d_index = MTHM_MCU_S2D_H2N;
		uni->option = MTHM_MCU_UNI_OPT_ACK | MTHM_MCU_UNI_OPT_UNI;
		if ((cmd & MTHM_MCU_CMD_FIELD_QUERY) == 0)
			uni->option |= MTHM_MCU_UNI_OPT_SET;
		if (cmd == MTHM_UNI_CMD(MTHM_MCU_UNI_CMD_CHIP_CONFIG))
			uni->option &= ~MTHM_MCU_UNI_OPT_ACK;
	} else {
		txd->len = htole16(total - MTHM_TXD_SIZE);
		txd->pq_id = htole16(MTHM_MCU_PQ_ID);
		txd->cid = cid;
		txd->pkt_type = MTHM_MCU_PKT_ID;
		txd->set_query = MTHM_MCU_Q_NA;
		txd->seq = seq;
		txd->s2d_index = MTHM_MCU_S2D_H2N;
	}
	memcpy(mcu->req + hdr, req, len);
	return (total);
}

int
mthm_mcu_send(struct mthm_softc *sc, uint32_t cmd, const void *req, size_t len,
    bool wait)
{
	struct mthm_mcu *mcu = &sc->sc_mcu;
	int deadline, error, left;
	size_t total;
	u_int slot;
	uint8_t seq;
	bool scrub;

	MTHM_SX_ASSERT(sc);
	scrub = mcu->scrub;
	mcu->scrub = false;
	if (len > sizeof(mcu->req) - sizeof(struct mthm_mcu_txd))
		return (E2BIG);
	seq = mthm_mcu_next_seq(sc);
	total = mthm_mcu_fill(sc, cmd, seq, req, len);
	MTHM_DPRINTF(sc, MTHM_DBG_MCU, "mcu tx seq %u cmd %#x len %zu%s\n",
	    seq, cmd, total, wait ? "" : " nowait");

	MTHM_LOCK(sc);
	if (mcu->dead) {
		sc->sc_stats.mcu_dead++;
		if (scrub)
			explicit_bzero(mcu->req, total);
		MTHM_UNLOCK(sc);
		return (ENXIO);
	}
	mcu->done = false;
	mcu->resp_len = 0;
	mcu->wait_seq = wait ? seq : 0;
	mcu->wait_cmd = cmd;
	mthm_tx_complete(sc, MTHM_TXQ_MCU);
	slot = sc->sc_ring[MTHM_TXQ_MCU].head;
	error = mthm_tx_enqueue(sc, MTHM_TXQ_MCU, mcu->req, total);
	if (scrub) {
		explicit_bzero(mcu->req, total);
		if (error == 0)
			mthm_tx_scrub_mark(sc, MTHM_TXQ_MCU, slot);
	}
	if (error == ENOBUFS)
		sc->sc_stats.tx_full++;
	if (error == 0) {
		sc->sc_stats.mcu_cmd++;
		deadline = ticks + howmany(MTHM_MCU_TIMEOUT_MS * hz, 1000);
		while (wait && !mcu->done) {
			left = deadline - ticks;
			if (left <= 0) {
				sc->sc_stats.mcu_timeout++;
				mcu->dead = true;
				error = ETIMEDOUT;
				break;
			}
			(void)mtx_sleep(mcu, &sc->sc_mtx, 0, "mthmcu", left);
		}
	}
	mcu->wait_seq = 0;
	if (scrub && error == 0)
		mthm_tx_complete(sc, MTHM_TXQ_MCU);
	MTHM_UNLOCK(sc);

	if (error == ETIMEDOUT) {
		mthm_bus_log(sc, "mcu: cmd %#x seq %u timeout\n", cmd, seq);
		mthm_diag_log(sc);
		if (sc->sc_dispatching)
			sc->sc_fail_deferred = true;
		else if (mthm_chip_state(sc) == MTHM_CHIP_UP)
			(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
	} else if (error != 0) {
		mthm_bus_log(sc, "mcu: cmd %#x seq %u not sent: %d\n", cmd,
		    seq, error);
	}
	return (error);
}

const uint8_t *
mthm_mcu_reply(struct mthm_softc *sc, size_t *lenp)
{
	struct mthm_mcu *mcu = &sc->sc_mcu;

	MTHM_SX_ASSERT(sc);
	if (mcu->resp_len < MTHM_MCU_EVT_BODY_OFF) {
		*lenp = 0;
		return (NULL);
	}
	*lenp = mcu->resp_len - MTHM_MCU_EVT_BODY_OFF;
	return (mcu->resp + MTHM_MCU_EVT_BODY_OFF);
}

u_int
mthm_mcu_status(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	if (sc->sc_mcu.resp_len <= MTHM_MCU_EVT_STATUS_OFF)
		return (0xff);
	return (sc->sc_mcu.resp[MTHM_MCU_EVT_STATUS_OFF]);
}

int
mthm_mcu_scatter(struct mthm_softc *sc, const uint8_t *data, size_t len)
{
	int deadline = ticks + howmany(MTHM_FWDL_SECTION_MS * hz, 1000);
	size_t n;
	int error = 0;

	MTHM_SX_ASSERT(sc);
	for (; len > 0 && error == 0; data += n, len -= n) {
		n = MIN(len, MTHM_FW_SCATTER_MAX);
		(void)mthm_mcu_next_seq(sc);
		MTHM_LOCK(sc);
		while ((error = mthm_tx_enqueue(sc, MTHM_TXQ_FWDL, data,
		    n)) == ENOBUFS) {
			sc->sc_stats.fwdl_wait++;
			error = mthm_tx_wait(sc, MTHM_TXQ_FWDL, deadline);
			if (error != 0)
				break;
		}
		if (error == 0)
			sc->sc_stats.fwdl_chunks++;
		MTHM_UNLOCK(sc);
	}
	if (error != 0) {
		mthm_bus_log(sc, "firmware scatter failed: %d\n", error);
		if (error == ETIMEDOUT)
			mthm_diag_log(sc);
	}
	return (error);
}

static bool
mthm_mcu_reply_has_cid(uint32_t cmd)
{
	switch (cmd) {
	case MTHM_UNI_CMD(MTHM_MCU_UNI_CMD_DEV_INFO_UPDATE):
	case MTHM_UNI_CMD(MTHM_MCU_UNI_CMD_BSS_INFO_UPDATE):
	case MTHM_UNI_CMD(MTHM_MCU_UNI_CMD_STA_REC_UPDATE):
		return (true);
	default:
		return (false);
	}
}

void
mthm_mcu_rx(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	struct mthm_mcu *mcu = &sc->sc_mcu;
	const struct mthm_mcu_rxd *rxd = (const struct mthm_mcu_rxd *)buf;

	MTHM_ASSERT_LOCKED(sc);
	if (len < sizeof(*rxd)) {
		sc->sc_stats.rx_drop++;
		MTHM_DPRINTF(sc, MTHM_DBG_MCU, "mcu: %zu byte event dropped\n",
		    len);
		return;
	}
	sc->sc_stats.mcu_event++;
	MTHM_DPRINTF(sc, MTHM_DBG_MCU, "mcu rx seq %u eid 0x%02x len %zu "
	    "status %u option 0x%02x\n", rxd->seq, rxd->eid, len,
	    buf[MTHM_MCU_EVT_STATUS_OFF], rxd->option);
	if (mcu->dead) {
		sc->sc_stats.mcu_stale++;
		return;
	}
	if ((rxd->option & MTHM_MCU_OPT_UNSOLICITED) != 0) {
		sc->sc_stats.mcu_unsol++;
		mthm_mac_event(sc, rxd->eid, buf, len);
		return;
	}
	if (mcu->wait_seq != 0 && !mcu->done && rxd->seq == mcu->wait_seq &&
	    mthm_mcu_reply_has_cid(mcu->wait_cmd) &&
	    len >= MTHM_MCU_EVT_BODY_OFF + sizeof(struct mthm_uni_event) &&
	    buf[MTHM_MCU_EVT_BODY_OFF] !=
	    (mcu->wait_cmd & MTHM_MCU_CMD_FIELD_ID)) {
		sc->sc_stats.mcu_stale++;
		MTHM_DPRINTF(sc, MTHM_DBG_MCU, "mcu: seq %u answers cmd "
		    "0x%02x, not %#x\n", rxd->seq,
		    buf[MTHM_MCU_EVT_BODY_OFF], mcu->wait_cmd);
		return;
	}
	if (mcu->wait_seq == 0 || mcu->done || rxd->seq != mcu->wait_seq) {
		sc->sc_stats.mcu_stale++;
		MTHM_DPRINTF(sc, MTHM_DBG_MCU, "mcu: stale event seq %u eid "
		    "0x%02x len %zu, waiting for %u\n", rxd->seq, rxd->eid,
		    len, mcu->wait_seq);
		return;
	}
	if ((mcu->wait_cmd & MTHM_MCU_CMD_FIELD_UNI) != 0 &&
	    rxd->eid != (mcu->wait_cmd & MTHM_MCU_CMD_FIELD_ID) &&
	    !mcu->eid_noted) {
		mcu->eid_noted = true;
		mthm_bus_log(sc, "mcu: reply to cmd %#x carries eid 0x%02x\n",
		    mcu->wait_cmd, rxd->eid);
	}
	mcu->resp_len = MIN(len, sizeof(mcu->resp));
	memcpy(mcu->resp, buf, mcu->resp_len);
	mcu->done = true;
	wakeup(mcu);
}

int
mthm_mcu_power_on(struct mthm_softc *sc)
{
	static const uint8_t power[4] = { 1, 0, 0, 0 };
	int error;

	MTHM_SX_ASSERT(sc);
	if ((error = mthm_fw_own(sc)) != 0 || (error = mthm_drv_own(sc)) != 0)
		return (error);
	mthm_set(sc, MTHM_PCIE_MAC_PM, MTHM_PCIE_MAC_PM_L0S_DIS);
	error = mthm_mcu_send(sc, MTHM_CMD(MTHM_MCU_CMD_NIC_POWER_CTRL),
	    power, sizeof(power), false);
	if (error != 0)
		return (error);
	if (!mthm_poll(sc, MTHM_CONN_ON_MISC, MTHM_MISC_FW_STATE,
	    MTHM_MISC_FW_PWR_ON, 1000, 10))
		mthm_bus_log(sc, "MCU not in ROM state\n");
	mthm_bus_log(sc, "mcu power on, LPCTL %#x CONN_ON_MISC %#x\n",
	    mthm_rr(sc, MTHM_CONN_ON_LPCTL), mthm_rr(sc, MTHM_CONN_ON_MISC));
	return (0);
}

int
mthm_mcu_patch_sem(struct mthm_softc *sc, uint32_t op, u_int *status)
{
	uint32_t req = htole32(op);
	int error;

	error = mthm_mcu_send(sc,
	    MTHM_CMD(MTHM_MCU_CMD_PATCH_SEM_CONTROL), &req, sizeof(req),
	    true);
	if (error != 0)
		return (error);
	*status = mthm_mcu_status(sc);
	return (0);
}

static void
mthm_mcu_nic_cap_tlv(struct mthm_caps *c, u_int tag, const uint8_t *data,
    size_t len)
{
	switch (tag) {
	case MTHM_NIC_CAP_HW_VER:
		c->hw_ver_len = MIN(len, sizeof(c->hw_ver));
		memcpy(c->hw_ver, data, c->hw_ver_len);
		break;
	case MTHM_NIC_CAP_SW_VER:
		c->sw_ver_len = MIN(len, sizeof(c->sw_ver));
		memcpy(c->sw_ver, data, c->sw_ver_len);
		break;
	case MTHM_NIC_CAP_MAC_ADDR:
		if (len >= sizeof(c->macaddr)) {
			memcpy(c->macaddr, data, sizeof(c->macaddr));
			c->valid = true;
		}
		break;
	case MTHM_NIC_CAP_PHY:
		memcpy(&c->phy, data, MIN(len, sizeof(c->phy)));
		break;
	case MTHM_NIC_CAP_6G:
		c->has_6g = len >= 1 && data[0] != 0;
		break;
	case MTHM_NIC_CAP_CHIP_CAP:
		if (len >= sizeof(c->chip_cap))
			c->chip_cap = le64dec(data);
		break;
	}
}

static int
mthm_mcu_nic_cap(struct mthm_softc *sc)
{
	struct {
		uint8_t		rsv[4];
		struct mthm_tlv	tlv;
	} __packed req = {
		.tlv.tag = htole16(MTHM_UNI_CHIP_CONFIG_NIC_CAPA),
		.tlv.len = htole16(sizeof(req.tlv)),
	};
	struct mthm_caps caps, *c = &caps;
	const uint8_t *p;
	size_t rem, tlen = 0;
	u_int n;
	int error;

	memset(c, 0, sizeof(*c));
	MTHM_LOCK(sc);
	sc->sc_caps = caps;
	MTHM_UNLOCK(sc);
	error = mthm_mcu_send(sc,
	    MTHM_UNI_CMD(MTHM_MCU_UNI_CMD_CHIP_CONFIG), &req, sizeof(req),
	    true);
	if (error != 0)
		return (error);
	p = mthm_mcu_reply(sc, &rem);
	if (rem < 4) {
		mthm_bus_log(sc, "NIC capability reply too short: %zu\n", rem);
		return (EBADMSG);
	}
	n = le16dec(p);
	for (p += 4, rem -= 4; n > 0 && rem >= sizeof(struct mthm_tlv);
	    n--, p += tlen, rem -= tlen) {
		tlen = le16dec(p + 2);
		if (tlen < sizeof(struct mthm_tlv) || tlen > rem)
			break;
		MTHM_DPRINTF(sc, MTHM_DBG_MCU, "nic cap tag 0x%02x len %zu\n",
		    le16dec(p), tlen);
		mthm_mcu_nic_cap_tlv(c, le16dec(p),
		    p + sizeof(struct mthm_tlv),
		    tlen - sizeof(struct mthm_tlv));
	}
	if (n != 0)
		mthm_bus_log(sc, "NIC capability reply truncated, %u "
		    "elements short\n", n);
	if (!c->valid) {
		mthm_bus_log(sc, "no MAC address in the NIC capability\n");
		return (EBADMSG);
	}
	MTHM_LOCK(sc);
	sc->sc_caps = caps;
	MTHM_UNLOCK(sc);
	mthm_bus_log(sc, "address %6D, %u streams,%s%s%s%s%s%s%s\n",
	    c->macaddr, ":", c->phy.nss,
	    (c->phy.hw_path & MTHM_PHY_PATH_2G) != 0 ? " 2.4GHz" : "",
	    (c->phy.hw_path & MTHM_PHY_PATH_5G) != 0 ? " 5GHz" : "",
	    c->has_6g ? " 6GHz" : "", c->phy.ht != 0 ? " HT" : "",
	    c->phy.vht != 0 ? " VHT" : "", c->phy.he != 0 ? " HE" : "",
	    c->phy.eht != 0 ? " EHT" : "");
	return (0);
}

static int
mthm_mcu_efuse_mode(struct mthm_softc *sc)
{
	struct {
		uint8_t		rsv[4];
		struct mthm_tlv	tlv;
		uint8_t		buffer_mode;
		uint8_t		format;
		uint16_t	buf_len;
	} __packed req = {
		.tlv.tag = htole16(MTHM_UNI_EFUSE_BUFFER_MODE),
		.tlv.len = htole16(sizeof(req) - sizeof(req.rsv)),
		.buffer_mode = MTHM_EE_MODE_EFUSE,
		.format = MTHM_EE_FORMAT_WHOLE,
	};
	sbintime_t t0 = sbinuptime();
	size_t len;
	int error;

	error = mthm_mcu_send(sc,
	    MTHM_UNI_CMD(MTHM_MCU_UNI_CMD_EFUSE_CTRL), &req, sizeof(req),
	    true);
	if (error != 0)
		return (error);
	(void)mthm_mcu_reply(sc, &len);
	mthm_bus_log(sc, "efuse buffer mode set in %u ms, %zu byte reply\n",
	    (u_int)sbttoms(sbinuptime() - t0), len);
	return (0);
}

static int
mthm_mcu_chip_cfg(struct mthm_softc *sc, const char *str)
{
	struct {
		uint8_t		rsv[4];
		struct mthm_tlv	tlv;
		uint16_t	id;
		uint8_t		type;
		uint8_t		resp_type;
		uint16_t	data_size;
		uint16_t	resv;
		char		data[MTHM_CHIP_CFG_DATA_SIZE];
	} __packed req = {
		.tlv.tag = htole16(MTHM_UNI_CHIP_CONFIG_CHIP_CFG),
		.tlv.len = htole16(sizeof(req) - sizeof(req.rsv)),
		.data_size = htole16(strlen(str) + 1),
	};
	int error;

	strlcpy(req.data, str, sizeof(req.data));
	error = mthm_mcu_send(sc,
	    MTHM_UNI_CMD(MTHM_MCU_UNI_CMD_CHIP_CONFIG), &req, sizeof(req),
	    false);
	if (error == 0)
		mthm_bus_log(sc, "chip config \"%s\" sent\n", str);
	return (error);
}

int
mthm_mcu_postboot(struct mthm_softc *sc)
{
	int error;

	MTHM_SX_ASSERT(sc);
	if ((error = mthm_mcu_nic_cap(sc)) != 0 ||
	    (error = mthm_mcu_efuse_mode(sc)) != 0)
		return (error);
	return (mthm_mcu_chip_cfg(sc, "KeepFullPwr 1"));
}
