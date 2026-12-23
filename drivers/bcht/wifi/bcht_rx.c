/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/endian.h>

#include "bcht.h"

#define	BCHT_RXREG(o)		(BCHT_DMA_RX(0) + (o))

static void
bcht_rx_post(struct bcht_softc *sc, u_int i)
{
	struct bcht_desc *d = &sc->sc_rxring[i];
	uint64_t a = sc->sc_rxbuf_daddr + BCHT_RXBUF_OFF(i);

	memset(sc->sc_rxbuf + BCHT_RXBUF_OFF(i), 0, sizeof(uint32_t));
	d->ctrl1 = htole32(i == BCHT_NRXD - 1 ? BCHT_DD_EOT : 0);
	d->ctrl2 = htole32(BCHT_RX_BUFLEN);
	d->addrlo = htole32((uint32_t)a);
	d->addrhi = htole32((uint32_t)(a >> 32));
}

static void
bcht_rx_ptr(struct bcht_softc *sc)
{
	W4(sc, BCHT_RXREG(BCHT_DMA_PTR), (uint32_t)sc->sc_rxring_daddr +
	    sc->sc_rxout * sizeof(struct bcht_desc));
}

void
bcht_dma_ring_init(struct bcht_softc *sc, bus_size_t base, uint32_t flags,
    uint64_t daddr)
{
	uint32_t ctl;

	ctl = (R4(sc, base + BCHT_DMA_CTL) & BCHT_DMA_CTL_AE) | flags |
	    BCHT_DMA_CTL_PARDIS | BCHT_DMA_CTL_EN;
	if (sc->sc_dma_align16) {
		W4(sc, base + BCHT_DMA_ADDRLO, (uint32_t)daddr);
		W4(sc, base + BCHT_DMA_ADDRHI, (uint32_t)(daddr >> 32));
		W4(sc, base + BCHT_DMA_CTL, ctl);
	} else {
		W4(sc, base + BCHT_DMA_CTL, ctl);
		W4(sc, base + BCHT_DMA_ADDRLO, (uint32_t)daddr);
		W4(sc, base + BCHT_DMA_ADDRHI, (uint32_t)(daddr >> 32));
	}
}

bool
bcht_dma_disable(struct bcht_softc *sc, bus_size_t base)
{
	W4(sc, base + BCHT_DMA_CTL, 0);
	for (u_int i = 0; i < 1000; i++) {
		if ((R4(sc, base + BCHT_DMA_ST0) & BCHT_DMA_ST0_STATE) == 0)
			return (true);
		DELAY(10);
	}
	return (false);
}

void
bcht_rx_init(struct bcht_softc *sc)
{
	for (u_int i = 0; i < BCHT_NRXD; i++)
		bcht_rx_post(sc, i);
	sc->sc_rxin = 0;
	sc->sc_rxout = BCHT_NRXD - 1;
	sc->sc_rx_skip = 0;
	bcht_bus_rx_sync(sc, false);

	bcht_dma_ring_init(sc, BCHT_DMA_RX(0),
	    BCHT_RXH_LEN << BCHT_DMA_CTL_ROFF_SHIFT, sc->sc_rxring_daddr);
	bcht_rx_ptr(sc);
}

void
bcht_rx_stop(struct bcht_softc *sc)
{
	if (!bcht_dma_disable(sc, BCHT_DMA_RX(0)))
		device_printf(sc->sc_dev,
		    "RX DMA did not stop (status %#x)\n",
		    R4(sc, BCHT_RXREG(BCHT_DMA_ST0)));
}

static int
bcht_rx_rssi(struct bcht_softc *sc, const uint8_t *h, int8_t core[3])
{
	uint16_t s2 = le16dec(h + BCHT_RXH_PHYST2);
	uint16_t s3 = le16dec(h + BCHT_RXH_PHYST3);
	int best = -128, r, d;

	core[0] = (int8_t)(s2 >> 8);
	core[1] = (int8_t)(s3 & 0xff);
	core[2] = (int8_t)(s3 >> 8);
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		d = 2 * sc->sc_rssi_off[c];
		r = core[c] - (d >= 0 ? (d + 2) / 4 : -((-d + 2) / 4));
		core[c] = MAX(r, -128);
		if ((sc->sc_rxchain & (1u << c)) && core[c] > best)
			best = core[c];
	}
	return (best);
}

static bool
bcht_rx_tsf(struct bcht_softc *sc, const uint8_t *h, const uint8_t *plcp,
    struct bcht_rxtsf *rt)
{
	static const uint8_t ofdm[8] = { 96, 48, 24, 12, 108, 72, 36, 18 };
	uint64_t now = bcht_tsf_read(sc);
	uint16_t lo = le16dec(h + BCHT_RXH_TSF);
	u_int rate = 0;

	switch (le16dec(h + BCHT_RXH_PHYST0) & 3) {
	case BCHT_PHYC_FMT_CCK:
		rate = plcp[0] / 5;
		break;
	case BCHT_PHYC_FMT_OFDM:
		rate = ofdm[plcp[0] & 7];
		break;
	}
	if (rate == 0)
		return (false);
	if (lo > (now & 0xffff)) {
		if (now < 0x10000)
			return (false);
		now -= 0x10000;
	}
	rt->tsf = (now & ~(uint64_t)0xffff) | lo;
	rt->gen = sc->sc_bss_gen;
	rt->air = bcht_frame_us(sc, rate, 24) - 4;
	return (true);
}

static void
bcht_rx_frame(struct bcht_softc *sc, const uint8_t *h)
{
	struct bcht_rxtsf rt;
	const uint8_t *wh;
	int8_t core[3];
	uint16_t len, stat1;
	u_int pad;
	int rssi;

	if (sc->sc_rx_skip > 0) {
		sc->sc_rx_skip--;
		sc->sc_stats.rx_cont++;
		return;
	}
	len = le16dec(h + BCHT_RXH_FRAMELEN);
	if (BCHT_RXH_LEN + len > BCHT_RX_BUFLEN) {
		sc->sc_stats.rx_drop++;
		sc->sc_stats.rx_oversize++;
		sc->sc_rx_skip = howmany(BCHT_RXH_LEN + len,
		    BCHT_RX_BUFLEN) - 1;
		return;
	}
	stat1 = le16dec(h + BCHT_RXH_STAT1);
	pad = (stat1 & BCHT_RXS_PBPRES) ? 2 : 0;
	if (len < 8 || len < pad + BCHT_PLCP_LEN + 10 + 4) {
		sc->sc_stats.rx_drop++;
		return;
	}
	if (stat1 & BCHT_RXS_FCSERR) {
		sc->sc_stats.rx_fcserr++;
		return;
	}
	sc->sc_stats.rx_good++;
	wh = h + BCHT_RXH_LEN + pad + BCHT_PLCP_LEN;
	rssi = bcht_rx_rssi(sc, h, core);
	if (sc->sc_assoc && len >= pad + BCHT_PLCP_LEN + 16 + 4 &&
	    memcmp(wh + 10, sc->sc_bssid, sizeof(sc->sc_bssid)) == 0)
		sc->sc_bss_rssi = sc->sc_bss_rssi == 0 ? rssi :
		    (3 * sc->sc_bss_rssi + rssi) / 4;
	bcht_bus_rx_input(sc, wh, len - pad - BCHT_PLCP_LEN - 4, rssi,
	    (le16dec(h + BCHT_RXH_CHAN) >> 3) & 0xff, sc->sc_ibss &&
	    !sc->sc_mesh && !sc->sc_ap && wh[0] == BCHT_FC0_BEACON &&
	    bcht_rx_tsf(sc, h, wh - BCHT_PLCP_LEN, &rt) ? &rt : NULL);
}

void
bcht_rx_drain(struct bcht_softc *sc)
{
	uint32_t st0;
	u_int cur, n = 0;

	bcht_bus_rx_sync(sc, true);
	st0 = R4(sc, BCHT_RXREG(BCHT_DMA_ST0));
	cur = (((st0 & BCHT_DMA_ST0_CD) -
	    ((uint32_t)sc->sc_rxring_daddr & BCHT_DMA_ST0_CD)) /
	    sizeof(struct bcht_desc)) % BCHT_NRXD;
	while (sc->sc_rxin != cur) {
		bcht_rx_frame(sc, sc->sc_rxbuf + BCHT_RXBUF_OFF(sc->sc_rxin));
		bcht_rx_post(sc, sc->sc_rxout);
		sc->sc_rxin = (sc->sc_rxin + 1) % BCHT_NRXD;
		sc->sc_rxout = (sc->sc_rxout + 1) % BCHT_NRXD;
		n++;
	}
	if (n != 0) {
		bcht_bus_rx_sync(sc, false);
		bcht_rx_ptr(sc);
	}
}
