/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/sbuf.h>

#include "drivers/bcht/wifi/bcht.h"

static const uint16_t bcht_btc_ucmask[9] = {
	0x0200, 0x0004, 0x0008, 0x0100, 0x0200, 0x0400, 0x1000, 0x0002, 0x0004,
};

static void
bcht_coex_mode_set(struct bcht_softc *sc, u_int mode)
{
	bool run = sc->sc_up && (sc->sc_maccontrol & BCHT_MC_EN) != 0;
	uint16_t flags = 0, v3 = 0, v5 = 0;

	if (sc->sc_coex.wire != 3)
		return;
	if (mode == 3)
		flags = (sc->sc_boardflags & (1u << 22)) ? 0x108 : 0x88;
	else if (mode == 4)
		flags = 0x100;
	else if (mode == 5)
		flags = 0x08;
	else if (mode != 0)
		flags = 0x14;
	if (mode != 0)
		flags |= 0x40;
	for (u_int i = 1; i < 7; i++)
		if (flags & (1u << i))
			v3 |= bcht_btc_ucmask[i];
	v3 &= 0xfdf7;
	for (u_int i = 7; i < 9; i++)
		if (flags & (1u << i))
			v5 |= bcht_btc_ucmask[i];

	sc->sc_coex.flags = flags;
	sc->sc_maccap = (sc->sc_maccap & ~BCHT_MACCAP_BTC) |
	    (mode != 0 ? BCHT_MACCAP_BTC : 0);
	sc->sc_coex.mode = mode;
	if (run)
		bcht_mac_suspend(sc);
	bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF1, BCHT_MHF1_BTC,
	    mode != 0 ? BCHT_MHF1_BTC : 0);
	bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF2, 0x0100, 0);
	bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF3, 0x2000, 0);
	bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF2, bcht_btc_ucmask[0],
	    (flags & 1) ? bcht_btc_ucmask[0] : 0);
	bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF3, 0x1504, v3);
	if ((v3 & 0xedf7) == 0)
		bcht_mhf_soft(sc, BCHT_BAND(sc), BCHT_MHF3, 0x1000, 0);
	bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF5, 0x0006, v5);
	if (sc->sc_boardvendor == 0x106b && (sc->sc_boardtype == 0xef ||
	    sc->sc_boardtype == 0xf4 || sc->sc_boardtype == 0x10e ||
	    sc->sc_boardtype == 0x10f))
		bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF5, 0x0001, 0x0001);
	if (sc->sc_up)
		bcht_mhf_flush(sc);
	if (run)
		bcht_mac_enable(sc);
}

static void
bcht_coex_psprot(struct bcht_softc *sc)
{
	uint16_t thr, v = 0;

	if (!sc->sc_up || sc->sc_coex.mode == 0 || sc->sc_coex.btc_base == 0 ||
	    BCHT_IS5G(sc))
		return;
	thr = bcht_shm_read(sc, BCHT_OBJ_SHM,
	    sc->sc_coex.btc_base + BCHT_BTC_PS_THR);
	if (sc->sc_coex.psprot || (sc->sc_coex.flags & 0x4) != 0 ||
	    (thr != 0 && sc->sc_bss_rssi < -(int)thr))
		v = 0x0008;
	v |= (sc->sc_coex.flags & 0x10) << 5;
	if (!sc->sc_assoc)
		v = 0;
	if ((sc->sc_mhf[BCHT_BAND_2G][BCHT_MHF3] & 0x0208) != v)
		bcht_mhf_band(sc, BCHT_BAND_2G, BCHT_MHF3, 0x0208, v);
}

static void
bcht_coex_show(struct bcht_softc *sc)
{
	struct bcht_coex *c = &sc->sc_coex;

	BCHT_ASSERT_LOCKED(sc);
	c->shown.mode = c->mode;
	c->shown.wire = c->wire;
	c->shown.flags = c->flags;
	c->shown.seci_up = c->seci_up;
	c->shown.psprot = (sc->sc_mhf[BCHT_BAND_2G][BCHT_MHF3] & 0x0008) != 0;
	c->shown.rssi = sc->sc_bss_rssi;
}

static void
bcht_coex_apply(void *arg, const struct kwx_coex_view *v)
{
	struct bcht_softc *sc = arg;
	struct bcht_coex *c = &sc->sc_coex;
	int error;

	BCHT_ASSERT_LOCKED(sc);
	switch (v->event) {
	case KWX_COEX_EV_WIFI_UP:
		if (c->wire != 3)
			break;
		bcht_coex_mode_set(sc, c->mode);
		if ((error = bcht_bus_seci_init(sc)) != 0)
			device_printf(sc->sc_dev, "SECI init: %d\n", error);
		c->seci_up = error == 0;
		break;
	case KWX_COEX_EV_WIFI_DOWN:
		if (c->seci_up) {
			(void)bcht_bus_seci_down(sc);
			c->seci_up = false;
		}
		break;
	case KWX_COEX_EV_WIFI_BAND:
		if (c->wire != 3)
			break;
		error = bcht_bus_seci_band(sc,
		    v->wifi.band == KWX_COEX_BAND_2G);
		if (error != 0)
			device_printf(sc->sc_dev, "SECI band update: %d\n",
			    error);
		break;
	case KWX_COEX_EV_WIFI_CHAN:
		if (c->wire == 3 && c->mode != 0)
			(void)bcht_bus_seci_chan(sc,
			    v->wifi.band == KWX_COEX_BAND_2G ?
			    v->wifi.chan : 0);
		break;
	case KWX_COEX_EV_WIFI_ASSOC:
	case KWX_COEX_EV_WIFI_DISASSOC:
		if (!sc->sc_assoc && !sc->sc_up)
			bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF3, 0x0208, 0);
		bcht_coex_psprot(sc);
		break;
	case KWX_COEX_EV_BT_ACTIVITY:
		bcht_coex_psprot(sc);
		break;
	default:
		break;
	}
	bcht_coex_show(sc);
}

static bool
bcht_coex_poll(void *arg, struct kwx_coex_obs *o)
{
	struct bcht_softc *sc = arg;
	u_int b = sc->sc_coex.btc_base;
	uint16_t p, v;

	bcht_coex_show(sc);
	if (!sc->sc_up || sc->sc_coex.mode == 0 || b == 0 || BCHT_IS5G(sc))
		return (false);
	p = bcht_shm_read(sc, BCHT_OBJ_SHM, b + BCHT_BTC_PERIOD);
	o->period = p != 0 &&
	    bcht_shm_read(sc, BCHT_OBJ_SHM, b + BCHT_BTC_CONF) >= 5 ? p : 0;
	if (R4(sc, BCHT_MACCTL) & BCHT_MC_PSM_RUN) {
		v = R2(sc, BCHT_BTC_ACT);
		if (v == 0xffff) {
			o->level = 0;
			sc->sc_coex.bt_ticks = 0;
		} else if (o->level == 0 && ++sc->sc_coex.bt_ticks >= 5)
			o->level = 1;
	}
	return (true);
}

static void
bcht_coex_describe(void *arg, struct sbuf *sb)
{
	struct bcht_softc *sc = arg;
	const struct bcht_coex_shown *c = &sc->sc_coex.shown;

	sbuf_printf(sb, "%s mode %u wire %u flags %#x seci %s psprot %u "
	    "rssi %d", c->wire == 3 ? "seci" : "no wire", c->mode, c->wire,
	    c->flags, c->seci_up ? "up" : "down", c->psprot, c->rssi);
}

static const struct kwx_coex_ops bcht_coex_ops = {
	.apply = bcht_coex_apply,
	.poll = bcht_coex_poll,
	.describe = bcht_coex_describe,
};

int
bcht_coex_init(struct bcht_softc *sc)
{
	struct bcht_coex *c = &sc->sc_coex;
	int error;

	c->chip = kwx_chip_get("bcm4331", device_get_unit(sc->sc_dev));
	if (c->chip == NULL)
		return (ENOMEM);
	c->coex = kwx_chip_coex(c->chip);
	error = kwx_chip_register(c->chip, KWX_FUNC_WIFI, sc);
	if (error == 0) {
		BCHT_LOCK(sc);
		error = kwx_coex_backend_set(c->coex, &bcht_coex_ops, sc);
		BCHT_UNLOCK(sc);
		if (error != 0)
			kwx_chip_unregister(c->chip, KWX_FUNC_WIFI, sc);
	}
	if (error != 0) {
		kwx_chip_put(c->chip);
		c->chip = NULL;
		c->coex = NULL;
	}
	return (error);
}

void
bcht_coex_fini(struct bcht_softc *sc)
{
	struct bcht_coex *c = &sc->sc_coex;

	if (c->chip == NULL)
		return;
	kwx_coex_backend_clear(c->coex, sc);
	kwx_chip_unregister(c->chip, KWX_FUNC_WIFI, sc);
	kwx_chip_put(c->chip);
	c->chip = NULL;
	c->coex = NULL;
}

void
bcht_coex_wire(struct bcht_softc *sc, bool seci, uint32_t cap)
{
	BCHT_ASSERT_LOCKED(sc);
	sc->sc_coex.wire = 2;
	if (seci) {
		sc->sc_coex.wire = 3;
		sc->sc_coex.mode = sc->sc_aa2g > 2 ? 5 : 1;
		sc->sc_maccap = cap & ~0x80000000u;
		(void)kwx_coex_bt_present(sc->sc_coex.coex);
	}
}

void
bcht_coex_ucode(struct bcht_softc *sc)
{
	if (sc->sc_coex.wire == 3)
		sc->sc_coex.btc_base = bcht_shm_read(sc, BCHT_OBJ_SHM,
		    BCHT_SHM_BTC_BASE) * 2;
}

void
bcht_coex_bt_reset(struct bcht_softc *sc)
{
	sc->sc_coex.bt_ticks = 0;
	if (sc->sc_coex.wire == 3)
		(void)kwx_coex_bt_activity(sc->sc_coex.coex, 0, 0);
}

void
bcht_coex_chan(struct bcht_softc *sc, enum kwx_coex_band band, u_int chan)
{
	(void)kwx_coex_wifi_chan(sc->sc_coex.coex, band, chan,
	    band == KWX_COEX_BAND_NONE ? 0 : 20);
}

void
bcht_coex_assoc(struct bcht_softc *sc, const uint8_t *bssid, bool assoc)
{
	memcpy(sc->sc_bssid, bssid, sizeof(sc->sc_bssid));
	sc->sc_assoc = assoc;
	sc->sc_bss_rssi = 0;
	if (assoc)
		(void)kwx_coex_wifi_assoc(sc->sc_coex.coex, 0);
	else
		(void)kwx_coex_wifi_disassoc(sc->sc_coex.coex);
}

void
bcht_coex_slot(struct bcht_softc *sc)
{
	u_int b = sc->sc_coex.btc_base;
	uint32_t p, t, lo, hi;

	if (b == 0 ||
	    (p = bcht_shm_read(sc, BCHT_OBJ_SHM, b + BCHT_BTC_PERIOD)) == 0)
		return;
	t = R4(sc, BCHT_TSF_LO);
	for (u_int i = 0; i < 4; i++) {
		lo = bcht_shm_read(sc, BCHT_OBJ_SHM, b + BCHT_BTC_SLOT_LO);
		hi = bcht_shm_read(sc, BCHT_OBJ_SHM, b + BCHT_BTC_SLOT_HI);
		if (bcht_shm_read(sc, BCHT_OBJ_SHM, b + BCHT_BTC_SLOT_LO) != lo)
			continue;
		bcht_shm_write(sc, BCHT_OBJ_SHM, b + BCHT_BTC_SLOT_NEXT,
		    (uint16_t)(((t - (hi << 16 | lo)) / p + 1) * p + lo));
		return;
	}
}
