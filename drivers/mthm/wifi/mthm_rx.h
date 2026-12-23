/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _MTHM_RX_H_
#define	_MTHM_RX_H_

#define	MTHM_BAND_2G		1
#define	MTHM_BAND_5G		2
#define	MTHM_BAND_6G		3

#define	MTHM_RX_CHAINS		4
#define	MTHM_RX_FRAME_MIN	10

#define	MTHM_RXF_RSSI		0x01
#define	MTHM_RXF_UNICAST	0x02
#define	MTHM_RXF_DECRYPTED	0x04
#define	MTHM_RXF_FRAG		0x08
#define	MTHM_RXF_PN		0x10
#define	MTHM_RXF_TSTAMP		0x20
#define	MTHM_RXF_RATE		0x40
#define	MTHM_RXF_LEN_DIFF	0x80
#define	MTHM_RXF_PN_OK		0x100
#define	MTHM_RXF_AMSDU		0x200
#define	MTHM_RXF_AMSDU_FIRST	0x400
#define	MTHM_RXF_AMSDU_LAST	0x800
#define	MTHM_RXF_HTC_STRIP	0x1000

#define	MTHM_RX_FC1_PROTECTED	0x40

enum mthm_rxd_err {
	MTHM_RXE_NONE,
	MTHM_RXE_SHORT,
	MTHM_RXE_LENGTH,
	MTHM_RXE_AMSDU_ERR,
	MTHM_RXE_MAXLEN,
	MTHM_RXE_HDRTRANS,
	MTHM_RXE_GROUP,
	MTHM_RXE_RUNT,
	MTHM_RXE_AMSDU,
	MTHM_RXE_CHAN,
	MTHM_RXE_FCS,
	MTHM_RXE_ICV,
	MTHM_RXE_MIC,
	MTHM_RXE_COUNT
};

struct mthm_rx_info {
	const uint8_t	*frame;
	size_t		 len;
	uint16_t	 hole;
	uint8_t		 hole_len;
	uint32_t	 flags;
	uint32_t	 tstamp;
	uint16_t	 wcid;
	uint8_t		 chan;
	uint8_t		 band;
	int8_t		 rssi;
	int8_t		 chain_rssi[MTHM_RX_CHAINS];
	uint8_t		 nchain;
	uint8_t		 rate_mode;
	uint8_t		 rate_idx;
	uint8_t		 rate_nsts;
	uint8_t		 rate_bw;
	uint8_t		 sec_mode;
	uint8_t		 key_id;
	uint8_t		 pn[6];
};

bool			mthm_chan_known(u_int, u_int);
bool			mthm_chan_dfs(u_int, u_int);
enum mthm_rxd_err	mthm_rxd_parse(const uint8_t *, size_t, u_int,
			    struct mthm_rx_info *);
void			mthm_rx_copy(const struct mthm_rx_info *, uint8_t *);

#endif
