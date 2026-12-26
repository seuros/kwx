/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/systm.h>

#include "bcht.h"

enum {
	BCHT_CB_ATTACH,
	BCHT_CB_START,
	BCHT_CB_STOP,
};

#define	BCHT_STATE(s, n, f) { .id = (s), .parent = STATE_MACHINE_ID_NONE, \
    .initial = STATE_MACHINE_ID_NONE,					\
    .history_slot = STATE_MACHINE_ID_NONE, .flags = (f), .name = (n) }

static const state_machine_state_def_t bcht_chip_states[] = {
	BCHT_STATE(BCHT_CHIP_OFF, "off", 0),
	BCHT_STATE(BCHT_CHIP_DOWN, "down", 0),
	BCHT_STATE(BCHT_CHIP_UP, "up", 0),
	BCHT_STATE(BCHT_CHIP_SUSPENDED, "suspended", 0),
	BCHT_STATE(BCHT_CHIP_GONE, "gone", STATE_MACHINE_STATE_F_FINAL),
};

static int
bcht_chip_attach_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx __unused)
{
	return (bcht_hw_attach(state_machine_userdata(m)));
}

static int
bcht_chip_start_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx __unused)
{
	return (bcht_hw_up(state_machine_userdata(m)));
}

static int
bcht_chip_stop_cb(const state_machine_t *m,
    const state_machine_hook_ctx_t *ctx __unused)
{
	bcht_hw_stop(state_machine_userdata(m));
	return (0);
}

static const state_machine_callback_def_t bcht_chip_cbs[] = {
	[BCHT_CB_ATTACH] = { bcht_chip_attach_cb, "hw_attach" },
	[BCHT_CB_START] = { bcht_chip_start_cb, "hw_up" },
	[BCHT_CB_STOP] = { bcht_chip_stop_cb, "hw_stop" },
};

static const state_machine_callback_ref_t bcht_do_attach[] = {
	STATE_MACHINE_CB(BEFORE, BCHT_CB_ATTACH),
};
static const state_machine_callback_ref_t bcht_do_start[] = {
	STATE_MACHINE_CB(BEFORE, BCHT_CB_START),
};
static const state_machine_callback_ref_t bcht_do_stop[] = {
	STATE_MACHINE_CB(BEFORE, BCHT_CB_STOP),
};

static const state_machine_state_id_t bcht_from_off[] = { BCHT_CHIP_OFF };
static const state_machine_state_id_t bcht_from_down[] = { BCHT_CHIP_DOWN };
static const state_machine_state_id_t bcht_from_up[] = { BCHT_CHIP_UP };
static const state_machine_state_id_t bcht_from_susp[] = {
	BCHT_CHIP_SUSPENDED
};
static const state_machine_state_id_t bcht_from_idle[] = {
	BCHT_CHIP_OFF, BCHT_CHIP_DOWN, BCHT_CHIP_SUSPENDED
};

#define	BCHT_EDGE(from, to, cb, ord) { .sources = (from),		\
    .source_count = nitems(from), .target = (to),			\
    .callbacks = (cb), .callback_count = (cb) == NULL ? 0 : 1,		\
    .ordinal = (ord) }

static const state_machine_transition_def_t bcht_attach_edges[] = {
	BCHT_EDGE(bcht_from_off, BCHT_CHIP_DOWN, bcht_do_attach, 0),
};
static const state_machine_transition_def_t bcht_start_edges[] = {
	BCHT_EDGE(bcht_from_down, BCHT_CHIP_UP, bcht_do_start, 0),
};
static const state_machine_transition_def_t bcht_stop_edges[] = {
	BCHT_EDGE(bcht_from_up, BCHT_CHIP_DOWN, bcht_do_stop, 0),
};
static const state_machine_transition_def_t bcht_suspend_edges[] = {
	BCHT_EDGE(bcht_from_up, BCHT_CHIP_SUSPENDED, bcht_do_stop, 0),
	BCHT_EDGE(bcht_from_down, BCHT_CHIP_SUSPENDED, NULL, 1),
};
static const state_machine_transition_def_t bcht_resume_edges[] = {
	BCHT_EDGE(bcht_from_susp, BCHT_CHIP_DOWN, NULL, 0),
};
static const state_machine_transition_def_t bcht_detach_edges[] = {
	BCHT_EDGE(bcht_from_up, BCHT_CHIP_GONE, bcht_do_stop, 0),
	BCHT_EDGE(bcht_from_idle, BCHT_CHIP_GONE, NULL, 1),
};

#define	BCHT_EVENT(e, edges, n) { .id = (e),				\
    .transition_count = nitems(edges), .transitions = (edges),	\
    .completion_scope = STATE_MACHINE_ID_NONE, .name = (n) }

static const state_machine_event_def_t bcht_chip_events[] = {
	BCHT_EVENT(BCHT_CHIP_ATTACH, bcht_attach_edges, "attach"),
	BCHT_EVENT(BCHT_CHIP_START, bcht_start_edges, "start"),
	BCHT_EVENT(BCHT_CHIP_STOP, bcht_stop_edges, "stop"),
	BCHT_EVENT(BCHT_CHIP_SUSPEND, bcht_suspend_edges, "suspend"),
	BCHT_EVENT(BCHT_CHIP_RESUME, bcht_resume_edges, "resume"),
	BCHT_EVENT(BCHT_CHIP_DETACH, bcht_detach_edges, "detach"),
};

STATE_MACHINE_CTASSERT(nitems(bcht_chip_states) == BCHT_CHIP_NSTATES,
    bcht_chip_states_complete);
STATE_MACHINE_CTASSERT(nitems(bcht_chip_events) == BCHT_CHIP_NEVENTS,
    bcht_chip_events_complete);

static const state_machine_def_t bcht_chip_def = {
	STATE_MACHINE_DEF_PREAMBLE,
	.name = "bcht-chip",
	.states = bcht_chip_states,
	.state_count = nitems(bcht_chip_states),
	.events = bcht_chip_events,
	.event_count = nitems(bcht_chip_events),
	.callbacks = bcht_chip_cbs,
	.callback_count = nitems(bcht_chip_cbs),
	.initial = BCHT_CHIP_OFF,
};

int
bcht_chip_init(struct bcht_softc *sc)
{
	return (state_machine_init(&sc->sc_chip, &bcht_chip_def, sc));
}

u_int
bcht_chip_state(struct bcht_softc *sc)
{
	return (state_machine_current(&sc->sc_chip));
}

int
bcht_chip_event(struct bcht_softc *sc, enum bcht_chip_event ev)
{
	state_machine_result_t r;
	int error;

	BCHT_ASSERT_LOCKED(sc);
	error = state_machine_dispatch_ex(&sc->sc_chip, ev, NULL, &r);
	if (error == ECANCELED)
		error = r.error != 0 ? r.error : EIO;
	device_printf(sc->sc_dev, "chip %s: %s -> %s%s\n",
	    state_machine_event_name(&bcht_chip_def, ev),
	    state_machine_state_name(&bcht_chip_def, r.from),
	    state_machine_state_name(&bcht_chip_def,
	    error == 0 ? r.to : r.from), error == 0 ? "" : " (refused)");
	return (error);
}

const char *
bcht_chip_state_name(struct bcht_softc *sc)
{
	return (state_machine_state_name(&bcht_chip_def,
	    state_machine_current(&sc->sc_chip)));
}
