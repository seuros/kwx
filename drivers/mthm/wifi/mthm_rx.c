/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

#define	MTHM_LOG_BYTES		40

const char *const mthm_rxe_name[MTHM_RXE_COUNT] = {
	[MTHM_RXE_NONE] = "none",
	[MTHM_RXE_SHORT] = "short",
	[MTHM_RXE_LENGTH] = "length",
	[MTHM_RXE_AMSDU_ERR] = "amsdu_err",
	[MTHM_RXE_MAXLEN] = "maxlen",
	[MTHM_RXE_HDRTRANS] = "hdrtrans",
	[MTHM_RXE_GROUP] = "group",
	[MTHM_RXE_RUNT] = "runt",
	[MTHM_RXE_AMSDU] = "amsdu",
	[MTHM_RXE_CHAN] = "chan",
	[MTHM_RXE_FCS] = "fcs",
	[MTHM_RXE_ICV] = "icv",
	[MTHM_RXE_MIC] = "tkip_mic",
};

static bool
mthm_rx_first(struct mthm_softc *sc, u_int type)
{
	if ((sc->sc_rx_logged & 1u << type) != 0)
		return (false);
	sc->sc_rx_logged |= 1u << type;
	return (true);
}

static void
mthm_rx_note(struct mthm_softc *sc, u_int type, const char *what,
    const uint8_t *buf, size_t len)
{
	if (!mthm_rx_first(sc, type))
		return;
	mthm_bus_log(sc, "rx: first %s, type %u, %zu bytes: %*D\n", what, type,
	    len, (int)MIN(len, MTHM_LOG_BYTES), buf, " ");
}

void
mthm_rx_unit_drop(struct mthm_softc *sc)
{
	struct mthm_rx_unit *u = &sc->sc_rx_unit;

	MTHM_ASSERT_LOCKED(sc);
	if (!u->open)
		return;
	u->open = false;
	sc->sc_stats.rx_amsdu_lost++;
	mthm_bus_rx_unit_drop(sc);
}

static bool
mthm_rx_unit(struct mthm_softc *sc, const struct mthm_rx_info *ri)
{
	struct mthm_rx_unit *u = &sc->sc_rx_unit;
	const uint8_t *wh = ri->frame;

	if ((ri->flags & MTHM_RXF_AMSDU) == 0) {
		mthm_rx_unit_drop(sc);
		return (true);
	}
	if ((ri->flags & MTHM_RXF_AMSDU_FIRST) != 0) {
		mthm_rx_unit_drop(sc);
		u->open = true;
		memcpy(u->ta, wh + 10, sizeof(u->ta));
		u->seq = le16dec(wh + 22);
		return (true);
	}
	if (u->open && memcmp(u->ta, wh + 10, sizeof(u->ta)) == 0 &&
	    u->seq == le16dec(wh + 22))
		return (true);
	mthm_rx_unit_drop(sc);
	return (false);
}

static void
mthm_rx_frame(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	struct mthm_stats *st = &sc->sc_stats;
	struct mthm_rx_info ri;
	enum mthm_rxd_err e;
	uint32_t claimed;
	bool ok;

	e = mthm_rxd_parse(buf, len, sc->sc_caps.phy.nss, &ri);
	if ((ri.flags & MTHM_RXF_LEN_DIFF) != 0)
		st->rx_len_diff++;
	if (e != MTHM_RXE_NONE)
		mthm_rx_unit_drop(sc);
	else if (!mthm_rx_unit(sc, &ri))
		e = MTHM_RXE_AMSDU;
	if (e != MTHM_RXE_NONE) {
		if (e == MTHM_RXE_AMSDU && st->rx_err[e] == 0)
			mthm_bus_log(sc, "rx: A-MSDU subframe refused: %*D\n",
			    (int)MIN(len, MTHM_RXD_SIZE), buf, " ");
		st->rx_err[e]++;
		MTHM_DPRINTF(sc, MTHM_DBG_RX, "rx: dropped, %s: %zu bytes: "
		    "%*D\n", mthm_rxe_name[e], len,
		    (int)MIN(len, MTHM_RXD_SIZE), buf, " ");
		return;
	}
	st->rx_frames++;
	MTHM_DPRINTF(sc, MTHM_DBG_RX, "rx: fc %02x%02x len %zu chan %u band %u "
	    "wcid %u rssi %d flags %#x sec %u rxd0 %08x ring len %zu\n",
	    ri.frame[0], ri.frame[1], ri.len, ri.chan, ri.band, ri.wcid,
	    ri.rssi, ri.flags, ri.sec_mode, le32dec(buf), len);
	claimed = ri.flags & MTHM_RXF_DECRYPTED;
	ok = mthm_key_rx(sc, &ri);
	if (sc->sc_rx_dbg_data != 0 && (sc->sc_debug & MTHM_DBG_RX) != 0 &&
	    (ri.frame[0] & MTHM_FC0_TYPE_MASK) == MTHM_FC0_TYPE_DATA) {
		sc->sc_rx_dbg_data--;
		mthm_bus_log(sc, "rx: data: sec %u key %u, rxd %s, %s%s%s, "
		    "%zu bytes: %*D\n", ri.sec_mode, ri.key_id,
		    claimed != 0 ? "decrypted" : "not decrypted",
		    (ri.flags & MTHM_RXF_DECRYPTED) != 0 ? "passed decrypted" :
		    "passed as it is", (ri.flags & MTHM_RXF_PN) != 0 ?
		    ", pn" : "", ok ? "" : ", dropped", ri.len,
		    (int)MIN(ri.len, MTHM_RX_DBG_BYTES), ri.frame, " ");
	}
	if (!ok) {
		MTHM_DPRINTF(sc, MTHM_DBG_RX, "rx: dropped, %s, pn %6D\n",
		    (ri.flags & MTHM_RXF_DECRYPTED) != 0 ? "replay or no pn" :
		    "not decrypted", ri.pn, " ");
		mthm_rx_unit_drop(sc);
		return;
	}
	if ((ri.flags & MTHM_RXF_AMSDU) != 0) {
		if ((ri.frame[1] & MTHM_RX_FC1_PROTECTED) != 0 &&
		    (ri.flags & MTHM_RXF_DECRYPTED) == 0) {
			st->rx_err[MTHM_RXE_AMSDU]++;
			mthm_rx_unit_drop(sc);
			return;
		}
		st->rx_amsdu++;
		if ((ri.flags & MTHM_RXF_AMSDU_LAST) != 0)
			sc->sc_rx_unit.open = false;
	}
	mthm_bus_rx_frame(sc, &ri);
}

void
mthm_rx_packet(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	uint32_t w0;
	u_int type;

	MTHM_ASSERT_LOCKED(sc);
	if (len < sizeof(w0)) {
		sc->sc_stats.rx_drop++;
		mthm_rx_unit_drop(sc);
		return;
	}
	w0 = le32dec(buf);
	type = MTHM_RXD0_PKT_TYPE(w0);
	if (type != MTHM_PKT_TYPE_NORMAL &&
	    MTHM_RXD0_SW_TYPE(w0) == MTHM_RXD0_SW_TYPE_FRAME)
		type = MTHM_PKT_TYPE_NORMAL;
	if (type == MTHM_PKT_TYPE_RX_EVENT &&
	    MTHM_RXD0_PKT_FLAG(w0) == MTHM_PKT_FLAG_RX_FRAME)
		type = MTHM_PKT_TYPE_NORMAL_MCU;
	sc->sc_stats.rx_type[type]++;

	switch (type) {
	case MTHM_PKT_TYPE_TXS:
		mthm_tx_status_rx(sc, buf, len);
		break;
	case MTHM_PKT_TYPE_TXRX_NOTIFY:
		mthm_rx_note(sc, type, "TX-free", buf, len);
		mthm_tx_free_rx(sc, buf, len);
		break;
	case MTHM_PKT_TYPE_RX_EVENT:
		mthm_mcu_rx(sc, buf, len);
		break;
	case MTHM_PKT_TYPE_NORMAL:
	case MTHM_PKT_TYPE_NORMAL_MCU:
		mthm_rx_frame(sc, buf, len);
		break;
	default:
		sc->sc_stats.rx_unknown++;
		mthm_rx_unit_drop(sc);
		mthm_rx_note(sc, type, "unknown packet", buf, len);
		break;
	}
}

void
mthm_rx_types(struct mthm_softc *sc, struct sbuf *sb)
{
	bool any = false;

	MTHM_ASSERT_LOCKED(sc);
	for (u_int t = 0; t < MTHM_PKT_NTYPES; t++) {
		if (sc->sc_stats.rx_type[t] == 0)
			continue;
		sbuf_printf(sb, "%s%u:%ju", any ? " " : "", t,
		    (uintmax_t)sc->sc_stats.rx_type[t]);
		any = true;
	}
	if (!any)
		sbuf_cat(sb, "none");
}
