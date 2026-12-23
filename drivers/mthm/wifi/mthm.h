/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _MTHM_H_
#define	_MTHM_H_

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/endian.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/mutex.h>
#include <sys/sbuf.h>
#include <sys/sx.h>

#include "drivers/mthm/coex/mthm_coex.h"
#include "mthm_reg.h"
#include "mthm_rx.h"
#include "mthm_tx.h"
#include "state_machine.h"

MALLOC_DECLARE(M_MTHM);

#define	MTHM_DBG_REG		0x01
#define	MTHM_DBG_MCU		0x02
#define	MTHM_DBG_INTR		0x04
#define	MTHM_DBG_DMA		0x08
#define	MTHM_DBG_FW		0x10
#define	MTHM_DBG_RX		0x20
#define	MTHM_DBG_SCAN		0x40
#define	MTHM_DBG_MAC		0x80
#define	MTHM_DBG_TX		0x100
#define	MTHM_DBG_TXS		0x200
#define	MTHM_DBG_ROC		0x400
#define	MTHM_DBG_KEY		0x800
#define	MTHM_DBG_COEX		0x1000

#define	MTHM_NTXD_DATA		2048
#define	MTHM_NTXD_MCU		256
#define	MTHM_NTXD_FWDL		128
#define	MTHM_NRXD_MCU		512
#define	MTHM_NRXD_DATA		1536
#define	MTHM_RXBUF_SIZE		2048
#define	MTHM_MCU_BUF_SIZE	2048
#define	MTHM_FWDL_BUF_SIZE	4096
#define	MTHM_DMA_CHUNK		(128 * 1024)

#define	MTHM_MCU_TIMEOUT_MS	3000
#define	MTHM_FWDL_SECTION_MS	2000
#define	MTHM_SCAN_DONE_DELAY_MS	100
#define	MTHM_SCAN_WATCHDOG_MS	15000
#define	MTHM_SCAN_REQ_SSIDS	4
#define	MTHM_NOISE_FLOOR	(-95)
#define	MTHM_MCU_EVT_MAX	(4 * MTHM_RXBUF_SIZE)
#define	MTHM_DIAG_SIZE		2048

#define	MTHM_NTOKENS		1024
#define	MTHM_TXBUF_SIZE		2048
#define	MTHM_TX_FRAME_MAX	(MTHM_TXBUF_SIZE - MTHM_TXD_BUF_SIZE)
#define	MTHM_TX_TIMEOUT_MS	5000
#define	MTHM_TX_WATCHDOG_MS	1000
#define	MTHM_TX_DRAIN_MS	200
#define	MTHM_TXS_LOG_FIRST	4
#define	MTHM_TOK_RESERVE	8
#define	MTHM_TX_LATE_MAX	64
#define	MTHM_TX_DBG_DATA	8
#define	MTHM_RX_DBG_DATA	16
#define	MTHM_TX_DBG_BYTES	32
#define	MTHM_RX_DBG_BYTES	24
#define	MTHM_FC0_TYPE_MASK	0x0c
#define	MTHM_FC0_TYPE_DATA	0x08
#define	MTHM_ROC_GRANT_MS	4000
#define	MTHM_ROC_INTERVAL_MAX_MS	10000
#define	MTHM_ROC_RETRY_MS	1000
#define	MTHM_KEY_PAIRWISE	0
#define	MTHM_KEY_GROUP		1
#define	MTHM_NKEYS		5
#define	MTHM_PN_SPACES		17

#define	MTHM_TXQ_STATS		5

enum mthm_join_fail {
	MTHM_JOIN_FAIL_CHIP,
	MTHM_JOIN_FAIL_BSS,
	MTHM_JOIN_FAIL_STA,
	MTHM_JOIN_FAIL_ROC_CMD,
	MTHM_JOIN_FAIL_ROC_GRANT,
	MTHM_JOIN_FAIL_RUN,
	MTHM_JOIN_NFAIL
};

enum mthm_ring_id {
	MTHM_TXQ_DATA,
	MTHM_TXQ_MCU,
	MTHM_TXQ_FWDL,
	MTHM_RXQ_MCU,
	MTHM_RXQ_DATA,
	MTHM_NRINGS
};

#define	MTHM_SYNC_PREREAD	0x1
#define	MTHM_SYNC_POSTREAD	0x2
#define	MTHM_SYNC_PREWRITE	0x4
#define	MTHM_SYNC_POSTWRITE	0x8

struct mthm_dmamem {
	void		*va;
	uint64_t	 paddr;
	void		*cookie;
};

struct mthm_ring {
	const char		*name;
	bool			 rx;
	uint32_t		 regs;
	u_int			 ndesc;
	u_int			 bufsz;
	u_int			 head;
	u_int			 tail;
	u_int			 queued;
	bool			 chain;
	bool			*scrub;
	struct mthm_desc	*desc;
	struct mthm_dmamem	 descmem;
	struct mthm_dmamem	*bufmem;
	u_int			 nchunk;
	uint8_t			*frame;
	size_t			 frame_len;
	bool			 frame_bad;
	uint64_t		 count;
};

struct mthm_stats {
	uint64_t	intr;
	uint64_t	intr_pass;
	uint64_t	mcu2host;
	uint64_t	tx_full;
	uint64_t	rx_chain;
	uint64_t	rx_drop;
	uint64_t	mcu_cmd;
	uint64_t	mcu_event;
	uint64_t	mcu_timeout;
	uint64_t	mcu_stale;
	uint64_t	mcu_unsol;
	uint64_t	fwdl_chunks;
	uint64_t	fwdl_wait;
	uint64_t	mcu_dead;
	uint64_t	mac_fail;
	uint64_t	rx_type[MTHM_PKT_NTYPES];
	uint64_t	rx_frames;
	uint64_t	rx_unknown;
	uint64_t	rx_err[MTHM_RXE_COUNT];
	uint64_t	rx_len_diff;
	uint64_t	rx_qdrop;
	uint64_t	rx_nombuf;
	uint64_t	rx_notag;
	uint64_t	rx_amsdu;
	uint64_t	rx_amsdu_lost;
	uint64_t	ev_scan_done;
	uint64_t	ev_fwlog;
	uint64_t	ev_assert;
	uint64_t	ev_other;
	uint64_t	scan_start;
	uint64_t	scan_event;
	uint64_t	scan_watchdog;
	uint64_t	scan_cancel;
	uint64_t	scan_stale;
	uint64_t	tx_q[MTHM_TXQ_STATS];
	uint64_t	tx_ok;
	uint64_t	tx_fail;
	uint64_t	tx_late;
	uint64_t	tx_free;
	uint64_t	tx_free_bad;
	uint64_t	tx_free_stale;
	uint64_t	tx_qfull;
	uint64_t	tx_ring_full;
	uint64_t	tx_no_token;
	uint64_t	tx_toobig;
	uint64_t	tx_drop;
	uint64_t	txs;
	uint64_t	txs_ok;
	uint64_t	txs_fail;
	uint64_t	txs_stale;
	uint64_t	txs_orphan;
	uint64_t	roc_grant;
	uint64_t	roc_timeout;
	uint64_t	roc_abort;
	uint64_t	roc_expire;
	uint64_t	roc_stale;
	uint64_t	ev_bcn_loss;
	uint64_t	join;
	uint64_t	join_run;
	uint64_t	join_leave;
	uint64_t	join_fail[MTHM_JOIN_NFAIL];
	uint64_t	key_set;
	uint64_t	key_del;
	uint64_t	rx_decrypted;
	uint64_t	rx_dec_nokey;
	uint64_t	rx_undecrypted;
	uint64_t	rx_sw_protected;
	uint64_t	rx_replay;
	uint64_t	rx_nopn;
};

struct mthm_mcu {
	uint8_t		seq;
	uint8_t		wait_seq;
	uint32_t	wait_cmd;
	bool		done;
	bool		dead;
	bool		eid_noted;
	bool		scrub;
	size_t		resp_len;
	uint8_t		resp[MTHM_MCU_EVT_MAX];
	uint8_t		req[MTHM_MCU_BUF_SIZE] __aligned(4);
};

struct mthm_fwimg {
	const uint8_t	*data;
	size_t		 size;
};

struct mthm_fwinfo {
	char		patch_build[17];
	char		patch_platform[5];
	uint32_t	patch_hw_sw_ver;
	char		ram_ver[11];
	char		ram_build[16];
	u_int		ram_regions;
};

struct mthm_caps {
	bool			valid;
	bool			has_6g;
	uint8_t			macaddr[6];
	struct mthm_phy_cap	phy;
	uint64_t		chip_cap;
	uint8_t			hw_ver[16];
	uint8_t			hw_ver_len;
	uint8_t			sw_ver[16];
	uint8_t			sw_ver_len;
};

struct mthm_vif {
	bool		active;
	uint8_t		addr[6];
	uint8_t		bss_idx;
	uint8_t		omac_idx;
	uint8_t		wmm_idx;
	uint8_t		band_idx;
	uint8_t		wcid;
};

enum mthm_scan_state {
	MTHM_SCAN_IDLE,
	MTHM_SCAN_RUNNING,
	MTHM_SCAN_DONE_WAIT,
};

enum mthm_scan_owner {
	MTHM_SCAN_OWNER_ANY,
	MTHM_SCAN_OWNER_RAW,
	MTHM_SCAN_OWNER_NET,
};

enum mthm_scan_cause {
	MTHM_SCAN_NONE,
	MTHM_SCAN_EVENT,
	MTHM_SCAN_WATCHDOG,
	MTHM_SCAN_CANCEL,
	MTHM_SCAN_STOP,
};

struct mthm_scan_req {
	bool		active;
	bool		raw;
	u_int		nssid;
	struct {
		uint8_t	len;
		uint8_t	ssid[32];
	} ssid[MTHM_SCAN_REQ_SSIDS];
	u_int		nchan;
	struct {
		uint8_t	band;
		uint8_t	chan;
	} chan[MTHM_SCAN_MAX_CHANS];
};

struct mthm_scan {
	enum mthm_scan_state	state;
	bool			raw;
	bool			cancel_wait;
	bool			basic_logged;
	bool			reply_logged;
	uint8_t			seq;
	uint8_t			done_seq;
	sbintime_t		cancel_until;
	sbintime_t		t0;
	sbintime_t		deadline;
	enum mthm_scan_cause	last_cause;
	bool			last_raw;
	u_int			last_ms;
	char			last_alpha2[3];
};

struct mthm_bss_conf {
	uint8_t		bssid[6];
	uint8_t		chan;
	uint8_t		band;
	uint16_t	bintval;
	uint16_t	aid;
	uint16_t	rates;
	uint16_t	basic;
	uint16_t	htcap;
	uint8_t		htparam;
	uint8_t		dtim;
	uint8_t		mbssid_max;
	uint8_t		mbssid_idx;
	uint8_t		mcs[MTHM_HT_MCS_MASK_NUM];
	bool		qos;
	bool		short_slot;
	bool		ht;
};

struct mthm_edca {
	uint8_t		aifsn;
	uint8_t		logcwmin;
	uint8_t		logcwmax;
	uint16_t	txop;
};

enum mthm_join_state {
	MTHM_JOIN_NONE,
	MTHM_JOIN_PEER,
	MTHM_JOIN_UNDO,
	MTHM_JOIN_RUN,
};

struct mthm_bss {
	enum mthm_join_state	state;
	bool			tx_closed;
	uint32_t		gen;
	struct mthm_bss_conf	conf;
	uint8_t			wcid;
	uint8_t			cipher;
	uint8_t			rate_idx;
};

enum mthm_roc_state {
	MTHM_ROC_IDLE,
	MTHM_ROC_WAIT,
	MTHM_ROC_GRANTED,
	MTHM_ROC_ABORT,
};

struct mthm_roc {
	enum mthm_roc_state	state;
	uint8_t			token;
	sbintime_t		t0;
	sbintime_t		deadline;
	bool			seen;
	u_int			grant_ms;
	struct mthm_roc_grant_tlv grant;
};

struct mthm_key {
	bool		installed;
	bool		held;
	bool		del_pending;
	uint8_t		keyix;
	uint32_t	gen;
	uint32_t	del_gen;
	uint64_t	pn[MTHM_PN_SPACES];
};

struct mthm_rx_amsdu {
	bool		open;
	uint8_t		slot;
	uint8_t		tid;
	uint32_t	gen;
	uint64_t	pn;
};

struct mthm_rx_unit {
	bool		open;
	uint8_t		ta[6];
	uint16_t	seq;
};

struct mthm_key_req {
	bool		 group;
	uint8_t		 keyix;
	uint8_t		 len;
	const uint8_t	*key;
};

#define	MTHM_TOK_INUSE		0x01
#define	MTHM_TOK_FAILED		0x02
#define	MTHM_TOK_EAPOL		0x04
#define	MTHM_TOK_NOTE		0x08
#define	MTHM_TOK_LATE		0x10

struct mthm_token {
	void		*cookie;
	sbintime_t	 t0;
	uint8_t		 flags;
	uint8_t		 pid;
	uint8_t		 subtype;
};

struct mthm_tx_note {
	uint16_t	token;
	uint16_t	wcid;
	uint8_t		pid;
	uint8_t		qidx;
	uint8_t		tid;
	uint8_t		type;
	uint8_t		subtype;
	uint8_t		rate_idx;
	uint8_t		band_idx;
};

struct mthm_tx {
	struct mthm_token	*tok;
	uint16_t		*freeq;
	struct mthm_dmamem	*bufmem;
	u_int			 nchunk;
	u_int			 free_head;
	u_int			 nfree;
	u_int			 inuse;
	u_int			 hiwat;
	u_int			 late;
	uint8_t			 pid;
	uint16_t		 pid_tok[MTHM_PID_LAST + 1];
	bool			 wd_armed;
	u_int			 txs_logged;
	bool			 free_logged;
	uint32_t		 txs_last[4];
	u_int			 txs_stride;
	u_int			 dbg_data;
	struct mthm_tx_note	 note;
};

#define	MTHM_EV_SCAN_DONE	0x1
#define	MTHM_EV_FW_ASSERT	0x2
#define	MTHM_EV_SCAN_ABORT	0x4
#define	MTHM_EV_BEACON_LOSS	0x8
#define	MTHM_EV_KEY_DEL		0x10
#define	MTHM_EV_LINK_LOST	0x20
#define	MTHM_EV_TX_STUCK	0x40
#define	MTHM_EV_AFTER_RESET	(MTHM_EV_SCAN_ABORT | MTHM_EV_LINK_LOST)

enum mthm_chip_state {
	MTHM_CHIP_OFF,
	MTHM_CHIP_DOWN,
	MTHM_CHIP_UP,
	MTHM_CHIP_SUSPENDED,
	MTHM_CHIP_DEAD,
	MTHM_CHIP_GONE,
	MTHM_CHIP_NSTATES
};

enum mthm_chip_event {
	MTHM_CHIP_ATTACH,
	MTHM_CHIP_START,
	MTHM_CHIP_STOP,
	MTHM_CHIP_SUSPEND,
	MTHM_CHIP_RESUME,
	MTHM_CHIP_FAIL,
	MTHM_CHIP_RECOVER,
	MTHM_CHIP_DETACH,
	MTHM_CHIP_NEVENTS
};

struct mthm_softc {
	void			*sc_bus;
	struct sx		 sc_sx;
	struct mtx		 sc_mtx;
	state_machine_t		 sc_chip;
	struct mthm_coex	 sc_coex;

	uint32_t		 sc_debug;
	uint64_t		 sc_mapsize;
	bool			 sc_badreg;
	uint32_t		 sc_chipid;
	uint32_t		 sc_chiprev;

	bool			 sc_dispatching;
	bool			 sc_fail_deferred;
	bool			 sc_drv_own;
	bool			 sc_fw_dirty;
	bool			 sc_diag_logged;
	bool			 sc_intr_on;
	uint32_t		 sc_int_mask;
	uint32_t		 sc_rx_pend;

	struct mthm_ring	 sc_ring[MTHM_NRINGS];
	struct mthm_mcu		 sc_mcu;
	struct mthm_stats	 sc_stats;
	struct mthm_fwinfo	 sc_fwinfo;
	struct mthm_caps	 sc_caps;
	char			 sc_diag[MTHM_DIAG_SIZE];

	bool			 sc_passive_5g;
	bool			 sc_hwcrypto;
	struct mthm_vif		 sc_vif;
	struct mthm_bss		 sc_bss;
	struct mthm_roc		 sc_roc;
	struct mthm_key		 sc_key[MTHM_NKEYS];
	struct mthm_rx_amsdu	 sc_rx_amsdu;
	struct mthm_rx_unit	 sc_rx_unit;
	struct mthm_tx		 sc_tx;
	struct mthm_scan	 sc_scan;
	uint32_t		 sc_scan_watchdog_ms;
	uint32_t		 sc_evpend;
	uint32_t		 sc_lost_gen;
	uint32_t		 sc_rx_logged;
	u_int			 sc_rx_dbg_data;
	bool			 sc_assert_logged;
	uint8_t			 sc_ev_last;
	uint64_t		 sc_ev_count;
};

#define	MTHM_SX_LOCK(sc)	sx_xlock(&(sc)->sc_sx)
#define	MTHM_SX_UNLOCK(sc)	sx_xunlock(&(sc)->sc_sx)
#define	MTHM_SX_ASSERT(sc)	sx_assert(&(sc)->sc_sx, SA_XLOCKED)
#define	MTHM_LOCK(sc)		mtx_lock(&(sc)->sc_mtx)
#define	MTHM_UNLOCK(sc)		mtx_unlock(&(sc)->sc_mtx)
#define	MTHM_ASSERT_LOCKED(sc)	mtx_assert(&(sc)->sc_mtx, MA_OWNED)
#define	MTHM_ASSERT_UNLOCKED(sc) mtx_assert(&(sc)->sc_mtx, MA_NOTOWNED)

uint32_t	mthm_bus_read_4(struct mthm_softc *, uint32_t);
void		mthm_bus_write_4(struct mthm_softc *, uint32_t, uint32_t);
int		mthm_bus_dma_alloc(struct mthm_softc *, struct mthm_dmamem *,
		    size_t, size_t);
void		mthm_bus_dma_free(struct mthm_softc *, struct mthm_dmamem *);
void		mthm_bus_dma_sync(struct mthm_softc *, struct mthm_dmamem *,
		    int);
void		mthm_bus_pause(struct mthm_softc *, u_int);
void		mthm_bus_intr_drain(struct mthm_softc *);
int		mthm_bus_fw_get(struct mthm_softc *, struct mthm_fwimg *,
		    struct mthm_fwimg *);
void		mthm_bus_log(struct mthm_softc *, const char *, ...)
		    __printflike(2, 3);
void		mthm_bus_busmaster(struct mthm_softc *, bool);
void		mthm_bus_event_kick(struct mthm_softc *);
void		mthm_bus_scan_timer(struct mthm_softc *, u_int);
void		mthm_bus_scan_done(struct mthm_softc *, bool);
void		mthm_bus_rx_frame(struct mthm_softc *,
		    const struct mthm_rx_info *);
void		mthm_bus_rx_unit_drop(struct mthm_softc *);
void		mthm_bus_tx_copy(struct mthm_softc *, void *, uint8_t *,
		    size_t);
void		mthm_bus_tx_done(struct mthm_softc *, void *, bool);
void		mthm_bus_tx_timer(struct mthm_softc *, u_int);
void		mthm_bus_roc_timer(struct mthm_softc *, u_int);
void		mthm_bus_beacon_loss(struct mthm_softc *);
void		mthm_bus_link_lost(struct mthm_softc *);

#define	MTHM_DPRINTF(sc, m, ...) do {					\
	if (__predict_false(((sc)->sc_debug & (m)) != 0))		\
		mthm_bus_log((sc), __VA_ARGS__);			\
} while (0)

int		mthm_chip_init(struct mthm_softc *);
int		mthm_chip_event(struct mthm_softc *, enum mthm_chip_event);
u_int		mthm_chip_state(struct mthm_softc *);
const char	*mthm_chip_state_name(struct mthm_softc *);

uint32_t	mthm_rr(struct mthm_softc *, uint32_t);
void		mthm_wr(struct mthm_softc *, uint32_t, uint32_t);
void		mthm_set(struct mthm_softc *, uint32_t, uint32_t);
void		mthm_clear(struct mthm_softc *, uint32_t, uint32_t);
bool		mthm_poll(struct mthm_softc *, uint32_t, uint32_t, uint32_t,
		    u_int, u_int);
int		mthm_fw_own(struct mthm_softc *);
int		mthm_drv_own(struct mthm_softc *);
int		mthm_hw_attach(struct mthm_softc *);
int		mthm_hw_up(struct mthm_softc *);
void		mthm_hw_stop(struct mthm_softc *);
void		mthm_hw_fail(struct mthm_softc *);
int		mthm_hw_release(struct mthm_softc *);
int		mthm_rings_alloc(struct mthm_softc *);
void		mthm_rings_free(struct mthm_softc *);
int		mthm_tx_enqueue(struct mthm_softc *, enum mthm_ring_id,
		    const void *, size_t);
int		mthm_tx_enqueue_buf(struct mthm_softc *, enum mthm_ring_id,
		    uint32_t, size_t);
void		mthm_tx_scrub_mark(struct mthm_softc *, enum mthm_ring_id,
		    u_int);
void		mthm_tx_complete(struct mthm_softc *, enum mthm_ring_id);
int		mthm_tx_wait(struct mthm_softc *, enum mthm_ring_id, int);
bool		mthm_intr_mask(struct mthm_softc *, bool);
bool		mthm_intr(struct mthm_softc *);
void		mthm_diag(struct mthm_softc *, struct sbuf *);
void		mthm_diag_log(struct mthm_softc *);

int		mthm_mcu_send(struct mthm_softc *, uint32_t, const void *,
		    size_t, bool);
const uint8_t	*mthm_mcu_reply(struct mthm_softc *, size_t *);
u_int		mthm_mcu_status(struct mthm_softc *);
int		mthm_mcu_scatter(struct mthm_softc *, const uint8_t *, size_t);
void		mthm_mcu_rx(struct mthm_softc *, const uint8_t *, size_t);
int		mthm_mcu_power_on(struct mthm_softc *);
int		mthm_mcu_patch_sem(struct mthm_softc *, uint32_t, u_int *);
int		mthm_mcu_postboot(struct mthm_softc *);

int		mthm_fw_load(struct mthm_softc *);

extern const char *const mthm_rxe_name[MTHM_RXE_COUNT];
void		mthm_rx_packet(struct mthm_softc *, const uint8_t *, size_t);
void		mthm_rx_unit_drop(struct mthm_softc *);
void		mthm_rx_types(struct mthm_softc *, struct sbuf *);

int		mthm_tx_alloc(struct mthm_softc *);
void		mthm_tx_free(struct mthm_softc *);
void		mthm_tx_reset(struct mthm_softc *);
int		mthm_tx_frame(struct mthm_softc *, void *, const uint8_t *,
		    size_t, size_t, u_int, uint32_t);
void		mthm_tx_free_rx(struct mthm_softc *, const uint8_t *, size_t);
void		mthm_tx_status_rx(struct mthm_softc *, const uint8_t *, size_t);
void		mthm_tx_status(struct mthm_softc *, const uint8_t *, size_t);
void		mthm_tx_watchdog(struct mthm_softc *);
int		mthm_tx_drain(struct mthm_softc *, u_int);
void		mthm_tx_diag(struct mthm_softc *, struct sbuf *);

int		mthm_mac_start(struct mthm_softc *);
int		mthm_mac_vif_up(struct mthm_softc *, const uint8_t *);
int		mthm_vif_add(struct mthm_softc *, const uint8_t *);
void		mthm_vif_remove(struct mthm_softc *);
void		mthm_mac_event(struct mthm_softc *, u_int, const uint8_t *,
		    size_t);
void		mthm_event_task(struct mthm_softc *);
void		mthm_scan_all(struct mthm_scan_req *);
int		mthm_scan_start(struct mthm_softc *,
		    const struct mthm_scan_req *);
int		mthm_scan_cancel(struct mthm_softc *, enum mthm_scan_owner);
void		mthm_scan_timeout(struct mthm_softc *);
void		mthm_mac_reset(struct mthm_softc *, bool);
void		mthm_scan_last(struct mthm_softc *, struct sbuf *);
extern const char *const mthm_join_fail_name[MTHM_JOIN_NFAIL];
int		mthm_join(struct mthm_softc *, const struct mthm_bss_conf *);
int		mthm_join_roc(struct mthm_softc *);
void		mthm_tx_close(struct mthm_softc *);
int		mthm_run(struct mthm_softc *, const struct mthm_bss_conf *,
		    const struct mthm_edca *, bool);
void		mthm_leave(struct mthm_softc *, const char *);
int		mthm_roc_release(struct mthm_softc *, const char *);
void		mthm_roc_timeout(struct mthm_softc *);
int		mthm_edca_update(struct mthm_softc *, const struct mthm_edca *);
int		mthm_slot_update(struct mthm_softc *, bool);
int		mthm_key_set(struct mthm_softc *, const struct mthm_key_req *);
void		mthm_key_delete(struct mthm_softc *, bool, u_int);
bool		mthm_key_rx(struct mthm_softc *, struct mthm_rx_info *);
void		mthm_mac_diag(struct mthm_softc *, struct sbuf *);

#endif
