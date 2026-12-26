/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/endian.h>
#include <sys/kernel.h>

#include "bcht.h"

#define	BCHT_TXREG(q, o)	(BCHT_DMA_TX(q) + (o))

static bool
bcht_tx_reset(struct bcht_softc *sc, u_int q)
{
	uint32_t st;

	W4(sc, BCHT_TXREG(q, BCHT_DMA_CTL), BCHT_DMA_CTL_SUSP);
	for (u_int i = 0; i < 1000; i++) {
		st = (R4(sc, BCHT_TXREG(q, BCHT_DMA_ST0)) &
		    BCHT_DMA_ST0_STATE) >> BCHT_DMA_ST0_STATE_SHIFT;
		if (st == BCHT_DMA_ST_DISABLED || st == BCHT_DMA_ST_IDLE ||
		    st == BCHT_DMA_ST_STOPPED)
			break;
		DELAY(10);
	}
	if (bcht_dma_disable(sc, BCHT_DMA_TX(q)))
		return (true);
	device_printf(sc->sc_dev, "TX DMA %u did not stop (status %#x)\n", q,
	    R4(sc, BCHT_TXREG(q, BCHT_DMA_ST0)));
	DELAY(300);
	return (false);
}

static bool
bcht_txs_next(struct bcht_softc *sc, uint32_t *s1, uint32_t *s2)
{
	*s1 = R4(sc, BCHT_TXSTAT1);
	if ((*s1 & BCHT_TXS_VALID) == 0)
		return (false);
	if (*s1 == 0xffffffff) {
		device_printf(sc->sc_dev, "TX status reads all ones\n");
		return (false);
	}
	*s2 = R4(sc, BCHT_TXSTAT2);
	return (true);
}

static void
bcht_tx_ptr(struct bcht_softc *sc, u_int q)
{
	struct bcht_txq *tq = &sc->sc_txq[q];

	W4(sc, BCHT_TXREG(q, BCHT_DMA_PTR), (uint32_t)tq->ring_daddr +
	    tq->txout * sizeof(struct bcht_desc));
}

static void
bcht_tx_rings(struct bcht_softc *sc)
{
	for (u_int q = 0; q < BCHT_NTXQ; q++) {
		struct bcht_txq *tq = &sc->sc_txq[q];
		memset(tq->ring, 0, BCHT_NTXD * sizeof(struct bcht_desc));
		memset(tq->fid, 0, sizeof(tq->fid));
		memset(tq->nseg, 0, sizeof(tq->nseg));
		tq->txin = tq->txout = 0;
		bcht_bus_tx_sync(sc, q, false);

		bcht_dma_ring_init(sc, BCHT_DMA_TX(q), 0, tq->ring_daddr);
		bcht_tx_ptr(sc, q);
	}
}

void
bcht_tx_init(struct bcht_softc *sc)
{
	bcht_tx_rings(sc);
	device_printf(sc->sc_dev, "TX engines up, states %u %u %u %u %u\n",
	    R4(sc, BCHT_TXREG(0, BCHT_DMA_ST0)) >> BCHT_DMA_ST0_STATE_SHIFT,
	    R4(sc, BCHT_TXREG(1, BCHT_DMA_ST0)) >> BCHT_DMA_ST0_STATE_SHIFT,
	    R4(sc, BCHT_TXREG(2, BCHT_DMA_ST0)) >> BCHT_DMA_ST0_STATE_SHIFT,
	    R4(sc, BCHT_TXREG(3, BCHT_DMA_ST0)) >> BCHT_DMA_ST0_STATE_SHIFT,
	    R4(sc, BCHT_TXREG(4, BCHT_DMA_ST0)) >> BCHT_DMA_ST0_STATE_SHIFT);
}

int
bcht_tx_stop(struct bcht_softc *sc)
{
	int error = 0;

	for (u_int q = 0; q < BCHT_NTXQ; q++) {
		struct bcht_txq *tq = &sc->sc_txq[q];

		if (!bcht_tx_reset(sc, q))
			error = ETIMEDOUT;
		for (u_int i = 0; i < BCHT_NTXD; i++) {
			if (tq->cookie[i] != NULL)
				bcht_bus_tx_done(sc, tq->cookie[i], false, 0,
				    0, 0, 0);
			tq->cookie[i] = NULL;
		}
		tq->txin = tq->txout;
	}
	return (error);
}

int
bcht_tx_reclaim(struct bcht_softc *sc)
{
	uint32_t s1, s2;
	int error;

	if ((error = bcht_tx_stop(sc)) != 0)
		return (error);
	bcht_tx_rings(sc);
	for (u_int n = 0; n < BCHT_NTXQ * BCHT_NTXD; n++)
		if (!bcht_txs_next(sc, &s1, &s2))
			break;
	return (0);
}

u_int
bcht_rate_fmt(u_int rate)
{
	if (rate & BCHT_RATE_MCS)
		return (BCHT_PHYC_FMT_MCS);
	if (rate == 2 || rate == 4 || rate == 11 || rate == 22)
		return (BCHT_PHYC_FMT_CCK);
	return (BCHT_PHYC_FMT_OFDM);
}

u_int
bcht_ofdm_code(u_int rate)
{
	static const uint8_t code[][2] = {
		{ 12, 0xb }, { 18, 0xf }, { 24, 0xa }, { 36, 0xe },
		{ 48, 0x9 }, { 72, 0xd }, { 96, 0x8 },
	};

	for (u_int i = 0; i < nitems(code); i++)
		if (code[i][0] == rate)
			return (code[i][1]);
	return (0xc);
}

const uint8_t bcht_ofdm_rates[8] = { 12, 18, 24, 36, 48, 72, 96, 108 };

u_int
bcht_ofdm_rsp(u_int basic, u_int rate)
{
	u_int rr = rate < 24 ? 12 : rate < 48 ? 24 : 48;

	for (u_int i = 0; i < nitems(bcht_ofdm_rates) &&
	    bcht_ofdm_rates[i] <= rate; i++)
		if (basic & (1u << i))
			rr = bcht_ofdm_rates[i];
	return (rr);
}

static const uint16_t bcht_mcs_ndbps[8] = {
	26, 52, 78, 104, 156, 208, 234, 260,
};
static const uint8_t bcht_mcs_legacy[8] = {
	12, 24, 36, 48, 72, 96, 108, 108,
};

static u_int
bcht_mcs_nsym(u_int rate, size_t l)
{
	return (howmany(8 * l + 22, bcht_mcs_ndbps[rate & 7]));
}

u_int
bcht_frame_us(struct bcht_softc *sc, u_int rate, size_t l)
{
	u_int ext = BCHT_IS5G(sc) ? 0 : 6;

	switch (bcht_rate_fmt(rate)) {
	case BCHT_PHYC_FMT_CCK:
		return (howmany(16 * l, rate) + 192);
	case BCHT_PHYC_FMT_MCS:
		return (36 + 4 * bcht_mcs_nsym(rate, l) + ext);
	default:
		return (20 + ext + 4 * howmany(8 * l + 22, 2 * rate));
	}
}

static u_int
bcht_sifs(struct bcht_softc *sc)
{
	return (BCHT_IS5G(sc) ? 16 : 10);
}

static u_int
bcht_ack_rate(struct bcht_softc *sc, u_int rate)
{
	if (rate & BCHT_RATE_MCS)
		rate = bcht_mcs_legacy[rate & 7];
	if (bcht_rate_fmt(rate) == BCHT_PHYC_FMT_CCK)
		return (rate);
	return (bcht_ofdm_rsp(BCHT_IS5G(sc) ? sc->sc_basic : 0, rate));
}

static u_int
bcht_exchange_us(struct bcht_softc *sc, u_int rate, size_t l)
{
	return (bcht_frame_us(sc, rate, l) + bcht_sifs(sc) +
	    bcht_frame_us(sc, bcht_ack_rate(sc, rate), 14));
}

static u_int
bcht_mmlen(u_int rate, size_t l)
{
	if ((rate & BCHT_RATE_MCS) == 0)
		return (0);
	return (3 * (4 + bcht_mcs_nsym(rate, l)) - 3);
}

void
bcht_plcp(uint8_t *p, u_int rate, size_t l)
{
	uint32_t sig;

	memset(p, 0, BCHT_PLCP_LEN);
	switch (bcht_rate_fmt(rate)) {
	case BCHT_PHYC_FMT_CCK:
		p[0] = rate * 5;
		p[1] = 0x04;
		le16enc(p + 2, howmany(16 * l, rate));
		break;
	case BCHT_PHYC_FMT_MCS:
		p[0] = rate & 7;
		le16enc(p + 1, l);
		p[3] = 7;
		break;
	default:
		sig = bcht_ofdm_code(rate) | (uint32_t)l << 5;
		p[0] = sig & 0xff;
		p[1] = (sig >> 8) & 0xff;
		p[2] = (sig >> 16) & 0xff;
		break;
	}
}

static int
bcht_tx_build(struct bcht_softc *sc, uint8_t *buf, size_t buflen,
    const uint8_t *mpdu, size_t len, u_int fifo, u_int rate, u_int fbrate,
    bool psovr, struct bcht_txplan *p)
{
	const uint8_t *a1 = mpdu + 4;
	size_t l = len + 4, total = BCHT_TXH_LEN + BCHT_PLCP_LEN + len;
	uint16_t maclo, phyc, phyc1, dur;
	u_int r;
	bool group;

	if (len < 24 || total > buflen || rate > (BCHT_RATE_MCS | 7) ||
	    fbrate > (BCHT_RATE_MCS | 7))
		return (EINVAL);
	if (BCHT_IS5G(sc) && (bcht_rate_fmt(rate) == BCHT_PHYC_FMT_CCK ||
	    bcht_rate_fmt(fbrate) == BCHT_PHYC_FMT_CCK))
		return (EINVAL);
	group = (a1[0] & 0x01) != 0;

	memset(buf, 0, BCHT_TXH_LEN);
	maclo = BCHT_TXC_FIRSTFRAG;
	if (BCHT_IS5G(sc))
		maclo |= BCHT_TXC_5G;
	if ((mpdu[0] & 0x8c) != 0x88)
		maclo |= BCHT_TXC_HWSEQ;
	if (!group)
		maclo |= BCHT_TXC_ACK;
	if (psovr)
		maclo |= BCHT_TXC_PSOVR;
	le16enc(buf + BCHT_TXH_MACLO, maclo);
	memcpy(buf + BCHT_TXH_FC, mpdu, 2);

	if (!group && fifo < 4 && sc->sc_txop[bcht_ac2fifo[fifo]] != 0) {
		le16enc(buf + BCHT_TXH_AIRTIME, bcht_exchange_us(sc, rate, l));
		le16enc(buf + BCHT_TXH_AIRTIME_FB,
		    bcht_exchange_us(sc, fbrate, l));
	}

	phyc = bcht_rate_fmt(rate) |
	    ((sc->sc_txcore << BCHT_PHYC_CORE_SHIFT) & BCHT_PHYC_CORE_MASK);
	le16enc(buf + BCHT_TXH_PHYCTL, phyc);
	phyc1 = BCHT_PHYC1_BW20;
	le16enc(buf + BCHT_TXH_PHYCTL1, phyc1);
	le16enc(buf + BCHT_TXH_PHYCTL1_FB, phyc1);

	bcht_plcp(buf + BCHT_TXH_LEN, rate, l);
	buf[BCHT_TXH_PLCP0] = bcht_rate_fmt(rate) == BCHT_PHYC_FMT_OFDM ?
	    buf[BCHT_TXH_LEN] & 0xf : buf[BCHT_TXH_LEN];
	le16enc(buf + BCHT_TXH_FBFMT, bcht_rate_fmt(fbrate) |
	    BCHT_CHANSPEC_CHAN(sc->sc_chanspec) << 8);
	memcpy(buf + BCHT_TXH_RA, a1, 6);

	bcht_plcp(buf + BCHT_TXH_PLCP_FB, fbrate, l);
	if (bcht_rate_fmt(fbrate) == BCHT_PHYC_FMT_CCK)
		le16enc(buf + BCHT_TXH_PLCP_FB + 4, l);
	le16enc(buf + BCHT_TXH_MMLEN, bcht_mmlen(rate, l));
	le16enc(buf + BCHT_TXH_MMLEN_FB, bcht_mmlen(fbrate, l));

	p->frameid = (fifo & 7) | ((sc->sc_txseq << 4) << 5 & 0x7fe0);
	le16enc(buf + BCHT_TXH_FRAMEID, p->frameid);

	memcpy(buf + BCHT_TXH_LEN + BCHT_PLCP_LEN, mpdu, len);

	dur = le16dec(mpdu + 2);
	if (!group && dur == 0) {
		dur = bcht_sifs(sc) +
		    bcht_frame_us(sc, bcht_ack_rate(sc, rate), 14);
		le16enc(buf + BCHT_TXH_LEN + BCHT_PLCP_LEN + 2, dur);
	}
	le16enc(buf + BCHT_TXH_DUR_FB, group ? 0 :
	    bcht_sifs(sc) + bcht_frame_us(sc, bcht_ack_rate(sc, fbrate), 14));

	p->len = total;
	p->nseg = 1;
	p->seglen[0] = total;
	r = total % 128;
	if (sc->sc_tx_split && total > 128 && r >= 1 && r <= 4) {
		p->nseg = 2;
		p->seglen[1] = r + 64;
		p->seglen[0] = total - p->seglen[1];
	}
	return (0);
}

static void
bcht_tx_desc(struct bcht_txq *tq, u_int i, uint32_t flags, uint64_t a,
    u_int len)
{
	struct bcht_desc *d = &tq->ring[i];

	if (i == BCHT_NTXD - 1)
		flags |= BCHT_DD_EOT;
	d->ctrl1 = htole32(flags);
	d->ctrl2 = htole32(len & BCHT_DD_LEN);
	d->addrlo = htole32((uint32_t)a);
	d->addrhi = htole32((uint32_t)(a >> 32));
}

int
bcht_tx_frame(struct bcht_softc *sc, u_int fifo, u_int rate, u_int fbrate,
    const uint8_t *mpdu, size_t len, void *cookie, u_int rcgen, bool psovr)
{
	struct bcht_txq *tq = &sc->sc_txq[fifo];
	struct bcht_txplan p;
	uint64_t a;
	u_int slot, free;
	int error;

	BCHT_ASSERT_LOCKED(sc);
	if (!sc->sc_up || !sc->sc_tx_armed)
		return (ENXIO);
	free = (tq->txin + BCHT_NTXD - tq->txout - 1) % BCHT_NTXD;
	if (free < 2) {
		sc->sc_stats.tx_full++;
		return (ENOBUFS);
	}
	slot = tq->txout;
	error = bcht_tx_build(sc, tq->buf + BCHT_TXBUF_OFF(slot),
	    BCHT_TXBUF_STRIDE, mpdu, len, fifo, rate, fbrate, psovr, &p);
	if (error != 0)
		return (error);
	a = tq->buf_daddr + BCHT_TXBUF_OFF(slot);

	tq->fid[slot] = p.frameid;
	tq->cookie[slot] = cookie;
	tq->nseg[slot] = p.nseg;
	tq->rate[slot] = rate;
	tq->fbrate[slot] = fbrate;
	tq->rcgen[slot] = rcgen;
	if (p.nseg == 1) {
		bcht_tx_desc(tq, slot, BCHT_DD_SOF | BCHT_DD_EOF | BCHT_DD_IOC,
		    a, p.seglen[0]);
	} else {
		bcht_tx_desc(tq, slot, BCHT_DD_SOF, a, p.seglen[0]);
		bcht_tx_desc(tq, (slot + 1) % BCHT_NTXD,
		    BCHT_DD_EOF | BCHT_DD_IOC, a + p.seglen[0], p.seglen[1]);
	}
	tq->txout = (slot + p.nseg) % BCHT_NTXD;
	sc->sc_txseq++;
	bcht_bus_tx_sync(sc, fifo, false);
	bcht_tx_ptr(sc, fifo);
	(void)R4(sc, BCHT_MACCTL);
	sc->sc_stats.tx_queued++;
	return (0);
}

void
bcht_tx_status(struct bcht_softc *sc)
{
	struct bcht_txq *tq;
	uint32_t s1, s2;
	u_int fid, q, supr, tries, rate, fbrate, phyerr;
	bool ack, ackreq;

	for (u_int n = 0; n < 64; n++) {
		if (!bcht_txs_next(sc, &s1, &s2))
			return;
		if ((s1 & BCHT_TXS_INTERM_MASK) == BCHT_TXS_INTERM)
			continue;
		fid = BCHT_TXS_FRAMEID(s1);
		supr = (s1 & BCHT_TXS_SUPR_MASK) >> BCHT_TXS_SUPR_SHIFT;
		phyerr = (s2 >> 16) & 0xff;
		if (supr != 0 || (phyerr != 0 && sc->sc_stats.tx_phyerr < 64))
			device_printf(sc->sc_dev,
			    "TX status %#010x %#010x: frame %#06x %s tries %u "
			    "rts %u suppress %u seq %u phy %#x\n", s1, s2, fid,
			    (s1 & BCHT_TXS_ACK) ? "ACK" : "no-ack",
			    BCHT_TXS_TRIES(s1), BCHT_TXS_RTSRETRY(s1), supr,
			    s2 & 0xffff, phyerr);
		ack = (s1 & BCHT_TXS_ACK) != 0;
		tries = BCHT_TXS_TRIES(s1);
		if (ack)
			sc->sc_stats.tx_ok++;
		else
			sc->sc_stats.tx_fail++;
		if (tries > 1)
			sc->sc_stats.tx_retry++;
		if (supr != 0)
			sc->sc_stats.tx_suppress++;
		if (phyerr != 0)
			sc->sc_stats.tx_phyerr++;

		q = fid & 7;
		if (q >= BCHT_NTXQ)
			continue;
		tq = &sc->sc_txq[q];
		if (tq->txin == tq->txout || tq->fid[tq->txin] != fid)
			continue;
		bcht_bus_tx_sync(sc, q, true);
		rate = tq->rate[tq->txin];
		fbrate = tq->fbrate[tq->txin];
		if (supr != 0 || phyerr != 0)
			tries = 0;
		if (tries > BCHT_TXS_SFBL)
			sc->sc_stats.tx_fallback++;
		if (tq->cookie[tq->txin] != NULL) {
			ackreq = le16dec(tq->buf + BCHT_TXBUF_OFF(tq->txin) +
			    BCHT_TXH_MACLO) & BCHT_TXC_ACK;
			if (supr == 1 && !ack)
				bcht_bus_tx_suppr(sc, tq->cookie[tq->txin]);
			else
				bcht_bus_tx_done(sc, tq->cookie[tq->txin],
				    ack || (!ackreq && supr == 0), rate,
				    fbrate, tries, tq->rcgen[tq->txin]);
		}
		tq->cookie[tq->txin] = NULL;
		tq->txin = (tq->txin + tq->nseg[tq->txin]) % BCHT_NTXD;
	}
}

void
bcht_rc_init(struct bcht_softc *sc, struct bcht_rc *rc, const uint8_t *rates,
    u_int n)
{
	memset(rc, 0, sizeof(*rc));
	if (++sc->sc_rc_gen == 0)
		sc->sc_rc_gen = 1;
	rc->gen = sc->sc_rc_gen;
	rc->n = MIN(n, BCHT_RC_MAX);
	memcpy(rc->rate, rates, rc->n);
	rc->cur = rc->n / 2;
	rc->last = ticks;
}

static int
bcht_rc_idx(const struct bcht_rc *rc, u_int rate)
{
	for (u_int i = 0; i < rc->n; i++)
		if (rc->rate[i] == rate)
			return (i);
	return (-1);
}

u_int
bcht_rc_fbrate(const struct bcht_rc *rc, u_int rate)
{
	u_int fb = rate;

	for (u_int i = 0; i < rc->n; i++)
		if (rc->rate[i] < rate &&
		    bcht_rate_fmt(rc->rate[i]) == bcht_rate_fmt(rate))
			fb = rc->rate[i];
	return (fb);
}

u_int
bcht_rc_pick(struct bcht_rc *rc, u_int *fbrate)
{
	u_int i = rc->cur;

	if (rc->n == 0)
		return (0);
	if ((++rc->nframes & 15) == 0) {
		if ((rc->nframes & 16) != 0 && i + 1 < rc->n)
			i++;
		else if (i > 0)
			i--;
	}
	*fbrate = rc->rate[i > 0 ? i - 1 : 0];
	return (rc->rate[i]);
}

static u_int
bcht_rc_tp(struct bcht_softc *sc, const struct bcht_rc *rc, u_int i)
{
	return (rc->prob[i] * 100000 /
	    (bcht_exchange_us(sc, rc->rate[i], 1534) + 100));
}

void
bcht_rc_txs(struct bcht_softc *sc, struct bcht_rc *rc, u_int rate,
    u_int fbrate, u_int tries, bool ack)
{
	u_int best, p;
	int i;

	if ((i = bcht_rc_idx(rc, rate)) >= 0) {
		rc->att[i] += MIN(tries, BCHT_TXS_SFBL);
		if (ack && tries <= BCHT_TXS_SFBL)
			rc->ok[i]++;
	}
	if (tries > BCHT_TXS_SFBL && (i = bcht_rc_idx(rc, fbrate)) >= 0) {
		rc->att[i] += tries - BCHT_TXS_SFBL;
		if (ack)
			rc->ok[i]++;
	}
	if (rc->n == 0 || ticks - rc->last < hz / 10)
		return;
	rc->last = ticks;
	best = rc->cur;
	for (u_int j = 0; j < rc->n; j++) {
		if (rc->att[j] != 0) {
			p = rc->ok[j] * 1024 / rc->att[j];
			rc->prob[j] = (rc->seen & 1u << j) != 0 ?
			    (rc->prob[j] * 3 + p) / 4 : p;
			rc->seen |= 1u << j;
			rc->att[j] = rc->ok[j] = 0;
		}
		if ((rc->seen & 1u << j) != 0 &&
		    ((rc->seen & 1u << best) == 0 ||
		    bcht_rc_tp(sc, rc, j) > bcht_rc_tp(sc, rc, best)))
			best = j;
	}
	rc->cur = best;
}
