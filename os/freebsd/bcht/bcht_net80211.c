/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/endian.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/sbuf.h>
#include <sys/socket.h>

#include <machine/bus.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include <dev/bhnd/bhnd.h>

#include "drivers/bcht/wifi/bcht.h"
#include "os/freebsd/bcht/bcht_bhnd.h"

#define	BCHT_RXQ_MAX	256
#define	BCHT_MTAG_RXTSF	0x62636874
#define	BCHT_BCN_APPIE	256
#define	BCHT_MTAG_ENCAP	0x62636875

struct bcht_vap {
	struct ieee80211vap	vap;
	int			(*newstate)(struct ieee80211vap *,
				    enum ieee80211_state, int);
	void			(*recv_mgmt)(struct ieee80211_node *,
				    struct mbuf *, int,
				    const struct ieee80211_rx_stats *, int,
				    int);
	struct mbuf		*bcn;
	struct timeval		 lograte;
	int			 logpps;
	int			 fail_ticks;
	u_int			 nfail;
};

struct bcht_node {
	struct ieee80211_node	ni;
	struct bcht_rc		rc;
	uint16_t		llid;
	uint16_t		plid;
};

#define	BCHT_NODE(ni)	((struct bcht_node *)(ni))

#define	BCHT_IBSS_RETRY		3
#define	BCHT_IBSS_FAILWIN	(60 * hz)

static MALLOC_DEFINE(M_BCHT_VAP, "bcht_vap", "bcht net80211 vap");

static void	bcht_ibss_fail(struct ieee80211vap *, int, bool);

static bool
bcht_beaconing(enum ieee80211_opmode opmode)
{
	return (opmode == IEEE80211_M_IBSS || opmode == IEEE80211_M_MBSS ||
	    opmode == IEEE80211_M_HOSTAP);
}

static bool
bcht_24g_mode(struct ieee80211vap *vap)
{
	struct ieee80211com *ic = vap->iv_ic;

	switch (vap->iv_des_mode) {
	case IEEE80211_MODE_AUTO:
		vap->iv_des_mode = isset(ic->ic_modecaps, IEEE80211_MODE_11NG) ?
		    IEEE80211_MODE_11NG : IEEE80211_MODE_11G;
		return (true);
	case IEEE80211_MODE_11B:
	case IEEE80211_MODE_11G:
	case IEEE80211_MODE_11NG:
		return (true);
	default:
		return (false);
	}
}

static const uint8_t bcht_chans_2g[] = {
	1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
};

static int
bcht_noise(struct bcht_softc *sc, u_int chan)
{
	int nf = 0;

	for (u_int c = 0; c < BCHT_NCORES; c++)
		nf += sc->sc_noise[bcht_rxgrp(chan)][c];
	return (nf / BCHT_NCORES);
}

void
bcht_bus_rx_input(struct bcht_softc *sc, const uint8_t *wh, size_t len,
    int rssi, u_int chan, const struct bcht_rxtsf *rt)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct ieee80211_rx_stats rxs;
	struct m_tag *mt;
	struct mbuf *m;
	uint32_t band = chan > 14 ? IEEE80211_CHAN_5GHZ : IEEE80211_CHAN_2GHZ;
	int nf;

	if (!b->net_up)
		return;
	if (len < sizeof(struct ieee80211_frame_min) || len > MJUMPAGESIZE) {
		sc->sc_stats.rx_drop++;
		return;
	}
	if (mbufq_full(&b->rxq)) {
		sc->sc_stats.rx_drop++;
		return;
	}
	if ((m = m_get2(len, M_NOWAIT, MT_DATA, M_PKTHDR)) == NULL) {
		sc->sc_stats.rx_drop++;
		return;
	}
	memcpy(mtod(m, void *), wh, len);
	m->m_len = m->m_pkthdr.len = len;

	nf = bcht_noise(sc, chan);
	memset(&rxs, 0, sizeof(rxs));
	rxs.r_flags = IEEE80211_R_NF | IEEE80211_R_RSSI | IEEE80211_R_IEEE |
	    IEEE80211_R_FREQ | IEEE80211_R_BAND;
	rxs.c_nf = nf;
	rxs.c_rssi = MAX(0, 2 * (rssi - nf));
	rxs.c_ieee = chan;
	rxs.c_freq = ieee80211_ieee2mhz(chan, band);
	rxs.c_band = band;
	if (rt != NULL && (mt = m_tag_alloc(BCHT_MTAG_RXTSF, 0, sizeof(*rt),
	    M_NOWAIT)) != NULL) {
		memcpy(mt + 1, rt, sizeof(*rt));
		m_tag_prepend(m, mt);
		rxs.r_flags |= IEEE80211_R_TSF64 | IEEE80211_R_TSF_START;
		rxs.c_rx_tsf = rt->tsf;
	}
	if (ieee80211_add_rx_params(m, &rxs) == 0 ||
	    mbufq_enqueue(&b->rxq, m) != 0) {
		sc->sc_stats.rx_drop++;
		m_freem(m);
	}
}

static void
bcht_flush_done(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	BCHT_LOCK(sc);
	if (--b->busy == 0)
		wakeup(&b->busy);
	BCHT_UNLOCK(sc);
}

void
bcht_bus_rx_flush(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct ieee80211com *ic = &b->ic;
	struct ieee80211_node *ni;
	struct mbuf *m;

	BCHT_LOCK(sc);
	b->busy++;
	BCHT_UNLOCK(sc);
	for (;;) {
		BCHT_LOCK(sc);
		m = mbufq_dequeue(&b->rxq);
		BCHT_UNLOCK(sc);
		if (m == NULL)
			break;
		ni = ieee80211_find_rxnode(ic,
		    mtod(m, struct ieee80211_frame_min *));
		if (ni != NULL) {
			(void)ieee80211_input_mimo(ni, m);
			ieee80211_free_node(ni);
		} else {
			(void)ieee80211_input_mimo_all(ic, m);
		}
	}
	bcht_flush_done(sc);
}

static bool
bcht_has_5g(struct bcht_softc *sc)
{
	switch (sc->sc_boardtype) {
	case 0xec:
	case 0xed:
	case 0x59b:
	case 0x5b7:
	case 0xef:
	case 0x5c6:
		return (false);
	}
	return (sc->sc_antswctl5g < 2 || sc->sc_antswctl5g > 4);
}

static void
bcht_getradiocaps(struct ieee80211com *ic, int maxchans, int *nchans,
    struct ieee80211_channel chans[])
{
	uint8_t bands[IEEE80211_MODE_BYTES];
	int n;

	memset(bands, 0, sizeof(bands));
	setbit(bands, IEEE80211_MODE_11B);
	setbit(bands, IEEE80211_MODE_11G);
	setbit(bands, IEEE80211_MODE_11NG);
	ieee80211_add_channel_list_2ghz(chans, maxchans, nchans,
	    bcht_chans_2g, nitems(bcht_chans_2g), bands, 0);
	if (!bcht_has_5g(ic->ic_softc))
		return;

	memset(bands, 0, sizeof(bands));
	setbit(bands, IEEE80211_MODE_11A);
	setbit(bands, IEEE80211_MODE_11NA);
	n = *nchans;
	ieee80211_add_channel_list_5ghz(chans, maxchans, nchans,
	    bcht_chans_5g, bcht_nchans_5g, bands, 0);
	for (; n < *nchans; n++)
		chans[n].ic_flags |= IEEE80211_CHAN_NOADHOC |
		    IEEE80211_CHAN_NOHOSTAP;
}

static void
bcht_cap_rates(struct ieee80211com *ic)
{
	struct ieee80211_rateset *rs = &ic->ic_sup_rates[IEEE80211_MODE_11G];
	int n = 0;

	for (int i = 0; i < rs->rs_nrates; i++)
		if ((rs->rs_rates[i] & IEEE80211_RATE_VAL) <= 48)
			rs->rs_rates[n++] = rs->rs_rates[i];
	rs->rs_nrates = n;
}

static void
bcht_set_channel_ic(struct ieee80211com *ic)
{
	struct bcht_softc *sc = ic->ic_softc;
	u_int chan = ieee80211_chan2ieee(ic, ic->ic_curchan);
	struct ieee80211vap *vap;
	bool up, restart;
	int error;

	if (chan > 14 && bcht_beaconing(ic->ic_opmode)) {
		device_printf(sc->sc_dev, "BSS tune to 5 GHz "
		    "channel %u\n", chan);
		BCHT_LOCK(sc);
		bcht_mac_fence(sc);
		BCHT_UNLOCK(sc);
		bcht_bus_tx_flush(sc);
		error = EINVAL;
		restart = true;
	} else {
		BCHT_LOCK(sc);
		up = sc->sc_up;
		if ((error = bcht_set_channel(sc, chan)) != 0)
			device_printf(sc->sc_dev,
			    "cannot tune to channel %u\n", chan);
		restart = up && !sc->sc_up;
		BCHT_UNLOCK(sc);
		bcht_bus_tx_flush(sc);
	}
	if (!restart)
		return;
	IEEE80211_LOCK(ic);
	vap = TAILQ_FIRST(&ic->ic_vaps);
	if (vap != NULL && bcht_beaconing(vap->iv_opmode))
		bcht_ibss_fail(vap, error, true);
	else
		ieee80211_restart_all(ic);
	IEEE80211_UNLOCK(ic);
}

static void
bcht_ic_nop(struct ieee80211com *ic)
{
}

static void
bcht_parent(struct ieee80211com *ic)
{
	struct bcht_softc *sc = ic->ic_softc;
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct ieee80211vap *vap;
	bool run;
	u_int st;
	int error = 0;

	BCHT_LOCK(sc);
	run = ic->ic_nrunning > 0 && !b->deleting;
	st = bcht_chip_state(sc);
	if (run && st != BCHT_CHIP_UP)
		error = bcht_chip_event(sc, BCHT_CHIP_START);
	else if (!run && st == BCHT_CHIP_UP)
		error = bcht_chip_event(sc, BCHT_CHIP_STOP);
	BCHT_UNLOCK(sc);
	bcht_bus_tx_flush(sc);
	if (run && error == 0)
		ieee80211_start_all(ic);
	else if (run && (vap = TAILQ_FIRST(&ic->ic_vaps)) != NULL)
		ieee80211_stop(vap);
}

static bool
bcht_tx_ratectl(struct mbuf *m)
{
	struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);

	return (IEEE80211_IS_DATA(wh) && (m->m_flags & M_EAPOL) == 0 &&
	    !IEEE80211_IS_MULTICAST(wh->i_addr1));
}

static const uint8_t bcht_mcs_legacy[8] =
    { 12, 24, 36, 48, 72, 96, 108, 108 };

static u_int
bcht_rc_rates(struct ieee80211_node *ni, uint8_t *r)
{
	const struct ieee80211_rateset *rs = &ni->ni_rates;
	u_int fmt = BCHT_PHYC_FMT_CCK, n = 0, v;

	if (ni->ni_chan != IEEE80211_CHAN_ANYC &&
	    IEEE80211_IS_CHAN_5GHZ(ni->ni_chan))
		fmt = BCHT_PHYC_FMT_OFDM;

	if (ieee80211_ht_check_tx_ht(ni)) {
		for (int i = 0; i < ni->ni_htrates.rs_nrates; i++)
			if (ni->ni_htrates.rs_rates[i] <= 7 && n < BCHT_RC_MAX)
				r[n++] = BCHT_RATE_MCS |
				    ni->ni_htrates.rs_rates[i];
		return (n);
	}
	for (int i = 0; i < rs->rs_nrates; i++)
		if (bcht_rate_fmt(rs->rs_rates[i] & IEEE80211_RATE_VAL) ==
		    BCHT_PHYC_FMT_OFDM)
			fmt = BCHT_PHYC_FMT_OFDM;
	for (int i = 0; i < rs->rs_nrates; i++) {
		v = rs->rs_rates[i] & IEEE80211_RATE_VAL;
		if (bcht_rate_fmt(v) == fmt && n < BCHT_RC_MAX &&
		    (fmt != BCHT_PHYC_FMT_OFDM || v <= 48))
			r[n++] = v;
	}
	return (n);
}

static struct ieee80211_node *
bcht_node_alloc(struct ieee80211vap *vap __unused,
    const uint8_t mac[IEEE80211_ADDR_LEN] __unused)
{
	return (malloc(sizeof(struct bcht_node), M_80211_NODE,
	    M_NOWAIT | M_ZERO));
}

static void
bcht_newassoc(struct ieee80211_node *ni, int isnew __unused)
{
	struct bcht_softc *sc = ni->ni_ic->ic_softc;

	BCHT_LOCK(sc);
	BCHT_NODE(ni)->rc.gen = 0;
	BCHT_UNLOCK(sc);
}

static struct bcht_rc *
bcht_node_rc(struct bcht_softc *sc, struct ieee80211_node *ni)
{
	struct bcht_node *bn = BCHT_NODE(ni);
	uint8_t rates[BCHT_RC_MAX];

	if (ni->ni_vap->iv_opmode == IEEE80211_M_MBSS &&
	    ni->ni_mlstate != IEEE80211_NODE_MESH_ESTABLISHED) {
		bn->rc.gen = 0;
		return (NULL);
	}
	if (bn->rc.gen == 0 || bn->llid != ni->ni_mllid ||
	    bn->plid != ni->ni_mlpid) {
		bn->llid = ni->ni_mllid;
		bn->plid = ni->ni_mlpid;
		bcht_rc_init(sc, &bn->rc, rates, bcht_rc_rates(ni, rates));
	}
	return (&bn->rc);
}

struct bcht_dump {
	struct bcht_softc	*sc;
	struct sbuf		*sb;
	bool			 any;
};

static void
bcht_node_dump(void *arg, struct ieee80211_node *ni)
{
	struct bcht_dump *d = arg;
	struct sbuf *sb = d->sb;
	struct bcht_rc rc;

	BCHT_LOCK(d->sc);
	rc = BCHT_NODE(ni)->rc;
	BCHT_UNLOCK(d->sc);
	if (rc.gen == 0)
		return;
	sbuf_printf(sb, "%s%6D:", d->any ? "\n" : "", ni->ni_macaddr, ":");
	d->any = true;
	for (u_int i = 0; i < rc.n; i++)
		sbuf_printf(sb, " %u:%u%s", rc.rate[i], rc.prob[i],
		    i == rc.cur ? "*" : "");
}

int
bcht_net80211_rc_dump(struct bcht_softc *sc, struct sbuf *sb)
{
	struct bcht_dump d = { sc, sb, false };

	return (ieee80211_iterate_nodes_vap(&BCHT_BUS(sc)->ic.ic_sta, NULL,
	    bcht_node_dump, &d));
}

static u_int
bcht_peer_rate(struct ieee80211_node *ni, u_int base)
{
	u_int r = 0, v;

	for (int i = 0; i < ni->ni_rates.rs_nrates; i++) {
		v = ni->ni_rates.rs_rates[i] & IEEE80211_RATE_VAL;
		if (bcht_rate_fmt(v) == BCHT_PHYC_FMT_OFDM && (r == 0 || v < r))
			r = v;
	}
	return (r != 0 ? r : base);
}

void
bcht_bus_tx_done(struct bcht_softc *sc, void *cookie, bool ok, u_int rate,
    u_int fbrate, u_int tries, u_int rcgen)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct mbuf *m = cookie;
	struct bcht_rc *rc;

	if (tries != 0 && sc->sc_data_rate == 0 && bcht_tx_ratectl(m)) {
		rc = &BCHT_NODE((struct ieee80211_node *)m->m_pkthdr.rcvif)->rc;
		if (rcgen != 0 && rc->gen == rcgen)
			bcht_rc_txs(sc, rc, rate, fbrate, tries, ok);
	}
	(void)mbufq_enqueue(ok ? &b->txdone_ok : &b->txdone_fail, m);
}

void
bcht_bus_tx_suppr(struct bcht_softc *sc, void *cookie)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	(void)mbufq_enqueue(&b->txdone_ps, cookie);
}

static bool
bcht_requeue_ps(struct ieee80211_node *ni, struct mbuf *m)
{
	struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);

	if (ni->ni_vap->iv_opmode != IEEE80211_M_HOSTAP ||
	    (ni->ni_flags & IEEE80211_NODE_PWR_MGT) == 0 ||
	    (m->m_flags & M_ENCAP) == 0 || !IEEE80211_IS_DATA(wh) ||
	    ((wh->i_fc[1] & IEEE80211_FC1_PROTECTED) != 0 &&
	    m_tag_locate(m, BCHT_MTAG_ENCAP, 0, NULL) == NULL))
		return (false);
	(void)ieee80211_pwrsave(ni, m);
	return (true);
}

void
bcht_bus_tx_flush(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct ieee80211_node *ni;
	struct mbuf *m;
	int status;

	BCHT_LOCK(sc);
	b->busy++;
	BCHT_UNLOCK(sc);
	for (;;) {
		BCHT_LOCK(sc);
		status = 0;
		if ((m = mbufq_dequeue(&b->txdone_ok)) == NULL) {
			m = mbufq_dequeue(&b->txdone_fail);
			status = 1;
		}
		if (m == NULL && (m = mbufq_dequeue(&b->txdone_ps)) != NULL)
			status = 2;
		BCHT_UNLOCK(sc);
		if (m == NULL)
			break;
		ni = (struct ieee80211_node *)m->m_pkthdr.rcvif;
		if (status != 2 || !bcht_requeue_ps(ni, m))
			ieee80211_tx_complete(ni, m, status != 0);
	}
	bcht_flush_done(sc);
}

static int
bcht_tx_start(struct bcht_softc *sc, struct ieee80211_node *ni,
    struct mbuf *m)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);
	u_int fifo = BCHT_TXQ_MGMT, base, rate, fbrate, rcgen = 0;
	struct bcht_rc *rc;
	struct m_tag *mt;
	bool data, psovr;
	int error;

	if (IEEE80211_QOS_HAS_SEQ(wh))
		fifo = bcht_ac2fifo[M_WME_GETAC(m) & 3];
	data = bcht_tx_ratectl(m);
	psovr = (m->m_flags & M_PWR_SAV) != 0 &&
	    ni->ni_vap->iv_opmode == IEEE80211_M_HOSTAP &&
	    (ni->ni_flags & IEEE80211_NODE_PWR_MGT) != 0;
	if (data && !IEEE80211_QOS_HAS_SEQ(wh))
		fifo = bcht_ac2fifo[WME_AC_BE];

	if ((wh->i_fc[1] & IEEE80211_FC1_PROTECTED) != 0 &&
	    m_tag_locate(m, BCHT_MTAG_ENCAP, 0, NULL) == NULL) {
		if (ieee80211_crypto_encap(ni, m) == NULL)
			return (EIO);
		if ((mt = m_tag_alloc(BCHT_MTAG_ENCAP, 0, 0, M_NOWAIT)) != NULL)
			m_tag_prepend(m, mt);
	}
	if (m->m_pkthdr.len > BCHT_TXBUF_STRIDE - BCHT_TXH_LEN -
	    BCHT_PLCP_LEN)
		return (EMSGSIZE);
	BCHT_LOCK(sc);
	base = rate = fbrate = BCHT_IS5G(sc) ? 12 : 2;
	if (data) {
		rate = sc->sc_data_rate;
		fbrate = 0;
		if (BCHT_IS5G(sc) && bcht_rate_fmt(rate) == BCHT_PHYC_FMT_CCK)
			rate = 0;
		rc = bcht_node_rc(sc, ni);
		if (rate == 0 && rc == NULL)
			rate = fbrate = bcht_peer_rate(ni, base);
		else if (rate == 0 && (rate = bcht_rc_pick(rc, &fbrate)) == 0)
			rate = fbrate = base;
		else if (fbrate != 0)
			rcgen = rc->gen;
		if (fbrate == 0)
			fbrate = rc != NULL ? bcht_rc_fbrate(rc, rate) : rate;
		if (ni->ni_vap->iv_opmode == IEEE80211_M_MBSS &&
		    (rate & BCHT_RATE_MCS) != 0)
			ieee80211_node_set_txrate_dot11rate(ni,
			    bcht_mcs_legacy[rate & 7]);
		else
			ieee80211_node_set_txrate_dot11rate(ni, rate);
	}
	m_copydata(m, 0, m->m_pkthdr.len, b->txscratch);
	if (psovr && (m->m_flags & M_ENCAP) != 0 && IEEE80211_IS_DATA(wh)) {
		wh = (struct ieee80211_frame *)b->txscratch;
		if ((m->m_flags & M_MORE_DATA) != 0)
			wh->i_fc[1] |= IEEE80211_FC1_MORE_DATA;
		else
			wh->i_fc[1] &= ~IEEE80211_FC1_MORE_DATA;
	}
	error = bcht_tx_frame(sc, fifo, rate, fbrate, b->txscratch,
	    m->m_pkthdr.len, m, rcgen, psovr);
	BCHT_UNLOCK(sc);
	return (error);
}

static int
bcht_transmit(struct ieee80211com *ic, struct mbuf *m)
{
	return (bcht_tx_start(ic->ic_softc,
	    (struct ieee80211_node *)m->m_pkthdr.rcvif, m));
}

static int
bcht_raw_xmit(struct ieee80211_node *ni, struct mbuf *m,
    const struct ieee80211_bpf_params *params)
{
	int error;

	error = bcht_tx_start(ni->ni_ic->ic_softc, ni, m);
	if (error != 0)
		m_freem(m);
	return (error);
}

static int
bcht_wme_update(struct ieee80211com *ic)
{
	struct bcht_softc *sc = ic->ic_softc;
	struct chanAccParams chp;

	ieee80211_wme_ic_getparams(ic, &chp);
	BCHT_LOCK(sc);
	if (sc->sc_up && bcht_mac_suspend(sc) == 0) {
		for (u_int ac = 0; ac < WME_NUM_AC; ac++) {
			const struct wmeParams *w = &chp.cap_wmeParams[ac];

			bcht_edcf(sc, ac, w->wmep_aifsn, w->wmep_logcwmin,
			    w->wmep_logcwmax, w->wmep_txopLimit);
		}
		bcht_mhf(sc, BCHT_MHF1, BCHT_MHF1_WME, BCHT_MHF1_WME);
		W2(sc, BCHT_IHR_688, R2(sc, BCHT_IHR_688) | 0x4);
		bcht_mac_enable(sc);
	}
	BCHT_UNLOCK(sc);
	return (0);
}

static void
bcht_ibss_fail(struct ieee80211vap *vap, int error, bool down)
{
	struct bcht_vap *bv = (struct bcht_vap *)vap;
	struct ieee80211com *ic = vap->iv_ic;
	struct bcht_softc *sc = ic->ic_softc;

	IEEE80211_LOCK_ASSERT(ic);
	if (ticks - bv->fail_ticks > BCHT_IBSS_FAILWIN) {
		bv->nfail = 0;
		bv->fail_ticks = ticks;
	}
	if (down && ++bv->nfail <= BCHT_IBSS_RETRY) {
		device_printf(sc->sc_dev, "IBSS setup: error %d, restarting\n",
		    error);
		ieee80211_restart_all(ic);
	} else {
		device_printf(sc->sc_dev, "IBSS setup: error %d, stopping %s\n",
		    error, if_name(vap->iv_ifp));
		ieee80211_stop_locked(vap);
	}
}

static int
bcht_ibss_run(struct ieee80211vap *vap)
{
	struct bcht_vap *bv = (struct bcht_vap *)vap;
	struct ieee80211com *ic = vap->iv_ic;
	struct bcht_softc *sc = ic->ic_softc;
	struct ieee80211_node *ni = vap->iv_bss;
	int error = ENOMEM;
	u_int flags = 0;
	int room = 0;
	bool up;

	IEEE80211_LOCK_ASSERT(ic);
	if (vap->iv_opmode == IEEE80211_M_MBSS)
		flags = BCHT_BSS_MESH;
	else if (vap->iv_opmode == IEEE80211_M_HOSTAP) {
		flags = BCHT_BSS_AP;
		if ((vap->iv_flags & IEEE80211_F_HIDESSID) != 0)
			flags |= BCHT_BSS_CLOSED;
		if (vap->iv_dtim_period != BCHT_AP_DTIM) {
			device_printf(sc->sc_dev, "%s: DTIM period %u, using "
			    "%u\n", if_name(vap->iv_ifp), vap->iv_dtim_period,
			    BCHT_AP_DTIM);
			vap->iv_dtim_period = BCHT_AP_DTIM;
		}
	}
	bv->bcn = ieee80211_beacon_alloc(ni);
	if (bv->bcn != NULL && vap->iv_opmode == IEEE80211_M_HOSTAP) {
		room = BCHT_TPL_MAX - BCHT_PLCP_LEN - bv->bcn->m_len -
		    BCHT_BCN_APPIE;
		if (vap->iv_appie_beacon != NULL)
			room += vap->iv_appie_beacon->ie_len;
		if (room < 0)
			error = EMSGSIZE;
		else if (vap->iv_max_aid > 8 * (room + 1))
			vap->iv_max_aid = 8 * (room + 1);
	}
	BCHT_LOCK(sc);
	if (bv->bcn != NULL && room >= 0 &&
	    (error = bcht_bcn_set(sc, mtod(bv->bcn, uint8_t *),
	    bv->bcn->m_len)) == 0)
		error = bcht_ibss_start(sc, ni->ni_bssid,
		    ieee80211_chan2ieee(ic, ni->ni_chan), ni->ni_intval,
		    vap->iv_opmode != IEEE80211_M_IBSS ? 0 :
		    le64toh(ni->ni_tstamp.tsf), flags);
	up = sc->sc_up;
	BCHT_UNLOCK(sc);
	if (error == 0) {
		bv->nfail = 0;
		return (0);
	}
	m_freem(bv->bcn);
	bv->bcn = NULL;
	bcht_ibss_fail(vap, error, !up);
	return (error);
}

static int
bcht_newstate(struct ieee80211vap *vap, enum ieee80211_state nstate, int arg)
{
	struct bcht_vap *bv = (struct bcht_vap *)vap;
	struct ieee80211com *ic = vap->iv_ic;
	struct bcht_softc *sc = ic->ic_softc;
	static const uint8_t zero[IEEE80211_ADDR_LEN];
	static const uint8_t ofdm[8] = { 12, 18, 24, 36, 48, 72, 96, 108 };
	const struct ieee80211_rateset *rs;
	uint8_t bssid[IEEE80211_ADDR_LEN];
	u_int basic = 0, bsschan = 0;
	bool down;
	int error;

	if (vap->iv_opmode == IEEE80211_M_HOSTAP && nstate == IEEE80211_S_CSA)
		return (EOPNOTSUPP);
	if (bcht_beaconing(vap->iv_opmode) && nstate != IEEE80211_S_INIT &&
	    (!bcht_24g_mode(vap) || (vap->iv_des_chan != IEEE80211_CHAN_ANYC &&
	    IEEE80211_IS_CHAN_5GHZ(vap->iv_des_chan)))) {
		device_printf(sc->sc_dev, "%s: no IBSS, mesh or AP on 5 GHz\n",
		    if_name(vap->iv_ifp));
		return (EINVAL);
	}
	if (bcht_beaconing(vap->iv_opmode)) {
		m_freem(bv->bcn);
		bv->bcn = NULL;
		BCHT_LOCK(sc);
		down = sc->sc_up;
		bcht_ibss_stop(sc);
		down = down && !sc->sc_up;
		BCHT_UNLOCK(sc);
		if (down) {
			bcht_ibss_fail(vap, ETIMEDOUT, true);
			if (nstate == IEEE80211_S_RUN)
				return (ETIMEDOUT);
		}
	}
	if (nstate == IEEE80211_S_AUTH || nstate == IEEE80211_S_ASSOC ||
	    nstate == IEEE80211_S_RUN)
		IEEE80211_ADDR_COPY(bssid, vap->iv_bss->ni_bssid);
	else
		IEEE80211_ADDR_COPY(bssid, zero);
	if (nstate == IEEE80211_S_RUN) {
		bsschan = ieee80211_chan2ieee(ic, vap->iv_bss->ni_chan);
		rs = &vap->iv_bss->ni_rates;
		for (int i = 0; i < rs->rs_nrates; i++)
			for (u_int j = 0; j < nitems(ofdm); j++)
				if (rs->rs_rates[i] ==
				    (IEEE80211_RATE_BASIC | ofdm[j]))
					basic |= 1u << j;
	}
	IEEE80211_UNLOCK(ic);
	BCHT_LOCK(sc);
	if (sc->sc_up)
		bcht_set_addrmatch(sc, 3, bssid);
	bcht_bss_rates(sc, bsschan, basic);
	bcht_coex_assoc(sc, bssid, nstate == IEEE80211_S_RUN &&
	    vap->iv_opmode == IEEE80211_M_STA);
	BCHT_UNLOCK(sc);
	IEEE80211_LOCK(ic);
	error = bv->newstate(vap, nstate, arg);
	if (error == 0 && nstate == IEEE80211_S_RUN &&
	    bcht_beaconing(vap->iv_opmode))
		error = bcht_ibss_run(vap);
	return (error);
}

static void
bcht_update_beacon(struct ieee80211vap *vap, int item)
{
	struct bcht_vap *bv = (struct bcht_vap *)vap;
	struct ieee80211com *ic = vap->iv_ic;
	struct bcht_softc *sc = ic->ic_softc;
	int error;

	if (item == IEEE80211_BEACON_CSA &&
	    vap->iv_opmode == IEEE80211_M_HOSTAP)
		return;
	IEEE80211_LOCK(ic);
	if (bv->bcn != NULL) {
		setbit(vap->iv_bcn_off.bo_flags, item);
		ieee80211_beacon_update(vap->iv_bss, bv->bcn, 0);
		BCHT_LOCK(sc);
		error = bcht_bcn_update(sc, mtod(bv->bcn, uint8_t *),
		    bv->bcn->m_len);
		if (error != 0)
			sc->sc_stats.bcn_fail++;
		BCHT_UNLOCK(sc);
		if (error != 0 && ppsratecheck(&bv->lograte, &bv->logpps, 1))
			device_printf(sc->sc_dev, "beacon of %d bytes not "
			    "updated: error %d\n", bv->bcn->m_len, error);
	}
	IEEE80211_UNLOCK(ic);
}

static bool
bcht_merge_valid(struct ieee80211vap *vap, u_int gen, u_int chan)
{
	struct bcht_softc *sc = vap->iv_ic->ic_softc;
	bool ok;

	BCHT_LOCK(sc);
	ok = sc->sc_up && sc->sc_ibss && sc->sc_bss_gen == gen;
	BCHT_UNLOCK(sc);
	return (ok && vap->iv_state == IEEE80211_S_RUN &&
	    chan == ieee80211_chan2ieee(vap->iv_ic, vap->iv_bss->ni_chan));
}

static void
bcht_recv_mgmt(struct ieee80211_node *ni, struct mbuf *m, int subtype,
    const struct ieee80211_rx_stats *rxs, int rssi, int nf)
{
	struct ieee80211vap *vap = ni->ni_vap;
	struct bcht_vap *bv = (struct bcht_vap *)vap;
	struct ieee80211com *ic = vap->iv_ic;
	const struct ieee80211_frame *wh;
	const struct bcht_rxtsf *rt;
	struct ieee80211_node *peer;
	const uint8_t *frm;
	struct m_tag *mt;
	uint64_t ts;

	bv->recv_mgmt(ni, m, subtype, rxs, rssi, nf);
	if (subtype != IEEE80211_FC0_SUBTYPE_BEACON || rxs == NULL ||
	    m->m_len < (int)sizeof(*wh) + 12 ||
	    (mt = m_tag_locate(m, BCHT_MTAG_RXTSF, 0, NULL)) == NULL)
		return;
	rt = (const struct bcht_rxtsf *)(mt + 1);
	wh = mtod(m, const struct ieee80211_frame *);
	frm = (const uint8_t *)(wh + 1);
	ts = le64dec(frm);
	if ((le16dec(frm + 10) & IEEE80211_CAPINFO_IBSS) == 0 ||
	    ts <= rt->tsf + rt->air ||
	    !bcht_merge_valid(vap, rt->gen, rxs->c_ieee))
		return;
	peer = ieee80211_find_vap_node(&ic->ic_sta, vap, wh->i_addr2);
	if (peer == NULL)
		return;
	IEEE80211_LOCK(ic);
	if (IEEE80211_ADDR_EQ(peer->ni_bssid, wh->i_addr3) &&
	    ieee80211_ibss_merge_check(peer) &&
	    bcht_merge_valid(vap, rt->gen, rxs->c_ieee)) {
		peer->ni_tstamp.tsf = htole64(ts);
		(void)ieee80211_ibss_merge(peer);
	}
	IEEE80211_UNLOCK(ic);
	ieee80211_free_node(peer);
}

static int
bcht_media_change(if_t ifp)
{
	struct ieee80211vap *vap = if_getsoftc(ifp);
	struct ieee80211com *ic = vap->iv_ic;
	uint16_t old;
	int error;

	IEEE80211_LOCK(ic);
	old = vap->iv_des_mode;
	if ((error = ieee80211_media_change(ifp)) == 0 &&
	    !bcht_24g_mode(vap)) {
		vap->iv_des_mode = old;
		error = EINVAL;
	}
	IEEE80211_UNLOCK(ic);
	return (error);
}

static int
bcht_vap_ioctl(struct ifnet *ifp, u_long cmd, caddr_t data)
{
	struct ieee80211vap *vap = if_getsoftc(ifp);
	const struct ieee80211req *ireq = (const struct ieee80211req *)data;

	if (cmd == SIOCS80211 && vap->iv_opmode == IEEE80211_M_HOSTAP &&
	    ((ireq->i_type == IEEE80211_IOC_DOTH && ireq->i_val != 0) ||
	    ireq->i_type == IEEE80211_IOC_CHANSWITCH))
		return (EOPNOTSUPP);
	if (cmd == SIOCS80211 && ireq->i_type == IEEE80211_IOC_APPIE &&
	    (ireq->i_val & IEEE80211_FC0_SUBTYPE_MASK) ==
	    IEEE80211_FC0_SUBTYPE_BEACON) {
		if (ireq->i_len > BCHT_BCN_APPIE)
			return (EINVAL);
		if (ireq->i_len != 0 && vap->iv_state == IEEE80211_S_RUN &&
		    vap->iv_appie_beacon == NULL)
			return (EINVAL);
	}
	return (ieee80211_ioctl(ifp, cmd, data));
}

static struct ieee80211vap *
bcht_vap_create(struct ieee80211com *ic, const char name[IFNAMSIZ], int unit,
    enum ieee80211_opmode opmode, int flags,
    const uint8_t bssid[IEEE80211_ADDR_LEN],
    const uint8_t mac[IEEE80211_ADDR_LEN])
{
	struct bcht_softc *sc = ic->ic_softc;
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct bcht_vap *bv;
	struct ieee80211vap *vap;

	if (opmode != IEEE80211_M_STA && !bcht_beaconing(opmode) &&
	    opmode != IEEE80211_M_MONITOR)
		return (NULL);
	if (opmode == IEEE80211_M_HOSTAP &&
	    (ic->ic_caps & IEEE80211_C_HOSTAP) == 0)
		return (NULL);
	BCHT_LOCK(sc);
	if (!b->net_up || b->creating || !TAILQ_EMPTY(&ic->ic_vaps)) {
		BCHT_UNLOCK(sc);
		return (NULL);
	}
	b->creating = true;
	BCHT_UNLOCK(sc);
	vap = NULL;
	if (bcht_fw_load(sc) != 0)
		goto done;
	bv = malloc(sizeof(*bv), M_BCHT_VAP, M_WAITOK | M_ZERO);
	vap = &bv->vap;
	if (ieee80211_vap_setup(ic, vap, name, unit, opmode, flags,
	    bssid) != 0) {
		free(bv, M_BCHT_VAP);
		vap = NULL;
		goto done;
	}
	BCHT_LOCK(sc);
	sc->sc_ibss_vap = bcht_beaconing(opmode);
	memcpy(sc->sc_macaddr, mac, IEEE80211_ADDR_LEN);
	if (sc->sc_up)
		bcht_set_addrmatch(sc, 0, mac);
	BCHT_UNLOCK(sc);
	bv->newstate = vap->iv_newstate;
	vap->iv_newstate = bcht_newstate;
	if (bcht_beaconing(opmode)) {
		if (opmode == IEEE80211_M_HOSTAP)
			vap->iv_flags &= ~IEEE80211_F_DOTH;
		vap->iv_update_beacon = bcht_update_beacon;
		(void)bcht_24g_mode(vap);
	}
	if (opmode == IEEE80211_M_IBSS) {
		bv->recv_mgmt = vap->iv_recv_mgmt;
		vap->iv_recv_mgmt = bcht_recv_mgmt;
	}
	if (opmode == IEEE80211_M_HOSTAP)
		if_setioctlfn(vap->iv_ifp, bcht_vap_ioctl);
	ieee80211_vap_attach(vap, bcht_beaconing(opmode) ? bcht_media_change :
	    ieee80211_media_change, ieee80211_media_status, mac);
	ic->ic_opmode = opmode;
done:
	BCHT_LOCK(sc);
	b->creating = false;
	BCHT_UNLOCK(sc);
	return (vap);
}

static void
bcht_quiesce(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	BCHT_LOCK(sc);
	if (bcht_chip_state(sc) == BCHT_CHIP_UP)
		(void)bcht_chip_event(sc, BCHT_CHIP_STOP);
	BCHT_UNLOCK(sc);
	bcht_bus_tx_flush(sc);
	bcht_bus_rx_flush(sc);
	BCHT_LOCK(sc);
	while (b->busy != 0)
		msleep(&b->busy, &sc->sc_mtx, 0, "bchtq", 0);
	BCHT_UNLOCK(sc);
}

static void
bcht_vap_delete(struct ieee80211vap *vap)
{
	struct bcht_softc *sc = vap->iv_ic->ic_softc;
	struct bcht_bhnd *b = BCHT_BUS(sc);

	BCHT_LOCK(sc);
	b->deleting = true;
	BCHT_UNLOCK(sc);
	ieee80211_stop(vap);
	bcht_quiesce(sc);
	ieee80211_vap_detach(vap);
	BCHT_LOCK(sc);
	b->deleting = false;
	sc->sc_ibss_vap = false;
	memcpy(sc->sc_macaddr, vap->iv_ic->ic_macaddr, IEEE80211_ADDR_LEN);
	if (sc->sc_up)
		bcht_set_addrmatch(sc, 0, sc->sc_macaddr);
	BCHT_UNLOCK(sc);
	m_freem(((struct bcht_vap *)vap)->bcn);
	free(vap, M_BCHT_VAP);
}

int
bcht_net80211_attach(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct ieee80211com *ic = &b->ic;

	mbufq_init(&b->rxq, BCHT_RXQ_MAX);
	mbufq_init(&b->txdone_ok, BCHT_NTXD * BCHT_NTXQ);
	mbufq_init(&b->txdone_fail, BCHT_NTXD * BCHT_NTXQ);
	mbufq_init(&b->txdone_ps, BCHT_NTXD * BCHT_NTXQ);
	ic->ic_softc = sc;
	ic->ic_name = device_get_nameunit(sc->sc_dev);
	ic->ic_phytype = IEEE80211_T_OFDM;
	ic->ic_opmode = IEEE80211_M_STA;
	ic->ic_caps = IEEE80211_C_STA | IEEE80211_C_IBSS | IEEE80211_C_HOSTAP |
	    IEEE80211_C_MBSS | IEEE80211_C_MONITOR | IEEE80211_C_WPA |
	    IEEE80211_C_WME;
	ic->ic_txstream = 1;
	ic->ic_rxstream = 1;
	ic->ic_htcaps = IEEE80211_HTC_HT | IEEE80211_HTCAP_SMPS_OFF |
	    IEEE80211_HTCAP_MAXAMSDU_3839;
	IEEE80211_ADDR_COPY(ic->ic_macaddr, sc->sc_macaddr);
	bcht_getradiocaps(ic, IEEE80211_CHAN_MAX, &ic->ic_nchans,
	    ic->ic_channels);

	ieee80211_ifattach(ic);
	bcht_cap_rates(ic);
	ic->ic_getradiocaps = bcht_getradiocaps;
	ic->ic_set_channel = bcht_set_channel_ic;
	ic->ic_scan_start = bcht_ic_nop;
	ic->ic_scan_end = bcht_ic_nop;
	ic->ic_update_mcast = bcht_ic_nop;
	ic->ic_update_promisc = bcht_ic_nop;
	ic->ic_parent = bcht_parent;
	ic->ic_transmit = bcht_transmit;
	ic->ic_raw_xmit = bcht_raw_xmit;
	ic->ic_vap_create = bcht_vap_create;
	ic->ic_vap_delete = bcht_vap_delete;
	ic->ic_wme.wme_update = bcht_wme_update;
	ic->ic_node_alloc = bcht_node_alloc;
	ic->ic_newassoc = bcht_newassoc;

	BCHT_LOCK(sc);
	b->net_up = true;
	BCHT_UNLOCK(sc);
	if (bootverbose)
		ieee80211_announce(ic);
	return (0);
}

void
bcht_net80211_detach(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	if (b->ic.ic_softc == NULL)
		return;
	BCHT_LOCK(sc);
	b->net_up = false;
	BCHT_UNLOCK(sc);
	ieee80211_ifdetach(&b->ic);
	mbufq_drain(&b->rxq);
	b->ic.ic_softc = NULL;
}
