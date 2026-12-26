/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

enum {
	MTHM_CB_ATTACH,
	MTHM_CB_START,
	MTHM_CB_STOP,
	MTHM_CB_FAIL,
};

#define	MTHM_STATE(s, n, f) { .id = (s), .parent = STATE_MACHINE_ID_NONE, \
    .initial = STATE_MACHINE_ID_NONE,					\
    .history_slot = STATE_MACHINE_ID_NONE, .flags = (f), .name = (n) }

static const state_machine_state_def_t mthm_chip_states[] = {
	MTHM_STATE(MTHM_CHIP_OFF, "off", 0),
	MTHM_STATE(MTHM_CHIP_DOWN, "down", 0),
	MTHM_STATE(MTHM_CHIP_UP, "up", 0),
	MTHM_STATE(MTHM_CHIP_SUSPENDED, "suspended", 0),
	MTHM_STATE(MTHM_CHIP_DEAD, "dead", 0),
	MTHM_STATE(MTHM_CHIP_GONE, "gone", STATE_MACHINE_STATE_F_FINAL),
};

static int
mthm_chip_attach_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx __unused)
{
	return (mthm_hw_attach(state_machine_userdata(m)));
}

static int
mthm_chip_start_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx __unused)
{
	return (mthm_hw_up(state_machine_userdata(m)));
}

static int
mthm_chip_stop_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx __unused)
{
	mthm_hw_stop(state_machine_userdata(m));
	return (0);
}

static int
mthm_chip_fail_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx __unused)
{
	mthm_hw_fail(state_machine_userdata(m));
	return (0);
}

static const state_machine_callback_def_t mthm_chip_cbs[] = {
	[MTHM_CB_ATTACH] = { mthm_chip_attach_cb, "hw_attach" },
	[MTHM_CB_START] = { mthm_chip_start_cb, "hw_up" },
	[MTHM_CB_STOP] = { mthm_chip_stop_cb, "hw_stop" },
	[MTHM_CB_FAIL] = { mthm_chip_fail_cb, "hw_fail" },
};

static const state_machine_callback_ref_t mthm_do_attach[] = {
	STATE_MACHINE_CB(BEFORE, MTHM_CB_ATTACH),
};
static const state_machine_callback_ref_t mthm_do_start[] = {
	STATE_MACHINE_CB(BEFORE, MTHM_CB_START),
};
static const state_machine_callback_ref_t mthm_do_stop[] = {
	STATE_MACHINE_CB(BEFORE, MTHM_CB_STOP),
};
static const state_machine_callback_ref_t mthm_do_fail[] = {
	STATE_MACHINE_CB(BEFORE, MTHM_CB_FAIL),
};

static const state_machine_state_id_t mthm_from_off[] = { MTHM_CHIP_OFF };
static const state_machine_state_id_t mthm_from_down[] = { MTHM_CHIP_DOWN };
static const state_machine_state_id_t mthm_from_up[] = { MTHM_CHIP_UP };
static const state_machine_state_id_t mthm_from_susp[] = {
	MTHM_CHIP_SUSPENDED
};
static const state_machine_state_id_t mthm_from_dead[] = { MTHM_CHIP_DEAD };
static const state_machine_state_id_t mthm_from_live[] = {
	MTHM_CHIP_OFF, MTHM_CHIP_DOWN, MTHM_CHIP_UP, MTHM_CHIP_SUSPENDED
};
static const state_machine_state_id_t mthm_from_started[] = {
	MTHM_CHIP_UP, MTHM_CHIP_DEAD
};
static const state_machine_state_id_t mthm_from_idle[] = {
	MTHM_CHIP_OFF, MTHM_CHIP_DOWN, MTHM_CHIP_SUSPENDED
};

#define	MTHM_EDGE(from, to, cb, ord) { .sources = (from),		\
    .source_count = nitems(from), .target = (to),			\
    .callbacks = (cb), .callback_count = (cb) == NULL ? 0 : 1,		\
    .ordinal = (ord) }

#define	MTHM_STAY(from, at, cb, ord) { .sources = (from),		\
    .source_count = nitems(from), .target = (at),			\
    .callbacks = (cb), .callback_count = 1, .ordinal = (ord),		\
    .kind = STATE_MACHINE_KIND_INTERNAL }

static const state_machine_transition_def_t mthm_attach_edges[] = {
	MTHM_EDGE(mthm_from_off, MTHM_CHIP_DOWN, mthm_do_attach, 0),
};
static const state_machine_transition_def_t mthm_start_edges[] = {
	MTHM_EDGE(mthm_from_down, MTHM_CHIP_UP, mthm_do_start, 0),
};
static const state_machine_transition_def_t mthm_stop_edges[] = {
	MTHM_EDGE(mthm_from_up, MTHM_CHIP_DOWN, mthm_do_stop, 0),
};
static const state_machine_transition_def_t mthm_suspend_edges[] = {
	MTHM_EDGE(mthm_from_up, MTHM_CHIP_SUSPENDED, mthm_do_stop, 0),
	MTHM_EDGE(mthm_from_down, MTHM_CHIP_SUSPENDED, NULL, 1),
	MTHM_STAY(mthm_from_dead, MTHM_CHIP_DEAD, mthm_do_stop, 2),
};
static const state_machine_transition_def_t mthm_resume_edges[] = {
	MTHM_EDGE(mthm_from_susp, MTHM_CHIP_DOWN, mthm_do_attach, 0),
};
static const state_machine_transition_def_t mthm_fail_edges[] = {
	MTHM_EDGE(mthm_from_live, MTHM_CHIP_DEAD, mthm_do_fail, 0),
};
static const state_machine_transition_def_t mthm_recover_edges[] = {
	MTHM_EDGE(mthm_from_dead, MTHM_CHIP_DOWN, mthm_do_attach, 0),
};
static const state_machine_transition_def_t mthm_detach_edges[] = {
	MTHM_EDGE(mthm_from_started, MTHM_CHIP_GONE, mthm_do_stop, 0),
	MTHM_EDGE(mthm_from_idle, MTHM_CHIP_GONE, NULL, 1),
};

#define	MTHM_EVENT(e, edges, n) { .id = (e),				\
    .transition_count = nitems(edges), .transitions = (edges),	\
    .completion_scope = STATE_MACHINE_ID_NONE, .name = (n) }

static const state_machine_event_def_t mthm_chip_events[] = {
	MTHM_EVENT(MTHM_CHIP_ATTACH, mthm_attach_edges, "attach"),
	MTHM_EVENT(MTHM_CHIP_START, mthm_start_edges, "start"),
	MTHM_EVENT(MTHM_CHIP_STOP, mthm_stop_edges, "stop"),
	MTHM_EVENT(MTHM_CHIP_SUSPEND, mthm_suspend_edges, "suspend"),
	MTHM_EVENT(MTHM_CHIP_RESUME, mthm_resume_edges, "resume"),
	MTHM_EVENT(MTHM_CHIP_FAIL, mthm_fail_edges, "fail"),
	MTHM_EVENT(MTHM_CHIP_RECOVER, mthm_recover_edges, "recover"),
	MTHM_EVENT(MTHM_CHIP_DETACH, mthm_detach_edges, "detach"),
};

STATE_MACHINE_CTASSERT(nitems(mthm_chip_states) == MTHM_CHIP_NSTATES,
    mthm_chip_states_complete);
STATE_MACHINE_CTASSERT(nitems(mthm_chip_events) == MTHM_CHIP_NEVENTS,
    mthm_chip_events_complete);

static const state_machine_def_t mthm_chip_def = {
	STATE_MACHINE_DEF_PREAMBLE,
	.name = "mthm-chip",
	.states = mthm_chip_states,
	.state_count = nitems(mthm_chip_states),
	.events = mthm_chip_events,
	.event_count = nitems(mthm_chip_events),
	.callbacks = mthm_chip_cbs,
	.callback_count = nitems(mthm_chip_cbs),
	.initial = MTHM_CHIP_OFF,
};

int
mthm_chip_init(struct mthm_softc *sc)
{
	return (state_machine_init(&sc->sc_chip, &mthm_chip_def, sc));
}

u_int
mthm_chip_state(struct mthm_softc *sc)
{
	return (state_machine_current(&sc->sc_chip));
}

int
mthm_chip_event(struct mthm_softc *sc, enum mthm_chip_event ev)
{
	state_machine_result_t r;
	int error;

	MTHM_SX_ASSERT(sc);
	sc->sc_dispatching = true;
	error = state_machine_dispatch_ex(&sc->sc_chip, ev, NULL, &r);
	sc->sc_dispatching = false;
	if (error == ECANCELED)
		error = r.error != 0 ? r.error : EIO;
	mthm_bus_log(sc, "chip %s: %s -> %s%s\n",
	    state_machine_event_name(&mthm_chip_def, ev),
	    state_machine_state_name(&mthm_chip_def, r.from),
	    state_machine_state_name(&mthm_chip_def,
	    error == 0 ? r.to : r.from), error == 0 ? "" : " (refused)");
	if (sc->sc_fail_deferred) {
		sc->sc_fail_deferred = false;
		if (mthm_chip_state(sc) == MTHM_CHIP_UP)
			(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
	}
	mthm_coex_wifi_state(&sc->sc_coex,
	    mthm_chip_state(sc) == MTHM_CHIP_UP);
	return (error);
}

const char *
mthm_chip_state_name(struct mthm_softc *sc)
{
	return (state_machine_state_name(&mthm_chip_def,
	    state_machine_current(&sc->sc_chip)));
}
