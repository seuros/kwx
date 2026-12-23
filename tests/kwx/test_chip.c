/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/resource.h>
#include <sys/wait.h>

#include <signal.h>
#include <unistd.h>

#include "kwx/chip.h"

static int failures;

#define	FAIL(...)	do { printf("FAIL %d: ", __LINE__);		\
			    printf(__VA_ARGS__); printf("\n");		\
			    failures++; } while (0)
#define	CHECK(c, ...)	do { if (!(c)) FAIL(__VA_ARGS__); } while (0)

#define	OFF	KWX_COEX_OFF
#define	WIFI	KWX_COEX_WIFI
#define	BT	KWX_COEX_BT
#define	SHARED	KWX_COEX_SHARED
#define	NONE	KWX_COEX_NSTATES

static const uint8_t table[KWX_COEX_NEVENTS][KWX_COEX_NSTATES] = {
	[KWX_COEX_EV_WIFI_UP]	    = {	WIFI,	WIFI,	SHARED,	SHARED },
	[KWX_COEX_EV_WIFI_DOWN]	    = {	OFF,	OFF,	BT,	BT },
	[KWX_COEX_EV_WIFI_BAND]	    = {	NONE,	WIFI,	NONE,	SHARED },
	[KWX_COEX_EV_WIFI_CHAN]	    = {	NONE,	WIFI,	NONE,	SHARED },
	[KWX_COEX_EV_WIFI_ASSOC]    = {	OFF,	WIFI,	BT,	SHARED },
	[KWX_COEX_EV_WIFI_DISASSOC] = {	OFF,	WIFI,	BT,	SHARED },
	[KWX_COEX_EV_BT_PRESENT]    = {	BT,	SHARED,	BT,	SHARED },
	[KWX_COEX_EV_BT_GONE]	    = {	OFF,	WIFI,	OFF,	WIFI },
	[KWX_COEX_EV_BT_ACTIVITY]   = {	NONE,	NONE,	BT,	SHARED },
};

struct fake {
	struct kwx_coex		*coex;
	struct kwx_coex_view	 last;
	u_int			 napply;
	u_int			 nchanged;
	bool			 reenter;
	bool			 poll_ok;
	struct kwx_coex_obs	 poll_in, poll_out;
};

static void
fake_apply(void *arg, const struct kwx_coex_view *v)
{
	struct fake *f = arg;

	f->last = *v;
	f->napply++;
	if (v->changed)
		f->nchanged++;
	if (f->reenter)
		(void)kwx_coex_wifi_disassoc(f->coex);
}

static bool
fake_poll(void *arg, struct kwx_coex_obs *o)
{
	struct fake *f = arg;

	f->poll_in = *o;
	*o = f->poll_out;
	return (f->poll_ok);
}

static void
fake_describe(void *arg __unused, struct sbuf *sb)
{
	sbuf_cat(sb, "fake backend");
}

static const struct kwx_coex_ops fake_ops = {
	.apply = fake_apply,
	.poll = fake_poll,
	.describe = fake_describe,
};

static const char *
describe(struct kwx_coex *c)
{
	static char buf[512];
	struct sbuf sb;

	sbuf_new(&sb, buf, sizeof(buf), SBUF_FIXEDLEN);
	kwx_coex_describe(c, &sb);
	sbuf_finish(&sb);
	return (buf);
}

static bool
described(struct kwx_coex *c, const char *what)
{
	return (strstr(describe(c), what) != NULL);
}

static const struct kwx_coex_arg arg = { .band = KWX_COEX_BAND_2G, .chan = 6,
    .bw = 20, .rssi = -52, .level = 2, .period = 3750 };

static void
goto_state(struct kwx_coex *c, enum kwx_coex_state s)
{
	if (s == WIFI || s == SHARED)
		CHECK(kwx_coex_wifi_up(c) == 0, "wifi_up");
	if (s == BT || s == SHARED)
		CHECK(kwx_coex_bt_present(c) == 0, "bt_present");
}

static void
expect_view(struct kwx_coex_view *e, enum kwx_coex_event ev,
    enum kwx_coex_state to)
{
	switch (ev) {
	case KWX_COEX_EV_WIFI_UP:
		e->wifi.up = true;
		break;
	case KWX_COEX_EV_WIFI_DOWN:
		e->wifi.up = false;
		e->wifi.band = KWX_COEX_BAND_NONE;
		e->wifi.chan = 0;
		e->wifi.bw = 0;
		break;
	case KWX_COEX_EV_WIFI_BAND:
		e->wifi.band = arg.band;
		e->wifi.chan = 0;
		e->wifi.bw = 0;
		break;
	case KWX_COEX_EV_WIFI_CHAN:
		e->wifi.band = arg.band;
		e->wifi.chan = arg.chan;
		e->wifi.bw = arg.bw;
		break;
	case KWX_COEX_EV_WIFI_ASSOC:
		e->wifi.assoc = true;
		e->wifi.rssi = arg.rssi;
		break;
	case KWX_COEX_EV_WIFI_DISASSOC:
		e->wifi.assoc = false;
		e->wifi.rssi = 0;
		break;
	case KWX_COEX_EV_BT_PRESENT:
		e->bt.present = true;
		break;
	case KWX_COEX_EV_BT_GONE:
		memset(&e->bt, 0, sizeof(e->bt));
		break;
	case KWX_COEX_EV_BT_ACTIVITY:
		e->bt.level = arg.level;
		e->bt.period = arg.period;
		break;
	default:
		break;
	}
	e->mode = to;
	e->event = ev;
}

static bool
view_eq(const struct kwx_coex_view *a, const struct kwx_coex_view *b)
{
	return (a->wifi.up == b->wifi.up && a->wifi.assoc == b->wifi.assoc &&
	    a->wifi.band == b->wifi.band && a->wifi.chan == b->wifi.chan &&
	    a->wifi.bw == b->wifi.bw && a->wifi.rssi == b->wifi.rssi &&
	    a->bt.present == b->bt.present && a->bt.level == b->bt.level &&
	    a->bt.period == b->bt.period && a->mode == b->mode &&
	    a->event == b->event);
}

static void
test_table(void)
{
	struct kwx_chip *chip;
	struct kwx_coex *c;
	struct kwx_coex_view before, want, got;
	struct fake f;
	int error;

	for (u_int ev = 0; ev < KWX_COEX_NEVENTS; ev++) {
		for (u_int s = 0; s < KWX_COEX_NSTATES; s++) {
			chip = kwx_chip_get("table", 0);
			c = kwx_chip_coex(chip);
			goto_state(c, s);
			memset(&f, 0, sizeof(f));
			f.coex = c;
			CHECK(kwx_coex_backend_set(c, &fake_ops, &f) == 0,
			    "backend_set");
			CHECK(f.napply == 1 &&
			    f.last.event == KWX_COEX_EV_NONE &&
			    f.last.changed && f.last.mode == s,
			    "no sync apply at backend_set");
			kwx_coex_view_get(c, &before);
			CHECK(before.mode == s, "state %u, wanted %u",
			    before.mode, s);
			f.napply = 0;

			error = kwx_coex_event(c, ev, &arg);
			kwx_coex_view_get(c, &got);
			if (table[ev][s] == NONE) {
				CHECK(error == EOPNOTSUPP,
				    "%s in %s: error %d",
				    kwx_coex_event_name(ev),
				    kwx_coex_state_name(s), error);
				CHECK(f.napply == 0,
				    "apply after a rejected event");
				CHECK(view_eq(&got, &before),
				    "a rejected event changed the view");
				CHECK(described(c, " rejected 1;"),
				    "rejected count: %s", describe(c));
			} else {
				want = before;
				expect_view(&want, ev, table[ev][s]);
				CHECK(error == 0, "%s in %s: error %d",
				    kwx_coex_event_name(ev),
				    kwx_coex_state_name(s), error);
				CHECK(view_eq(&got, &want),
				    "%s in %s: view, state %s",
				    kwx_coex_event_name(ev),
				    kwx_coex_state_name(s),
				    kwx_coex_state_name(got.mode));
				CHECK(f.napply == 1 && view_eq(&f.last, &want),
				    "%s in %s: apply saw another view",
				    kwx_coex_event_name(ev),
				    kwx_coex_state_name(s));
				want.event = before.event;
				CHECK(f.last.changed ==
				    !view_eq(&want, &before),
				    "%s in %s: changed is %d",
				    kwx_coex_event_name(ev),
				    kwx_coex_state_name(s), f.last.changed);
			}
			kwx_coex_backend_clear(c, &f);
			kwx_chip_put(chip);
		}
	}
}

static void
test_repeat(void)
{
	struct kwx_chip *chip = kwx_chip_get("repeat", 0);
	struct kwx_coex *c = kwx_chip_coex(chip);
	struct kwx_coex_view v1, v2;
	struct fake f;

	memset(&f, 0, sizeof(f));
	f.coex = c;
	(void)kwx_coex_backend_set(c, &fake_ops, &f);
	f.napply = f.nchanged = 0;
	CHECK(kwx_coex_wifi_up(c) == 0, "wifi_up");
	CHECK(kwx_coex_wifi_chan(c, KWX_COEX_BAND_2G, 6, 20) == 0, "chan");
	CHECK(kwx_coex_wifi_assoc(c, -40) == 0, "assoc");
	CHECK(kwx_coex_bt_present(c) == 0, "bt_present");
	CHECK(f.napply == 4 && f.nchanged == 4, "four changes: %u/%u",
	    f.napply, f.nchanged);
	kwx_coex_view_get(c, &v1);

	CHECK(kwx_coex_wifi_up(c) == 0, "wifi_up again");
	CHECK(kwx_coex_wifi_chan(c, KWX_COEX_BAND_2G, 6, 20) == 0, "chan 2");
	CHECK(kwx_coex_wifi_assoc(c, -40) == 0, "assoc again");
	CHECK(kwx_coex_bt_present(c) == 0, "bt_present again");
	kwx_coex_view_get(c, &v2);
	v2.event = v1.event;
	CHECK(view_eq(&v1, &v2), "a repeat changed the view");
	CHECK(f.napply == 8, "repeats applied: %u", f.napply);
	CHECK(f.nchanged == 4, "a repeat marked changed: %u", f.nchanged);
	CHECK(!f.last.changed, "repeat marked changed");

	CHECK(kwx_coex_wifi_assoc(c, -70) == 0, "assoc, new rssi");
	CHECK(f.last.changed && f.last.wifi.rssi == -70, "rssi refresh");
	CHECK(kwx_coex_wifi_down(c) == 0, "wifi_down");
	CHECK(f.last.wifi.assoc && f.last.wifi.rssi == -70 &&
	    f.last.wifi.chan == 0 && f.last.wifi.bw == 0 &&
	    f.last.wifi.band == KWX_COEX_BAND_NONE && f.last.mode == BT,
	    "wifi_down: channel kept or association lost");
	CHECK(kwx_coex_wifi_up(c) == 0 && f.last.wifi.assoc,
	    "association lost over down and up");
	CHECK(kwx_coex_wifi_band(c, KWX_COEX_BAND_5G) == 0 &&
	    f.last.wifi.band == KWX_COEX_BAND_5G && f.last.wifi.chan == 0,
	    "wifi_band");
	CHECK(kwx_coex_wifi_down(c) == 0, "wifi_down again");
	CHECK(kwx_coex_wifi_disassoc(c) == 0 && !f.last.wifi.assoc &&
	    f.last.wifi.rssi == 0, "disassoc while down");
	CHECK(kwx_coex_event(c, KWX_COEX_NEVENTS, NULL) == EINVAL,
	    "bad event accepted");
	kwx_coex_backend_clear(c, &f);
	kwx_chip_put(chip);
}

static void
test_reenter(void)
{
	struct kwx_chip *chip;
	struct rlimit nocore = { 0, 0 };
	struct fake f;
	pid_t pid;
	int status = 0;

	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		(void)signal(SIGABRT, SIG_DFL);
		(void)setrlimit(RLIMIT_CORE, &nocore);
		(void)close(STDERR_FILENO);
		chip = kwx_chip_get("reenter", 0);
		memset(&f, 0, sizeof(f));
		f.coex = kwx_chip_coex(chip);
		(void)kwx_coex_backend_set(f.coex, &fake_ops, &f);
		f.reenter = true;
		(void)kwx_coex_wifi_up(f.coex);
		_exit(0);
	}
	CHECK(pid > 0 && waitpid(pid, &status, 0) == pid &&
	    WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT,
	    "an event from inside apply was not caught: status %#x", status);
}

static void
test_poll(void)
{
	struct kwx_chip *chip = kwx_chip_get("poll", 0);
	struct kwx_coex *c = kwx_chip_coex(chip);
	struct kwx_coex_view v;
	struct fake f;

	kwx_coex_poll(c);
	CHECK(strcmp(describe(c), "off wifi down bt absent last none "
	    "events 0 rejected 0; no backend") == 0, "new chip: %s",
	    describe(c));
	memset(&f, 0, sizeof(f));
	f.coex = c;
	(void)kwx_coex_backend_set(c, &fake_ops, &f);
	(void)kwx_coex_wifi_up(c);
	(void)kwx_coex_bt_present(c);
	(void)kwx_coex_bt_activity(c, 1, 100);
	f.napply = 0;

	f.poll_ok = false;
	kwx_coex_poll(c);
	CHECK(f.napply == 0, "apply without an observation");
	CHECK(f.poll_in.level == 1 && f.poll_in.period == 100,
	    "poll did not get the view's values");

	f.poll_ok = true;
	f.poll_out.level = 3;
	f.poll_out.period = 3750;
	kwx_coex_poll(c);
	kwx_coex_view_get(c, &v);
	CHECK(f.napply == 1 && f.last.event == KWX_COEX_EV_BT_ACTIVITY &&
	    f.last.changed && v.bt.level == 3 && v.bt.period == 3750,
	    "observation not applied");
	kwx_coex_poll(c);
	CHECK(f.napply == 2 && !f.last.changed, "same observation again");

	CHECK(strcmp(describe(c), "shared wifi up band - chan 0 bw 0 "
	    "bt present level 3 period 3750 last bt_activity events 5 "
	    "rejected 0; fake backend") == 0, "describe: %s", describe(c));

	CHECK(kwx_coex_backend_set(c, &fake_ops, &v) == EBUSY,
	    "second backend accepted");
	kwx_coex_backend_clear(c, &v);
	f.napply = 0;
	(void)kwx_coex_wifi_down(c);
	CHECK(f.napply == 1, "a stranger cleared the backend");
	kwx_coex_backend_clear(c, &f);
	(void)kwx_coex_wifi_up(c);
	CHECK(f.napply == 1, "apply after clear");

	CHECK(described(c, "; no backend"), "no-op describe: %s",
	    describe(c));
	kwx_chip_put(chip);
}

static void
test_registry(bool wifi_first)
{
	struct kwx_chip *w = NULL, *b = NULL, *other, *again;
	struct kwx_coex_view v;
	struct fake f;
	int wifi_sc, bt_sc, intruder;

	for (int pass = 0; pass < 2; pass++) {
		if ((pass == 0) == wifi_first) {
			w = kwx_chip_get("mt7925", 0);
			CHECK(kwx_chip_register(w, KWX_FUNC_WIFI,
			    &wifi_sc) == 0, "wifi register");
			memset(&f, 0, sizeof(f));
			f.coex = kwx_chip_coex(w);
			CHECK(kwx_coex_backend_set(f.coex, &fake_ops,
			    &f) == 0, "backend_set");
			CHECK(f.last.bt.present == !wifi_first,
			    "sync view: bt %d", f.last.bt.present);
			(void)kwx_coex_wifi_up(kwx_chip_coex(w));
		} else {
			b = kwx_chip_get("mt7925", 0);
			CHECK(kwx_chip_register(b, KWX_FUNC_BT, &bt_sc) == 0,
			    "bt register");
			(void)kwx_coex_bt_present(kwx_chip_coex(b));
		}
	}
	CHECK(w == b, "the functions got different chips");
	kwx_coex_view_get(kwx_chip_coex(w), &v);
	CHECK(v.mode == SHARED && f.last.mode == SHARED, "not shared");

	CHECK(kwx_chip_register(w, KWX_FUNC_BT, &intruder) == EBUSY,
	    "second bt function");
	f.napply = 0;
	kwx_chip_unregister(w, KWX_FUNC_BT, &intruder);
	CHECK(f.napply == 0, "a stranger unregistered bt");
	CHECK(kwx_chip_register(w, KWX_FUNC_BT, &intruder) == EBUSY,
	    "bt slot lost to a stranger");

	other = kwx_chip_get("mt7925", 1);
	again = kwx_chip_get("bcm4331", 0);
	CHECK(other != w && again != w && other != again, "keys collide");
	kwx_coex_view_get(kwx_chip_coex(other), &v);
	CHECK(v.mode == OFF, "a new chip is not off");
	kwx_chip_put(other);
	kwx_chip_put(again);
	CHECK(kwx_chip_get("a-family-name-that-cannot-fit-in-a-key", 0) ==
	    NULL, "oversize key");

	if (wifi_first) {
		kwx_coex_backend_clear(kwx_chip_coex(w), &f);
		kwx_chip_unregister(w, KWX_FUNC_WIFI, &wifi_sc);
		kwx_chip_put(w);
		kwx_coex_view_get(kwx_chip_coex(b), &v);
		CHECK(v.mode == BT && !v.wifi.up, "wifi not reported down");
		CHECK(kwx_chip_register(b, KWX_FUNC_WIFI, &wifi_sc) == 0,
		    "wifi slot not empty");
		kwx_chip_unregister(b, KWX_FUNC_WIFI, &wifi_sc);
		kwx_chip_unregister(b, KWX_FUNC_BT, &bt_sc);
		kwx_coex_view_get(kwx_chip_coex(b), &v);
		CHECK(v.mode == OFF, "bt not reported gone");
		kwx_chip_put(b);
	} else {
		f.napply = 0;
		kwx_chip_unregister(b, KWX_FUNC_BT, &bt_sc);
		kwx_chip_put(b);
		CHECK(f.napply == 1 && f.last.event == KWX_COEX_EV_BT_GONE &&
		    f.last.mode == WIFI, "bt not reported gone");
		b = kwx_chip_get("mt7925", 0);
		CHECK(b == w, "re-attach got another chip");
		CHECK(kwx_chip_register(b, KWX_FUNC_BT, &bt_sc) == 0,
		    "bt register again");
		kwx_chip_unregister(b, KWX_FUNC_BT, &bt_sc);
		kwx_chip_put(b);
		(void)kwx_coex_wifi_down(kwx_chip_coex(w));
		kwx_coex_backend_clear(kwx_chip_coex(w), &f);
		kwx_chip_unregister(w, KWX_FUNC_WIFI, &wifi_sc);
		kwx_chip_put(w);
	}
	w = kwx_chip_get("mt7925", 0);
	CHECK(strcmp(describe(kwx_chip_coex(w)), "off wifi down bt absent "
	    "last none events 0 rejected 0; no backend") == 0,
	    "the chip outlived its last reference: %s",
	    describe(kwx_chip_coex(w)));
	kwx_chip_put(w);
}

int
main(void)
{
	test_table();
	test_repeat();
	test_reenter();
	test_poll();
	test_registry(true);
	test_registry(false);
	if (failures != 0) {
		printf("%d failure(s)\n", failures);
		return (1);
	}
	printf("ok\n");
	return (0);
}
