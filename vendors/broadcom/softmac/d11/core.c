/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/endian.h>

#include "bcht.h"

static const uint16_t bcht_mhf_shm[5] = { 0x5e, 0x60, 0x62, 0x78, 0xd4 };

const uint8_t bcht_ac2fifo[4] = { 1, 0, 2, 3 };

static const uint16_t bcht_fifo_sz[6] = { 150, 223, 223, 21, 17, 5 };

static void
bcht_obj_sel(struct bcht_softc *sc, uint32_t sel)
{
	W4(sc, BCHT_OBJADDR, sel);
	(void)R4(sc, BCHT_OBJADDR);
}

uint16_t
bcht_shm_read(struct bcht_softc *sc, uint32_t sel, u_int off)
{
	bcht_obj_sel(sc, sel | (off >> 2));
	return (R2(sc, (off & 2) ? BCHT_OBJDATA_HI : BCHT_OBJDATA));
}

void
bcht_shm_write(struct bcht_softc *sc, uint32_t sel, u_int off, uint16_t v)
{
	bcht_obj_sel(sc, sel | (off >> 2));
	W2(sc, (off & 2) ? BCHT_OBJDATA_HI : BCHT_OBJDATA, v);
}

static void
bcht_scratch_write(struct bcht_softc *sc, u_int word, uint16_t v)
{
	bcht_obj_sel(sc, BCHT_OBJ_SCRATCH | word);
	W2(sc, BCHT_OBJDATA, v);
}

void
bcht_mhf_soft(struct bcht_softc *sc, u_int band, u_int idx, uint16_t mask,
    uint16_t val)
{
	uint16_t *m = &sc->sc_mhf[band][idx];

	*m = (*m & ~mask) | (val & mask);
}

void
bcht_mhf_flush(struct bcht_softc *sc)
{
	for (u_int i = 0; i < nitems(sc->sc_mhf[0]); i++)
		bcht_shm_write(sc, BCHT_OBJ_SHM, bcht_mhf_shm[i],
		    sc->sc_mhf[BCHT_BAND(sc)][i]);
}

void
bcht_mhf_band(struct bcht_softc *sc, u_int band, u_int idx, uint16_t mask,
    uint16_t val)
{
	bcht_mhf_soft(sc, band, idx, mask, val);
	if (band == BCHT_BAND(sc))
		bcht_shm_write(sc, BCHT_OBJ_SHM, bcht_mhf_shm[idx],
		    sc->sc_mhf[band][idx]);
}

void
bcht_mhf(struct bcht_softc *sc, u_int idx, uint16_t mask, uint16_t val)
{
	bcht_mhf_soft(sc, BCHT_BAND(sc) ^ 1, idx, mask, val);
	bcht_mhf_band(sc, BCHT_BAND(sc), idx, mask, val);
}

void
bcht_edcf(struct bcht_softc *sc, u_int ac, u_int aifsn, u_int ecwmin,
    u_int ecwmax, u_int txop)
{
	u_int base = BCHT_SHM_EDCF + 0x20 * bcht_ac2fifo[ac];
	uint16_t cwmin = (1u << ecwmin) - 1, cwmax = (1u << ecwmax) - 1;
	uint16_t slots, old;

	if (aifsn < 1 || aifsn > 15)
		return;
	sc->sc_txop[ac] = txop;
	if (ac == 2 && aifsn != 15 && txop == 0)
		aifsn++;
	slots = cwmin & R2(sc, BCHT_IHR_RAND);
	old = bcht_shm_read(sc, BCHT_OBJ_SHM, base + 0x0e);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x00, txop << 5);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x02, cwmin);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x04, cwmax);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x06, cwmin);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x08, aifsn);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x0a, slots);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x0c, aifsn + slots);
	bcht_shm_write(sc, BCHT_OBJ_SHM, base + 0x0e, old | 0x100);
	for (u_int o = 0x10; o < 0x20; o += 2)
		bcht_shm_write(sc, BCHT_OBJ_SHM, base + o, 0);
}

void
bcht_set_ratetable(struct bcht_softc *sc, u_int basic)
{
	u_int rr;
	uint16_t p;

	if (!BCHT_IS5G(sc))
		return;
	sc->sc_basic = basic;
	for (u_int i = 0; i < nitems(bcht_ofdm_rates); i++) {
		rr = bcht_ofdm_rsp(basic, bcht_ofdm_rates[i]);
		p = bcht_shm_read(sc, BCHT_OBJ_SHM,
		    BCHT_SHM_OFDM_DIRMAP + 2 * bcht_ofdm_code(rr));
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_OFDM_RSPMAP +
		    2 * bcht_ofdm_code(bcht_ofdm_rates[i]), p);
	}
}

static u_int
bcht_chan_basic(struct bcht_softc *sc, u_int chan)
{
	return (chan == sc->sc_bss_chan ? sc->sc_bss_basic : 0);
}

void
bcht_bss_rates(struct bcht_softc *sc, u_int chan, u_int basic)
{
	sc->sc_bss_chan = chan;
	sc->sc_bss_basic = basic;
	if (sc->sc_up && BCHT_IS5G(sc) && chan == sc->sc_chan &&
	    bcht_mac_suspend(sc) == 0) {
		bcht_set_ratetable(sc, basic);
		bcht_mac_enable(sc);
	}
}

static void
bcht_mctrl(struct bcht_softc *sc, uint32_t mask, uint32_t val)
{
	sc->sc_maccontrol = (sc->sc_maccontrol & ~mask) | (val & mask);
	W4(sc, BCHT_MACCTL, sc->sc_maccontrol);
}

static void
bcht_log_psm(struct bcht_softc *sc, const char *why)
{
	device_printf(sc->sc_dev,
	    "%s: maccontrol %#x intstat %#x psmdebug %#x phydebug %#x "
	    "psm_brc %#x\n", why, R4(sc, BCHT_MACCTL), R4(sc, BCHT_MACINTSTAT),
	    R4(sc, BCHT_PSM_DEBUG), R4(sc, BCHT_PHY_DEBUG),
	    R2(sc, BCHT_PSM_BRC));
}

int
bcht_mac_suspend(struct bcht_softc *sc)
{
	if ((sc->sc_maccontrol & BCHT_MC_EN) == 0)
		return (0);
	bcht_mctrl(sc, BCHT_MC_EN, 0);
	for (u_int i = 0; i < 8300; i++) {
		if (R4(sc, BCHT_MACINTSTAT) & BCHT_MI_SUSPENDED)
			return (0);
		DELAY(10);
	}
	bcht_log_psm(sc, "MAC suspend timeout");
	return (ETIMEDOUT);
}

void
bcht_mac_enable(struct bcht_softc *sc)
{
	bcht_mctrl(sc, BCHT_MC_EN, BCHT_MC_EN);
	W4(sc, BCHT_MACINTSTAT, BCHT_MI_SUSPENDED);
}

uint64_t
bcht_tsf_read(struct bcht_softc *sc)
{
	uint32_t hi, lo;

	hi = R4(sc, BCHT_TSF_HI);
	lo = R4(sc, BCHT_TSF_LO);
	if (R4(sc, BCHT_TSF_HI) != hi) {
		hi = R4(sc, BCHT_TSF_HI);
		lo = R4(sc, BCHT_TSF_LO);
	}
	return ((uint64_t)hi << 32 | lo);
}

static void
bcht_maccmd(struct bcht_softc *sc, uint32_t bits)
{
	if (bits != 0)
		W4(sc, BCHT_MACCMD, R4(sc, BCHT_MACCMD) | bits);
}

int
bcht_bcn_set(struct bcht_softc *sc, const uint8_t *mpdu, size_t len)
{
	u_int tim = 0;

	if (len < 24 || len > BCHT_TPL_MAX - BCHT_PLCP_LEN)
		return (EMSGSIZE);
	for (u_int o = 36; o + 2 <= len && o + 2 + mpdu[o + 1] <= len;
	    o += 2 + mpdu[o + 1]) {
		if (mpdu[o] == BCHT_IE_TIM) {
			if (mpdu[o + 1] >= 4)
				tim = BCHT_PLCP_LEN + o;
			break;
		}
	}
	if (sc->sc_ap && tim == 0)
		return (EINVAL);
	memset(sc->sc_bcn, 0, sizeof(sc->sc_bcn));
	bcht_plcp(sc->sc_bcn, 2, len + 4);
	memcpy(sc->sc_bcn + BCHT_PLCP_LEN, mpdu, len);
	sc->sc_bcn_len = len + BCHT_PLCP_LEN;
	sc->sc_tim_off = tim;
	return (0);
}

static void
bcht_bcn_tpl(struct bcht_softc *sc, u_int i)
{
	W4(sc, BCHT_TPL_ADDR, BCHT_TPL_BCN(i));
	for (u_int o = 0; o < roundup2(sc->sc_bcn_len, 4); o += 4)
		W4(sc, BCHT_TPL_DATA, le32dec(sc->sc_bcn + o));
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_BCN_LEN(i), sc->sc_bcn_len);
	if (sc->sc_ap)
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_TIM_OFF,
		    sc->sc_tim_off);
}

static void
bcht_bcn_push(struct bcht_softc *sc)
{
	uint32_t cmd = R4(sc, BCHT_MACCMD) & BCHT_CMD_BCN;
	u_int i;

	if (cmd == BCHT_CMD_BCN) {
		if (!sc->sc_bcn_dirty)
			W4(sc, BCHT_MACINTSTAT, BCHT_MI_BCNTPL);
		sc->sc_bcn_dirty = true;
		sc->sc_intmask |= BCHT_MI_BCNTPL;
		return;
	}
	i = (cmd & BCHT_CMD_BCN0) != 0;
	bcht_bcn_tpl(sc, i);
	bcht_maccmd(sc, BCHT_CMD_BCN0 << i);
	sc->sc_bcn_dirty = false;
	sc->sc_intmask &= ~BCHT_MI_BCNTPL;
}

int
bcht_bcn_update(struct bcht_softc *sc, const uint8_t *mpdu, size_t len)
{
	int error;

	BCHT_ASSERT_LOCKED(sc);
	if ((error = bcht_bcn_set(sc, mpdu, len)) != 0)
		return (error);
	if (sc->sc_up && sc->sc_ibss) {
		bcht_bcn_push(sc);
		W4(sc, BCHT_MACINTMASK, sc->sc_intmask);
	}
	return (0);
}

static void
bcht_prb_host(struct bcht_softc *sc)
{
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_PRB_LEN, 0);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_SSID_LEN, 0);
}

static void
bcht_ibss_shm(struct bcht_softc *sc)
{
	uint16_t v;

	v = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_BCN_PHYCTL);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_BCN_PHYCTL, (v & 0xc03c) |
	    ((sc->sc_txcore << BCHT_PHYC_CORE_SHIFT) & BCHT_PHYC_CORE_MASK) |
	    (2 * 5) << 10);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_BCN_PHYCTL1, BCHT_PHYC1_BW20);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_BCN_TSFOFF, 192 + 3 + 192);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_PRETBTT,
	    sc->sc_ap ? 0x200 : 2);
	if (sc->sc_ap) {
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_DTIM, BCHT_AP_DTIM);
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_TIM_OFF,
		    sc->sc_tim_off);
	}
	bcht_prb_host(sc);
}

static void
bcht_mesh_clear(struct bcht_softc *sc)
{
	if (!sc->sc_mesh)
		return;
	sc->sc_mesh = false;
	bcht_mhf_soft(sc, BCHT_BAND_2G, BCHT_MHF2, BCHT_MHF2_NOADJTSF, 0);
	bcht_mhf_soft(sc, BCHT_BAND_5G, BCHT_MHF2, BCHT_MHF2_NOADJTSF, 0);
	if (sc->sc_up)
		bcht_mhf(sc, BCHT_MHF2, BCHT_MHF2_NOADJTSF, 0);
}

static void
bcht_mark_down(struct bcht_softc *sc)
{
	sc->sc_up = false;
	W4(sc, BCHT_MACINTMASK, 0);
}

void
bcht_mac_fence(struct bcht_softc *sc)
{
	BCHT_ASSERT_LOCKED(sc);
	if (!sc->sc_up)
		return;
	bcht_mark_down(sc);
	if (bcht_mac_suspend(sc) == 0)
		return;
	device_printf(sc->sc_dev, "MAC did not suspend: stopping DMA and "
	    "radio\n");
	(void)bcht_tx_stop(sc);
	bcht_rx_stop(sc);
	bcht_radio_off(sc);
}

int
bcht_ibss_start(struct bcht_softc *sc, const uint8_t *bssid, u_int chan,
    u_int bi, uint64_t tsf, u_int flags)
{
	uint64_t intv;
	uint32_t cmd;
	int error;

	BCHT_ASSERT_LOCKED(sc);
	if (!sc->sc_up)
		return (ENXIO);
	if (chan > 14 || sc->sc_bcn_len == 0)
		return (EOPNOTSUPP);
	if ((flags & BCHT_BSS_AP) != 0 && sc->sc_tim_off == 0)
		return (EINVAL);
	if ((error = bcht_set_channel(sc, chan)) != 0) {
		bcht_mark_down(sc);
		return (error);
	}
	if (bi == 0)
		bi = tsf != 0 ? 1024 : 100;
	bcht_mctrl(sc, BCHT_MC_AP | BCHT_MC_INFRA, BCHT_MC_INFRA);
	if ((error = bcht_mac_suspend(sc)) != 0) {
		bcht_mark_down(sc);
		return (error);
	}
	sc->sc_ap = (flags & BCHT_BSS_AP) != 0;
	sc->sc_pmq_stall = 0;
	bcht_rx_drain(sc);
	sc->sc_bss_gen++;
	cmd = R4(sc, BCHT_MACCMD) & BCHT_CMD_BCN;
	if (cmd != 0)
		device_printf(sc->sc_dev, "rewriting pending beacon buffers "
		    "%#x\n", cmd);
	bcht_set_addrmatch(sc, 3, bssid);

	sc->sc_pretbtt = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_PRETBTT);
	sc->sc_tsfoff = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_BCN_TSFOFF);
	bcht_ibss_shm(sc);
	bcht_bcn_tpl(sc, 0);
	bcht_bcn_tpl(sc, 1);
	W4(sc, BCHT_TSF_ATIM, 0);
	if (tsf != 0)
		bcht_mctrl(sc, BCHT_MC_TSF_HOLD, BCHT_MC_TSF_HOLD);
	W4(sc, BCHT_TSF_LO, (uint32_t)tsf);
	W4(sc, BCHT_TSF_HI, tsf >> 32);
	intv = (uint64_t)bi << 10;
	W4(sc, BCHT_TSF_CFP_188, bi << 16);
	W4(sc, BCHT_TSF_CFP_18C, (uint32_t)((tsf / intv + 1) * intv));
	if (tsf != 0)
		bcht_mctrl(sc, BCHT_MC_TSF_HOLD, 0);

	if (sc->sc_ap)
		bcht_scratch_write(sc, 8, 0);
	if ((flags & BCHT_BSS_MESH) != 0) {
		sc->sc_mesh = true;
		bcht_mhf(sc, BCHT_MHF2, BCHT_MHF2_NOADJTSF,
		    BCHT_MHF2_NOADJTSF);
	}
	bcht_maccmd(sc, BCHT_CMD_BCN);
	if (sc->sc_ap)
		bcht_mctrl(sc, BCHT_MC_STA | BCHT_MC_CLOSED | BCHT_MC_AP |
		    BCHT_MC_INFRA, BCHT_MC_AP | BCHT_MC_INFRA |
		    ((flags & BCHT_BSS_CLOSED) != 0 ? BCHT_MC_CLOSED : 0));
	else
		bcht_mctrl(sc, BCHT_MC_STA | BCHT_MC_CLOSED | BCHT_MC_AP |
		    BCHT_MC_INFRA, BCHT_MC_STA);
	bcht_mctrl(sc, BCHT_MC_BCNS_PROMISC, BCHT_MC_BCNS_PROMISC);
	bcht_mac_enable(sc);

	sc->sc_ibss = true;
	sc->sc_ibss_chan = chan;
	sc->sc_bcn_dirty = false;
	W4(sc, BCHT_MACINTSTAT, BCHT_MI_BCNTPL | BCHT_MI_TBTT |
	    BCHT_MI_CMDKICK | BCHT_MI_PMQ);
	sc->sc_intmask &= ~BCHT_MI_BCNTPL;
	sc->sc_intmask |= BCHT_MI_TBTT | BCHT_MI_CMDKICK;
	if (sc->sc_ap)
		sc->sc_intmask |= BCHT_MI_PMQ;
	W4(sc, BCHT_MACINTMASK, sc->sc_intmask);
	return (0);
}

void
bcht_ibss_stop(struct bcht_softc *sc)
{
	static const uint8_t zero[6];

	BCHT_ASSERT_LOCKED(sc);
	if (!sc->sc_ibss)
		return;
	sc->sc_ibss = false;
	sc->sc_ap = false;
	sc->sc_pmq_stall = 0;
	sc->sc_bss_gen++;
	sc->sc_bcn_dirty = false;
	sc->sc_maccmd_defer = 0;
	sc->sc_intmask &= ~(BCHT_MI_BCNTPL | BCHT_MI_TBTT | BCHT_MI_CMDKICK |
	    BCHT_MI_PMQ);
	if (!sc->sc_up) {
		bcht_mesh_clear(sc);
		return;
	}
	W4(sc, BCHT_MACINTMASK, sc->sc_intmask);
	bcht_mctrl(sc, BCHT_MC_AP | BCHT_MC_INFRA, BCHT_MC_INFRA);
	if (bcht_mac_suspend(sc) != 0) {
		bcht_mark_down(sc);
		bcht_mesh_clear(sc);
		return;
	}
	bcht_mesh_clear(sc);
	bcht_mctrl(sc, BCHT_MC_STA | BCHT_MC_CLOSED, BCHT_MC_STA);
	bcht_set_addrmatch(sc, 3, zero);
	W4(sc, BCHT_TSF_CFP_188, 0x80000000);
	W4(sc, BCHT_TSF_CFP_18C, 0x02000000);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_BCN_TSFOFF, sc->sc_tsfoff);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_PRETBTT, sc->sc_pretbtt);
	bcht_mac_enable(sc);
}

static int
bcht_hw_power(struct bcht_softc *sc)
{
	uint16_t flags = BCHT_IOCTL_PCLKE, iost;
	int error;

	sc->sc_tables_loaded = false;
	sc->sc_radio_on = false;
	iost = bcht_bus_iost(sc);
	if ((iost & BCHT_IOST_2G) && !BCHT_IS5G(sc))
		flags |= BCHT_IOCTL_GMODE;
	if ((error = bcht_bus_core_reset(sc, flags)) != 0) {
		device_printf(sc->sc_dev, "core reset failed: %d\n", error);
		return (error);
	}
	sc->sc_maccontrol = 0;
	bcht_mctrl(sc, ~0u, BCHT_MC_WAKE | BCHT_MC_IHR_EN);
	if ((error = bcht_bus_clk_ht(sc)) != 0) {
		device_printf(sc->sc_dev, "HT clock request failed: %d\n",
		    error);
		return (error);
	}
	bcht_phy_reset(sc);
	if ((error = bcht_bus_phypll(sc, true)) != 0) {
		device_printf(sc->sc_dev, "PHY PLL request failed: %d\n",
		    error);
		return (error);
	}
	device_printf(sc->sc_dev, "iostatus %#x before reset, %#x after\n",
	    iost, bcht_bus_iost(sc));
	return (0);
}

int
bcht_hw_attach(struct bcht_softc *sc)
{
	int error;

	if ((error = bcht_hw_power(sc)) != 0)
		return (error);
	return (bcht_phy_identify(sc));
}

static int
bcht_upload_ucode(struct bcht_softc *sc, const struct bcht_fw *fw)
{
	if (fw->ucode_len == 0 || fw->ucode_len % 4 != 0)
		return (EINVAL);
	bcht_obj_sel(sc, BCHT_OBJ_AUTOINC);
	for (size_t i = 0; i < fw->ucode_len; i += 4)
		W4(sc, BCHT_OBJDATA, le32dec(fw->ucode + i));
	return (0);
}

static int
bcht_write_inits(struct bcht_softc *sc, const uint8_t *p, size_t len)
{
	uint16_t addr, size;
	uint32_t val;

	for (size_t i = 0; i + 8 <= len; i += 8) {
		addr = le16dec(p + i);
		size = le16dec(p + i + 2);
		val = le32dec(p + i + 4);
		if (addr == 0xffff)
			return (0);
		if (addr >= 0x1000 || (size != 2 && size != 4))
			return (EINVAL);
		if (size == 4)
			W4(sc, addr, val);
		else
			W2(sc, addr, val & 0xffff);
	}
	return (EINVAL);
}

static int
bcht_fifo_partition(struct bcht_softc *sc)
{
	const uint16_t *s = bcht_fifo_sz;
	uint16_t want[4], got;
	u_int start = 6, end;

	for (u_int i = 0; i < nitems(bcht_fifo_sz); i++) {
		end = start + s[i] - 1;
		W2(sc, BCHT_FIFO_SEL, 0x8000 | i << 8);
		W2(sc, BCHT_FIFO_START, (end & 0xff) << 8 | (start & 0xff));
		W2(sc, BCHT_FIFO_END, (end & 0x300) | ((start >> 8) & 0x3));
		W2(sc, BCHT_FIFO_SEL, 0x8000 | i << 8);
		start += s[i];
	}
	want[0] = s[1];
	want[1] = s[2];
	want[2] = s[3] << 8 | s[0];
	want[3] = s[5] << 8 | s[4];
	for (u_int i = 0; i < 4; i++)
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_FIFOSZ + 2 * i,
		    want[i]);
	for (u_int i = 0; i < 4; i++) {
		got = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_FIFOSZ + 2 * i);
		if (got != want[i]) {
			device_printf(sc->sc_dev,
			    "SHM %#x reads %#x, wrote %#x\n",
			    BCHT_SHM_FIFOSZ + 2 * i, got, want[i]);
			return (EIO);
		}
	}
	return (0);
}

static void
bcht_shm_setup(struct bcht_softc *sc)
{
	uint32_t cap;

	bcht_mhf(sc, BCHT_MHF1, 0x8000, 0);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_80, 8);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_5C, 10);
	W4(sc, BCHT_MISC_100, 0x01000000);
	bcht_mctrl(sc, BCHT_MC_STA | BCHT_MC_AP | BCHT_MC_INFRA,
	    BCHT_MC_STA | BCHT_MC_INFRA);
	W4(sc, BCHT_TSF_CFP_188, 0x80000000);
	W4(sc, BCHT_TSF_CFP_18C, 0x02000000);
	W4(sc, BCHT_MACINTSTAT, 0x4000);
	W4(sc, BCHT_DMA_INTMASK(0), BCHT_DMA_INT_RX);
	bcht_bus_ioctl(sc, BCHT_IOCTL_MPCLKE, BCHT_IOCTL_MPCLKE);
	W2(sc, BCHT_PWRUP_DLY, 3700);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_COREREV, sc->sc_corerev);
	cap = R4(sc, BCHT_MACCAP) & ~0x80000000u;
	cap = (cap & ~BCHT_MACCAP_BTC) | (sc->sc_maccap & BCHT_MACCAP_BTC);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_MACCAP_LO, cap & 0xffff);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_MACCAP_HI, cap >> 16);
	bcht_scratch_write(sc, 6, 7);
	bcht_scratch_write(sc, 7, 4);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_44, 3);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_46, 2);
	W2(sc, BCHT_IHR_688, R2(sc, BCHT_IHR_688) & 0x0fff);
	W2(sc, BCHT_IHR_69C, 1);
}

static void
bcht_txant(struct bcht_softc *sc)
{
	uint16_t ant = sc->sc_txcore << 6, v;

	v = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_TXANT2);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_TXANT2, (v & 0xfc3f) | ant);
	v = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_TXANT);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_TXANT, (v & 0xfc3f) | ant);
}

static int
bcht_bsinit(struct bcht_softc *sc, const struct bcht_fw *fw)
{
	int error;

	(void)kwx_coex_wifi_band(sc->sc_coex.coex, BCHT_COEX_BAND(sc));
	bcht_mhf_flush(sc);
	error = bcht_write_inits(sc, fw->bsinitvals, fw->bsinitvals_len);
	if (error != 0) {
		device_printf(sc->sc_dev, "bad bsinitvals\n");
		return (error);
	}
	if ((error = bcht_phy_init(sc)) != 0)
		return (error);
	bcht_scratch_write(sc, 3, 15);
	bcht_scratch_write(sc, 4, 1023);
	bcht_txant(sc);
	if (BCHT_IS5G(sc)) {
		W2(sc, BCHT_IHR_SLOT, 0x207);
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_SLOT, 9);
	}
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_PHYTYPE, BCHT_PHYTYPE_HT);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_PHYREV, sc->sc_phyrev);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_SYNTHPU, 0x0af0);
	bcht_mhf(sc, BCHT_MHF5, BCHT_MHF5_5G, BCHT_IS5G(sc) ? BCHT_MHF5_5G : 0);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_EXTLNA,
	    sc->sc_boardtype == 0xef ? 0x4c0 : 0x480);
	return (0);
}

static void
bcht_key_clear(struct bcht_softc *sc)
{
	u_int base;

	base = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_KEYBASE) * 2;
	for (u_int o = 0; o < 0x2a0; o += 2)
		bcht_shm_write(sc, BCHT_OBJ_SHM, base + o, 0);
	for (u_int o = 0x5d4; o < 0x640; o += 2)
		bcht_shm_write(sc, BCHT_OBJ_SHM, o, 0);
	for (u_int i = 0; i <= 0x25; i++) {
		bcht_obj_sel(sc, BCHT_OBJ_RCMTA | 2 * i);
		W4(sc, BCHT_OBJDATA, 0);
		bcht_obj_sel(sc, BCHT_OBJ_RCMTA | (2 * i + 1));
		W2(sc, BCHT_OBJDATA, 0);
	}
	W2(sc, BCHT_IHR_KEYCTL, 0x32);
	bcht_mhf(sc, BCHT_MHF1, BCHT_MHF1_DEFKEY, 0);
}

void
bcht_set_addrmatch(struct bcht_softc *sc, u_int idx, const uint8_t *a)
{
	W2(sc, BCHT_RCM_CTL, idx | 0x20);
	W2(sc, BCHT_RCM_DATA, a[1] << 8 | a[0]);
	W2(sc, BCHT_RCM_DATA, a[3] << 8 | a[2]);
	W2(sc, BCHT_RCM_DATA, a[5] << 8 | a[4]);
}

static bool
bcht_bt_shd0_board(struct bcht_softc *sc)
{
	switch (sc->sc_boardtype) {
	case 0xe4:
	case 0xef:
	case 0x10e:
	case 0x10f:
	case 0x5c6:
		return (true);
	}
	return (false);
}

static int
bcht_hw_init(struct bcht_softc *sc, const struct bcht_fw *fw)
{
	u_int i;
	int error;

	bcht_mctrl(sc, ~0u, BCHT_MC_WAKE | BCHT_MC_IHR_EN | BCHT_MC_PSM_JMP0);
	(void)kwx_coex_wifi_up(sc->sc_coex.coex);
	if ((error = bcht_upload_ucode(sc, fw)) != 0) {
		device_printf(sc->sc_dev, "bad ucode image\n");
		return (error);
	}
	W4(sc, BCHT_MACINTSTAT, 0xffffffff);
	bcht_mctrl(sc, ~0u, BCHT_MC_WAKE | BCHT_MC_INFRA | BCHT_MC_IHR_EN |
	    BCHT_MC_PSM_RUN);
	for (i = 0; i < 100000; i++) {
		if (R4(sc, BCHT_MACINTSTAT) & BCHT_MI_SUSPENDED)
			break;
		DELAY(10);
	}
	if (i == 100000) {
		bcht_log_psm(sc, "ucode did not come up");
		return (ETIMEDOUT);
	}
	device_printf(sc->sc_dev, "ucode ready after %u us\n", i * 10);
	bcht_mctrl(sc, BCHT_MC_C000, 0);

	error = bcht_write_inits(sc, fw->initvals, fw->initvals_len);
	if (error != 0) {
		device_printf(sc->sc_dev, "bad initvals\n");
		return (error);
	}
	if ((error = bcht_fifo_partition(sc)) != 0)
		return (error);
	if (sc->sc_maccontrol != R4(sc, BCHT_MACCTL))
		device_printf(sc->sc_dev, "maccontrol %#x, shadow %#x\n",
		    R4(sc, BCHT_MACCTL), sc->sc_maccontrol);
	bcht_shm_setup(sc);
	bcht_tx_init(sc);
	bcht_rx_init(sc);
	bcht_coex_ucode(sc);

	bcht_set_ratetable(sc, 0);
	bcht_radio_off(sc);
	bcht_coex_chan(sc, KWX_COEX_BAND_NONE, 0);
	if ((error = bcht_bsinit(sc, fw)) != 0)
		return (error);

	sc->sc_ucode_rev = (uint32_t)bcht_shm_read(sc, BCHT_OBJ_SHM,
	    BCHT_SHM_UCODE_MAJ) << 16 | bcht_shm_read(sc, BCHT_OBJ_SHM,
	    BCHT_SHM_UCODE_MIN);
	device_printf(sc->sc_dev, "ucode revision %u.%u (%#x)\n",
	    sc->sc_ucode_rev >> 16, sc->sc_ucode_rev & 0xffff,
	    sc->sc_ucode_rev);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_82, 10000);
	W4(sc, BCHT_TSF_3DC, 10000000);

	memset(sc->sc_txop, 0, sizeof(sc->sc_txop));
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_RETRY + 2 * 3, 0x243f);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_74, 0);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_LIFETIME, 800);
	bcht_mhf(sc, BCHT_MHF4, BCHT_MHF4_RFLIFE, BCHT_MHF4_RFLIFE);
	if ((sc->sc_boardflags & (1u << 14)) == 0)
		bcht_mhf(sc, BCHT_MHF4, BCHT_MHF4_STF, BCHT_MHF4_STF);
	bcht_key_clear(sc);
	if (sc->sc_ibss_vap)
		bcht_prb_host(sc);
	for (u_int i = 0; i < 5; i++)
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_TXCORE + 2 * i,
		    sc->sc_txcore);
	bcht_set_addrmatch(sc, 0, sc->sc_macaddr);
	if ((error = bcht_phy_tune(sc, sc->sc_chanspec)) != 0)
		return (error);
	bcht_coex_chan(sc, BCHT_COEX_BAND(sc), sc->sc_chan);
	bcht_mctrl(sc, BCHT_MC_PROMISC_MASK | BCHT_MC_BCNS_PROMISC,
	    BCHT_MC_PROMISC_MASK | BCHT_MC_BCNS_PROMISC);

	if (bcht_bt_shd0_board(sc)) {
		if (sc->sc_coex.wire == 3) {
			bcht_bus_chipctl(sc, BCHT_CC_BTSHD0, BCHT_CC_BTSHD0);
			bcht_bus_antsw_gpio(sc, -1);
		} else if (sc->sc_antsw_auto) {
			bcht_bus_chipctl(sc, BCHT_CC_BTSHD0, BCHT_CC_BTSHD0);
		} else {
			bcht_bus_chipctl(sc, 0, BCHT_CC_BTSHD0);
			bcht_bus_antsw_gpio(sc, 1);
		}
	}
	sc->sc_up = true;
	sc->sc_ibss = false;
	sc->sc_ap = false;
	sc->sc_bcn_dirty = false;
	sc->sc_maccmd_defer = 0;
	bcht_mac_enable(sc);
	sc->sc_intmask = BCHT_MI_RX | BCHT_MI_TXSTATUS | BCHT_MI_PSM_WDOG;
	if (sc->sc_coex.wire == 3)
		sc->sc_intmask |= BCHT_MI_BTC | BCHT_MI_BTSLOT;
	W4(sc, BCHT_MACINTMASK, sc->sc_intmask);
	return (0);
}

int
bcht_hw_up(struct bcht_softc *sc)
{
	int error;

	bcht_coex_bt_reset(sc);
	bcht_mesh_clear(sc);
	if ((error = bcht_hw_power(sc)) != 0) {
		bcht_bus_phypll(sc, false);
		bcht_bus_core_disable(sc);
		return (error);
	}
	if ((error = bcht_hw_init(sc, &sc->sc_fw)) != 0)
		bcht_hw_stop(sc);
	else if (sc->sc_coex.wire == 3)
		bcht_bus_coex_timer(sc, true);
	return (error);
}

void
bcht_hw_stop(struct bcht_softc *sc)
{
	bcht_bus_coex_timer(sc, false);
	sc->sc_up = false;
	sc->sc_intmask = 0;
	W4(sc, BCHT_MACINTMASK, 0);
	(void)R4(sc, BCHT_MACINTMASK);
	bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_EXTLNA, 0x480);
	bcht_mac_suspend(sc);
	(void)bcht_tx_stop(sc);
	bcht_rx_stop(sc);
	bcht_radio_off(sc);
	bcht_coex_chan(sc, KWX_COEX_BAND_NONE, 0);
	bcht_phy_anacore(sc, false);
	bcht_bus_phypll(sc, false);
	bcht_bus_core_disable(sc);
	bcht_bus_chipctl(sc, 0, BCHT_CC_EPA);
	if (bcht_bt_shd0_board(sc)) {
		bcht_bus_chipctl(sc, 0, BCHT_CC_BTSHD0);
		bcht_bus_antsw_gpio(sc, -1);
	}
	(void)kwx_coex_wifi_down(sc->sc_coex.coex);
}

static int
bcht_set_band(struct bcht_softc *sc, uint16_t cs)
{
	static const uint16_t prst[4][2] = {
		{ BCHT_IOCTL_FGC | BCHT_IOCTL_PRST,
		    BCHT_IOCTL_GMODE | BCHT_IOCTL_FGC | BCHT_IOCTL_PRST },
		{ BCHT_IOCTL_PRST, BCHT_IOCTL_FGC | BCHT_IOCTL_PRST },
		{ BCHT_IOCTL_FGC, BCHT_IOCTL_FGC | BCHT_IOCTL_PRST },
		{ 0, BCHT_IOCTL_FGC },
	};
	int error;

	sc->sc_chanspec = cs;
	bcht_set_ratetable(sc, bcht_chan_basic(sc, BCHT_CHANSPEC_CHAN(cs)));
	if ((error = bcht_bus_clk_ht(sc)) != 0)
		return (error);
	W4(sc, BCHT_MACINTMASK, 0);
	bcht_radio_off(sc);
	bcht_coex_chan(sc, KWX_COEX_BAND_NONE, 0);
	for (u_int i = 0; i < nitems(prst); i++) {
		if (i == 2 && !BCHT_CHANSPEC_IS5G(cs) &&
		    (error = bcht_bus_ioctl(sc, BCHT_IOCTL_GMODE,
		    BCHT_IOCTL_GMODE)) != 0)
			return (error);
		if ((error = bcht_bus_ioctl(sc, prst[i][0], prst[i][1])) != 0)
			return (error);
		DELAY(1);
	}
	if ((error = bcht_bsinit(sc, &sc->sc_fw)) != 0)
		return (error);
	W4(sc, BCHT_MACINTMASK, sc->sc_intmask);
	return (0);
}

int
bcht_set_channel(struct bcht_softc *sc, u_int chan)
{
	uint16_t cs = BCHT_CHANSPEC(chan), old = sc->sc_chanspec;
	int error;

	BCHT_ASSERT_LOCKED(sc);
	if (bcht_chan_lookup(&sc->sc_tbl, chan) == NULL)
		return (EINVAL);
	if (sc->sc_up && chan == sc->sc_chan)
		return (0);
	if (!sc->sc_up) {
		sc->sc_chanspec = cs;
		return (0);
	}
	if ((error = bcht_mac_suspend(sc)) != 0)
		goto fail;
	if (BCHT_CHANSPEC_IS5G(cs) != BCHT_IS5G(sc)) {
		if ((error = bcht_tx_reclaim(sc)) == 0)
			error = bcht_set_band(sc, cs);
	} else
		error = bcht_phy_tune(sc, cs);
	if (error != 0 && !BCHT_CHANSPEC_IS5G(cs) &&
	    !BCHT_CHANSPEC_IS5G(old) && !sc->sc_ibss) {
		bcht_mac_enable(sc);
		return (error);
	}
	if (error != 0)
		goto fail;
	bcht_coex_chan(sc, BCHT_COEX_BAND(sc), chan);
	if (sc->sc_ibss && chan == sc->sc_ibss_chan) {
		bcht_ibss_shm(sc);
		if (sc->sc_ap)
			bcht_mctrl(sc, BCHT_MC_AP, BCHT_MC_AP);
		else
			bcht_mctrl(sc, BCHT_MC_INFRA, 0);
	} else if (sc->sc_ibss) {
		if (sc->sc_ap)
			bcht_mctrl(sc, BCHT_MC_AP, 0);
		else
			bcht_mctrl(sc, BCHT_MC_INFRA, BCHT_MC_INFRA);
	}
	if (bcht_phy_verify_chan(sc, chan) != 0)
		sc->sc_stats.tune_bad++;
	if (BCHT_IS5G(sc) && bcht_chan_basic(sc, chan) != sc->sc_basic)
		bcht_set_ratetable(sc, bcht_chan_basic(sc, chan));
	bcht_mac_enable(sc);
	return (0);
fail:
	device_printf(sc->sc_dev, "channel %u: error %d, restarting\n", chan,
	    error);
	sc->sc_chanspec = old;
	sc->sc_up = false;
	W4(sc, BCHT_MACINTMASK, 0);
	return (error);
}

static void
bcht_pmq_drain(struct bcht_softc *sc)
{
	u_int n = 0;

	while (n < 64 && (R4(sc, BCHT_PMQ) & BCHT_PMQ_VALID) != 0) {
		(void)R4(sc, BCHT_PMQ_EA_LO);
		(void)R2(sc, BCHT_PMQ_EA_HI);
		n++;
	}
	sc->sc_stats.pmq += n;
	if ((R4(sc, BCHT_PMQ) & BCHT_PMQ_VALID) != 0 &&
	    ++sc->sc_pmq_stall < BCHT_PMQ_STALL) {
		sc->sc_intmask &= ~BCHT_MI_PMQ;
		return;
	}
	if (sc->sc_pmq_stall >= BCHT_PMQ_STALL)
		device_printf(sc->sc_dev, "PMQ not draining\n");
	if (n != 0 || sc->sc_pmq_stall != 0)
		W4(sc, BCHT_PMQ, BCHT_PMQ_ACK);
	sc->sc_pmq_stall = 0;
	sc->sc_intmask |= BCHT_MI_PMQ;
}

void
bcht_intr(struct bcht_softc *sc)
{
	uint32_t s, mc, dma;

	BCHT_LOCK(sc);
	if (!sc->sc_up || sc->sc_intmask == 0) {
		BCHT_UNLOCK(sc);
		return;
	}
	mc = R4(sc, BCHT_MACCTL);
	s = R4(sc, BCHT_MACINTSTAT);
	if (s == 0xffffffff || (mc & 0x404) != 0x400) {
		device_printf(sc->sc_dev, "device dead (maccontrol %#x)\n",
		    mc);
		sc->sc_up = false;
		W4(sc, BCHT_MACINTMASK, 0);
		BCHT_UNLOCK(sc);
		return;
	}
	s &= sc->sc_intmask;
	if (s == 0) {
		BCHT_UNLOCK(sc);
		return;
	}
	W4(sc, BCHT_MACINTMASK, 0);
	(void)R4(sc, BCHT_MACINTMASK);
	W4(sc, BCHT_MACINTSTAT, s);
	sc->sc_stats.intr++;
	if (s & BCHT_MI_BTSLOT)
		bcht_coex_slot(sc);

	dma = R4(sc, BCHT_DMA_INTSTAT(0));
	if (dma & BCHT_DMA_INT_ERR) {
		sc->sc_stats.dma_err++;
		device_printf(sc->sc_dev, "DMA error status %#x\n", dma);
		W4(sc, BCHT_DMA_INTSTAT(0), dma & BCHT_DMA_INT_ERR);
	}
	if (s & BCHT_MI_RX) {
		W4(sc, BCHT_DMA_INTSTAT(0), BCHT_DMA_INT_RX);
		bcht_rx_drain(sc);
	}
	if (s & BCHT_MI_TXSTATUS)
		bcht_tx_status(sc);
	if (s & BCHT_MI_PMQ)
		bcht_pmq_drain(sc);
	else if ((s & BCHT_MI_TBTT) && sc->sc_pmq_stall != 0)
		bcht_pmq_drain(sc);
	if ((s & BCHT_MI_TBTT) && !sc->sc_ap)
		sc->sc_maccmd_defer |= BCHT_CMD_ATIM;
	if (s & BCHT_MI_CMDKICK) {
		bcht_maccmd(sc, sc->sc_maccmd_defer);
		sc->sc_maccmd_defer = 0;
	}
	if ((s & (BCHT_MI_BCNTPL | BCHT_MI_TBTT)) && sc->sc_bcn_dirty)
		bcht_bcn_push(sc);
	if (s & BCHT_MI_PSM_WDOG) {
		sc->sc_stats.psm_wdog++;
		bcht_log_psm(sc, "PSM watchdog");
	}
	if (s & BCHT_MI_BTC)
		sc->sc_coex.intr++;
	if (sc->sc_up)
		W4(sc, BCHT_MACINTMASK, sc->sc_intmask);
	BCHT_UNLOCK(sc);
	bcht_bus_rx_flush(sc);
	bcht_bus_tx_flush(sc);
}
