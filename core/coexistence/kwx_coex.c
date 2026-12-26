/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "kwx/coex.h"
#include "state_machine.h"

#ifdef _KERNEL
#include <sys/sysctl.h>
#endif

struct kwx_coex {
	kwx_chip_lock_t			*kc_lock;
	state_machine_t			 kc_sm;
	const struct kwx_coex_ops	*kc_ops;
	void				*kc_arg;
	struct kwx_coex_view		 kc_view;
	uint64_t			 kc_accepted;
	uint64_t			 kc_rejected;
};

#define	KWX_COEX_STATE(s, n) { .id = (s), .parent = STATE_MACHINE_ID_NONE, \
    .initial = STATE_MACHINE_ID_NONE,					\
    .history_slot = STATE_MACHINE_ID_NONE, .flags = 0, .name = (n) }

static const state_machine_state_def_t kwx_coex_states[] = {
	KWX_COEX_STATE(KWX_COEX_OFF, "off"),
	KWX_COEX_STATE(KWX_COEX_WIFI, "wifi"),
	KWX_COEX_STATE(KWX_COEX_BT, "bt"),
	KWX_COEX_STATE(KWX_COEX_SHARED, "shared"),
};

static bool
kwx_coex_view_same(const struct kwx_coex_view *a,
    const struct kwx_coex_view *b)
{
	return (a->wifi.up == b->wifi.up && a->wifi.assoc == b->wifi.assoc &&
	    a->wifi.band == b->wifi.band && a->wifi.chan == b->wifi.chan &&
	    a->wifi.bw == b->wifi.bw && a->wifi.rssi == b->wifi.rssi &&
	    a->bt.present == b->bt.present && a->bt.level == b->bt.level &&
	    a->bt.period == b->bt.period && a->mode == b->mode);
}

static int
kwx_coex_apply_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx)
{
	struct kwx_coex *c = state_machine_userdata(m);
	const struct kwx_coex_arg *a = ctx->payload;
	struct kwx_coex_view old = c->kc_view, *v = &c->kc_view;

	switch (ctx->event) {
	case KWX_COEX_EV_WIFI_UP:
		v->wifi.up = true;
		break;
	case KWX_COEX_EV_WIFI_DOWN:
		v->wifi.up = false;
		v->wifi.band = KWX_COEX_BAND_NONE;
		v->wifi.chan = 0;
		v->wifi.bw = 0;
		break;
	case KWX_COEX_EV_WIFI_BAND:
		v->wifi.band = a->band;
		v->wifi.chan = 0;
		v->wifi.bw = 0;
		break;
	case KWX_COEX_EV_WIFI_CHAN:
		v->wifi.band = a->band;
		v->wifi.chan = a->chan;
		v->wifi.bw = a->bw;
		break;
	case KWX_COEX_EV_WIFI_ASSOC:
		v->wifi.assoc = true;
		v->wifi.rssi = a->rssi;
		break;
	case KWX_COEX_EV_WIFI_DISASSOC:
		v->wifi.assoc = false;
		v->wifi.rssi = 0;
		break;
	case KWX_COEX_EV_BT_PRESENT:
		v->bt.present = true;
		break;
	case KWX_COEX_EV_BT_GONE:
		memset(&v->bt, 0, sizeof(v->bt));
		break;
	case KWX_COEX_EV_BT_ACTIVITY:
		v->bt.level = a->level;
		v->bt.period = a->period;
		break;
	}
	v->mode = ctx->to;
	v->event = ctx->event;
	v->changed = !kwx_coex_view_same(&old, v);
	c->kc_ops->apply(c->kc_arg, v);
	return (0);
}

static const state_machine_callback_def_t kwx_coex_cbs[] = {
	{ kwx_coex_apply_cb, "apply" },
};

static const state_machine_callback_ref_t kwx_coex_do_apply[] = {
	STATE_MACHINE_CB(AFTER, 0),
};

static const state_machine_state_id_t kwx_coex_from[KWX_COEX_NSTATES][1] = {
	{ KWX_COEX_OFF }, { KWX_COEX_WIFI }, { KWX_COEX_BT },
	{ KWX_COEX_SHARED },
};

#define	KWX_COEX_EDGE(from, to, ord) {					\
    .sources = kwx_coex_from[from], .source_count = 1, .target = (to),	\
    .callbacks = kwx_coex_do_apply, .callback_count = 1, .ordinal = (ord) }

#define	KWX_COEX_EDGES_ON(name, off_to, other, both)			\
static const state_machine_transition_def_t name[] = {			\
	KWX_COEX_EDGE(KWX_COEX_OFF, off_to, 0),				\
	KWX_COEX_EDGE(other, both, 1),					\
	KWX_COEX_EDGE(off_to, off_to, 2),				\
	KWX_COEX_EDGE(both, both, 3),					\
}
#define	KWX_COEX_EDGES_OFF(name, on, other, both)			\
static const state_machine_transition_def_t name[] = {			\
	KWX_COEX_EDGE(on, KWX_COEX_OFF, 0),				\
	KWX_COEX_EDGE(both, other, 1),					\
	KWX_COEX_EDGE(KWX_COEX_OFF, KWX_COEX_OFF, 2),			\
	KWX_COEX_EDGE(other, other, 3),					\
}
#define	KWX_COEX_EDGES_STAY(name, on)					\
static const state_machine_transition_def_t name[] = {			\
	KWX_COEX_EDGE(on, on, 0),					\
	KWX_COEX_EDGE(KWX_COEX_SHARED, KWX_COEX_SHARED, 1),		\
}
#define	KWX_COEX_EDGES_ANY(name)					\
static const state_machine_transition_def_t name[] = {			\
	KWX_COEX_EDGE(KWX_COEX_OFF, KWX_COEX_OFF, 0),			\
	KWX_COEX_EDGE(KWX_COEX_WIFI, KWX_COEX_WIFI, 1),			\
	KWX_COEX_EDGE(KWX_COEX_BT, KWX_COEX_BT, 2),			\
	KWX_COEX_EDGE(KWX_COEX_SHARED, KWX_COEX_SHARED, 3),		\
}

KWX_COEX_EDGES_ON(kwx_coex_wifi_up_edges, KWX_COEX_WIFI, KWX_COEX_BT,
    KWX_COEX_SHARED);
KWX_COEX_EDGES_OFF(kwx_coex_wifi_down_edges, KWX_COEX_WIFI, KWX_COEX_BT,
    KWX_COEX_SHARED);
KWX_COEX_EDGES_STAY(kwx_coex_wifi_stay_edges, KWX_COEX_WIFI);
KWX_COEX_EDGES_ANY(kwx_coex_link_edges);
KWX_COEX_EDGES_ON(kwx_coex_bt_present_edges, KWX_COEX_BT, KWX_COEX_WIFI,
    KWX_COEX_SHARED);
KWX_COEX_EDGES_OFF(kwx_coex_bt_gone_edges, KWX_COEX_BT, KWX_COEX_WIFI,
    KWX_COEX_SHARED);
KWX_COEX_EDGES_STAY(kwx_coex_bt_activity_edges, KWX_COEX_BT);

#define	KWX_COEX_EVENT(e, edges, n) { .id = (e),			\
    .transition_count = nitems(edges), .transitions = (edges),	\
    .completion_scope = STATE_MACHINE_ID_NONE, .name = (n) }

static const state_machine_event_def_t kwx_coex_events[] = {
	KWX_COEX_EVENT(KWX_COEX_EV_WIFI_UP, kwx_coex_wifi_up_edges,
	    "wifi_up"),
	KWX_COEX_EVENT(KWX_COEX_EV_WIFI_DOWN, kwx_coex_wifi_down_edges,
	    "wifi_down"),
	KWX_COEX_EVENT(KWX_COEX_EV_WIFI_BAND, kwx_coex_wifi_stay_edges,
	    "wifi_band"),
	KWX_COEX_EVENT(KWX_COEX_EV_WIFI_CHAN, kwx_coex_wifi_stay_edges,
	    "wifi_chan"),
	KWX_COEX_EVENT(KWX_COEX_EV_WIFI_ASSOC, kwx_coex_link_edges,
	    "wifi_assoc"),
	KWX_COEX_EVENT(KWX_COEX_EV_WIFI_DISASSOC, kwx_coex_link_edges,
	    "wifi_disassoc"),
	KWX_COEX_EVENT(KWX_COEX_EV_BT_PRESENT, kwx_coex_bt_present_edges,
	    "bt_present"),
	KWX_COEX_EVENT(KWX_COEX_EV_BT_GONE, kwx_coex_bt_gone_edges,
	    "bt_gone"),
	KWX_COEX_EVENT(KWX_COEX_EV_BT_ACTIVITY, kwx_coex_bt_activity_edges,
	    "bt_activity"),
};

STATE_MACHINE_CTASSERT(nitems(kwx_coex_states) == KWX_COEX_NSTATES,
    kwx_coex_states_complete);
STATE_MACHINE_CTASSERT(nitems(kwx_coex_events) == KWX_COEX_NEVENTS,
    kwx_coex_events_complete);

static const state_machine_def_t kwx_coex_def = {
	STATE_MACHINE_DEF_PREAMBLE,
	.name = "kwx-coex",
	.states = kwx_coex_states,
	.state_count = nitems(kwx_coex_states),
	.events = kwx_coex_events,
	.event_count = nitems(kwx_coex_events),
	.callbacks = kwx_coex_cbs,
	.callback_count = nitems(kwx_coex_cbs),
	.initial = KWX_COEX_OFF,
};

static void
kwx_coex_noop_apply(void *arg __unused,
    const struct kwx_coex_view *v __unused)
{
}

static const struct kwx_coex_ops kwx_coex_noop = {
	.apply = kwx_coex_noop_apply,
};

struct kwx_coex *
kwx_coex_alloc(kwx_chip_lock_t *lock)
{
	struct kwx_coex *c;

	c = KWX_CHIP_ALLOC(sizeof(*c));
	if (c == NULL)
		return (NULL);
	c->kc_lock = lock;
	c->kc_ops = &kwx_coex_noop;
	c->kc_view.event = KWX_COEX_EV_NONE;
	if (state_machine_init(&c->kc_sm, &kwx_coex_def, c) != 0) {
		KWX_CHIP_FREE(c);
		return (NULL);
	}
	return (c);
}

void
kwx_coex_free(struct kwx_coex *c)
{
	state_machine_destroy(&c->kc_sm);
	KWX_CHIP_FREE(c);
}

int
kwx_coex_backend_set(struct kwx_coex *c, const struct kwx_coex_ops *ops,
    void *arg)
{
	struct kwx_coex_view v;

	KWX_CHIP_ASSERT_UNOWNED(c->kc_lock);
	KWX_CHIP_LOCK(c->kc_lock);
	if (c->kc_ops != &kwx_coex_noop) {
		KWX_CHIP_UNLOCK(c->kc_lock);
		return (EBUSY);
	}
	c->kc_ops = ops;
	c->kc_arg = arg;
	v = c->kc_view;
	v.event = KWX_COEX_EV_NONE;
	v.changed = true;
	ops->apply(arg, &v);
	KWX_CHIP_UNLOCK(c->kc_lock);
	return (0);
}

void
kwx_coex_backend_clear(struct kwx_coex *c, void *arg)
{
	KWX_CHIP_ASSERT_UNOWNED(c->kc_lock);
	KWX_CHIP_LOCK(c->kc_lock);
	if (c->kc_arg == arg && c->kc_ops != &kwx_coex_noop) {
		c->kc_ops = &kwx_coex_noop;
		c->kc_arg = NULL;
	}
	KWX_CHIP_UNLOCK(c->kc_lock);
}

static int
kwx_coex_dispatch(struct kwx_coex *c, enum kwx_coex_event ev,
    const struct kwx_coex_arg *arg)
{
	struct kwx_coex_arg a = { 0 };
	int error;

	if (arg != NULL)
		a = *arg;
	error = state_machine_dispatch(&c->kc_sm, ev, &a);
	if (error == 0)
		c->kc_accepted++;
	else
		c->kc_rejected++;
	return (error);
}

int
kwx_coex_event(struct kwx_coex *c, enum kwx_coex_event ev,
    const struct kwx_coex_arg *arg)
{
	int error;

	KWX_CHIP_ASSERT_UNOWNED(c->kc_lock);
	KWX_CHIP_LOCK(c->kc_lock);
	error = kwx_coex_event_locked(c, ev, arg);
	KWX_CHIP_UNLOCK(c->kc_lock);
	return (error);
}

int
kwx_coex_event_locked(struct kwx_coex *c, enum kwx_coex_event ev,
    const struct kwx_coex_arg *arg)
{
	KWX_CHIP_ASSERT_OWNED(c->kc_lock);
	if (ev >= KWX_COEX_NEVENTS)
		return (EINVAL);
	return (kwx_coex_dispatch(c, ev, arg));
}

void
kwx_coex_poll(struct kwx_coex *c)
{
	struct kwx_coex_arg a = { 0 };
	struct kwx_coex_obs o;

	KWX_CHIP_ASSERT_UNOWNED(c->kc_lock);
	KWX_CHIP_LOCK(c->kc_lock);
	o.level = c->kc_view.bt.level;
	o.period = c->kc_view.bt.period;
	if (c->kc_ops->poll != NULL && c->kc_ops->poll(c->kc_arg, &o)) {
		a.level = o.level;
		a.period = o.period;
		(void)kwx_coex_dispatch(c, KWX_COEX_EV_BT_ACTIVITY, &a);
	}
	KWX_CHIP_UNLOCK(c->kc_lock);
}

void
kwx_coex_view_get(struct kwx_coex *c, struct kwx_coex_view *v)
{
	KWX_CHIP_ASSERT_UNOWNED(c->kc_lock);
	KWX_CHIP_LOCK(c->kc_lock);
	*v = c->kc_view;
	KWX_CHIP_UNLOCK(c->kc_lock);
}

const char *
kwx_coex_state_name(enum kwx_coex_state s)
{
	return (state_machine_state_name(&kwx_coex_def, s));
}

const char *
kwx_coex_event_name(enum kwx_coex_event ev)
{
	return (ev == KWX_COEX_EV_NONE ? "none" :
	    state_machine_event_name(&kwx_coex_def, ev));
}

void
kwx_coex_describe(struct kwx_coex *c, struct sbuf *sb)
{
	static const char *const band[] = { "-", "2g", "5g", "6g" };
	const struct kwx_coex_view *v = &c->kc_view;

	KWX_CHIP_ASSERT_UNOWNED(c->kc_lock);
	KWX_CHIP_LOCK(c->kc_lock);
	sbuf_printf(sb, "%s wifi %s", kwx_coex_state_name(v->mode),
	    v->wifi.up ? "up" : "down");
	if (v->wifi.up)
		sbuf_printf(sb, " band %s chan %u bw %u",
		    band[v->wifi.band % nitems(band)], v->wifi.chan,
		    v->wifi.bw);
	if (v->wifi.assoc)
		sbuf_printf(sb, " assoc rssi %d", v->wifi.rssi);
	sbuf_printf(sb, " bt %s", v->bt.present ? "present" : "absent");
	if (v->bt.present)
		sbuf_printf(sb, " level %u period %u", v->bt.level,
		    v->bt.period);
	sbuf_printf(sb, " last %s events %ju rejected %ju; ",
	    kwx_coex_event_name(v->event), (uintmax_t)c->kc_accepted,
	    (uintmax_t)c->kc_rejected);
	if (c->kc_ops->describe != NULL)
		c->kc_ops->describe(c->kc_arg, sb);
	else
		sbuf_cat(sb, "no backend");
	KWX_CHIP_UNLOCK(c->kc_lock);
}

#ifdef _KERNEL
static int
kwx_coex_sysctl_state(SYSCTL_HANDLER_ARGS)
{
	struct sbuf sb;
	char buf[320];
	int error;

	sbuf_new(&sb, buf, sizeof(buf), SBUF_FIXEDLEN);
	kwx_coex_describe(arg1, &sb);
	(void)sbuf_finish(&sb);
	error = sysctl_handle_string(oidp, sbuf_data(&sb), 0, req);
	sbuf_delete(&sb);
	return (error);
}

void
kwx_coex_sysctl_attach(struct sysctl_ctx_list *ctx, struct sysctl_oid *tree,
    struct kwx_coex *c)
{
	SYSCTL_ADD_PROC(ctx, SYSCTL_CHILDREN(tree), OID_AUTO, "coex_state",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, c, 0,
	    kwx_coex_sysctl_state, "A",
	    "Coexistence state, view and backend");
}
#endif
