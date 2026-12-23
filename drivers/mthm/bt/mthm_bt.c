/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/endian.h>
#include <sys/errno.h>

#include <machine/stdarg.h>
#else
#include <sys/types.h>
#include <sys/endian.h>

#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#endif

#include "mthm_bt.h"

#define	MTHM_BT_WMT_POLL_MAX	\
	(2 * MTHM_BT_WMT_TIMEOUT_US / MTHM_BT_WMT_POLL_US)

static int	mthm_bt_fail(struct mthm_bt_result *, int, const char *, ...)
		    __printflike(3, 4);

static int
mthm_bt_fail(struct mthm_bt_result *res, int error, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(res->errmsg, sizeof(res->errmsg), fmt, ap);
	va_end(ap);
	return (error);
}

void
mthm_bt_begin(struct mthm_bt_session *s, const struct mthm_bt_transport *t,
    struct mthm_bt_result *res, uint64_t budget_us)
{
	memset(res, 0, sizeof(*res));
	s->t = t;
	s->res = res;
	s->deadline = t->uptime_us(t->arg) + budget_us;
}

static int
mthm_bt_expired(struct mthm_bt_session *s, const char *what)
{
	if (s->t->uptime_us(s->t->arg) < s->deadline)
		return (0);
	return (mthm_bt_fail(s->res, ETIMEDOUT, "out of time before %s",
	    what));
}

static int
mthm_bt_read(struct mthm_bt_session *s, uint8_t type, uint8_t req,
    uint32_t reg, uint32_t *val)
{
	const struct mthm_bt_transport *t = s->t;
	uint8_t buf[MTHM_BT_REG_LEN];
	uint16_t actlen;
	int error;

	error = mthm_bt_expired(s, "a register read");
	if (error != 0)
		return (error);
	actlen = 0;
	error = t->ctrl_in(t->arg, type, req, reg >> 16, reg & 0xffff, buf,
	    sizeof(buf), &actlen);
	if (error != 0)
		return (mthm_bt_fail(s->res, error,
		    "register %#x read failed, error %d", reg, error));
	if (actlen != sizeof(buf))
		return (mthm_bt_fail(s->res, EIO,
		    "register %#x read returned %u bytes", reg, actlen));
	*val = le32dec(buf);
	return (0);
}

static int
mthm_bt_reg_read(struct mthm_bt_session *s, uint32_t reg, uint32_t *val)
{
	return (mthm_bt_read(s, MTHM_BT_REQT_REG_READ, MTHM_BT_REQ_REG_READ,
	    reg, val));
}

static int
mthm_bt_uhw_read(struct mthm_bt_session *s, uint32_t reg, uint32_t *val)
{
	return (mthm_bt_read(s, MTHM_BT_REQT_UHW_READ, MTHM_BT_REQ_UHW_READ,
	    reg, val));
}

static int
mthm_bt_uhw_write(struct mthm_bt_session *s, uint32_t reg, uint32_t val)
{
	const struct mthm_bt_transport *t = s->t;
	uint8_t buf[MTHM_BT_REG_LEN];
	int error;

	error = mthm_bt_expired(s, "a register write");
	if (error != 0)
		return (error);
	le32enc(buf, val);
	error = t->ctrl_out(t->arg, MTHM_BT_REQT_UHW_WRITE,
	    MTHM_BT_REQ_UHW_WRITE, reg >> 16, reg & 0xffff, buf, sizeof(buf));
	if (error != 0)
		return (mthm_bt_fail(s->res, error,
		    "register %#x write failed, error %d", reg, error));
	return (0);
}

static int
mthm_bt_identify(struct mthm_bt_session *s)
{
	struct mthm_bt_result *res = s->res;
	int error;

	error = mthm_bt_reg_read(s, MTHM_BT_REG_HW_ID, &res->hw_id);
	if (error != 0)
		return (error);
	if (res->hw_id == MTHM_BT_CHIP_MT7663) {
		res->chip_id = res->hw_id;
		return (0);
	}
	error = mthm_bt_reg_read(s, MTHM_BT_REG_CHIP_ID, &res->chip_id);
	if (error != 0)
		return (error);
	error = mthm_bt_reg_read(s, MTHM_BT_REG_FW_VER, &res->fw_ver);
	if (error != 0)
		return (error);
	return (mthm_bt_reg_read(s, MTHM_BT_REG_FW_FLAVOR, &res->fw_flavor));
}

int
mthm_bt_image_parse(struct mthm_bt_image *img, const void *data, size_t size,
    struct mthm_bt_result *res)
{
	struct mthm_bt_section sec;
	const uint8_t *p;
	uint32_t i, n;
	int error;

	memset(img, 0, sizeof(*img));
	p = data;
	if (p == NULL || size < MTHM_BT_FW_HDR_SIZE + MTHM_BT_FW_GD_SIZE)
		return (mthm_bt_fail(res, EINVAL,
		    "firmware too small, %zu bytes", size));
	n = le32dec(p + MTHM_BT_FW_HDR_SIZE + MTHM_BT_FW_GD_SECTION_NUM);
	if (n == 0 || n > MTHM_BT_SECTIONS_MAX)
		return (mthm_bt_fail(res, EINVAL,
		    "firmware declares %u sections", n));
	if ((size - MTHM_BT_FW_HDR_SIZE - MTHM_BT_FW_GD_SIZE) /
	    MTHM_BT_FW_SEC_SIZE < n)
		return (mthm_bt_fail(res, EINVAL,
		    "firmware truncated, %zu bytes for %u sections", size, n));

	img->data = p;
	img->size = size;
	img->nsections = n;
	img->hwver = le16dec(p + MTHM_BT_FW_HDR_HWVER);
	img->swver = le16dec(p + MTHM_BT_FW_HDR_SWVER);
	memcpy(img->datetime, p + MTHM_BT_FW_HDR_DATETIME,
	    MTHM_BT_FW_HDR_DATETIME_LEN);
	memcpy(img->platform, p + MTHM_BT_FW_HDR_PLATFORM,
	    MTHM_BT_FW_HDR_PLATFORM_LEN);

	for (i = 0; i < n; i++) {
		error = mthm_bt_image_section(img, i, &sec);
		if (error != 0) {
			img->nsections = 0;
			return (mthm_bt_fail(res, error,
			    "firmware section %u out of bounds, "
			    "offset %#x size %#x in %zu bytes", i, sec.offset,
			    sec.dl_size, size));
		}
	}
	return (0);
}

int
mthm_bt_image_section(const struct mthm_bt_image *img, uint32_t idx,
    struct mthm_bt_section *sec)
{
	const uint8_t *e;

	memset(sec, 0, sizeof(*sec));
	if (idx >= img->nsections)
		return (ENOENT);
	e = img->data + MTHM_BT_FW_HDR_SIZE + MTHM_BT_FW_GD_SIZE +
	    (size_t)MTHM_BT_FW_SEC_SIZE * idx;
	sec->type = le32dec(e + MTHM_BT_FW_SEC_TYPE);
	sec->offset = le32dec(e + MTHM_BT_FW_SEC_OFFSET);
	sec->size = le32dec(e + MTHM_BT_FW_SEC_SIZE_F);
	sec->dl_addr = le32dec(e + MTHM_BT_FW_SEC_DLADDR);
	sec->dl_size = le32dec(e + MTHM_BT_FW_SEC_DLSIZE);
	sec->info = e + MTHM_BT_FW_SEC_COMMON;
	if (sec->dl_size == 0)
		return (0);
	if (sec->offset > img->size || sec->dl_size > img->size - sec->offset)
		return (EINVAL);
	sec->data = img->data + sec->offset;
	return (0);
}

static int
mthm_bt_wmt(struct mthm_bt_session *s, uint8_t op, uint8_t flag,
    const uint8_t *data, size_t dlen, uint8_t *evt)
{
	const struct mthm_bt_transport *t = s->t;
	uint8_t cmd[MTHM_BT_HCI_CMD_HDR + MTHM_BT_WMT_HDR +
	    MTHM_BT_WMT_DATA_MAX];
	uint64_t now, start;
	uint16_t actlen;
	int error;

	if (dlen > MTHM_BT_WMT_DATA_MAX)
		return (mthm_bt_fail(s->res, EINVAL,
		    "WMT op %#x payload of %zu bytes", op, dlen));
	error = mthm_bt_expired(s, "a WMT command");
	if (error != 0)
		return (error);
	le16enc(cmd, MTHM_BT_HCI_OP_WMT);
	cmd[2] = MTHM_BT_WMT_HDR + dlen;
	cmd[3] = MTHM_BT_WMT_DIR_TX;
	cmd[4] = op;
	le16enc(cmd + 5, dlen + 1);
	cmd[7] = flag;
	memcpy(cmd + MTHM_BT_HCI_CMD_HDR + MTHM_BT_WMT_HDR, data, dlen);

	error = t->hci_cmd(t->arg, cmd,
	    MTHM_BT_HCI_CMD_HDR + MTHM_BT_WMT_HDR + dlen);
	if (error != 0)
		return (mthm_bt_fail(s->res, error,
		    "WMT op %#x flag %u not sent, error %d", op, flag, error));
	s->res->exchanges++;

	memset(evt, 0, MTHM_BT_WMT_EVT_MAX);
	start = t->uptime_us(t->arg);
	for (uint32_t polls = 1;; polls++) {
		actlen = 0;
		error = t->poll_event(t->arg, evt, MTHM_BT_WMT_EVT_MAX,
		    &actlen);
		s->res->polls++;
		if (error != 0)
			return (mthm_bt_fail(s->res, error,
			    "WMT op %#x flag %u event poll failed, error %d",
			    op, flag, error));
		if (actlen != 0)
			break;
		now = t->uptime_us(t->arg);
		if (polls >= MTHM_BT_WMT_POLL_MAX ||
		    now - start >= MTHM_BT_WMT_TIMEOUT_US ||
		    now >= s->deadline)
			return (mthm_bt_fail(s->res, ETIMEDOUT,
			    "WMT op %#x flag %u: no event after %u polls",
			    op, flag, polls));
		t->sleep_us(t->arg, MTHM_BT_WMT_POLL_US);
	}

	if (actlen < MTHM_BT_WMT_EVT_MIN || actlen > MTHM_BT_WMT_EVT_MAX ||
	    evt[MTHM_BT_EVT_CODE] != MTHM_BT_HCI_EV_WMT ||
	    evt[MTHM_BT_EVT_PLEN] != actlen - MTHM_BT_HCI_EVT_HDR ||
	    evt[MTHM_BT_EVT_DIR] != MTHM_BT_WMT_DIR_RX ||
	    le16dec(evt + MTHM_BT_EVT_DLEN) != actlen - MTHM_BT_EVT_FLAG)
		return (mthm_bt_fail(s->res, EIO,
		    "WMT op %#x flag %u: bad event, %u bytes: "
		    "%02x %02x %02x %02x %02x %02x", op, flag, actlen, evt[0],
		    evt[1], evt[2], evt[3], evt[4], evt[5]));
	if (evt[MTHM_BT_EVT_OP] != op)
		return (mthm_bt_fail(s->res, EIO,
		    "WMT op %#x flag %u answered with op %#x", op, flag,
		    evt[MTHM_BT_EVT_OP]));
	return (0);
}

static int
mthm_bt_drain(struct mthm_bt_session *s, uint32_t settle_us)
{
	const struct mthm_bt_transport *t = s->t;
	uint8_t evt[MTHM_BT_WMT_EVT_MAX];
	uint64_t quiet;
	uint32_t events, limit, polls;
	uint16_t actlen;
	int error;

	limit = 2 * settle_us / MTHM_BT_WMT_POLL_US + MTHM_BT_DRAIN_MAX;
	quiet = t->uptime_us(t->arg);
	for (events = 0, polls = 0;; polls++) {
		error = mthm_bt_expired(s, "draining events");
		if (error != 0)
			return (error);
		actlen = 0;
		error = t->poll_event(t->arg, evt, sizeof(evt), &actlen);
		if (error != 0)
			return (mthm_bt_fail(s->res, error,
			    "event drain failed, error %d", error));
		if (actlen != 0) {
			s->res->drained++;
			if (++events == MTHM_BT_DRAIN_MAX)
				return (mthm_bt_fail(s->res, EBUSY,
				    "events still arriving after %u polls",
				    polls + 1));
			quiet = t->uptime_us(t->arg);
			continue;
		}
		if (t->uptime_us(t->arg) - quiet >= settle_us)
			return (0);
		if (polls + 1 >= limit)
			return (mthm_bt_fail(s->res, EBUSY,
			    "no %u us of quiet in %u polls", settle_us,
			    polls + 1));
		t->sleep_us(t->arg, MTHM_BT_WMT_POLL_US);
	}
}

static int
mthm_bt_section_query(struct mthm_bt_session *s, uint32_t idx,
    const struct mthm_bt_section *sec, bool *present)
{
	uint8_t evt[MTHM_BT_WMT_EVT_MAX], q[1 + MTHM_BT_FW_SEC_INFO];
	int error, tries;

	q[0] = MTHM_BT_DL_MODE_LEGACY;
	memcpy(q + 1, sec->info, MTHM_BT_FW_SEC_INFO);
	for (tries = 0; tries < MTHM_BT_BUSY_RETRIES; tries++) {
		error = mthm_bt_wmt(s, MTHM_BT_WMT_PATCH_DWNLD,
		    MTHM_BT_WMT_PKT_QUERY, q, sizeof(q), evt);
		if (error != 0)
			return (error);
		if (evt[MTHM_BT_EVT_FLAG] != MTHM_BT_WMT_PATCH_PROGRESS) {
			*present =
			    evt[MTHM_BT_EVT_FLAG] == MTHM_BT_WMT_PATCH_DONE;
			return (0);
		}
		s->res->busy++;
		s->t->sleep_us(s->t->arg, MTHM_BT_BUSY_WAIT_US);
	}
	return (mthm_bt_fail(s->res, EBUSY,
	    "section %u still being downloaded by another host after %d "
	    "queries", idx, tries));
}

static int
mthm_bt_section_send(struct mthm_bt_session *s, uint32_t idx,
    const struct mthm_bt_section *sec)
{
	uint8_t evt[MTHM_BT_WMT_EVT_MAX];
	const uint8_t *p;
	uint32_t left, n;
	uint8_t flag;
	int error;

	p = sec->data;
	for (left = sec->dl_size; left != 0; left -= n, p += n) {
		n = left < MTHM_BT_WMT_DATA_MAX ? left : MTHM_BT_WMT_DATA_MAX;
		if (left == sec->dl_size)
			flag = MTHM_BT_WMT_PKT_START;
		else if (left == n)
			flag = MTHM_BT_WMT_PKT_END;
		else
			flag = MTHM_BT_WMT_PKT_CONTINUE;
		error = mthm_bt_wmt(s, MTHM_BT_WMT_PATCH_DWNLD, flag, p, n,
		    evt);
		if (error != 0)
			return (error);
		if (evt[MTHM_BT_EVT_FLAG] == MTHM_BT_WMT_PATCH_PROGRESS) {
			s->res->busy++;
			return (mthm_bt_fail(s->res, EBUSY,
			    "section %u taken by another host at offset %#x",
			    idx, sec->dl_size - left));
		}
		s->res->fragments++;
	}
	return (0);
}

static int
mthm_bt_func_ctrl(struct mthm_bt_session *s, bool on)
{
	uint8_t evt[MTHM_BT_WMT_EVT_MAX], param;
	int error;

	param = on ? 1 : 0;
	error = mthm_bt_wmt(s, MTHM_BT_WMT_FUNC_CTRL, 0, &param,
	    sizeof(param), evt);
	if (error != 0)
		return (error);
	if (evt[MTHM_BT_EVT_PLEN] != MTHM_BT_WMT_HDR)
		return (mthm_bt_fail(s->res, EIO,
		    "function control %u answered with %u bytes", param,
		    evt[MTHM_BT_EVT_PLEN] + MTHM_BT_HCI_EVT_HDR));
	if (evt[MTHM_BT_EVT_FLAG] != 0)
		return (mthm_bt_fail(s->res, EIO,
		    "function control %u not done, status %#x", param,
		    evt[MTHM_BT_EVT_FLAG]));
	return (0);
}

static int
mthm_bt_setup(struct mthm_bt_session *s, const struct mthm_bt_image *img)
{
	struct mthm_bt_result *res = s->res;
	struct mthm_bt_section sec;
	bool present;
	int error;

	res->sections = res->present = res->downloaded = res->fragments = 0;
	res->activated = false;
	error = mthm_bt_drain(s, 0);
	if (error != 0)
		return (error);

	for (uint32_t i = 0; i < img->nsections; i++) {
		error = mthm_bt_image_section(img, i, &sec);
		if (error != 0)
			return (mthm_bt_fail(res, error,
			    "firmware section %u out of bounds", i));
		if (sec.dl_size == 0)
			continue;
		res->sections++;
		error = mthm_bt_section_query(s, i, &sec, &present);
		if (error != 0)
			return (error);
		if (present) {
			res->present++;
			continue;
		}
		error = mthm_bt_section_send(s, i, &sec);
		if (error != 0)
			return (error);
		res->downloaded++;
	}

	s->t->sleep_us(s->t->arg, MTHM_BT_ACTIVATE_WAIT_US);
	error = mthm_bt_uhw_write(s, MTHM_BT_REG_EP_RST_OPT,
	    MTHM_BT_EP_RST_IN_OUT_OPT);
	if (error != 0)
		return (error);
	error = mthm_bt_func_ctrl(s, true);
	if (error != 0)
		return (error);
	res->activated = true;
	return (0);
}

static int
mthm_bt_subsys_reset(struct mthm_bt_session *s)
{
	uint32_t misc, val;
	int error;
	bool done;

	error = mthm_bt_uhw_read(s, MTHM_BT_REG_RESET_CONNV3, &val);
	if (error == 0)
		error = mthm_bt_uhw_write(s, MTHM_BT_REG_RESET_CONNV3,
		    val | MTHM_BT_RESET_STEP1);
	if (error == 0)
		error = mthm_bt_uhw_read(s, MTHM_BT_REG_RESET_CONNV3, &val);
	if (error == 0)
		error = mthm_bt_uhw_write(s, MTHM_BT_REG_RESET_CONNV3,
		    (val & MTHM_BT_RESET_STEP2_MASK) | MTHM_BT_RESET_STEP2);
	if (error == 0)
		error = mthm_bt_uhw_write(s, MTHM_BT_REG_EP_RST_OPT,
		    MTHM_BT_EP_RST_IN_OUT_OPT);
	if (error == 0)
		error = mthm_bt_uhw_read(s, MTHM_BT_REG_RESET_CONNV3, &val);
	if (error == 0)
		error = mthm_bt_uhw_write(s, MTHM_BT_REG_RESET_CONNV3,
		    val | MTHM_BT_RESET_STEP3);
	if (error == 0)
		error = mthm_bt_uhw_write(s, MTHM_BT_REG_UDMA_INT_STA,
		    MTHM_BT_UDMA_INT_CLEAR);
	if (error == 0)
		error = mthm_bt_uhw_read(s, MTHM_BT_REG_UDMA_INT_STA, &val);
	if (error == 0)
		error = mthm_bt_uhw_write(s, MTHM_BT_REG_UDMA_INT_STA1,
		    MTHM_BT_UDMA_INT_CLEAR);
	if (error == 0)
		error = mthm_bt_uhw_read(s, MTHM_BT_REG_UDMA_INT_STA1, &val);
	if (error != 0)
		return (error);
	s->t->sleep_us(s->t->arg, MTHM_BT_RESET_WAIT_US);

	done = false;
	misc = 0;
	for (int i = 0; i < MTHM_BT_RESET_POLLS && !done; i++) {
		error = mthm_bt_uhw_read(s, MTHM_BT_REG_MISC, &misc);
		if (error != 0)
			return (error);
		done = (misc & MTHM_BT_MISC_RST_DONE) != 0;
		if (!done)
			s->t->sleep_us(s->t->arg, MTHM_BT_RESET_POLL_US);
	}
	error = mthm_bt_reg_read(s, MTHM_BT_REG_CHIP_ID, &val);
	if (error != 0)
		return (error);
	if (val == 0)
		return (mthm_bt_fail(s->res, ENODEV,
		    "no chip id after the subsystem reset"));
	if (!done)
		return (mthm_bt_fail(s->res, ETIMEDOUT,
		    "subsystem reset not done, status %#x", misc));
	return (0);
}

int
mthm_bt_start(struct mthm_bt_session *s, const struct mthm_bt_image *img,
    bool exclusive)
{
	struct mthm_bt_result *res = s->res;
	unsigned int variant;
	int error;

	error = mthm_bt_identify(s);
	if (error != 0)
		return (error);
	if (res->chip_id != MTHM_BT_CHIP_MT7925)
		return (mthm_bt_fail(res, ENODEV, "chip %#x is not an MT7925",
		    res->chip_id));
	variant = (res->fw_ver & 0xff) + 1;
	if (variant != 1)
		return (mthm_bt_fail(res, ENOTSUP,
		    "chip wants firmware variant 1_%u, only 1_1 is packaged",
		    variant));

	error = mthm_bt_setup(s, img);
	if (error == 0 || error == ENXIO || error == EBUSY)
		return (error);
	memcpy(res->errmsg_first, res->errmsg, sizeof(res->errmsg_first));
	if (!exclusive || res->busy != 0) {
		res->recover = true;
		return (error);
	}
	res->resets++;
	if (mthm_bt_subsys_reset(s) != 0) {
		res->recover = true;
		return (error);
	}
	res->reenumerate = true;
	return (mthm_bt_fail(res, error,
	    "subsystem reset, the device needs re-enumeration"));
}

int
mthm_bt_resume(struct mthm_bt_session *s, const struct mthm_bt_image *img)
{
	struct mthm_bt_result *res = s->res;
	int error;

	error = mthm_bt_reg_read(s, MTHM_BT_REG_CHIP_ID, &res->chip_id);
	if (error == 0 && res->chip_id != MTHM_BT_CHIP_MT7925)
		error = mthm_bt_fail(res, ENODEV, "chip id reads %#x",
		    res->chip_id);
	if (error == 0)
		error = mthm_bt_setup(s, img);
	if (error != 0 && error != ENXIO)
		res->recover = true;
	return (error);
}

int
mthm_bt_stop(struct mthm_bt_session *s)
{
	int error;

	error = mthm_bt_drain(s, MTHM_BT_OFF_SETTLE_US);
	if (error != 0)
		return (error);
	return (mthm_bt_func_ctrl(s, false));
}
