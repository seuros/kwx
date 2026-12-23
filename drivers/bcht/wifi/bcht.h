/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _BCHT_H_
#define	_BCHT_H_

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/lock.h>
#include <sys/mutex.h>

#include "bcht_tables.h"
#include "kwx/chip.h"
#include "state_machine.h"

#define	BCHT_NRXD		128
#define	BCHT_RXBUF_STRIDE	2048
#define	BCHT_RXBUF_SIZE		(BCHT_NRXD * BCHT_RXBUF_STRIDE)
#define	BCHT_RXBUF_OFF(i)	((size_t)(i) * BCHT_RXBUF_STRIDE)
#define	BCHT_NTXQ		5
#define	BCHT_NTXD		64
#define	BCHT_TXBUF_STRIDE	2048
#define	BCHT_TXBUF_SIZE		(BCHT_NTXD * BCHT_TXBUF_STRIDE)
#define	BCHT_TXBUF_OFF(i)	((size_t)(i) * BCHT_TXBUF_STRIDE)
#define	BCHT_TXQ_MGMT		3
#define	BCHT_RATE_MCS		0x80
#define	BCHT_NSPUR		8
#define	BCHT_NRXGRP		5

struct bcht_txpwr {
	uint8_t		maxp[BCHT_NCORES];
	int16_t		pa[BCHT_NCORES][3];
	uint32_t	ofdmpo;
	uint32_t	mcspo;
};

struct bcht_desc {
	uint32_t	ctrl1;
	uint32_t	ctrl2;
	uint32_t	addrlo;
	uint32_t	addrhi;
};

#define	BCHT_RC_MAX		16

struct bcht_rc {
	u_int			 gen;
	u_int			 n;
	u_int			 cur;
	u_int			 nframes;
	u_int			 seen;
	int			 last;
	uint8_t			 rate[BCHT_RC_MAX];
	uint16_t		 prob[BCHT_RC_MAX];
	uint32_t		 att[BCHT_RC_MAX];
	uint32_t		 ok[BCHT_RC_MAX];
};

struct bcht_txq {
	struct bcht_desc	*ring;
	uint64_t		 ring_daddr;
	uint8_t			*buf;
	uint64_t		 buf_daddr;
	u_int			 txin;
	u_int			 txout;
	uint16_t		 fid[BCHT_NTXD];
	void			*cookie[BCHT_NTXD];
	uint8_t			 nseg[BCHT_NTXD];
	uint8_t			 rate[BCHT_NTXD];
	uint8_t			 fbrate[BCHT_NTXD];
	u_int			 rcgen[BCHT_NTXD];
};

struct bcht_txplan {
	uint16_t	frameid;
	u_int		len;
	u_int		nseg;
	u_int		seglen[2];
};

struct bcht_stats {
	uint64_t	intr;
	uint64_t	rx_good;
	uint64_t	rx_fcserr;
	uint64_t	rx_drop;
	uint64_t	rx_oversize;
	uint64_t	rx_cont;
	uint64_t	dma_err;
	uint64_t	psm_wdog;
	uint64_t	tune_bad;
	uint64_t	tx_queued;
	uint64_t	tx_full;
	uint64_t	tx_ok;
	uint64_t	tx_fail;
	uint64_t	tx_retry;
	uint64_t	tx_suppress;
	uint64_t	tx_phyerr;
	uint64_t	tx_fallback;
	uint64_t	bcn_fail;
	uint64_t	pmq;
};

#define	BCHT_BSS_MESH	0x1
#define	BCHT_BSS_AP	0x2
#define	BCHT_BSS_CLOSED	0x4
#define	BCHT_AP_DTIM	1

struct bcht_rxtsf {
	uint64_t	tsf;
	u_int		gen;
	u_int		air;
};

struct bcht_fw {
	const uint8_t	*ucode;
	size_t		 ucode_len;
	const uint8_t	*initvals;
	size_t		 initvals_len;
	const uint8_t	*bsinitvals;
	size_t		 bsinitvals_len;
	const uint8_t	*htphy;
	size_t		 htphy_len;
};

struct bcht_coex_shown {
	u_int			 mode;
	u_int			 wire;
	uint16_t		 flags;
	bool			 seci_up;
	bool			 psprot;
	int			 rssi;
};

struct bcht_coex {
	struct kwx_chip		*chip;
	struct kwx_coex		*coex;
	u_int			 wire;
	u_int			 mode;
	uint16_t		 flags;
	uint64_t		 intr;
	bool			 seci_up;
	bool			 psprot;
	u_int			 btc_base;
	u_int			 bt_ticks;
	struct bcht_coex_shown	 shown;
};

enum bcht_chip_state {
	BCHT_CHIP_OFF,
	BCHT_CHIP_DOWN,
	BCHT_CHIP_UP,
	BCHT_CHIP_SUSPENDED,
	BCHT_CHIP_GONE,
	BCHT_CHIP_NSTATES
};

enum bcht_chip_event {
	BCHT_CHIP_ATTACH,
	BCHT_CHIP_START,
	BCHT_CHIP_STOP,
	BCHT_CHIP_SUSPEND,
	BCHT_CHIP_RESUME,
	BCHT_CHIP_DETACH,
	BCHT_CHIP_NEVENTS
};

struct bcht_softc {
	device_t		 sc_dev;
	struct mtx		 sc_mtx;
	void			*sc_bus;
	state_machine_t		 sc_chip;
	struct bcht_fw		 sc_fw;
	struct bcht_tables	 sc_tbl;

	u_int			 sc_corerev;
	u_int			 sc_phyrev;
	u_int			 sc_radiorev;
	uint32_t		 sc_ucode_rev;

	uint16_t		 sc_boardtype;
	uint16_t		 sc_devid;
	uint32_t		 sc_boardflags;
	uint32_t		 sc_boardflags2;
	uint8_t			 sc_chippkg;
	uint8_t			 sc_pdetrange2g;
	uint8_t			 sc_pdetrange5g;
	uint8_t			 sc_tssipos5g;
	uint8_t			 sc_antswctl5g;
	uint8_t			 sc_subband5gver;
	uint8_t			 sc_extpagain2g;
	uint8_t			 sc_extpagain5g;
	uint8_t			 sc_rxchain;
	int8_t			 sc_rxgainerr[BCHT_NRXGRP][BCHT_NCORES];
	int8_t			 sc_noise[BCHT_NRXGRP][BCHT_NCORES];
	uint8_t			 sc_rxgainerr_valid;
	struct bcht_txpwr	 sc_txpwr5g[3];
	uint8_t			 sc_macaddr[6];
	uint16_t		 sc_boardvendor;
	uint16_t		 sc_boardrev;
	uint8_t			 sc_aa2g;

	uint32_t		 sc_maccontrol;
	uint16_t		 sc_mhf[2][5];
	uint32_t		 sc_intmask;
	bool			 sc_up;

	bool			 sc_radio_on;
	bool			 sc_rcal_valid;
	uint8_t			 sc_rcal;
	uint8_t			 sc_rccal[3];
	bool			 sc_tables_loaded;
	uint16_t		 sc_chanspec;
	u_int			 sc_chan;
	uint16_t		 sc_spur_off[BCHT_NSPUR];
	uint8_t			 sc_spur_len[BCHT_NSPUR];
	u_int			 sc_nspur;
	int8_t			 sc_rssi_off[BCHT_NCORES];

	struct bcht_desc	*sc_rxring;
	uint64_t		 sc_rxring_daddr;
	uint8_t			*sc_rxbuf;
	uint64_t		 sc_rxbuf_daddr;
	u_int			 sc_rxin;
	u_int			 sc_rxout;
	u_int			 sc_rx_skip;
	bool			 sc_dma_align16;

	struct bcht_txq		 sc_txq[BCHT_NTXQ];
	uint16_t		 sc_txseq;
	bool			 sc_tx_split;
	bool			 sc_tx_armed;
	uint8_t			 sc_antsel;
	bool			 sc_antsw_auto;

	struct bcht_coex	 sc_coex;
	uint32_t		 sc_maccap;
	bool			 sc_assoc;
	uint8_t			 sc_bssid[6];
	int			 sc_bss_rssi;
	u_int			 sc_data_rate;
	u_int			 sc_basic;
	u_int			 sc_bss_chan;
	u_int			 sc_bss_basic;
	u_int			 sc_txcore;
	int			 sc_txidx;
	u_int			 sc_txop[4];

	bool			 sc_ibss;
	bool			 sc_ibss_vap;
	bool			 sc_mesh;
	bool			 sc_ap;
	u_int			 sc_pmq_stall;
	u_int			 sc_tim_off;
	u_int			 sc_ibss_chan;
	uint16_t		 sc_tsfoff;
	u_int			 sc_bss_gen;
	bool			 sc_bcn_dirty;
	uint32_t		 sc_maccmd_defer;
	uint16_t		 sc_pretbtt;
	u_int			 sc_bcn_len;
	uint8_t			 sc_bcn[BCHT_TPL_MAX];

	struct bcht_stats	 sc_stats;
	u_int			 sc_rc_gen;
};

#define	BCHT_LOCK(sc)		mtx_lock(&(sc)->sc_mtx)
#define	BCHT_UNLOCK(sc)		mtx_unlock(&(sc)->sc_mtx)
#define	BCHT_ASSERT_LOCKED(sc)	mtx_assert(&(sc)->sc_mtx, MA_OWNED)

#define	BCHT_CHANSPEC_2G	0x2000
#define	BCHT_CHANSPEC_5G	0x1000
#define	BCHT_CHANSPEC_BAND	0xf000
#define	BCHT_CHANSPEC_BW20	0x0800
#define	BCHT_CHANSPEC_SB_NONE	0x0300
#define	BCHT_CHANSPEC_CHAN(cs)	((cs) & 0xff)
#define	BCHT_CHANSPEC_IS5G(cs)	\
	(((cs) & BCHT_CHANSPEC_BAND) == BCHT_CHANSPEC_5G)
#define	BCHT_CHANSPEC(ch)	(((ch) > 14 ? BCHT_CHANSPEC_5G : \
	BCHT_CHANSPEC_2G) | BCHT_CHANSPEC_BW20 | BCHT_CHANSPEC_SB_NONE | (ch))
#define	BCHT_IS5G(sc)		BCHT_CHANSPEC_IS5G((sc)->sc_chanspec)
#define	BCHT_BAND_2G		0
#define	BCHT_BAND_5G		1
#define	BCHT_BAND(sc)		(BCHT_IS5G(sc) ? BCHT_BAND_5G : BCHT_BAND_2G)
#define	BCHT_COEX_BAND(sc)	\
	(BCHT_IS5G(sc) ? KWX_COEX_BAND_5G : KWX_COEX_BAND_2G)

uint16_t	bcht_bus_read_2(struct bcht_softc *, bus_size_t);
uint32_t	bcht_bus_read_4(struct bcht_softc *, bus_size_t);
void		bcht_bus_write_2(struct bcht_softc *, bus_size_t, uint16_t);
void		bcht_bus_write_4(struct bcht_softc *, bus_size_t, uint32_t);
int		bcht_bus_ioctl(struct bcht_softc *, uint16_t, uint16_t);
uint16_t	bcht_bus_iost(struct bcht_softc *);
int		bcht_bus_core_reset(struct bcht_softc *, uint16_t);
void		bcht_bus_core_disable(struct bcht_softc *);
int		bcht_bus_clk_ht(struct bcht_softc *);
int		bcht_bus_phypll(struct bcht_softc *, bool);
int		bcht_bus_spuravoid(struct bcht_softc *, int);
void		bcht_bus_pmu_chipctl(struct bcht_softc *, u_int, uint32_t,
		    bool);
void		bcht_bus_chipctl(struct bcht_softc *, uint32_t, uint32_t);
int		bcht_bus_antsw_gpio(struct bcht_softc *, int);
int		bcht_bus_seci_init(struct bcht_softc *);
int		bcht_bus_seci_band(struct bcht_softc *, bool);
int		bcht_bus_seci_chan(struct bcht_softc *, u_int);
int		bcht_bus_seci_down(struct bcht_softc *);
void		bcht_bus_coex_timer(struct bcht_softc *, bool);
void		bcht_bus_rx_sync(struct bcht_softc *, bool);
void		bcht_bus_tx_sync(struct bcht_softc *, u_int, bool);
void		bcht_bus_rx_input(struct bcht_softc *, const uint8_t *, size_t,
		    int, u_int, const struct bcht_rxtsf *);
void		bcht_bus_rx_flush(struct bcht_softc *);
void		bcht_bus_tx_done(struct bcht_softc *, void *, bool, u_int,
		    u_int, u_int, u_int);
void		bcht_bus_tx_suppr(struct bcht_softc *, void *);
void		bcht_bus_tx_flush(struct bcht_softc *);

#define	R2(sc, o)	bcht_bus_read_2((sc), (o))
#define	R4(sc, o)	bcht_bus_read_4((sc), (o))
#define	W2(sc, o, v)	bcht_bus_write_2((sc), (o), (v))
#define	W4(sc, o, v)	bcht_bus_write_4((sc), (o), (v))

int	bcht_hw_attach(struct bcht_softc *);
int	bcht_hw_up(struct bcht_softc *);
void	bcht_hw_stop(struct bcht_softc *);
void	bcht_intr(struct bcht_softc *);
int	bcht_set_channel(struct bcht_softc *, u_int);
int	bcht_mac_suspend(struct bcht_softc *);
void	bcht_set_addrmatch(struct bcht_softc *, u_int, const uint8_t *);
void	bcht_mac_enable(struct bcht_softc *);
uint16_t bcht_shm_read(struct bcht_softc *, uint32_t, u_int);
void	bcht_shm_write(struct bcht_softc *, uint32_t, u_int, uint16_t);
void	bcht_mhf(struct bcht_softc *, u_int, uint16_t, uint16_t);
void	bcht_mhf_band(struct bcht_softc *, u_int, u_int, uint16_t, uint16_t);
void	bcht_mhf_soft(struct bcht_softc *, u_int, u_int, uint16_t, uint16_t);
void	bcht_mhf_flush(struct bcht_softc *);
void	bcht_edcf(struct bcht_softc *, u_int, u_int, u_int, u_int, u_int);
void	bcht_set_ratetable(struct bcht_softc *, u_int);
void	bcht_bss_rates(struct bcht_softc *, u_int, u_int);
uint64_t bcht_tsf_read(struct bcht_softc *);
int	bcht_bcn_set(struct bcht_softc *, const uint8_t *, size_t);
int	bcht_bcn_update(struct bcht_softc *, const uint8_t *, size_t);
int	bcht_ibss_start(struct bcht_softc *, const uint8_t *, u_int, u_int,
	    uint64_t, u_int);
void	bcht_ibss_stop(struct bcht_softc *);
void	bcht_mac_fence(struct bcht_softc *);
extern const uint8_t bcht_ac2fifo[4];

int	bcht_coex_init(struct bcht_softc *);
void	bcht_coex_fini(struct bcht_softc *);
void	bcht_coex_wire(struct bcht_softc *, bool, uint32_t);
void	bcht_coex_ucode(struct bcht_softc *);
void	bcht_coex_bt_reset(struct bcht_softc *);
void	bcht_coex_chan(struct bcht_softc *, enum kwx_coex_band, u_int);
void	bcht_coex_assoc(struct bcht_softc *, const uint8_t *, bool);
void	bcht_coex_slot(struct bcht_softc *);

int	bcht_chip_init(struct bcht_softc *);
u_int	bcht_chip_state(struct bcht_softc *);
const char *bcht_chip_state_name(struct bcht_softc *);
int	bcht_chip_event(struct bcht_softc *, enum bcht_chip_event);

uint16_t bcht_phy_read(struct bcht_softc *, uint16_t);
void	bcht_phy_write(struct bcht_softc *, uint16_t, uint16_t);
void	bcht_phy_mod(struct bcht_softc *, uint16_t, uint16_t, uint16_t);
uint16_t bcht_radio_read(struct bcht_softc *, uint16_t);
void	bcht_radio_write(struct bcht_softc *, uint16_t, uint16_t);
void	bcht_tbl_write(struct bcht_softc *, u_int, u_int, u_int, u_int,
	    const void *);
void	bcht_tbl_read(struct bcht_softc *, u_int, u_int, u_int, u_int,
	    void *);
int	bcht_phy_identify(struct bcht_softc *);
void	bcht_phy_anacore(struct bcht_softc *, bool);
void	bcht_phy_reset(struct bcht_softc *);
void	bcht_radio_off(struct bcht_softc *);
int	bcht_phy_init(struct bcht_softc *);
int	bcht_phy_tune(struct bcht_softc *, uint16_t);
u_int	bcht_phy_verify_chan(struct bcht_softc *, u_int);
void	bcht_radio_mod(struct bcht_softc *, uint16_t, uint16_t, uint16_t);
void	bcht_tbl_w16(struct bcht_softc *, u_int, u_int, uint16_t);
uint16_t bcht_tbl_r16(struct bcht_softc *, u_int, u_int);
bool	bcht_phy_rfseq_wait(struct bcht_softc *, uint16_t, u_int);
void	bcht_phy_force_rfseq(struct bcht_softc *, u_int);
void	bcht_phy_resetcca(struct bcht_softc *);
void	bcht_phy_fixpower(struct bcht_softc *);
void	bcht_phy_txpower_index(struct bcht_softc *, u_int, u_int);
u_int	bcht_rxgrp(u_int);
u_int	bcht_txpwr_sb(struct bcht_softc *, u_int);
extern const uint16_t bcht_bbslot[BCHT_NCORES][2];

void	bcht_dma_ring_init(struct bcht_softc *, bus_size_t, uint32_t,
	    uint64_t);
bool	bcht_dma_disable(struct bcht_softc *, bus_size_t);
void	bcht_rx_init(struct bcht_softc *);
void	bcht_rx_stop(struct bcht_softc *);
void	bcht_rx_drain(struct bcht_softc *);

void	bcht_tx_init(struct bcht_softc *);
int	bcht_tx_stop(struct bcht_softc *);
int	bcht_tx_reclaim(struct bcht_softc *);
u_int	bcht_rate_fmt(u_int);
u_int	bcht_ofdm_code(u_int);
u_int	bcht_ofdm_rsp(u_int, u_int);
void	bcht_plcp(uint8_t *, u_int, size_t);
u_int	bcht_frame_us(struct bcht_softc *, u_int, size_t);
extern const uint8_t bcht_ofdm_rates[8];
void	bcht_rc_init(struct bcht_softc *, struct bcht_rc *, const uint8_t *,
	    u_int);
u_int	bcht_rc_pick(struct bcht_rc *, u_int *);
u_int	bcht_rc_fbrate(const struct bcht_rc *, u_int);
void	bcht_rc_txs(struct bcht_softc *, struct bcht_rc *, u_int, u_int,
	    u_int, bool);
int	bcht_tx_frame(struct bcht_softc *, u_int, u_int, u_int,
	    const uint8_t *, size_t, void *, u_int, bool);
void	bcht_tx_status(struct bcht_softc *);

#endif
