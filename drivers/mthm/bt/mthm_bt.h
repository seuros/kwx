/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _MTHM_BT_H_
#define	_MTHM_BT_H_

#include "mthm_bt_reg.h"

#define	MTHM_BT_START_BUDGET_US		(20 * 1000 * 1000)
#define	MTHM_BT_STOP_BUDGET_US		(1000 * 1000)
#define	MTHM_BT_SECTIONS_MAX		64
#define	MTHM_BT_DRAIN_MAX		8
#define	MTHM_BT_OFF_SETTLE_US		(50 * 1000)
#define	MTHM_BT_ERRMSG_SIZE		96

struct mthm_bt_transport {
	void	*arg;
	int	(*ctrl_in)(void *, uint8_t, uint8_t, uint16_t, uint16_t,
		    void *, uint16_t, uint16_t *);
	int	(*ctrl_out)(void *, uint8_t, uint8_t, uint16_t, uint16_t,
		    const void *, uint16_t);
	int	(*hci_cmd)(void *, const void *, uint16_t);
	int	(*poll_event)(void *, void *, uint16_t, uint16_t *);
	void	(*sleep_us)(void *, uint32_t);
	uint64_t (*uptime_us)(void *);
};

struct mthm_bt_section {
	uint32_t	 type;
	uint32_t	 offset;
	uint32_t	 size;
	uint32_t	 dl_addr;
	uint32_t	 dl_size;
	const uint8_t	*info;
	const uint8_t	*data;
};

struct mthm_bt_image {
	const uint8_t	*data;
	size_t		 size;
	uint32_t	 nsections;
	uint16_t	 hwver;
	uint16_t	 swver;
	char		 datetime[MTHM_BT_FW_HDR_DATETIME_LEN + 1];
	char		 platform[MTHM_BT_FW_HDR_PLATFORM_LEN + 1];
};

struct mthm_bt_result {
	uint32_t	hw_id;
	uint32_t	chip_id;
	uint32_t	fw_ver;
	uint32_t	fw_flavor;
	uint32_t	sections;
	uint32_t	present;
	uint32_t	downloaded;
	uint32_t	fragments;
	uint32_t	exchanges;
	uint32_t	polls;
	uint32_t	busy;
	uint32_t	drained;
	uint32_t	resets;
	bool		activated;
	bool		reenumerate;
	bool		recover;
	char		errmsg[MTHM_BT_ERRMSG_SIZE];
	char		errmsg_first[MTHM_BT_ERRMSG_SIZE];
};

struct mthm_bt_session {
	const struct mthm_bt_transport	*t;
	struct mthm_bt_result		*res;
	uint64_t			 deadline;
};

void	mthm_bt_begin(struct mthm_bt_session *,
	    const struct mthm_bt_transport *, struct mthm_bt_result *,
	    uint64_t);
int	mthm_bt_image_parse(struct mthm_bt_image *, const void *, size_t,
	    struct mthm_bt_result *);
int	mthm_bt_image_section(const struct mthm_bt_image *, uint32_t,
	    struct mthm_bt_section *);
int	mthm_bt_start(struct mthm_bt_session *, const struct mthm_bt_image *,
	    bool);
int	mthm_bt_resume(struct mthm_bt_session *,
	    const struct mthm_bt_image *);
int	mthm_bt_stop(struct mthm_bt_session *);

#endif
