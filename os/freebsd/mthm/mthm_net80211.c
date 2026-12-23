/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/epoch.h>
#include <sys/eventhandler.h>
#include <sys/kernel.h>
#include <sys/limits.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/sbuf.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/bus.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include "drivers/mthm/wifi/mthm.h"
#include "os/freebsd/mthm/mthm_pci.h"

#define	MTHM_NCHANS	40

#define	MTHM_STOP_WAIT_MS	1000
#define	MTHM_STOP_POLL_MS	10
#define	MTHM_BPF_REFUSED						\
	(IEEE80211_BPF_FCS | IEEE80211_BPF_DATAPAD |			\
	IEEE80211_BPF_RTS | IEEE80211_BPF_CTS)

#define	MTHM_M_FLAGS	0
#define	MTHM_M_STATUS	1
#define	MTHM_M_GEN	1
#define	MTHM_MF_PROTECT	0x1
#define	MTHM_MF_NOACK	0x2

struct mthm_vap {
	struct ieee80211vap	vap;
	int			(*newstate)(struct ieee80211vap *,
				    enum ieee80211_state, int);
	int			(*key_set)(struct ieee80211vap *,
				    const struct ieee80211_key *);
	bool			refused;
	bool			cipher_logged;
};

static void	mthm_mbss_learn(struct mthm_softc *, const uint8_t *, int,
		    u_int);

static const uint8_t mthm_rate_bits[] = {
	2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108,
};

static void
mthm_net_done(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	MTHM_LOCK(sc);
	if (--b->busy == 0)
		wakeup(&b->busy);
	MTHM_UNLOCK(sc);
}

static bool
mthm_net_enter(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	bool ok;

	MTHM_LOCK(sc);
	ok = b->net_up && !b->deleting;
	if (ok)
		b->busy++;
	MTHM_UNLOCK(sc);
	return (ok);
}

void
mthm_bus_rx_unit_drop(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	MTHM_ASSERT_LOCKED(sc);
	b->unit_bad = true;
	if (b->net_attached)
		mbufq_drain(&b->unitq);
}

void
mthm_bus_rx_frame(struct mthm_softc *sc, const struct mthm_rx_info *ri)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211_rx_stats rxs;
	struct mbuf *m;
	uint32_t band;
	bool amsdu;
	int rssi;

	MTHM_ASSERT_LOCKED(sc);
	amsdu = (ri->flags & MTHM_RXF_AMSDU) != 0;
	if (!b->net_up || b->deleting) {
		if (b->net_attached)
			mbufq_drain(&b->unitq);
		return;
	}
	if ((ri->flags & MTHM_RXF_AMSDU_FIRST) != 0) {
		mbufq_drain(&b->unitq);
		b->unit_bad = false;
	}
	if (amsdu && b->unit_bad)
		return;
	if (!amsdu && mbufq_full(&b->rxq)) {
		sc->sc_stats.rx_qdrop++;
		return;
	}
	if ((m = m_get2(ri->len, M_NOWAIT, MT_DATA, M_PKTHDR)) == NULL) {
		sc->sc_stats.rx_nombuf++;
		goto unit;
	}
	mthm_rx_copy(ri, mtod(m, uint8_t *));
	m->m_len = m->m_pkthdr.len = ri->len;
	mthm_mbss_learn(sc, mtod(m, const uint8_t *), m->m_len, ri->chan);

	band = ri->band == MTHM_BAND_2G ? IEEE80211_CHAN_2GHZ :
	    IEEE80211_CHAN_5GHZ;
	rssi = (ri->flags & MTHM_RXF_RSSI) != 0 ? ri->rssi : MTHM_NOISE_FLOOR;
	memset(&rxs, 0, sizeof(rxs));
	rxs.r_flags = IEEE80211_R_NF | IEEE80211_R_IEEE | IEEE80211_R_FREQ |
	    IEEE80211_R_BAND;
	rxs.c_nf = MTHM_NOISE_FLOOR;
	if ((ri->flags & MTHM_RXF_RSSI) != 0) {
		rxs.r_flags |= IEEE80211_R_RSSI;
		rxs.c_rssi = MIN(127, MAX(0, 2 * (rssi - MTHM_NOISE_FLOOR)));
	}
	if ((ri->flags & MTHM_RXF_DECRYPTED) != 0) {
		rxs.c_pktflags = IEEE80211_RX_F_DECRYPTED |
		    IEEE80211_RX_F_IV_STRIP | IEEE80211_RX_F_MIC_STRIP;
		if ((ri->flags & MTHM_RXF_PN_OK) != 0)
			rxs.c_pktflags |= IEEE80211_RX_F_PN_VALIDATED;
	}
	if ((ri->flags & MTHM_RXF_AMSDU) != 0) {
		rxs.c_pktflags |= IEEE80211_RX_F_AMSDU;
		if ((ri->flags & MTHM_RXF_AMSDU_LAST) == 0)
			rxs.c_pktflags |= IEEE80211_RX_F_AMSDU_MORE;
	}
	rxs.c_ieee = ri->chan;
	rxs.c_freq = ieee80211_ieee2mhz(ri->chan, band);
	rxs.c_band = band;
	if (ieee80211_add_rx_params(m, &rxs) == 0) {
		sc->sc_stats.rx_notag++;
		m_freem(m);
		goto unit;
	}
	if (!amsdu) {
		if (mbufq_enqueue(&b->rxq, m) != 0) {
			sc->sc_stats.rx_qdrop++;
			m_freem(m);
		}
		return;
	}
	if (mbufq_enqueue(&b->unitq, m) != 0) {
		m_freem(m);
		goto unit;
	}
	if ((ri->flags & MTHM_RXF_AMSDU_LAST) == 0)
		return;
	if (mbufq_len(&b->rxq) + mbufq_len(&b->unitq) > MTHM_NRXD_DATA) {
		sc->sc_stats.rx_qdrop += mbufq_len(&b->unitq);
		goto unit;
	}
	mbufq_concat(&b->rxq, &b->unitq);
	return;
unit:
	if (!amsdu)
		return;
	sc->sc_stats.rx_amsdu_lost++;
	mthm_bus_rx_unit_drop(sc);
}

void
mthm_net80211_rx_flush(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211com *ic = &b->ic;
	struct epoch_tracker et;
	struct ieee80211_node *ni;
	struct mbufq q;
	struct mbuf *m;

	if (!b->net_attached || !mthm_net_enter(sc))
		return;
	mbufq_init(&q, INT_MAX);
	MTHM_LOCK(sc);
	mbufq_concat(&q, &b->rxq);
	MTHM_UNLOCK(sc);
	NET_EPOCH_ENTER(et);
	while ((m = mbufq_dequeue(&q)) != NULL) {
		ni = m->m_len < (int)sizeof(struct ieee80211_frame) ? NULL :
		    ieee80211_find_rxnode(ic,
		    mtod(m, struct ieee80211_frame_min *));
		if (ni != NULL) {
			(void)ieee80211_input_mimo(ni, m);
			ieee80211_free_node(ni);
		} else {
			(void)ieee80211_input_mimo_all(ic, m);
		}
	}
	NET_EPOCH_EXIT(et);
	mthm_net_done(sc);
}

void
mthm_bus_tx_copy(struct mthm_softc *sc __unused, void *cookie, uint8_t *dst,
    size_t len)
{
	m_copydata(cookie, 0, len, dst);
}

void
mthm_bus_tx_done(struct mthm_softc *sc, void *cookie, bool ok)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct mbuf *m = cookie;

	MTHM_ASSERT_LOCKED(sc);
	m->m_pkthdr.PH_loc.eight[MTHM_M_STATUS] = !ok;
	(void)mbufq_enqueue(&b->txdoneq, m);
}

static void
mthm_net_tx_complete(struct mthm_softc *sc, struct mbufq *q, bool failed)
{
	struct ieee80211_node *ni;
	struct mbuf *m;

	for (;;) {
		MTHM_LOCK(sc);
		m = mbufq_dequeue(q);
		MTHM_UNLOCK(sc);
		if (m == NULL)
			break;
		ni = (struct ieee80211_node *)m->m_pkthdr.rcvif;
		m->m_pkthdr.rcvif = NULL;
		ieee80211_tx_complete(ni, m, failed ||
		    m->m_pkthdr.PH_loc.eight[MTHM_M_STATUS] != 0);
	}
}

void
mthm_net80211_tx_flush(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (!b->net_attached || !mthm_net_enter(sc))
		return;
	mthm_net_tx_complete(sc, &b->txdoneq, false);
	mthm_net_done(sc);
}

static void
mthm_net_tx_purge(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	mthm_net_tx_complete(sc, &b->sndq, true);
	mthm_net_tx_complete(sc, &b->txdoneq, false);
}

static int
mthm_net_tx(struct mthm_softc *sc, struct mbuf *m)
{
	uint32_t flags = 0;

	if ((m->m_pkthdr.PH_loc.eight[MTHM_M_FLAGS] & MTHM_MF_PROTECT) != 0)
		flags |= MTHM_TXF_PROTECT;
	if ((m->m_pkthdr.PH_loc.eight[MTHM_M_FLAGS] & MTHM_MF_NOACK) != 0)
		flags |= MTHM_TXF_NO_ACK;
	if ((m->m_flags & M_EAPOL) != 0)
		flags |= MTHM_TXF_FIXED_RATE;
	return (mthm_tx_frame(sc, m, mtod(m, const uint8_t *), m->m_len,
	    m->m_pkthdr.len, M_WME_GETAC(m), flags));
}

static bool
mthm_net_start(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct mbuf *m;
	bool failed = false;
	int error;

	MTHM_ASSERT_LOCKED(sc);
	while ((m = mbufq_first(&b->sndq)) != NULL) {
		if (m->m_pkthdr.PH_loc.thirtytwo[MTHM_M_GEN] !=
		    sc->sc_bss.gen)
			error = ENETDOWN;
		else if ((error = mthm_net_tx(sc, m)) == ENOBUFS)
			break;
		(void)mbufq_dequeue(&b->sndq);
		if (error != 0) {
			mthm_bus_tx_done(sc, m, false);
			failed = true;
		}
	}
	return (failed);
}

void
mthm_net80211_start(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	bool failed;

	if (!b->net_attached)
		return;
	MTHM_LOCK(sc);
	failed = mthm_net_start(sc);
	MTHM_UNLOCK(sc);
	if (failed)
		mthm_net80211_tx_flush(sc);
}

static bool
mthm_net_encap(struct ieee80211_node *ni, struct mbuf *m)
{
	const struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);
	const struct ieee80211_key *k;

	m->m_pkthdr.PH_loc.eight[MTHM_M_FLAGS] = 0;
	if (m->m_len < (int)sizeof(struct ieee80211_frame_min))
		return (true);
	if (!IEEE80211_IS_PROTECTED(wh))
		return (true);
	if ((k = ieee80211_crypto_encap(ni, m)) == NULL) {
		m_freem(m);
		return (false);
	}
	if ((k->wk_flags & IEEE80211_KEY_SWENCRYPT) == 0)
		m->m_pkthdr.PH_loc.eight[MTHM_M_FLAGS] |= MTHM_MF_PROTECT;
	return (true);
}

void
mthm_bus_scan_done(struct mthm_softc *sc, bool raw)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211vap *vap;

	if (raw || !b->net_attached || !mthm_net_enter(sc))
		return;
	if ((vap = TAILQ_FIRST(&b->ic.ic_vaps)) != NULL)
		ieee80211_scan_done(vap);
	mthm_net_done(sc);
}

void
mthm_bus_beacon_loss(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (!b->net_attached || !mthm_net_enter(sc))
		return;
	ieee80211_beacon_miss(&b->ic);
	mthm_net_done(sc);
}

static bool
mthm_net_ht(struct mthm_softc *sc, const struct mthm_caps *caps)
{
	return (caps->phy.ht != 0 && sc->sc_hwcrypto);
}

static void
mthm_getradiocaps(struct ieee80211com *ic, int maxchans, int *nchans,
    struct ieee80211_channel chans[])
{
	struct mthm_softc *sc = ic->ic_softc;
	uint8_t bands[IEEE80211_MODE_BYTES], list[MTHM_NCHANS];
	struct mthm_caps caps;
	u_int n = 0;
	int i;

	MTHM_LOCK(sc);
	caps = sc->sc_caps;
	MTHM_UNLOCK(sc);
	for (u_int c = 1; c <= 14 && n < nitems(list); c++)
		if (mthm_chan_known(MTHM_BAND_2G, c))
			list[n++] = c;
	memset(bands, 0, sizeof(bands));
	setbit(bands, IEEE80211_MODE_11B);
	setbit(bands, IEEE80211_MODE_11G);
	if (mthm_net_ht(sc, &caps))
		setbit(bands, IEEE80211_MODE_11NG);
	i = *nchans;
	ieee80211_add_channel_list_2ghz(chans, maxchans, nchans, list, n,
	    bands, 0);
	for (; i < *nchans; i++)
		if (chans[i].ic_ieee >= 12)
			chans[i].ic_flags |= IEEE80211_CHAN_PASSIVE;
	if ((caps.phy.hw_path & MTHM_PHY_PATH_5G) == 0)
		return;

	n = 0;
	for (u_int c = 36; c <= 177 && n < nitems(list); c++)
		if (mthm_chan_known(MTHM_BAND_5G, c))
			list[n++] = c;
	memset(bands, 0, sizeof(bands));
	setbit(bands, IEEE80211_MODE_11A);
	if (mthm_net_ht(sc, &caps))
		setbit(bands, IEEE80211_MODE_11NA);
	i = *nchans;
	ieee80211_add_channel_list_5ghz(chans, maxchans, nchans, list, n,
	    bands, 0);
	for (; i < *nchans; i++) {
		if (mthm_chan_dfs(MTHM_BAND_5G, chans[i].ic_ieee))
			chans[i].ic_flags |= IEEE80211_CHAN_DFS |
			    IEEE80211_CHAN_PASSIVE;
		else if (sc->sc_passive_5g)
			chans[i].ic_flags |= IEEE80211_CHAN_PASSIVE;
	}
}

static int
mthm_setregdomain(struct ieee80211com *ic __unused,
    struct ieee80211_regdomain *rd __unused, int nchans __unused,
    struct ieee80211_channel chans[] __unused)
{
	return (0);
}

static void
mthm_ic_nop(struct ieee80211com *ic __unused)
{
}

static void
mthm_scan_curchan(struct ieee80211_scan_state *ss __unused,
    unsigned long maxdwell __unused)
{
}

static void
mthm_scan_mindwell(struct ieee80211_scan_state *ss __unused)
{
}

static void
mthm_net_edca(struct ieee80211com *ic, struct mthm_edca *e)
{
	struct chanAccParams chp;

	ieee80211_wme_ic_getparams(ic, &chp);
	for (u_int i = 0; i < WME_NUM_AC; i++) {
		e[i].aifsn = chp.cap_wmeParams[i].wmep_aifsn;
		e[i].logcwmin = chp.cap_wmeParams[i].wmep_logcwmin;
		e[i].logcwmax = chp.cap_wmeParams[i].wmep_logcwmax;
		e[i].txop = chp.cap_wmeParams[i].wmep_txopLimit;
	}
}

static int
mthm_wme_update(struct ieee80211com *ic)
{
	struct mthm_softc *sc = ic->ic_softc;
	struct mthm_edca edca[WME_NUM_AC];
	int error = 0;

	mthm_net_edca(ic, edca);
	MTHM_SX_LOCK(sc);
	if (sc->sc_bss.state == MTHM_JOIN_RUN)
		error = mthm_edca_update(sc, edca);
	MTHM_SX_UNLOCK(sc);
	return (error);
}

static void
mthm_updateslot(struct ieee80211com *ic)
{
	struct mthm_softc *sc = ic->ic_softc;
	bool short_slot;

	IEEE80211_LOCK(ic);
	short_slot = (ic->ic_flags & IEEE80211_F_SHSLOT) != 0 ||
	    !IEEE80211_IS_CHAN_2GHZ(ic->ic_curchan);
	IEEE80211_UNLOCK(ic);
	MTHM_SX_LOCK(sc);
	(void)mthm_slot_update(sc, short_slot);
	MTHM_SX_UNLOCK(sc);
}

static void
mthm_net_down(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) != MTHM_CHIP_UP)
		return;
	(void)mthm_scan_cancel(sc, MTHM_SCAN_OWNER_ANY);
	mthm_vif_remove(sc);
	if (mthm_chip_state(sc) == MTHM_CHIP_UP)
		(void)mthm_chip_event(sc, MTHM_CHIP_STOP);
}

static void
mthm_parent(struct ieee80211com *ic)
{
	struct mthm_softc *sc = ic->ic_softc;
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211vap *vap = TAILQ_FIRST(&ic->ic_vaps);
	bool later = false, run;
	int error = 0;

	MTHM_SX_LOCK(sc);
	MTHM_LOCK(sc);
	run = ic->ic_nrunning > 0 && vap != NULL && !b->deleting;
	MTHM_UNLOCK(sc);
	if (run && b->suspending) {
		later = true;
	} else if (run) {
		if ((error = mthm_pci_bringup(sc)) == 0)
			error = mthm_vif_add(sc, vap->iv_myaddr);
	} else {
		mthm_net_down(sc);
	}
	MTHM_SX_UNLOCK(sc);
	mthm_net80211_tx_flush(sc);
	if (!run || later)
		return;
	if (error == 0) {
		ieee80211_start_all(ic);
		return;
	}
	device_printf(b->dev, "%s: cannot bring the chip up: %d\n",
	    if_name(vap->iv_ifp), error);
	ieee80211_stop(vap);
}

static void
mthm_scan_start_ic(struct ieee80211com *ic)
{
	struct mthm_softc *sc = ic->ic_softc;
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211_scan_state *ss = ic->ic_scan;
	struct ieee80211vap *vap = ss->ss_vap;
	struct mthm_scan_req *sr;
	const struct ieee80211_channel *c;
	u_int band, n;
	int error;

	sr = malloc(sizeof(*sr), M_MTHM, M_WAITOK | M_ZERO);
	sr->active = (ss->ss_flags & IEEE80211_SCAN_ACTIVE) != 0;
	for (int i = 0; i < ss->ss_nssid && i < MTHM_SCAN_REQ_SSIDS; i++) {
		if (ss->ss_ssid[i].len < 0 ||
		    ss->ss_ssid[i].len > (int)sizeof(sr->ssid[0].ssid))
			continue;
		sr->ssid[sr->nssid].len = ss->ss_ssid[i].len;
		memcpy(sr->ssid[sr->nssid].ssid, ss->ss_ssid[i].ssid,
		    ss->ss_ssid[i].len);
		sr->nssid++;
	}
	for (int i = 0; i < ss->ss_last; i++) {
		c = ss->ss_chans[i];
		band = IEEE80211_IS_CHAN_2GHZ(c) ? MTHM_BAND_2G : MTHM_BAND_5G;
		if (!mthm_chan_known(band, c->ic_ieee))
			continue;
		for (n = 0; n < sr->nchan; n++)
			if (sr->chan[n].band == band &&
			    sr->chan[n].chan == c->ic_ieee)
				break;
		if (n != sr->nchan || sr->nchan == MTHM_SCAN_MAX_CHANS)
			continue;
		sr->chan[sr->nchan].band = band;
		sr->chan[sr->nchan++].chan = c->ic_ieee;
	}
	MTHM_SX_LOCK(sc);
	error = mthm_scan_start(sc, sr);
	MTHM_SX_UNLOCK(sc);
	free(sr, M_MTHM);
	if (error == 0)
		return;
	device_printf(b->dev, "scan not started: %d\n", error);
	if (vap != NULL)
		ieee80211_cancel_scan(vap);
}

static void
mthm_scan_end_ic(struct ieee80211com *ic)
{
	struct mthm_softc *sc = ic->ic_softc;

	MTHM_SX_LOCK(sc);
	(void)mthm_scan_cancel(sc, MTHM_SCAN_OWNER_NET);
	MTHM_SX_UNLOCK(sc);
	mthm_pci_scan_sync(sc);
}

static int
mthm_transmit(struct ieee80211com *ic, struct mbuf *m)
{
	struct mthm_softc *sc = ic->ic_softc;
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211_node *ni = (struct ieee80211_node *)m->m_pkthdr.rcvif;
	uint32_t gen;
	bool failed, ok;
	int error;

	MTHM_LOCK(sc);
	ok = b->net_up && !b->deleting && sc->sc_bss.state == MTHM_JOIN_RUN &&
	    IEEE80211_ADDR_EQ(ni->ni_bssid, sc->sc_bss.conf.bssid);
	gen = sc->sc_bss.gen;
	MTHM_UNLOCK(sc);
	if (!ok)
		return (ENETDOWN);
	if (!mthm_net_encap(ni, m)) {
		if_inc_counter(ni->ni_vap->iv_ifp, IFCOUNTER_OERRORS, 1);
		ieee80211_free_node(ni);
		return (0);
	}
	MTHM_LOCK(sc);
	if (!b->net_up || b->deleting || sc->sc_bss.gen != gen) {
		MTHM_UNLOCK(sc);
		return (ENETDOWN);
	}
	m->m_pkthdr.PH_loc.thirtytwo[MTHM_M_GEN] = gen;
	if ((error = mbufq_enqueue(&b->sndq, m)) != 0) {
		sc->sc_stats.tx_qfull++;
		MTHM_UNLOCK(sc);
		return (error);
	}
	failed = mthm_net_start(sc);
	MTHM_UNLOCK(sc);
	if (failed)
		mthm_pci_intr_kick(sc);
	return (0);
}

static bool
mthm_net_admits(struct mthm_softc *sc, const struct ieee80211_node *ni,
    const struct mbuf *m)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct mthm_bss *bss = &sc->sc_bss;
	const struct ieee80211_frame *wh;

	MTHM_ASSERT_LOCKED(sc);
	if (m->m_len < (int)sizeof(struct ieee80211_frame_min))
		return (false);
	wh = mtod(m, const struct ieee80211_frame *);
	return (b->net_up && !b->deleting && !bss->tx_closed &&
	    bss->state != MTHM_JOIN_NONE && bss->state != MTHM_JOIN_UNDO &&
	    IEEE80211_ADDR_EQ(ni->ni_bssid, bss->conf.bssid) &&
	    (IEEE80211_IS_MULTICAST(wh->i_addr1) ||
	    IEEE80211_ADDR_EQ(wh->i_addr1, bss->conf.bssid)));
}

static int
mthm_raw_xmit(struct ieee80211_node *ni, struct mbuf *m,
    const struct ieee80211_bpf_params *params)
{
	struct mthm_softc *sc = ni->ni_ic->ic_softc;
	struct mthm_pci *b = MTHM_BUS(sc);
	uint32_t gen;
	int error;

	MTHM_LOCK(sc);
	gen = sc->sc_bss.gen;
	error = mthm_net_admits(sc, ni, m) ? 0 : ENETDOWN;
	MTHM_UNLOCK(sc);
	if (error != 0) {
		m_freem(m);
		return (error);
	}
	if (params != NULL && (params->ibp_flags & MTHM_BPF_REFUSED) != 0) {
		if (!b->inject_logged)
			device_printf(b->dev, "injected frame refused: flags "
			    "%#x are not implemented\n", params->ibp_flags);
		b->inject_logged = true;
		m_freem(m);
		return (EOPNOTSUPP);
	}
	if (!mthm_net_encap(ni, m))
		return (ENOBUFS);
	if (params != NULL && (params->ibp_flags & IEEE80211_BPF_NOACK) != 0)
		m->m_pkthdr.PH_loc.eight[MTHM_M_FLAGS] |= MTHM_MF_NOACK;
	m->m_pkthdr.rcvif = (struct ifnet *)ni;
	MTHM_LOCK(sc);
	error = mthm_net_admits(sc, ni, m) && sc->sc_bss.gen == gen ?
	    mthm_net_tx(sc, m) : ENETDOWN;
	MTHM_UNLOCK(sc);
	if (error != 0) {
		m->m_pkthdr.rcvif = NULL;
		m_freem(m);
	}
	return (error);
}

#define	MTHM_IE_FOREACH(e, ies, n)					\
	for (int _rem = (n), _l; (e = (ies)) != NULL && _rem >= 2 &&	\
	    (_l = (e)[1] + 2) <= _rem; _rem -= _l, (ies) += _l)

#define	MTHM_SUBIE_NONTX_PROFILE	0
#define	MTHM_MGMT_FIXED_LEN		(24 + 12)
#define	MTHM_FC0_BEACON			0x80
#define	MTHM_FC0_PROBE_RESP		0x50
#define	MTHM_FC0_SUBTYPE_MASK		0xfc

struct mthm_net_mbss {
	uint8_t		 bssid[IEEE80211_ADDR_LEN];
	u_int		 own_max;
	bool		 nontx;
	struct mthm_mbss_ent ent;
	u_int		 dtim;
	const char	*dtim_from;
};

static void
mthm_mbss_bssid(const uint8_t *tx, u_int n, u_int idx, uint8_t *out)
{
	uint64_t a = 0, mask = ((uint64_t)1 << n) - 1;

	for (u_int i = 0; i < IEEE80211_ADDR_LEN; i++)
		a = a << 8 | tx[i];
	a = (a & ~mask) | (((a & mask) + idx) & mask);
	for (u_int i = IEEE80211_ADDR_LEN; i > 0; i--) {
		out[i - 1] = a & 0xff;
		a >>= 8;
	}
}

static struct mthm_mbss_ent *
mthm_mbss_slot(struct mthm_pci *b, const uint8_t *bssid)
{
	struct mthm_mbss_ent *ent;

	for (u_int i = 0; i < MTHM_MBSS_MAX; i++)
		if (b->mbss[i].max != 0 &&
		    IEEE80211_ADDR_EQ(b->mbss[i].bssid, bssid))
			return (&b->mbss[i]);
	ent = NULL;
	for (u_int i = 0; ent == NULL && i < MTHM_MBSS_MAX; i++)
		if (b->mbss[i].max == 0)
			ent = &b->mbss[i];
	if (ent == NULL)
		ent = &b->mbss[b->mbss_next++ % MTHM_MBSS_MAX];
	memset(ent, 0, sizeof(*ent));
	IEEE80211_ADDR_COPY(ent->bssid, bssid);
	return (ent);
}

static bool
mthm_mbss_same(const struct mthm_mbss_ent *ent, const uint8_t *tx,
    u_int chan, u_int max, u_int idx)
{
	return (ent->max == max && ent->idx == idx && ent->chan == chan &&
	    IEEE80211_ADDR_EQ(ent->tx, tx) &&
	    sbttoms(sbinuptime() - ent->seen) < MTHM_MBSS_AGE_MS);
}

static void
mthm_mbss_learn(struct mthm_softc *sc, const uint8_t *wh, int len, u_int chan)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct mthm_mbss_ent *ent;
	const uint8_t *e, *s, *p, *ies, *sp, *pp;
	uint8_t bssid[IEEE80211_ADDR_LEN];

	MTHM_ASSERT_LOCKED(sc);
	if (len <= MTHM_MGMT_FIXED_LEN ||
	    ((wh[0] & MTHM_FC0_SUBTYPE_MASK) != MTHM_FC0_BEACON &&
	    (wh[0] & MTHM_FC0_SUBTYPE_MASK) != MTHM_FC0_PROBE_RESP))
		return;
	if ((wh[0] & MTHM_FC0_SUBTYPE_MASK) == MTHM_FC0_BEACON) {
		for (u_int i = 0; i < MTHM_MBSS_MAX; i++)
			if (IEEE80211_ADDR_EQ(b->mbss[i].bssid, wh + 16))
				b->mbss[i].max = 0;
	}
	ies = wh + MTHM_MGMT_FIXED_LEN;
	MTHM_IE_FOREACH(e, ies, len - MTHM_MGMT_FIXED_LEN) {
		if (e[0] != IEEE80211_ELEMID_MULTIBSSID || e[1] < 1 ||
		    e[2] < 1 || e[2] > 8)
			continue;
		sp = e + 3;
		MTHM_IE_FOREACH(s, sp, e[1] - 1) {
			if (s[0] != MTHM_SUBIE_NONTX_PROFILE)
				continue;
			pp = s + 2;
			MTHM_IE_FOREACH(p, pp, s[1]) {
				if (p[0] != IEEE80211_ELEMID_MULTI_BSSID_IDX ||
				    p[1] < 1 || p[2] == 0 ||
				    p[2] >= 1u << e[2])
					continue;
				mthm_mbss_bssid(wh + 16, e[2], p[2], bssid);
				ent = mthm_mbss_slot(b, bssid);
				if (!mthm_mbss_same(ent, wh + 16, chan, e[2],
				    p[2])) {
					memset(ent, 0, sizeof(*ent));
					IEEE80211_ADDR_COPY(ent->bssid, bssid);
				}
				IEEE80211_ADDR_COPY(ent->tx, wh + 16);
				ent->chan = chan;
				ent->max = e[2];
				ent->idx = p[2];
				ent->seen = sbinuptime();
				if (p[1] >= 2 && p[3] != 0) {
					ent->dtim = p[3];
					ent->dtim_seen = ent->seen;
				}
			}
		}
	}
}

static void
mthm_mbss_own(struct ieee80211vap *vap, struct mthm_net_mbss *mb)
{
	const struct ieee80211_node *ni = vap->iv_bss;
	const uint8_t *e, *ies = ni->ni_ies.data;

	memset(mb, 0, sizeof(*mb));
	IEEE80211_ADDR_COPY(mb->bssid, ni->ni_bssid);
	if (ni->ni_dtim_period != 0) {
		mb->dtim = ni->ni_dtim_period;
		mb->dtim_from = "a beacon";
	} else if (vap->iv_dtim_period != 0) {
		mb->dtim = vap->iv_dtim_period;
		mb->dtim_from = "the scan entry";
	}
	if (ies == NULL)
		return;
	MTHM_IE_FOREACH(e, ies, ni->ni_ies.len) {
		if (e[0] == IEEE80211_ELEMID_MULTIBSSID && e[1] >= 1)
			mb->own_max = e[2];
		if (mb->dtim == 0 && e[0] == IEEE80211_ELEMID_TIM &&
		    e[1] >= 2 && e[3] != 0) {
			mb->dtim = e[3];
			mb->dtim_from = "its TIM element";
		}
	}
}

static void
mthm_mbss_conf(struct mthm_softc *sc, struct mthm_net_mbss *mb,
    struct mthm_bss_conf *c)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	const char *from;

	MTHM_LOCK(sc);
	for (u_int i = 0; i < MTHM_MBSS_MAX; i++) {
		if (b->mbss[i].max != 0 && b->mbss[i].chan == c->chan &&
		    IEEE80211_ADDR_EQ(b->mbss[i].bssid, mb->bssid) &&
		    sbttoms(sbinuptime() - b->mbss[i].seen) <
		    MTHM_MBSS_AGE_MS) {
			mb->nontx = true;
			mb->ent = b->mbss[i];
		}
	}
	MTHM_UNLOCK(sc);
	if (mb->nontx) {
		c->mbssid_max = mb->ent.max;
		c->mbssid_idx = mb->ent.idx;
		if (mb->ent.dtim != 0 &&
		    sbttoms(sbinuptime() - mb->ent.dtim_seen) <
		    MTHM_MBSS_AGE_MS) {
			mb->dtim = mb->ent.dtim;
			mb->dtim_from = "its BSSID index";
		}
	}
	c->dtim = mb->dtim != 0 ? mb->dtim : 1;
	from = mb->dtim != 0 ? mb->dtim_from : "nowhere, 1 assumed";
	if (mb->nontx)
		device_printf(b->dev, "join: %6D is nontransmitted BSSID %u "
		    "of %u behind %6D; DTIM %u from %s\n", c->bssid, ":",
		    mb->ent.idx, 1u << mb->ent.max, mb->ent.tx, ":", c->dtim,
		    from);
	else
		device_printf(b->dev, "join: %6D is %s; DTIM %u from %s\n",
		    c->bssid, ":", mb->own_max != 0 ?
		    "the transmitted BSSID of a multiple BSSID set" :
		    "in no multiple BSSID set", c->dtim, from);
}

static int
mthm_net_wep_check(struct ieee80211vap *vap)
{
	struct mthm_vap *mv = (struct mthm_vap *)vap;
	const struct ieee80211_node *ni = vap->iv_bss;
	struct mthm_softc *sc = vap->iv_ic->ic_softc;

	if (vap->iv_ic->ic_htcaps == 0 ||
	    (vap->iv_flags_ht & IEEE80211_FHT_HT) == 0 ||
	    ni->ni_ies.htcap_ie == NULL || ni->ni_chan == IEEE80211_CHAN_ANYC ||
	    !IEEE80211_IS_CHAN_HT(ni->ni_chan) ||
	    (vap->iv_flags & IEEE80211_F_PRIVACY) == 0 ||
	    (vap->iv_flags & IEEE80211_F_WPA) != 0)
		return (0);
	if (!mv->cipher_logged)
		device_printf(MTHM_BUS(sc)->dev, "%s: %6D refused: WEP with "
		    "HT, the chip decrypts only CCMP\n",
		    if_name(vap->iv_ifp), ni->ni_bssid, ":");
	mv->cipher_logged = true;
	return (EOPNOTSUPP);
}

static void
mthm_net_bss_conf(struct ieee80211vap *vap, struct mthm_bss_conf *c,
    bool assoc)
{
	struct ieee80211com *ic = vap->iv_ic;
	const struct ieee80211_node *ni = vap->iv_bss;
	const struct ieee80211_channel *ch = ni->ni_chan;
	const struct ieee80211_rateset *rs = &ni->ni_rates;
	u_int mcs, rate;

	if (ch == IEEE80211_CHAN_ANYC)
		ch = ic->ic_curchan;
	memset(c, 0, sizeof(*c));
	IEEE80211_ADDR_COPY(c->bssid, ni->ni_bssid);
	c->chan = ieee80211_chan2ieee(ic, ch);
	c->band = IEEE80211_IS_CHAN_2GHZ(ch) ? MTHM_BAND_2G : MTHM_BAND_5G;
	c->bintval = ni->ni_intval;
	c->dtim = ni->ni_dtim_period;
	c->short_slot = c->band != MTHM_BAND_2G ||
	    (ic->ic_flags & IEEE80211_F_SHSLOT) != 0;
	for (int i = 0; i < rs->rs_nrates; i++) {
		rate = rs->rs_rates[i] & IEEE80211_RATE_VAL;
		for (u_int bit = 0; bit < nitems(mthm_rate_bits); bit++) {
			if (mthm_rate_bits[bit] != rate)
				continue;
			c->rates |= 1 << bit;
			if ((rs->rs_rates[i] & IEEE80211_RATE_BASIC) != 0)
				c->basic |= 1 << bit;
		}
	}
	if (!assoc)
		return;
	c->qos = (ni->ni_flags & IEEE80211_NODE_QOS) != 0;
	c->aid = IEEE80211_NODE_AID(ni);
	if ((ni->ni_flags & IEEE80211_NODE_HT) == 0)
		return;
	c->ht = true;
	c->htcap = ni->ni_htcap &
	    ~(IEEE80211_HTCAP_CHWIDTH40 | IEEE80211_HTCAP_SHORTGI40);
	c->htparam = ni->ni_htparam;
	for (int i = 0; i < ni->ni_htrates.rs_nrates; i++) {
		mcs = ni->ni_htrates.rs_rates[i] & IEEE80211_RATE_VAL;
		if (mcs < NBBY * sizeof(c->mcs))
			setbit(c->mcs, mcs);
	}
}

static int
mthm_net_join(struct mthm_softc *sc, const struct mthm_bss_conf *conf,
    bool fresh)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct mbufq old;
	int error;

	if (!mthm_chan_known(conf->band, conf->chan))
		return (EINVAL);
	mbufq_init(&old, INT_MAX);
	MTHM_SX_LOCK(sc);
	if (!fresh && sc->sc_bss.state != MTHM_JOIN_NONE &&
	    IEEE80211_ADDR_EQ(sc->sc_bss.conf.bssid, conf->bssid))
		fresh = false;
	else
		fresh = true;
	if (fresh) {
		MTHM_LOCK(sc);
		mthm_tx_close(sc);
		mbufq_concat(&old, &b->sndq);
		MTHM_UNLOCK(sc);
		if (mthm_tx_drain(sc, MTHM_TX_DRAIN_MS) != 0 &&
		    mthm_chip_state(sc) == MTHM_CHIP_UP) {
			device_printf(b->dev, "tx: %u frames not released "
			    "before the join, chip stopped\n", sc->sc_tx.inuse);
			(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
		}
	}
	error = fresh ? mthm_join(sc, conf) : mthm_join_roc(sc);
	MTHM_SX_UNLOCK(sc);
	mthm_net_tx_complete(sc, &old, true);
	mthm_net80211_tx_flush(sc);
	return (error);
}

static void
mthm_net_leave(struct mthm_softc *sc, const char *why)
{
	MTHM_SX_LOCK(sc);
	mthm_leave(sc, why);
	MTHM_SX_UNLOCK(sc);
	mthm_net80211_start(sc);
	mthm_net80211_tx_flush(sc);
}

static void
mthm_net_join_kick(struct mthm_softc *sc, uint32_t gen)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (!b->net_attached)
		return;
	MTHM_LOCK(sc);
	b->join_gen = gen;
	b->join_armed = true;
	MTHM_UNLOCK(sc);
	taskqueue_enqueue(b->evtq, &b->join_task);
}

static void
mthm_net_join_kick_now(struct mthm_softc *sc)
{
	uint32_t gen;

	MTHM_LOCK(sc);
	gen = sc->sc_bss.gen;
	MTHM_UNLOCK(sc);
	mthm_net_join_kick(sc, gen);
}

void
mthm_bus_link_lost(struct mthm_softc *sc)
{
	uint32_t gen;

	MTHM_LOCK(sc);
	gen = sc->sc_lost_gen;
	MTHM_UNLOCK(sc);
	mthm_net_join_kick(sc, gen);
}

static void
mthm_net_join_task(void *arg, int pending __unused)
{
	struct mthm_softc *sc = arg;
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211com *ic = &b->ic;
	struct ieee80211vap *vap;
	bool gone, stale;

	if (!b->net_attached || !mthm_net_enter(sc))
		return;
	IEEE80211_LOCK(ic);
	MTHM_LOCK(sc);
	gone = sc->sc_bss.state == MTHM_JOIN_NONE;
	stale = !b->join_armed || b->join_gen != sc->sc_bss.gen;
	b->join_armed = false;
	MTHM_UNLOCK(sc);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (stale)
		vap = NULL;
	if (vap != NULL && (vap->iv_state == IEEE80211_S_SCAN ||
	    vap->iv_state == IEEE80211_S_AUTH ||
	    vap->iv_state == IEEE80211_S_ASSOC))
		(void)ieee80211_new_state_locked(vap, IEEE80211_S_SCAN,
		    IEEE80211_SCAN_FAIL_TIMEOUT);
	else if (vap != NULL && vap->iv_state >= IEEE80211_S_RUN && gone)
		(void)ieee80211_new_state_locked(vap, IEEE80211_S_SCAN, 0);
	IEEE80211_UNLOCK(ic);
	mthm_net_done(sc);
}

static int
mthm_newstate(struct ieee80211vap *vap, enum ieee80211_state nstate, int arg)
{
	struct mthm_vap *mv = (struct mthm_vap *)vap;
	struct ieee80211com *ic = vap->iv_ic;
	struct mthm_softc *sc = ic->ic_softc;
	struct mthm_pci *b = MTHM_BUS(sc);
	enum ieee80211_state ostate = vap->iv_state;
	struct mthm_bss_conf conf;
	struct mthm_edca edca[WME_NUM_AC];
	struct mthm_net_mbss mb;
	bool joined, keep_roc;
	int error = 0, rssi;

	IEEE80211_LOCK_ASSERT(ic);
	joined = ostate == IEEE80211_S_AUTH || ostate == IEEE80211_S_ASSOC ||
	    ostate >= IEEE80211_S_RUN;

	switch (nstate) {
	case IEEE80211_S_INIT:
		if (!joined)
			break;
		error = mv->newstate(vap, nstate, arg);
		IEEE80211_UNLOCK(ic);
		mthm_net_leave(sc, "interface down");
		IEEE80211_LOCK(ic);
		return (error);
	case IEEE80211_S_SCAN:
		if (!joined)
			break;
		IEEE80211_UNLOCK(ic);
		mthm_net_leave(sc, ostate >= IEEE80211_S_RUN ?
		    "connection lost" : "no answer");
		IEEE80211_LOCK(ic);
		break;
	case IEEE80211_S_AUTH:
		if (ostate >= IEEE80211_S_RUN &&
		    (arg & 0xff) == IEEE80211_FC0_SUBTYPE_AUTH)
			break;
		if ((error = mthm_net_wep_check(vap)) != 0)
			break;
		mthm_net_bss_conf(vap, &conf, false);
		IEEE80211_UNLOCK(ic);
		error = mthm_net_join(sc, &conf, !joined ||
		    ostate >= IEEE80211_S_RUN);
		IEEE80211_LOCK(ic);
		break;
	case IEEE80211_S_ASSOC:
		if ((error = mthm_net_wep_check(vap)) != 0)
			break;
		mthm_net_bss_conf(vap, &conf, false);
		IEEE80211_UNLOCK(ic);
		error = mthm_net_join(sc, &conf, ostate >= IEEE80211_S_RUN);
		IEEE80211_LOCK(ic);
		break;
	case IEEE80211_S_RUN:
		if (ostate >= IEEE80211_S_RUN)
			break;
		mthm_net_bss_conf(vap, &conf, true);
		mthm_net_edca(ic, edca);
		mthm_mbss_own(vap, &mb);
		keep_roc = (vap->iv_flags & IEEE80211_F_WPA) != 0;
		rssi = MTHM_NOISE_FLOOR + ic->ic_node_getrssi(vap->iv_bss) / 2;
		IEEE80211_UNLOCK(ic);
		mthm_mbss_conf(sc, &mb, &conf);
		MTHM_SX_LOCK(sc);
		error = mthm_run(sc, &conf, edca, keep_roc);
		if (error == 0)
			mthm_coex_wifi_join(&sc->sc_coex,
			    conf.band == MTHM_BAND_2G ? KWX_COEX_BAND_2G :
			    KWX_COEX_BAND_5G, conf.chan, rssi);
		MTHM_SX_UNLOCK(sc);
		IEEE80211_LOCK(ic);
		break;
	default:
		break;
	}
	if (error != 0) {
		device_printf(b->dev, "%s: cannot move to %s: %d\n",
		    if_name(vap->iv_ifp), ieee80211_state_name[nstate], error);
		mthm_net_join_kick_now(sc);
		return (error);
	}
	return (mv->newstate(vap, nstate, arg));
}

static int
mthm_key_set_cb(struct ieee80211vap *vap, const struct ieee80211_key *k)
{
	struct mthm_vap *mv = (struct mthm_vap *)vap;
	struct mthm_softc *sc = vap->iv_ic->ic_softc;
	struct mthm_key_req kr = {
		.group = ieee80211_is_key_global(vap, k),
		.keyix = k->wk_keyix,
		.len = ieee80211_crypto_get_key_len(k),
		.key = ieee80211_crypto_get_key_data(k),
	};
	uint32_t gen;
	bool hw, left = false;
	int error = 0;

	hw = sc->sc_hwcrypto && (k->wk_flags & IEEE80211_KEY_SWCRYPT) == 0 &&
	    k->wk_cipher->ic_cipher == IEEE80211_CIPHER_AES_CCM;
	if (!hw && !kr.group &&
	    (vap->iv_bss->ni_flags & IEEE80211_NODE_HT) != 0) {
		device_printf(MTHM_BUS(sc)->dev, "%s: %s pairwise key not "
		    "in hardware on an HT association, BSS left\n",
		    if_name(vap->iv_ifp), k->wk_cipher->ic_name);
		mthm_net_leave(sc, "pairwise key not in hardware");
		mthm_net_join_kick_now(sc);
		return (0);
	}
	if (!hw && kr.group)
		return (mv->key_set(vap, k));
	MTHM_SX_LOCK(sc);
	MTHM_LOCK(sc);
	gen = sc->sc_bss.gen;
	MTHM_UNLOCK(sc);
	if (hw)
		error = mthm_key_set(sc, &kr);
	if (error == 0 && !kr.group) {
		error = mthm_roc_release(sc, "port secured");
		MTHM_LOCK(sc);
		if (error == 0 && (mthm_chip_state(sc) != MTHM_CHIP_UP ||
		    sc->sc_bss.state != MTHM_JOIN_RUN || sc->sc_bss.gen != gen))
			error = ENXIO;
		MTHM_UNLOCK(sc);
		if (error != 0)
			mthm_leave(sc, "port not secured");
		left = error != 0;
	}
	MTHM_SX_UNLOCK(sc);
	if (error != 0) {
		device_printf(MTHM_BUS(sc)->dev, "%s key %u not installed: "
		    "%d\n", kr.group ? "group" : "pairwise", kr.keyix, error);
		if (left) {
			mthm_net80211_start(sc);
			mthm_net80211_tx_flush(sc);
			mthm_net_join_kick_now(sc);
		}
		return (0);
	}
	return (hw ? 1 : mv->key_set(vap, k));
}

static int
mthm_key_alloc_cb(struct ieee80211vap *vap, struct ieee80211_key *k,
    ieee80211_keyix *keyix, ieee80211_keyix *rxkeyix)
{
	if (ieee80211_is_key_global(vap, k))
		*keyix = ieee80211_crypto_get_key_wepidx(vap, k);
	else if ((k->wk_flags & IEEE80211_KEY_GROUP) != 0)
		return (0);
	else
		*keyix = 0;
	*rxkeyix = *keyix;
	k->wk_flags &= ~(IEEE80211_KEY_NOIV | IEEE80211_KEY_NOMIC);
	if (k->wk_cipher->ic_cipher == IEEE80211_CIPHER_AES_CCM &&
	    (k->wk_flags & IEEE80211_KEY_SWCRYPT) == 0)
		k->wk_flags |= IEEE80211_KEY_NOIV | IEEE80211_KEY_NOMIC;
	else
		k->wk_flags |= IEEE80211_KEY_SWCRYPT | IEEE80211_KEY_SWMIC;
	return (1);
}

static int
mthm_key_delete_cb(struct ieee80211vap *vap, const struct ieee80211_key *k)
{
	struct mthm_softc *sc = vap->iv_ic->ic_softc;

	if ((k->wk_flags & IEEE80211_KEY_SWCRYPT) == 0 &&
	    k->wk_keyix != IEEE80211_KEYIX_NONE)
		mthm_key_delete(sc, ieee80211_is_key_global(vap, k),
		    k->wk_keyix);
	return (1);
}

static struct ieee80211vap *
mthm_vap_create(struct ieee80211com *ic, const char name[IFNAMSIZ], int unit,
    enum ieee80211_opmode opmode, int flags,
    const uint8_t bssid[IEEE80211_ADDR_LEN],
    const uint8_t mac[IEEE80211_ADDR_LEN])
{
	struct mthm_vap *mv;
	struct ieee80211vap *vap;
	struct mthm_softc *sc = ic->ic_softc;

	if (!TAILQ_EMPTY(&ic->ic_vaps) || opmode != IEEE80211_M_STA)
		return (NULL);
	mv = malloc(sizeof(*mv), M_MTHM, M_WAITOK | M_ZERO);
	vap = &mv->vap;
	if (ieee80211_vap_setup(ic, vap, name, unit, opmode,
	    flags & ~IEEE80211_CLONE_NOBEACONS, bssid) != 0) {
		free(mv, M_MTHM);
		return (NULL);
	}
	mv->newstate = vap->iv_newstate;
	vap->iv_newstate = mthm_newstate;
	mv->key_set = vap->iv_key_set;
	vap->iv_key_set = mthm_key_set_cb;
	if (sc->sc_hwcrypto) {
		vap->iv_key_alloc = mthm_key_alloc_cb;
		vap->iv_key_delete = mthm_key_delete_cb;
	}
	vap->iv_bmiss_max = 1;
	vap->iv_flags_ht &= ~(IEEE80211_FHT_AMPDU_RX | IEEE80211_FHT_AMPDU_TX |
	    IEEE80211_FHT_AMSDU_RX | IEEE80211_FHT_AMSDU_TX);
	ieee80211_vap_attach(vap, ieee80211_media_change,
	    ieee80211_media_status, mac);
	ic->ic_opmode = opmode;
	return (vap);
}

static void
mthm_vap_delete(struct ieee80211vap *vap)
{
	struct ieee80211com *ic = vap->iv_ic;
	struct mthm_softc *sc = ic->ic_softc;
	struct mthm_pci *b = MTHM_BUS(sc);
	enum ieee80211_state state;

	ieee80211_stop(vap);
	for (u_int n = MTHM_STOP_WAIT_MS / MTHM_STOP_POLL_MS; n > 0; n--) {
		IEEE80211_LOCK(ic);
		state = vap->iv_state;
		IEEE80211_UNLOCK(ic);
		if (state == IEEE80211_S_INIT)
			break;
		pause_sbt("mthmst", mstosbt(MTHM_STOP_POLL_MS), 0, 0);
	}
	MTHM_LOCK(sc);
	b->deleting = true;
	MTHM_UNLOCK(sc);
	MTHM_SX_LOCK(sc);
	mthm_net_down(sc);
	MTHM_SX_UNLOCK(sc);
	mthm_pci_scan_sync(sc);
	MTHM_LOCK(sc);
	mbufq_drain(&b->rxq);
	mbufq_drain(&b->unitq);
	while (b->busy != 0)
		msleep(&b->busy, &sc->sc_mtx, 0, "mthmq", 0);
	MTHM_UNLOCK(sc);
	mthm_net_tx_purge(sc);
	ieee80211_vap_detach(vap);
	MTHM_LOCK(sc);
	b->deleting = false;
	MTHM_UNLOCK(sc);
	free(vap, M_MTHM);
}

void
mthm_net80211_attach(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211com *ic = &b->ic;
	struct mthm_caps caps;

	if (b->net_attached)
		return;
	MTHM_LOCK(sc);
	caps = sc->sc_caps;
	MTHM_UNLOCK(sc);
	if (!caps.valid) {
		device_printf(b->dev, "the firmware gave no capabilities, no "
		    "net80211 attachment\n");
		return;
	}
	mbufq_init(&b->rxq, MTHM_NRXD_DATA);
	mbufq_init(&b->unitq, MTHM_UNIT_MAX);
	mbufq_init(&b->sndq, MTHM_SNDQ_MAX);
	mbufq_init(&b->txdoneq, INT_MAX);
	TASK_INIT(&b->join_task, 0, mthm_net_join_task, sc);
	ic->ic_softc = sc;
	ic->ic_name = device_get_nameunit(b->dev);
	ic->ic_phytype = IEEE80211_T_OFDM;
	ic->ic_opmode = IEEE80211_M_STA;
	ic->ic_caps = IEEE80211_C_STA | IEEE80211_C_WPA |
	    IEEE80211_C_SHPREAMBLE | IEEE80211_C_SHSLOT | IEEE80211_C_WME;
	if (sc->sc_hwcrypto)
		ic->ic_cryptocaps = IEEE80211_CRYPTO_AES_CCM;
	ic->ic_txstream = ic->ic_rxstream = MAX(1, MIN(caps.phy.nss, 2));
	if (mthm_net_ht(sc, &caps))
		ic->ic_htcaps = IEEE80211_HTC_HT | IEEE80211_HTCAP_SMPS_OFF |
		    IEEE80211_HTCAP_SHORTGI20 | IEEE80211_HTCAP_MAXAMSDU_3839;
	ic->ic_flags_ext |= IEEE80211_FEXT_SCAN_OFFLOAD;
	IEEE80211_ADDR_COPY(ic->ic_macaddr, caps.macaddr);
	mthm_getradiocaps(ic, IEEE80211_CHAN_MAX, &ic->ic_nchans,
	    ic->ic_channels);

	ic->ic_vap_create = mthm_vap_create;
	ic->ic_vap_delete = mthm_vap_delete;
	ic->ic_parent = mthm_parent;
	ic->ic_transmit = mthm_transmit;
	ic->ic_scan_start = mthm_scan_start_ic;
	ic->ic_scan_end = mthm_scan_end_ic;
	ic->ic_set_channel = mthm_ic_nop;
	ic->ic_updateslot = mthm_updateslot;
	ic->ic_wme.wme_update = mthm_wme_update;
	ieee80211_ifattach(ic);
	ic->ic_raw_xmit = mthm_raw_xmit;
	ic->ic_getradiocaps = mthm_getradiocaps;
	ic->ic_setregdomain = mthm_setregdomain;
	ic->ic_scan_curchan = mthm_scan_curchan;
	ic->ic_scan_mindwell = mthm_scan_mindwell;
	ic->ic_update_mcast = mthm_ic_nop;
	ic->ic_update_promisc = mthm_ic_nop;

	MTHM_LOCK(sc);
	b->net_up = true;
	MTHM_UNLOCK(sc);
	b->net_attached = true;
	device_printf(b->dev, "net80211 attached, %d channels\n",
	    ic->ic_nchans);
	if (bootverbose)
		ieee80211_announce(ic);
}

void
mthm_net80211_detach(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (!b->net_attached)
		return;
	MTHM_LOCK(sc);
	b->net_up = false;
	mbufq_drain(&b->rxq);
	mbufq_drain(&b->unitq);
	while (b->busy != 0)
		msleep(&b->busy, &sc->sc_mtx, 0, "mthmq", 0);
	MTHM_UNLOCK(sc);
	taskqueue_drain(b->evtq, &b->join_task);
	ieee80211_ifdetach(&b->ic);
	b->net_attached = false;
}

void
mthm_net80211_stats(struct mthm_softc *sc, struct sbuf *sb)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211com *ic = &b->ic;
	struct ieee80211_stats st;
	struct ieee80211vap *vap;

	if (!b->net_attached) {
		sbuf_cat(sb, "no net80211");
		return;
	}
	IEEE80211_LOCK(ic);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap != NULL)
		st = vap->iv_stats;
	IEEE80211_UNLOCK(ic);
	if (vap == NULL) {
		sbuf_cat(sb, "no vap");
		return;
	}
	sbuf_printf(sb, "dup %u decap %u demicfail %u badkeyid %u wepfail "
	    "%u ccmpreplay %u ccmpformat %u unencrypted %u wrongbss %u "
	    "tooshort %u unauth %u amsdu_decap %u amsdu_tooshort %u "
	    "amsdu_split %u nobuf %u", st.is_rx_dup, st.is_rx_decap,
	    st.is_rx_demicfail, st.is_rx_badkeyid, st.is_rx_wepfail,
	    st.is_rx_ccmpreplay, st.is_rx_ccmpformat, st.is_rx_unencrypted,
	    st.is_rx_wrongbss, st.is_rx_tooshort, st.is_rx_unauth,
	    st.is_amsdu_decap, st.is_amsdu_tooshort, st.is_amsdu_split,
	    st.is_rx_nobuf);
}

void
mthm_net80211_suspend(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b->net_attached)
		ieee80211_suspend_all(&b->ic);
}

bool
mthm_net80211_vap_up(struct mthm_softc *sc, uint8_t *addr)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211vap *vap;
	bool up = false;

	MTHM_SX_ASSERT(sc);
	if (!b->net_attached)
		return (false);
	IEEE80211_LOCK(&b->ic);
	vap = TAILQ_FIRST(&b->ic.ic_vaps);
	if (vap != NULL && (if_getflags(vap->iv_ifp) & IFF_UP) != 0) {
		IEEE80211_ADDR_COPY(addr, vap->iv_myaddr);
		up = true;
	}
	IEEE80211_UNLOCK(&b->ic);
	return (up);
}

void
mthm_net80211_restore(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct ieee80211com *ic = &b->ic;
	struct ieee80211vap *vap;
	bool idle;

	if (!b->net_attached)
		return;
	IEEE80211_LOCK(ic);
	TAILQ_FOREACH(vap, &ic->ic_vaps, iv_next) {
		vap->iv_flags_ext &= ~IEEE80211_FEXT_RESUME;
		if ((if_getflags(vap->iv_ifp) & IFF_UP) != 0)
			ieee80211_start_locked(vap);
	}
	IEEE80211_UNLOCK(ic);
	MTHM_SX_LOCK(sc);
	IEEE80211_LOCK(ic);
	idle = ic->ic_nrunning == 0;
	IEEE80211_UNLOCK(ic);
	if (idle && !b->suspending)
		mthm_net_down(sc);
	MTHM_SX_UNLOCK(sc);
}
