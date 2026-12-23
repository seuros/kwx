/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/sbuf.h>

#include "drivers/mthm/wifi/mthm.h"
#include "mthm_coex.h"

static void
mthm_coex_apply(void *arg, const struct kwx_coex_view *v)
{
	struct mthm_coex *c = arg;

	if (!v->changed || v->event == KWX_COEX_EV_NONE)
		return;
	c->changes++;
	MTHM_DPRINTF(c->sc, MTHM_DBG_COEX, "coex %s: %s, wifi %s%s band %u "
	    "chan %u bw %u rssi %d, bt %s level %u\n",
	    kwx_coex_event_name(v->event), kwx_coex_state_name(v->mode),
	    v->wifi.up ? "up" : "down", v->wifi.assoc ? " assoc" : "",
	    v->wifi.band, v->wifi.chan, v->wifi.bw, v->wifi.rssi,
	    v->bt.present ? "present" : "absent", v->bt.level);
}

static void
mthm_coex_describe(void *arg, struct sbuf *sb)
{
	struct mthm_coex *c = arg;

	sbuf_printf(sb, "firmware arbitrates, no host command; "
	    "bt activity not reported; %ju changes",
	    (uintmax_t)c->changes);
}

static const struct kwx_coex_ops mthm_coex_ops = {
	.apply = mthm_coex_apply,
	.describe = mthm_coex_describe,
};

int
mthm_coex_attach(struct mthm_coex *c, struct mthm_softc *sc, u_int unit)
{
	int error;

	memset(c, 0, sizeof(*c));
	c->sc = sc;
	c->chip = kwx_chip_get(MTHM_CHIP_FAMILY, unit);
	if (c->chip == NULL)
		return (ENOMEM);
	error = kwx_chip_register(c->chip, KWX_FUNC_WIFI, sc);
	if (error == 0) {
		error = kwx_coex_backend_set(kwx_chip_coex(c->chip),
		    &mthm_coex_ops, c);
		if (error != 0)
			kwx_chip_unregister(c->chip, KWX_FUNC_WIFI, sc);
	}
	if (error != 0) {
		kwx_chip_put(c->chip);
		c->chip = NULL;
	}
	return (error);
}

void
mthm_coex_detach(struct mthm_coex *c)
{
	struct kwx_chip *chip;

	if (c->chip == NULL)
		return;
	MTHM_SX_LOCK(c->sc);
	chip = c->chip;
	c->chip = NULL;
	c->up = false;
	MTHM_SX_UNLOCK(c->sc);
	kwx_coex_backend_clear(kwx_chip_coex(chip), c);
	kwx_chip_unregister(chip, KWX_FUNC_WIFI, c->sc);
	kwx_chip_put(chip);
}

void
mthm_coex_wifi_state(struct mthm_coex *c, bool up)
{
	if (c->chip == NULL || c->up == up)
		return;
	c->up = up;
	if (up)
		(void)kwx_coex_wifi_up(kwx_chip_coex(c->chip));
	else
		(void)kwx_coex_wifi_down(kwx_chip_coex(c->chip));
}

void
mthm_coex_wifi_join(struct mthm_coex *c, enum kwx_coex_band band, u_int chan,
    int rssi)
{
	if (c->chip == NULL)
		return;
	(void)kwx_coex_wifi_chan(kwx_chip_coex(c->chip), band, chan, 20);
	(void)kwx_coex_wifi_assoc(kwx_chip_coex(c->chip), rssi);
}

void
mthm_coex_wifi_leave(struct mthm_coex *c)
{
	if (c->chip == NULL)
		return;
	MTHM_SX_ASSERT(c->sc);
	(void)kwx_coex_wifi_disassoc(kwx_chip_coex(c->chip));
	if (c->up)
		(void)kwx_coex_wifi_chan(kwx_chip_coex(c->chip),
		    KWX_COEX_BAND_NONE, 0, 0);
}
