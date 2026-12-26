/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _MTHM_COEX_H_
#define	_MTHM_COEX_H_

#include "kwx/chip.h"

#define	MTHM_CHIP_FAMILY	"mt7925"

struct mthm_softc;

struct mthm_coex {
	struct mthm_softc	*sc;
	struct kwx_chip		*chip;
	bool			 up;
	uint64_t		 changes;
};

int	mthm_coex_attach(struct mthm_coex *, struct mthm_softc *, u_int);
void	mthm_coex_detach(struct mthm_coex *);
void	mthm_coex_wifi_state(struct mthm_coex *, bool);
void	mthm_coex_wifi_join(struct mthm_coex *, enum kwx_coex_band, u_int,
	    int);
void	mthm_coex_wifi_leave(struct mthm_coex *);

static inline struct kwx_chip *
mthm_coex_bt_attach(void *owner, u_int unit)
{
	struct kwx_chip *chip;

	chip = kwx_chip_get(MTHM_CHIP_FAMILY, unit);
	if (chip != NULL && kwx_chip_register(chip, KWX_FUNC_BT, owner) != 0) {
		kwx_chip_put(chip);
		chip = NULL;
	}
	return (chip);
}

static inline void
mthm_coex_bt_state(struct kwx_chip *chip, bool on)
{
	if (chip == NULL)
		return;
	if (on)
		(void)kwx_coex_bt_present(kwx_chip_coex(chip));
	else
		(void)kwx_coex_bt_gone(kwx_chip_coex(chip));
}

static inline void
mthm_coex_bt_detach(struct kwx_chip *chip, void *owner)
{
	if (chip == NULL)
		return;
	kwx_chip_unregister(chip, KWX_FUNC_BT, owner);
	kwx_chip_put(chip);
}

#endif
