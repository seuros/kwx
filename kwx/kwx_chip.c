/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "kwx/chip.h"

#include <sys/queue.h>

#ifdef _KERNEL
#include <sys/module.h>
#endif

struct kwx_chip {
	LIST_ENTRY(kwx_chip)	 kc_link;
	char			 kc_key[32];
	u_int			 kc_refs;
	kwx_chip_lock_t		 kc_mtx;
	void			*kc_owner[KWX_FUNC_COUNT];
	struct kwx_coex		*kc_coex;
};

static LIST_HEAD(, kwx_chip) kwx_chips = LIST_HEAD_INITIALIZER(kwx_chips);
static kwx_chip_lock_t kwx_chips_mtx;

#ifdef _KERNEL
MALLOC_DEFINE(M_KWX_CHIP, "kwx_chip", "kwx chip objects");
MTX_SYSINIT(kwx_chips, &kwx_chips_mtx, "kwx_chips", MTX_DEF);
#endif

static struct kwx_chip *
kwx_chip_find(const char *key)
{
	struct kwx_chip *chip;

	LIST_FOREACH(chip, &kwx_chips, kc_link) {
		if (strcmp(chip->kc_key, key) == 0) {
			chip->kc_refs++;
			return (chip);
		}
	}
	return (NULL);
}

static void
kwx_chip_free(struct kwx_chip *chip)
{
	if (chip->kc_coex != NULL)
		kwx_coex_free(chip->kc_coex);
	KWX_CHIP_LOCK_DESTROY(&chip->kc_mtx);
	KWX_CHIP_FREE(chip);
}

struct kwx_chip *
kwx_chip_get(const char *family, u_int unit)
{
	struct kwx_chip *chip, *new;
	char key[sizeof(chip->kc_key)];

	if (snprintf(key, sizeof(key), "%s.%u", family, unit) >=
	    (int)sizeof(key))
		return (NULL);
	KWX_CHIP_LOCK(&kwx_chips_mtx);
	chip = kwx_chip_find(key);
	KWX_CHIP_UNLOCK(&kwx_chips_mtx);
	if (chip != NULL)
		return (chip);

	new = KWX_CHIP_ALLOC(sizeof(*new));
	if (new == NULL)
		return (NULL);
	memcpy(new->kc_key, key, sizeof(key));
	new->kc_refs = 1;
	KWX_CHIP_LOCK_INIT(&new->kc_mtx, "kwx_chip");
	new->kc_coex = kwx_coex_alloc(&new->kc_mtx);
	if (new->kc_coex == NULL) {
		kwx_chip_free(new);
		return (NULL);
	}
	KWX_CHIP_LOCK(&kwx_chips_mtx);
	chip = kwx_chip_find(key);
	if (chip == NULL)
		LIST_INSERT_HEAD(&kwx_chips, new, kc_link);
	KWX_CHIP_UNLOCK(&kwx_chips_mtx);
	if (chip == NULL)
		return (new);
	kwx_chip_free(new);
	return (chip);
}

void
kwx_chip_put(struct kwx_chip *chip)
{
	bool last;

	KWX_CHIP_LOCK(&kwx_chips_mtx);
	last = --chip->kc_refs == 0;
	if (last)
		LIST_REMOVE(chip, kc_link);
	KWX_CHIP_UNLOCK(&kwx_chips_mtx);
	if (last)
		kwx_chip_free(chip);
}

struct kwx_coex *
kwx_chip_coex(struct kwx_chip *chip)
{
	return (chip->kc_coex);
}

int
kwx_chip_register(struct kwx_chip *chip, enum kwx_func f, void *owner)
{
	int error = 0;

	KWX_CHIP_LOCK(&chip->kc_mtx);
	if (chip->kc_owner[f] != NULL)
		error = EBUSY;
	else
		chip->kc_owner[f] = owner;
	KWX_CHIP_UNLOCK(&chip->kc_mtx);
	return (error);
}

void
kwx_chip_unregister(struct kwx_chip *chip, enum kwx_func f, void *owner)
{
	KWX_CHIP_ASSERT_UNOWNED(&chip->kc_mtx);
	KWX_CHIP_LOCK(&chip->kc_mtx);
	if (chip->kc_owner[f] == owner) {
		(void)kwx_coex_event_locked(chip->kc_coex, f == KWX_FUNC_WIFI ?
		    KWX_COEX_EV_WIFI_DOWN : KWX_COEX_EV_BT_GONE, NULL);
		chip->kc_owner[f] = NULL;
	}
	KWX_CHIP_UNLOCK(&chip->kc_mtx);
}

#if defined(_KERNEL) && defined(KWX_CHIP_KLD)
static int
kwx_chip_modevent(module_t mod __unused, int what, void *arg __unused)
{
	int error = 0;

	switch (what) {
	case MOD_LOAD:
		break;
	case MOD_UNLOAD:
		KWX_CHIP_LOCK(&kwx_chips_mtx);
		if (!LIST_EMPTY(&kwx_chips))
			error = EBUSY;
		KWX_CHIP_UNLOCK(&kwx_chips_mtx);
		break;
	default:
		error = EOPNOTSUPP;
		break;
	}
	return (error);
}

static moduledata_t kwx_chip_mod = {
	.name = "kwx_chip",
	.evhand = kwx_chip_modevent,
};

DECLARE_MODULE(kwx_chip, kwx_chip_mod, SI_SUB_DRIVERS, SI_ORDER_FIRST);
MODULE_VERSION(kwx_chip, 1);
#endif
