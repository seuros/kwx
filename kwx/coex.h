/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _KWX_COEX_H_
#define	_KWX_COEX_H_

#include "kwx/chip_os.h"

enum kwx_coex_state {
	KWX_COEX_OFF,
	KWX_COEX_WIFI,
	KWX_COEX_BT,
	KWX_COEX_SHARED,
	KWX_COEX_NSTATES
};

enum kwx_coex_event {
	KWX_COEX_EV_WIFI_UP,
	KWX_COEX_EV_WIFI_DOWN,
	KWX_COEX_EV_WIFI_BAND,
	KWX_COEX_EV_WIFI_CHAN,
	KWX_COEX_EV_WIFI_ASSOC,
	KWX_COEX_EV_WIFI_DISASSOC,
	KWX_COEX_EV_BT_PRESENT,
	KWX_COEX_EV_BT_GONE,
	KWX_COEX_EV_BT_ACTIVITY,
	KWX_COEX_NEVENTS,
	KWX_COEX_EV_NONE = KWX_COEX_NEVENTS
};

enum kwx_coex_band {
	KWX_COEX_BAND_NONE,
	KWX_COEX_BAND_2G,
	KWX_COEX_BAND_5G,
	KWX_COEX_BAND_6G
};

struct kwx_coex_view {
	struct {
		bool		up;
		bool		assoc;
		uint8_t		band;
		uint16_t	chan;
		uint16_t	bw;
		int		rssi;
	} wifi;
	struct {
		bool		present;
		u_int		level;
		u_int		period;
	} bt;
	enum kwx_coex_state	mode;
	enum kwx_coex_event	event;
	bool			changed;
};

struct kwx_coex_arg {
	uint8_t		band;
	uint16_t	chan;
	uint16_t	bw;
	int		rssi;
	u_int		level;
	u_int		period;
};

struct kwx_coex_obs {
	u_int		level;
	u_int		period;
};

struct kwx_coex_ops {
	void		(*apply)(void *, const struct kwx_coex_view *);
	bool		(*poll)(void *, struct kwx_coex_obs *);
	void		(*describe)(void *, struct sbuf *);
};

struct kwx_coex;

struct kwx_coex	*kwx_coex_alloc(kwx_chip_lock_t *);
void	kwx_coex_free(struct kwx_coex *);
int	kwx_coex_backend_set(struct kwx_coex *, const struct kwx_coex_ops *,
	    void *);
void	kwx_coex_backend_clear(struct kwx_coex *, void *);
int	kwx_coex_event(struct kwx_coex *, enum kwx_coex_event,
	    const struct kwx_coex_arg *);
int	kwx_coex_event_locked(struct kwx_coex *, enum kwx_coex_event,
	    const struct kwx_coex_arg *);
void	kwx_coex_poll(struct kwx_coex *);
void	kwx_coex_view_get(struct kwx_coex *, struct kwx_coex_view *);
void	kwx_coex_describe(struct kwx_coex *, struct sbuf *);
const char *kwx_coex_state_name(enum kwx_coex_state);
const char *kwx_coex_event_name(enum kwx_coex_event);

#ifdef _KERNEL
struct sysctl_ctx_list;
struct sysctl_oid;

void	kwx_coex_sysctl_attach(struct sysctl_ctx_list *, struct sysctl_oid *,
	    struct kwx_coex *);
#endif

static inline int
kwx_coex_wifi_up(struct kwx_coex *c)
{
	return (kwx_coex_event(c, KWX_COEX_EV_WIFI_UP, NULL));
}

static inline int
kwx_coex_wifi_down(struct kwx_coex *c)
{
	return (kwx_coex_event(c, KWX_COEX_EV_WIFI_DOWN, NULL));
}

static inline int
kwx_coex_wifi_band(struct kwx_coex *c, enum kwx_coex_band band)
{
	struct kwx_coex_arg a = { .band = band };

	return (kwx_coex_event(c, KWX_COEX_EV_WIFI_BAND, &a));
}

static inline int
kwx_coex_wifi_chan(struct kwx_coex *c, enum kwx_coex_band band, u_int chan,
    u_int bw)
{
	struct kwx_coex_arg a = { .band = band, .chan = chan, .bw = bw };

	return (kwx_coex_event(c, KWX_COEX_EV_WIFI_CHAN, &a));
}

static inline int
kwx_coex_wifi_assoc(struct kwx_coex *c, int rssi)
{
	struct kwx_coex_arg a = { .rssi = rssi };

	return (kwx_coex_event(c, KWX_COEX_EV_WIFI_ASSOC, &a));
}

static inline int
kwx_coex_wifi_disassoc(struct kwx_coex *c)
{
	return (kwx_coex_event(c, KWX_COEX_EV_WIFI_DISASSOC, NULL));
}

static inline int
kwx_coex_bt_present(struct kwx_coex *c)
{
	return (kwx_coex_event(c, KWX_COEX_EV_BT_PRESENT, NULL));
}

static inline int
kwx_coex_bt_gone(struct kwx_coex *c)
{
	return (kwx_coex_event(c, KWX_COEX_EV_BT_GONE, NULL));
}

static inline int
kwx_coex_bt_activity(struct kwx_coex *c, u_int level, u_int period)
{
	struct kwx_coex_arg a = { .level = level, .period = period };

	return (kwx_coex_event(c, KWX_COEX_EV_BT_ACTIVITY, &a));
}

#endif
