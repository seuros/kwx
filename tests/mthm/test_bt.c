/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/endian.h>

#include <err.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vendors/mediatek/bluetooth/bt.h"

static int failures;

#define	FAIL(...)	do { printf("FAIL: " __VA_ARGS__); printf("\n"); \
			    failures++; } while (0)
#define	CHECK(c, ...)	do { if (!(c)) FAIL(__VA_ARGS__); } while (0)

#define	XFER_US		400

static uint8_t *fw;
static size_t fwsize;

enum sim_fault {
	SIM_OK,
	SIM_SILENT,
	SIM_FROZEN_CLOCK,
	SIM_WRONG_OP,
	SIM_BAD_CODE,
	SIM_SHORT_EVT,
	SIM_BAD_DIR,
	SIM_BAD_PLEN,
	SIM_BAD_DLEN,
	SIM_FRAG_PROGRESS,
	SIM_IO_ERROR,
	SIM_GONE,
	SIM_BUSY,
	SIM_CHATTY,
	SIM_DRIP,
	SIM_FUNC_UNDONE,
	SIM_FUNC_LONG,
};

struct sim {
	struct mthm_bt_image	img;
	enum sim_fault		fault;
	bool			reset_stuck;
	bool			present[MTHM_BT_SECTIONS_MAX];
	int			busy[MTHM_BT_SECTIONS_MAX];
	int			empty;
	uint64_t		now;
	uint8_t			evt[16];
	int			evtlen;
	int			empty_left;
	int			cur;
	uint32_t		got;
	uint32_t		ncmd, nquery, nfrag, npoll, nsleep_poll;
	uint32_t		nsleep_busy, nsleep_act, nuhw, nfunc, nfunc_off;
	uint32_t		nsleep_rst, nsleep_rstpoll, nresets, nmisc;
	uint32_t		ncmd_reset;
	uint32_t		rst_reg;
	int			rst_step;
	bool			done[MTHM_BT_SECTIONS_MAX];
};

static void
sim_event(struct sim *s, uint8_t op, uint8_t flag)
{
	static const uint8_t tmpl[] = { 0xe4, 0x05, 0x02, 0, 0x01, 0x00, 0 };

	memcpy(s->evt, tmpl, sizeof(tmpl));
	s->evt[3] = op;
	s->evt[6] = flag;
	s->evtlen = sizeof(tmpl);
	s->empty_left = s->empty;
	if (s->fault == SIM_WRONG_OP)
		s->evt[3] = 0x07;
	if (s->fault == SIM_BAD_CODE)
		s->evt[0] = 0x0e;
	if (s->fault == SIM_SHORT_EVT)
		s->evtlen = 6;
	if (s->fault == SIM_BAD_DIR)
		s->evt[2] = 0x01;
	if (s->fault == SIM_BAD_PLEN)
		s->evt[1] = 0x06;
	if (s->fault == SIM_BAD_DLEN)
		s->evt[4] = 0x02;
	if (s->fault == SIM_SILENT || s->fault == SIM_FROZEN_CLOCK)
		s->evtlen = 0;
}

static int
sim_ctrl_in(void *arg, uint8_t type, uint8_t req, uint16_t value,
    uint16_t index, void *buf, uint16_t len, uint16_t *actlen)
{
	struct sim *s = arg;
	uint32_t reg, val;

	s->now += XFER_US;
	reg = (uint32_t)value << 16 | index;
	val = 0;
	if (type == 0xde && req == 0x01 && len == 4) {
		switch (reg) {
		case 0x70028610:
			val = s->rst_reg;
			break;
		case 0x74000024:
		case 0x74000308:
			break;
		case 0x70002510:
			CHECK(s->nsleep_rst == s->nresets + 1,
			    "sim: reset status read before the 100 ms");
			val = !s->reset_stuck && ++s->nmisc % 3 == 0 ? 0x100 :
			    0;
			break;
		default:
			FAIL("sim: uhw read of register %#x", reg);
		}
		le32enc(buf, val);
		*actlen = 4;
		return (0);
	}
	CHECK(type == 0xc0 && req == 0x63 && len == 4,
	    "sim: unexpected IN %02x %02x len %u", type, req, len);
	switch (reg) {
	case 0x80000008:
		val = 0x4254;
		break;
	case 0x70010200:
		val = 0x7925;
		if (s->rst_step == 6) {
			s->rst_step = 0;
			s->rst_reg = 0x1100;
			s->nresets++;
			s->evtlen = 0;
			s->cur = -1;
			memset(s->done, 0, sizeof(s->done));
		}
		break;
	case 0x80021004:
		val = 0x4200;
		break;
	case 0x70010020:
		val = 0x0310;
		break;
	default:
		FAIL("sim: read of register %#x", reg);
	}
	le32enc(buf, val);
	*actlen = 4;
	return (0);
}

static int
sim_ctrl_out(void *arg, uint8_t type, uint8_t req, uint16_t value,
    uint16_t index, const void *buf, uint16_t len)
{
	static const uint32_t rst_want[] = { 0x1120, 0x2020, 0x2021 };
	struct sim *s = arg;
	uint32_t reg, val;

	s->now += XFER_US;
	reg = (uint32_t)value << 16 | index;
	CHECK(type == 0x5e && req == 0x02 && len == 4,
	    "sim: unexpected OUT %02x %02x len %u", type, req, len);
	val = le32dec(buf);
	switch (reg) {
	case 0x70028610:
		CHECK(s->rst_step == 0 || s->rst_step == 1 ||
		    s->rst_step == 3, "sim: reset write at step %d",
		    s->rst_step);
		CHECK(val == rst_want[s->rst_step == 3 ? 2 : s->rst_step],
		    "sim: reset step %d wrote %#x", s->rst_step, val);
		s->rst_reg = val;
		s->rst_step++;
		break;
	case 0x74011890:
		CHECK(val == 0x00010001, "sim: endpoint reset option %#x",
		    val);
		if (s->rst_step == 2) {
			s->rst_step++;
			break;
		}
		CHECK(s->nsleep_act >= 1,
		    "sim: register write before the 120 ms");
		s->nuhw++;
		break;
	case 0x74000024:
	case 0x74000308:
		CHECK(val == 0xff && s->rst_step ==
		    (reg == 0x74000024 ? 4 : 5),
		    "sim: interrupt clear %#x at step %d", val, s->rst_step);
		s->rst_step++;
		break;
	default:
		FAIL("sim: write of register %#x", reg);
	}
	return (0);
}

static void
sim_query(struct sim *s, const uint8_t *p, size_t n)
{
	struct mthm_bt_section sec;
	uint32_t i;

	s->nquery++;
	CHECK(n == 53 && p[0] == 0, "sim: query of %zu bytes, mode %u", n,
	    p[0]);
	for (i = 0; i < s->img.nsections; i++) {
		mthm_bt_image_section(&s->img, i, &sec);
		if (sec.dl_size != 0 && memcmp(p + 1, sec.info, 52) == 0)
			break;
	}
	if (i == s->img.nsections) {
		FAIL("sim: query matches no section");
		sim_event(s, 0x01, 0);
		return;
	}
	CHECK(!s->done[i], "sim: section %u queried after it was settled", i);
	if (s->busy[i] > 0 || (s->fault == SIM_BUSY && i == 0)) {
		if (s->busy[i] > 0)
			s->busy[i]--;
		sim_event(s, 0x01, 1);
	} else if (s->present[i]) {
		s->done[i] = true;
		sim_event(s, 0x01, 2);
	} else {
		s->cur = i;
		s->got = 0;
		sim_event(s, 0x01, 0);
	}
}

static void
sim_fragment(struct sim *s, uint8_t flag, const uint8_t *p, size_t n)
{
	struct mthm_bt_section sec;
	uint8_t want;

	s->nfrag++;
	if (s->cur < 0) {
		FAIL("sim: fragment with no section open");
		sim_event(s, 0x01, 0);
		return;
	}
	mthm_bt_image_section(&s->img, s->cur, &sec);
	if (s->got == 0)
		want = 1;
	else if (s->got + n == sec.dl_size)
		want = 3;
	else
		want = 2;
	CHECK(flag == want, "sim: section %d offset %u flag %u, want %u",
	    s->cur, s->got, flag, want);
	CHECK(n == (sec.dl_size - s->got < 250 ? sec.dl_size - s->got : 250),
	    "sim: section %d offset %u fragment of %zu", s->cur, s->got, n);
	CHECK(s->got + n <= sec.dl_size &&
	    memcmp(p, sec.data + s->got, n) == 0,
	    "sim: section %d offset %u payload differs", s->cur, s->got);
	s->got += n;
	if (s->got >= sec.dl_size) {
		s->done[s->cur] = true;
		s->cur = -1;
	}
	sim_event(s, 0x01,
	    s->fault == SIM_FRAG_PROGRESS && s->nfrag == 3 ? 1 : 0);
}

static void
sim_func(struct sim *s)
{
	sim_event(s, 0x06, s->fault == SIM_FUNC_UNDONE ? 1 : 0);
	if (s->fault == SIM_FUNC_LONG) {
		s->evt[1] = 0x07;
		s->evt[4] = 0x03;
		s->evt[7] = 0x04;
		s->evt[8] = 0x04;
		s->evtlen = 9;
	}
}

static int
sim_hci_cmd(void *arg, const void *cmd, uint16_t len)
{
	struct sim *s = arg;
	const uint8_t *p = cmd;
	size_t n;

	s->now += XFER_US;
	s->ncmd++;
	if (s->nresets != 0)
		s->ncmd_reset++;
	if (s->fault == SIM_IO_ERROR && s->ncmd == 5)
		return (EIO);
	if (s->fault == SIM_GONE && s->ncmd == 5)
		return (ENXIO);
	CHECK(s->evtlen == 0 || s->fault != SIM_OK,
	    "sim: command %u sent before the last event was read", s->ncmd);
	if (len < 8 || len > 258) {
		FAIL("sim: command of %u bytes", len);
		return (0);
	}
	n = len - 8;
	CHECK(le16dec(p) == 0xfc6f && p[2] == len - 3 && p[3] == 0x01 &&
	    le16dec(p + 5) == n + 1, "sim: bad WMT framing, %u bytes", len);
	if (p[4] == 0x01 && p[7] == 0)
		sim_query(s, p + 8, n);
	else if (p[4] == 0x01)
		sim_fragment(s, p[7], p + 8, n);
	else if (p[4] == 0x06 && n == 1 && p[8] == 0) {
		CHECK(p[7] == 0, "sim: bad function control");
		s->nfunc_off++;
		sim_func(s);
		s->empty_left = 13;
	} else if (p[4] == 0x06) {
		CHECK(p[7] == 0 && n == 1 && p[8] == 1,
		    "sim: bad function control");
		CHECK(s->nuhw == s->nfunc + 1, "sim: function control "
		    "before the register write");
		s->nfunc++;
		sim_func(s);
		s->empty_left = 23;
	} else
		FAIL("sim: WMT op %#x", p[4]);
	return (0);
}

static int
sim_poll_event(void *arg, void *buf, uint16_t len, uint16_t *actlen)
{
	struct sim *s = arg;

	s->now += s->fault == SIM_FROZEN_CLOCK ? 0 : XFER_US;
	s->npoll++;
	CHECK(len == 64, "sim: poll for %u bytes", len);
	*actlen = 0;
	if (s->fault == SIM_CHATTY ||
	    (s->fault == SIM_DRIP && s->npoll % 40 == 0))
		sim_event(s, 0x06, 0);
	if (s->evtlen == 0)
		return (0);
	if (s->empty_left > 0) {
		s->empty_left--;
		return (0);
	}
	memcpy(buf, s->evt, s->evtlen);
	*actlen = s->evtlen;
	s->evtlen = 0;
	return (0);
}

static void
sim_sleep_us(void *arg, uint32_t us)
{
	struct sim *s = arg;

	if (s->fault != SIM_FROZEN_CLOCK)
		s->now += us;
	if (us == 500)
		s->nsleep_poll++;
	else if (us == 100000 && s->rst_step == 6)
		s->nsleep_rst++;
	else if (us == 100000)
		s->nsleep_busy++;
	else if (us == 120000)
		s->nsleep_act++;
	else if (us == 20000 && s->rst_step == 6)
		s->nsleep_rstpoll++;
	else
		FAIL("sim: sleep of %u us", us);
}

static uint64_t
sim_uptime_us(void *arg)
{
	return (((struct sim *)arg)->now);
}

static void
sim_init(struct sim *s, struct mthm_bt_transport *t)
{
	struct mthm_bt_result res;

	memset(s, 0, sizeof(*s));
	s->cur = -1;
	s->now = 1000000;
	s->rst_reg = 0x1100;
	if (mthm_bt_image_parse(&s->img, fw, fwsize, &res) != 0)
		errx(1, "firmware: %s", res.errmsg);
	t->arg = s;
	t->ctrl_in = sim_ctrl_in;
	t->ctrl_out = sim_ctrl_out;
	t->hci_cmd = sim_hci_cmd;
	t->poll_event = sim_poll_event;
	t->sleep_us = sim_sleep_us;
	t->uptime_us = sim_uptime_us;
}

static int
sim_run(struct mthm_bt_transport *t, struct mthm_bt_result *res,
    bool exclusive)
{
	struct mthm_bt_session ses;
	struct mthm_bt_image img;
	int error;

	mthm_bt_begin(&ses, t, res, MTHM_BT_START_BUDGET_US);
	error = mthm_bt_image_parse(&img, fw, fwsize, res);
	if (error != 0)
		return (error);
	error = mthm_bt_start(&ses, &img, exclusive);
	CHECK(res->hw_id == 0x4254 && res->chip_id == 0x7925 &&
	    res->fw_ver == 0x4200 && res->fw_flavor == 0x0310,
	    "identify: %#x %#x %#x %#x", res->hw_id, res->chip_id,
	    res->fw_ver, res->fw_flavor);
	return (error);
}

static void
test_table(void)
{
	struct mthm_bt_result res;
	struct mthm_bt_section sec;
	struct mthm_bt_image img;
	uint32_t frags, i, total;

	if (mthm_bt_image_parse(&img, fw, fwsize, &res) != 0)
		errx(1, "firmware: %s", res.errmsg);
	printf("image: %zu bytes, build %s platform %s hwver %#x swver %#x, "
	    "%u sections\n", img.size, img.datetime, img.platform, img.hwver,
	    img.swver, img.nsections);
	printf(" # sectype    offset   secsize  dladdr     dlsize   "
	    "fragments (last)\n");
	total = frags = 0;
	for (i = 0; i < img.nsections; i++) {
		if (mthm_bt_image_section(&img, i, &sec) != 0)
			errx(1, "section %u", i);
		printf("%2u %#010x %#08x %#08x %#010x %#08x ", i, sec.type,
		    sec.offset, sec.size, sec.dl_addr, sec.dl_size);
		if (sec.dl_size == 0) {
			printf("not sent\n");
			continue;
		}
		printf("%u (%u)\n", (sec.dl_size + 249) / 250,
		    (sec.dl_size - 1) % 250 + 1);
		total += sec.dl_size;
		frags += (sec.dl_size + 249) / 250;
	}
	printf("downloadable: %u bytes in %u fragments\n", total, frags);
	CHECK(mthm_bt_image_section(&img, img.nsections, &sec) == ENOENT,
	    "section past the end accepted");
}

static void
test_malformed(void)
{
	struct mthm_bt_result res;
	struct mthm_bt_image img;
	uint8_t *b;
	size_t sizes[] = { 0, 1, 95, 96, 96 + 63, 96 + 64 * 5 - 1 };

	b = malloc(fwsize);
	for (size_t i = 0; i < nitems(sizes); i++) {
		memcpy(b, fw, fwsize);
		CHECK(mthm_bt_image_parse(&img, b, sizes[i], &res) == EINVAL,
		    "accepted a %zu byte image", sizes[i]);
	}
	CHECK(mthm_bt_image_parse(&img, NULL, fwsize, &res) == EINVAL,
	    "accepted a null image");

	memcpy(b, fw, fwsize);
	le32enc(b + 0x2c, 0);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == EINVAL,
	    "accepted 0 sections");
	le32enc(b + 0x2c, 0xffffffff);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == EINVAL,
	    "accepted 2^32-1 sections");
	le32enc(b + 0x2c, 0x04000001);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == EINVAL,
	    "accepted a wrapping section count");
	le32enc(b + 0x2c, MTHM_BT_SECTIONS_MAX + 1);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == EINVAL,
	    "accepted too many sections");

	memcpy(b, fw, fwsize);
	le32enc(b + 0x60 + 64 * 2 + 4, (uint32_t)fwsize + 1);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == EINVAL,
	    "accepted an offset past the end");
	memcpy(b, fw, fwsize);
	le32enc(b + 0x60 + 64 * 2 + 16, (uint32_t)fwsize);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == EINVAL,
	    "accepted a size past the end");
	memcpy(b, fw, fwsize);
	le32enc(b + 0x60 + 64 * 2 + 4, 0xfffffff0);
	le32enc(b + 0x60 + 64 * 2 + 16, 0x20);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == EINVAL,
	    "accepted a wrapping offset + size");
	memcpy(b, fw, fwsize);
	le32enc(b + 0x60 + 64 * 2 + 4, (uint32_t)fwsize - 0xa200);
	CHECK(mthm_bt_image_parse(&img, b, fwsize, &res) == 0,
	    "refused a section ending at the last byte: %s", res.errmsg);
	CHECK(img.nsections == 5, "section count %u", img.nsections);
	CHECK(mthm_bt_image_parse(&img, fw, fwsize - 0x100, &res) == EINVAL,
	    "accepted a truncated image");
	free(b);
}

static void
test_cold(void)
{
	struct mthm_bt_session ses;
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct mthm_bt_image img;
	struct sim s;
	int error;

	sim_init(&s, &t);
	s.empty = 1;
	s.busy[1] = 3;
	error = sim_run(&t, &res, true);
	CHECK(error == 0, "cold: error %d: %s", error, res.errmsg);
	CHECK(res.sections == 3 && res.present == 0 && res.downloaded == 3 &&
	    res.fragments == 1793 && res.busy == 3 && res.activated &&
	    res.resets == 0 && res.drained == 0 && !res.recover &&
	    !res.reenumerate,
	    "cold: %u sections, %u present, %u downloaded, %u fragments, "
	    "%u busy", res.sections, res.present, res.downloaded,
	    res.fragments, res.busy);
	CHECK(s.done[0] && s.done[1] && s.done[2] && s.cur == -1,
	    "cold: a section is incomplete");
	CHECK(s.nquery == 6 && s.nfrag == 1793 && s.nuhw == 1 &&
	    s.nfunc == 1 && s.ncmd == 6 + 1793 + 1,
	    "cold: %u queries, %u fragments, %u commands", s.nquery, s.nfrag,
	    s.ncmd);
	CHECK(s.nsleep_busy == 3 && s.nsleep_act == 1 &&
	    s.nsleep_poll == 6 + 1793 + 23 &&
	    s.npoll == 1 + 2 * (6 + 1793) + 24,
	    "cold: %u busy sleeps, %u poll sleeps, %u polls", s.nsleep_busy,
	    s.nsleep_poll, s.npoll);
	CHECK(res.exchanges == s.ncmd && res.polls == s.npoll - 1,
	    "cold: counters %u/%u against %u/%u", res.exchanges, res.polls,
	    s.ncmd, s.npoll);
	printf("cold: %u sections: %u present, %u downloaded, %u fragments, "
	    "%u polls, %ju ms on the fake clock\n", res.sections,
	    res.present, res.downloaded, res.fragments, res.polls,
	    (uintmax_t)(s.now - 1000000) / 1000);

	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == 0 && s.nfunc_off == 1 && res.polls == 14 &&
	    res.drained == 0, "off: error %d, %u commands, %u polls", error,
	    s.nfunc_off, res.polls);
	sim_event(&s, 0x06, 0);
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == 0 && res.drained == 1 && s.nfunc_off == 2 &&
	    res.polls == 14, "off, stale ON answer: error %d, %u drained, "
	    "%u commands", error, res.drained, s.nfunc_off);
	printf("off, stale ON answer: drained %u, then off\n", res.drained);
	s.fault = SIM_CHATTY;
	s.empty = 0;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == EBUSY && s.nfunc_off == 2,
	    "off, endless events: error %d, %u commands", error,
	    s.nfunc_off);
	s.fault = SIM_DRIP;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == EBUSY && s.nfunc_off == 2 && res.drained > 1 &&
	    res.drained < MTHM_BT_DRAIN_MAX, "off, no quiet: error %d, "
	    "%u drained, %u commands", error, res.drained, s.nfunc_off);
	printf("off, no quiet: error %d after %u events: %s\n", error,
	    res.drained, res.errmsg);
	s.fault = SIM_FUNC_UNDONE;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == EIO && s.nfunc_off == 3,
	    "off, status 1: error %d (%s)", error, res.errmsg);
	printf("off, status 1: error %d: %s\n", error, res.errmsg);
	s.fault = SIM_FUNC_LONG;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == EIO && s.nfunc_off == 4,
	    "off, 9 bytes: error %d (%s)", error, res.errmsg);
	printf("off, 9 bytes: error %d: %s\n", error, res.errmsg);
	s.fault = SIM_SILENT;
	s.now = 5000000;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == ETIMEDOUT && s.nfunc_off == 5 &&
	    s.now - 5000000 <= MTHM_BT_STOP_BUDGET_US + 3 * XFER_US + 500,
	    "off, silent: error %d, %ju us", error,
	    (uintmax_t)(s.now - 5000000));
	printf("off, silent: error %d after %ju ms: %s\n", error,
	    (uintmax_t)(s.now - 5000000) / 1000, res.errmsg);

	sim_init(&s, &t);
	s.present[0] = s.present[1] = s.present[2] = true;
	error = sim_run(&t, &res, true);
	CHECK(error == 0 && res.present == 3 && res.downloaded == 0 &&
	    res.fragments == 0 && s.ncmd == 4 && res.activated,
	    "repeat: error %d, %u present, %u commands", error, res.present,
	    s.ncmd);

	sim_init(&s, &t);
	sim_event(&s, 0x06, 0);
	error = sim_run(&t, &res, true);
	CHECK(error == 0 && res.drained == 1 && res.downloaded == 3,
	    "stale event: error %d (%s), %u drained", error, res.errmsg,
	    res.drained);
	printf("stale event: drained %u, then %u sections downloaded\n",
	    res.drained, res.downloaded);

	sim_init(&s, &t);
	s.fault = SIM_CHATTY;
	error = sim_run(&t, &res, true);
	CHECK(error == EBUSY && res.drained == MTHM_BT_DRAIN_MAX &&
	    s.ncmd == 0 && s.nresets == 0 && res.resets == 0 &&
	    !res.reenumerate, "endless events: error %d, %u drained, "
	    "%u commands, %u resets", error, res.drained, s.ncmd, s.nresets);
	printf("endless events: error %d: %s\n", error, res.errmsg);

	sim_init(&s, &t);
	s.present[0] = s.present[1] = s.present[2] = true;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_START_BUDGET_US);
	if (mthm_bt_image_parse(&img, fw, fwsize, &res) != 0)
		errx(1, "firmware: %s", res.errmsg);
	error = mthm_bt_resume(&ses, &img);
	CHECK(error == 0 && s.ncmd == 4 && s.nfunc == 1 && s.nuhw == 1 &&
	    res.activated && res.present == 3 && !res.recover,
	    "resume, state kept: error %d, %u commands, %u enables", error,
	    s.ncmd, s.nfunc);
	sim_init(&s, &t);
	s.present[0] = s.present[1] = true;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_START_BUDGET_US);
	error = mthm_bt_resume(&ses, &img);
	CHECK(error == 0 && res.downloaded == 1 && res.fragments == 166 &&
	    s.nfunc == 1 && s.nuhw == 1 && res.activated,
	    "resume, state lost: error %d, %u downloaded, %u enables", error,
	    res.downloaded, s.nfunc);
	printf("resume: state kept 4 commands; section 2 lost %u fragments "
	    "and an enable\n", res.fragments);
	sim_init(&s, &t);
	s.present[0] = s.present[1] = s.present[2] = true;
	s.fault = SIM_FUNC_UNDONE;
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_START_BUDGET_US);
	error = mthm_bt_resume(&ses, &img);
	CHECK(error == EIO && !res.activated && res.recover &&
	    res.resets == 0 && s.nresets == 0,
	    "resume, function off: error %d, %u resets", error, s.nresets);
	printf("resume, function off: error %d, recovery required: %s\n",
	    error, res.errmsg);

	sim_init(&s, &t);
	mthm_bt_begin(&ses, &t, &res, 0);
	error = mthm_bt_start(&ses, &img, true);
	CHECK(error == ETIMEDOUT && s.ncmd == 0 && s.npoll == 0 &&
	    s.now == 1000000, "no budget: error %d, %u commands", error,
	    s.ncmd);
}

static void
test_fault(const char *name, enum sim_fault fault, bool exclusive, int want,
    uint32_t maxpolls)
{
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct sim s;
	uint32_t resets;
	int error;

	sim_init(&s, &t);
	s.fault = fault;
	error = sim_run(&t, &res, exclusive);
	resets = !exclusive || want == ENXIO || want == EBUSY ? 0 : 1;
	CHECK(error == want, "%s: error %d (%s), want %d", name, error,
	    res.errmsg, want);
	CHECK(res.resets == resets && s.nresets == resets &&
	    res.reenumerate == (resets != 0) && s.ncmd_reset == 0,
	    "%s: %u resets, chip saw %u, %u commands after", name,
	    res.resets, s.nresets, s.ncmd_reset);
	CHECK(res.recover == (!exclusive && resets == 0 && want != ENXIO &&
	    want != EBUSY), "%s: recovery %d", name, res.recover);
	CHECK(want == ENXIO || want == EBUSY || res.errmsg_first[0] != '\0',
	    "%s: first failure not kept", name);
	CHECK(s.npoll <= maxpolls, "%s: %u polls", name, s.npoll);
	CHECK(s.now - 1000000 <= MTHM_BT_START_BUDGET_US + 10000000,
	    "%s: took %ju ms", name, (uintmax_t)(s.now - 1000000) / 1000);
	CHECK(!res.activated && res.errmsg[0] != '\0',
	    "%s: enabled, or no message", name);
	printf("%s%s: error %d, %u reset, %u polls, %ju ms: %s\n", name,
	    exclusive ? "" : ", shared", error, res.resets, s.npoll,
	    (uintmax_t)(s.now - 1000000) / 1000,
	    res.errmsg_first[0] != '\0' ? res.errmsg_first : res.errmsg);
}

static void
test_busy_then_fail(void)
{
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct sim s;
	int error;

	sim_init(&s, &t);
	s.busy[0] = 2;
	s.fault = SIM_FUNC_UNDONE;
	error = sim_run(&t, &res, true);
	CHECK(error == EIO && res.busy == 2 && res.resets == 0 &&
	    s.nresets == 0 && res.recover && !res.reenumerate,
	    "busy, then not on: error %d, %u resets", error, s.nresets);
	printf("busy, then not on: error %d, recovery required: %s\n", error,
	    res.errmsg);
}

static void
test_reset_stuck(void)
{
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct sim s;
	int error;

	sim_init(&s, &t);
	s.fault = SIM_WRONG_OP;
	s.reset_stuck = true;
	error = sim_run(&t, &res, true);
	CHECK(error == EIO && res.resets == 1 && res.recover &&
	    !res.reenumerate && s.nsleep_rstpoll == MTHM_BT_RESET_POLLS &&
	    s.nfunc == 0 && s.ncmd_reset == 0,
	    "stuck reset: error %d, %u status polls", error,
	    s.nsleep_rstpoll);
	printf("stuck reset: error %d after %u status polls: %s\n", error,
	    s.nsleep_rstpoll, res.errmsg);
}

struct rec {
	char		tag[20];
	int		line;
	bool		in;
	bool		complete;
	unsigned int	setup[5];
	uint8_t		data[64];
	int		ndata;
	int		actlen;
};

struct replay {
	const char	*name;
	struct rec	*recs;
	int		 nrecs;
	int		 pos;
	uint64_t	 now;
	uint32_t	 empty, sleeps_poll, sleeps_act, sleeps_other;
	uint32_t	 cmds, extra, drain_sleeps;
};

static int
hexbytes(char *s, uint8_t *out, int max)
{
	int n;

	for (n = 0; *s != '\0' && n < max; ) {
		if (*s == ' ' || *s == '\n') {
			s++;
			continue;
		}
		if (sscanf(s, "%2hhx", &out[n]) != 1)
			break;
		n++;
		s += 2;
	}
	return (n);
}

static void
replay_load(struct replay *rp, const char *path, bool shutdown)
{
	static const uint8_t func_off[] = { 0x6f, 0xfc, 0x06, 0x01, 0x06,
	    0x02, 0x00, 0x00, 0x00 };
	uint8_t head[sizeof(func_off)];
	char line[512], tag[20], type, addr[32], dev[16], *eq;
	unsigned int f[5], dlen;
	struct rec *r;
	FILE *fp;
	int i, lineno, off, st;

	memset(rp, 0, sizeof(*rp));
	rp->name = path;
	rp->now = 1000000;
	rp->recs = calloc(8192, sizeof(*rp->recs));
	dev[0] = '\0';
	if ((fp = fopen(path, "r")) == NULL)
		err(1, "%s", path);
	for (lineno = 1; fgets(line, sizeof(line), fp) != NULL; lineno++) {
		if (sscanf(line, "%19s %*s %c %31s %n", tag, &type, addr,
		    &off) != 3 || addr[0] != 'C')
			continue;
		if (type == 'S') {
			if (sscanf(line + off, "s %x %x %x %x %x %u", &f[0],
			    &f[1], &f[2], &f[3], &f[4], &dlen) != 6)
				continue;
			if (dev[0] == '\0') {
				if (f[0] != 0xc0 || f[1] != 0x63)
					continue;
				snprintf(dev, sizeof(dev), "%s", addr + 2);
			}
			if (strcmp(addr + 2, dev) != 0)
				continue;
			if (f[0] == 0x01 && f[1] == 0x0b) {
				if (!shutdown || rp->nrecs != 0)
					break;
				continue;
			}
			if (shutdown && rp->nrecs == 0 &&
			    ((eq = strchr(line + off, '=')) == NULL ||
			    hexbytes(eq + 1, head, sizeof(head)) !=
			    sizeof(head) ||
			    memcmp(head, func_off, sizeof(head)) != 0))
				continue;
			if (rp->nrecs == 8192)
				errx(1, "%s: too many transfers", path);
			r = &rp->recs[rp->nrecs++];
			snprintf(r->tag, sizeof(r->tag), "%s", tag);
			r->line = lineno;
			r->in = addr[1] == 'i';
			memcpy(r->setup, f, sizeof(f));
			if ((eq = strchr(line + off, '=')) != NULL)
				r->ndata = hexbytes(eq + 1, r->data,
				    sizeof(r->data));
		} else if (type == 'C' && dev[0] != '\0' &&
		    strcmp(addr + 2, dev) == 0) {
			for (i = rp->nrecs - 1; i >= 0; i--)
				if (!rp->recs[i].complete &&
				    strcmp(rp->recs[i].tag, tag) == 0)
					break;
			if (i < 0)
				continue;
			r = &rp->recs[i];
			if (sscanf(line + off, "%d %d", &st, &r->actlen) != 2
			    || st != 0)
				errx(1, "%s:%d: failed transfer", path,
				    lineno);
			r->complete = true;
			if (r->in && (eq = strchr(line + off, '=')) != NULL)
				r->ndata = hexbytes(eq + 1, r->data,
				    sizeof(r->data));
			if (r->in && r->ndata != r->actlen)
				errx(1, "%s:%d: reply cut short", path,
				    lineno);
		}
	}
	fclose(fp);
	for (i = 0; i < rp->nrecs; i++)
		if (!rp->recs[i].complete)
			errx(1, "%s:%d: transfer never completed", path,
			    rp->recs[i].line);
}

static struct rec *
replay_next(struct replay *rp, bool in, uint8_t type, uint8_t req,
    uint16_t value, uint16_t index, uint16_t len)
{
	struct rec *r;

	rp->now += XFER_US;
	if (rp->pos >= rp->nrecs) {
		FAIL("%s: transfer %d (%02x %02x %04x %04x %04x) is past "
		    "the end of the capture", rp->name, rp->pos, type, req,
		    value, index, len);
		rp->pos++;
		return (NULL);
	}
	r = &rp->recs[rp->pos++];
	if (r->in != in || r->setup[0] != type || r->setup[1] != req ||
	    r->setup[2] != value || r->setup[3] != index ||
	    r->setup[4] != len) {
		FAIL("%s:%d: sent %s %02x %02x %04x %04x %04x, capture has "
		    "%s %02x %02x %04x %04x %04x", rp->name, r->line,
		    in ? "Ci" : "Co", type, req, value, index, len,
		    r->in ? "Ci" : "Co", r->setup[0], r->setup[1],
		    r->setup[2], r->setup[3], r->setup[4]);
		return (NULL);
	}
	return (r);
}

static int
replay_in(void *arg, uint8_t type, uint8_t req, uint16_t value,
    uint16_t index, void *buf, uint16_t len, uint16_t *actlen)
{
	struct replay *rp = arg;
	struct rec *r;

	r = replay_next(rp, true, type, req, value, index, len);
	if (r == NULL)
		return (EIO);
	memcpy(buf, r->data, r->actlen);
	*actlen = r->actlen;
	if (r->actlen == 0)
		rp->empty++;
	return (0);
}

static int
replay_out(void *arg, uint8_t type, uint8_t req, uint16_t value,
    uint16_t index, const void *buf, uint16_t len)
{
	struct replay *rp = arg;
	struct rec *r;

	r = replay_next(rp, false, type, req, value, index, len);
	if (r == NULL)
		return (EIO);
	if (r->actlen != len || r->ndata != (len < 32 ? len : 32) ||
	    memcmp(buf, r->data, r->ndata) != 0)
		FAIL("%s:%d: payload differs in the first %d bytes",
		    rp->name, r->line, r->ndata);
	return (0);
}

static int
replay_hci_cmd(void *arg, const void *cmd, uint16_t len)
{
	((struct replay *)arg)->cmds++;
	return (replay_out(arg, 0x20, 0x00, 0, 0, cmd, len));
}

static int
replay_poll_event(void *arg, void *buf, uint16_t len, uint16_t *actlen)
{
	struct replay *rp = arg;

	if (rp->cmds == 0) {
		CHECK(len == 64, "%s: drain poll for %u bytes", rp->name, len);
		rp->now += XFER_US;
		rp->extra++;
		*actlen = 0;
		return (0);
	}
	return (replay_in(arg, 0xc0, 0x01, 0x0030, 0, buf, len, actlen));
}

static void
replay_sleep_us(void *arg, uint32_t us)
{
	struct replay *rp = arg;

	rp->now += us;
	if (us == 500 && rp->cmds == 0)
		rp->drain_sleeps++;
	else if (us == 500)
		rp->sleeps_poll++;
	else if (us == 120000)
		rp->sleeps_act++;
	else
		rp->sleeps_other++;
}

static uint64_t
replay_uptime_us(void *arg)
{
	return (((struct replay *)arg)->now);
}

static void
replay_open(struct replay *rp, struct mthm_bt_transport *t, const char *path,
    bool shutdown)
{
	int nin, nout;

	replay_load(rp, path, shutdown);
	nin = nout = 0;
	for (int i = 0; i < rp->nrecs; i++) {
		if (rp->recs[i].in)
			nin++;
		else
			nout++;
	}
	t->arg = rp;
	t->ctrl_in = replay_in;
	t->ctrl_out = replay_out;
	t->hci_cmd = replay_hci_cmd;
	t->poll_event = replay_poll_event;
	t->sleep_us = replay_sleep_us;
	t->uptime_us = replay_uptime_us;
	printf("  %s: lines %d-%d, %d control transfers (%d OUT, %d IN)\n",
	    shutdown ? "shutdown" : "bring-up",
	    rp->nrecs ? rp->recs[0].line : 0,
	    rp->nrecs ? rp->recs[rp->nrecs - 1].line : 0, rp->nrecs, nout,
	    nin);
}

static void
test_replay(const char *path)
{
	struct mthm_bt_session ses;
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct mthm_bt_image img;
	struct replay rp;
	int error;

	printf("%s\n", path);
	replay_open(&rp, &t, path, false);
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_START_BUDGET_US);
	if (mthm_bt_image_parse(&img, fw, fwsize, &res) != 0)
		errx(1, "firmware: %s", res.errmsg);
	error = mthm_bt_start(&ses, &img, true);
	CHECK(error == 0, "%s: start: error %d: %s", path, error,
	    res.errmsg);
	CHECK(rp.pos == rp.nrecs, "%s: emitted %d transfers, capture has %d",
	    path, rp.pos, rp.nrecs);
	CHECK(rp.extra == 1 && rp.drain_sleeps == 0 && res.drained == 0 &&
	    res.resets == 0,
	    "%s: %u drain polls, %u resets", path, rp.extra, res.resets);
	CHECK(rp.sleeps_poll == rp.empty && rp.sleeps_act == 1 &&
	    rp.sleeps_other == 0, "%s: %u poll sleeps for %u empty polls, "
	    "%u activation sleeps, %u others", path, rp.sleeps_poll,
	    rp.empty, rp.sleeps_act, rp.sleeps_other);
	printf("    chip %#x hw %#x fw %#x flavor %#x\n", res.chip_id,
	    res.hw_id, res.fw_ver, res.fw_flavor);
	printf("    %u sections: %u present, %u downloaded, %u fragments; "
	    "%u commands, %u polls (%u empty), function on\n",
	    res.sections, res.present, res.downloaded, res.fragments,
	    res.exchanges, res.polls, rp.empty);
	printf("    %d of %d transfers matched, plus %u drain poll of ours\n",
	    rp.pos < rp.nrecs ? rp.pos : rp.nrecs, rp.nrecs, rp.extra);
	free(rp.recs);

	replay_open(&rp, &t, path, true);
	mthm_bt_begin(&ses, &t, &res, MTHM_BT_STOP_BUDGET_US);
	error = mthm_bt_stop(&ses);
	CHECK(error == 0, "%s: off: error %d: %s", path, error, res.errmsg);
	CHECK(rp.nrecs != 0 && rp.pos == rp.nrecs &&
	    rp.extra == rp.drain_sleeps + 1 &&
	    rp.drain_sleeps * (500 + XFER_US) >= MTHM_BT_OFF_SETTLE_US,
	    "%s: power off emitted %d transfers, capture has %d, "
	    "%u drain polls", path, rp.pos, rp.nrecs, rp.extra);
	CHECK(rp.sleeps_poll == rp.empty && rp.sleeps_act == 0 &&
	    rp.sleeps_other == 0, "%s: shutdown sleeps", path);
	printf("    %d of %d transfers matched, %u polls, plus %u drain "
	    "polls of ours\n", rp.pos < rp.nrecs ? rp.pos : rp.nrecs,
	    rp.nrecs, res.polls, rp.extra);
	free(rp.recs);
}

int
main(int argc, char **argv)
{
	FILE *fp;
	long n;

	if (argc < 2)
		errx(2, "usage: test_bt firmware [usbmon.txt ...]");
	if ((fp = fopen(argv[1], "rb")) == NULL)
		err(1, "%s", argv[1]);
	fseek(fp, 0, SEEK_END);
	n = ftell(fp);
	rewind(fp);
	fw = malloc(n);
	fwsize = fread(fw, 1, n, fp);
	fclose(fp);
	if (n <= 0 || fwsize != (size_t)n)
		errx(1, "%s: short read", argv[1]);

	test_table();
	test_malformed();
	test_cold();
	test_fault("silent chip", SIM_SILENT, true, ETIMEDOUT, 11200);
	test_fault("stopped clock", SIM_FROZEN_CLOCK, true, ETIMEDOUT, 40001);
	test_fault("wrong op", SIM_WRONG_OP, true, EIO, 2);
	test_fault("wrong op", SIM_WRONG_OP, false, EIO, 2);
	test_fault("wrong event code", SIM_BAD_CODE, true, EIO, 2);
	test_fault("short event", SIM_SHORT_EVT, true, EIO, 2);
	test_fault("wrong direction", SIM_BAD_DIR, true, EIO, 2);
	test_fault("wrong event length", SIM_BAD_PLEN, true, EIO, 2);
	test_fault("wrong data length", SIM_BAD_DLEN, true, EIO, 2);
	test_fault("fragment taken", SIM_FRAG_PROGRESS, true, EBUSY, 5);
	test_fault("command not sent", SIM_IO_ERROR, true, EIO, 5);
	test_fault("device gone", SIM_GONE, true, ENXIO, 5);
	test_fault("section busy", SIM_BUSY, true, EBUSY, 21);
	test_fault("function not done", SIM_FUNC_UNDONE, true, EIO, 3700);
	test_fault("function long event", SIM_FUNC_LONG, true, EIO, 3700);
	test_busy_then_fail();
	test_reset_stuck();
	for (int i = 2; i < argc; i++)
		test_replay(argv[i]);

	if (failures != 0) {
		printf("%d failure(s)\n", failures);
		return (1);
	}
	printf("ok\n");
	return (0);
}
