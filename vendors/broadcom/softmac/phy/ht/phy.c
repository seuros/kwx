/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "bcht.h"

static const uint16_t bcht_radio_common[13] = {
	0x016, 0x017, 0x022, 0x025, 0x027, 0x028, 0x029, 0x02c, 0x02d, 0x037,
	0x041, 0x043, 0x047,
};

static const uint16_t bcht_radio_percore[8] = {
	0x04a, 0x058, 0x05a, 0x06a, 0x06d, 0x06e, 0x092, 0x098,
};

static const uint16_t bcht_txfilt_2ca[15] = {
	0xfe98, 0x00a4, 0xfe88, 0x00a4, 0xfa03, 0x0240, 0x0134, 0xfec6,
	0x0134, 0x0079, 0xffb7, 0x0079, 0x005b, 0x007c, 0x005b,
};

static const uint16_t bcht_txfilt_195[15] = {
	0xffb3, 0x0014, 0xff9e, 0x0031, 0xffa3, 0x003c, 0x0038, 0x006f,
	0x0038, 0x001a, 0xfffb, 0x001a, 0x0022, 0xffe0, 0x0022,
};

static const uint16_t bcht_txfilt_186[15] = {
	0xfed9, 0x00c8, 0xfe95, 0x008e, 0xfa91, 0x033a, 0x0097, 0x012d,
	0x0097, 0x0097, 0x012d, 0x0097, 0x025a, 0xfd10, 0x025a,
};

static const uint16_t bcht_spur2g[4] = { 2420, 2440, 2460, 2480 };
static const uint16_t bcht_spur5g[1] = { 5800 };

static const u_int bcht_gain_db[BCHT_NCORES] = {
	BCHT_TBL_GAIN_DB0, BCHT_TBL_GAIN_DB1, BCHT_TBL_GAIN_DB2,
};

static const u_int bcht_gain_bits[BCHT_NCORES] = {
	BCHT_TBL_GAIN_BITS0, BCHT_TBL_GAIN_BITS1, BCHT_TBL_GAIN_BITS2,
};

const uint16_t bcht_bbslot[BCHT_NCORES][2] = {
	{ 0x63, 0x73 }, { 0x67, 0x77 }, { 0x6b, 0x7b },
};

uint16_t
bcht_phy_read(struct bcht_softc *sc, uint16_t reg)
{
	W2(sc, BCHT_PHY_ADDR, reg);
	return (R2(sc, BCHT_PHY_DATA));
}

void
bcht_phy_write(struct bcht_softc *sc, uint16_t reg, uint16_t val)
{
	W4(sc, BCHT_PHY_ADDR, (uint32_t)val << 16 | reg);
}

void
bcht_phy_mod(struct bcht_softc *sc, uint16_t reg, uint16_t mask, uint16_t val)
{
	uint16_t v;

	W2(sc, BCHT_PHY_ADDR, reg);
	v = R2(sc, BCHT_PHY_DATA);
	W2(sc, BCHT_PHY_DATA, (v & ~mask) | (val & mask));
}

uint16_t
bcht_radio_read(struct bcht_softc *sc, uint16_t reg)
{
	W2(sc, BCHT_RADIO_ADDR, reg | BCHT_RADIO_READ);
	return (R2(sc, BCHT_RADIO_DATA));
}

void
bcht_radio_write(struct bcht_softc *sc, uint16_t reg, uint16_t val)
{
	W2(sc, BCHT_RADIO_ADDR, reg);
	W2(sc, BCHT_RADIO_DATA, val);
}

void
bcht_radio_mod(struct bcht_softc *sc, uint16_t reg, uint16_t mask,
    uint16_t val)
{
	uint16_t v;

	v = bcht_radio_read(sc, reg);
	bcht_radio_write(sc, reg, (v & ~mask) | (val & mask));
}

static inline void
bcht_tbl_write_word(struct bcht_softc *sc, u_int width, uint32_t v)
{
	if (width == 32)
		bcht_phy_write(sc, BCHT_PHY_TBL_HI, v >> 16);
	bcht_phy_write(sc, BCHT_PHY_TBL_LO, v & 0xffff);
}

static void
bcht_tbl_write_le(struct bcht_softc *sc, u_int id, u_int off, u_int width,
    u_int n, const uint8_t *p)
{
	bcht_phy_write(sc, BCHT_PHY_TBL_ADDR, id << 10 | off);
	for (u_int i = 0; i < n; i++, p += width / 8)
		bcht_tbl_write_word(sc, width, bcht_phytbl_word(p, width));
}

void
bcht_tbl_write(struct bcht_softc *sc, u_int id, u_int off, u_int width,
    u_int n, const void *data)
{
	bcht_phy_write(sc, BCHT_PHY_TBL_ADDR, id << 10 | off);
	for (u_int i = 0; i < n; i++) {
		uint32_t v;

		switch (width) {
		case 32:
			v = ((const uint32_t *)data)[i];
			break;
		case 16:
			v = ((const uint16_t *)data)[i];
			break;
		default:
			v = ((const uint8_t *)data)[i];
			break;
		}
		bcht_tbl_write_word(sc, width, v);
	}
}

void
bcht_tbl_read(struct bcht_softc *sc, u_int id, u_int off, u_int width,
    u_int n, void *data)
{
	bcht_phy_write(sc, BCHT_PHY_TBL_ADDR, id << 10 | off);
	for (u_int i = 0; i < n; i++) {
		switch (width) {
		case 32: {
			uint32_t lo = bcht_phy_read(sc, BCHT_PHY_TBL_LO);
			uint32_t hi = bcht_phy_read(sc, BCHT_PHY_TBL_HI);

			((uint32_t *)data)[i] = hi << 16 | lo;
			break;
		}
		case 16:
			((uint16_t *)data)[i] = bcht_phy_read(sc,
			    BCHT_PHY_TBL_LO);
			break;
		default:
			((uint8_t *)data)[i] = bcht_phy_read(sc,
			    BCHT_PHY_TBL_LO) & 0xff;
			break;
		}
	}
}

void
bcht_tbl_w16(struct bcht_softc *sc, u_int id, u_int off, uint16_t v)
{
	bcht_tbl_write(sc, id, off, 16, 1, &v);
}

uint16_t
bcht_tbl_r16(struct bcht_softc *sc, u_int id, u_int off)
{
	uint16_t v;

	bcht_tbl_read(sc, id, off, 16, 1, &v);
	return (v);
}

static void
bcht_tbl_w16x3(struct bcht_softc *sc, u_int id, u_int off, uint16_t a,
    uint16_t b, uint16_t c)
{
	const uint16_t v[3] = { a, b, c };

	bcht_tbl_write(sc, id, off, 16, 3, v);
}

void
bcht_phy_anacore(struct bcht_softc *sc, bool on)
{
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		if (on) {
			bcht_phy_write(sc, BCHT_PHY_AFE_CTL(c), 0x00cd);
			bcht_phy_write(sc, BCHT_PHY_AFE_OVR(c), 0x0000);
		} else {
			bcht_phy_write(sc, BCHT_PHY_AFE_OVR(c), 0x07ff);
			bcht_phy_write(sc, BCHT_PHY_AFE_CTL(c), 0x00fd);
		}
	}
}

void
bcht_phy_reset(struct bcht_softc *sc)
{
	bcht_bus_ioctl(sc, BCHT_IOCTL_BW_20 | BCHT_IOCTL_PCLKE |
	    BCHT_IOCTL_PRST, BCHT_IOCTL_BW_MASK | BCHT_IOCTL_PCLKE |
	    BCHT_IOCTL_PRST);
	DELAY(2);
	bcht_bus_ioctl(sc, BCHT_IOCTL_FGC, BCHT_IOCTL_FGC | BCHT_IOCTL_PRST);
	DELAY(1);
	bcht_bus_ioctl(sc, 0, BCHT_IOCTL_FGC);
	DELAY(1);
	bcht_phy_anacore(sc, true);
}

void
bcht_radio_off(struct bcht_softc *sc)
{
	bcht_phy_mod(sc, BCHT_PHY_RADIOCTL, BCHT_PHY_RADIO_EN, 0);
	sc->sc_radio_on = false;
}

int
bcht_phy_identify(struct bcht_softc *sc)
{
	uint16_t ver, r[3];
	u_int type, id;

	ver = R2(sc, BCHT_PHY_VER);
	type = (ver >> 8) & 0xf;
	sc->sc_phyrev = ver & 0xf;
	if (type != BCHT_PHYTYPE_HT) {
		device_printf(sc->sc_dev, "PHY type %u, not HT (version %#x)\n",
		    type, ver);
		return (ENXIO);
	}
	if (sc->sc_phyrev == 0) {
		device_printf(sc->sc_dev, "HT-PHY rev 0 tables not included\n");
		return (ENXIO);
	}

	bcht_phy_anacore(sc, true);
	for (u_int i = 0; i < 3; i++) {
		W2(sc, BCHT_RADIO_ADDR, i);
		r[i] = R2(sc, BCHT_RADIO_DATA) & 0xff;
	}
	id = r[2] << 8 | r[1];
	sc->sc_radiorev = (r[0] >> 4) & 0xf;
	if (id != BCHT_RADIO_ID) {
		device_printf(sc->sc_dev, "radio id %#x, expected %#x\n", id,
		    BCHT_RADIO_ID);
		return (ENXIO);
	}
	device_printf(sc->sc_dev,
	    "HT-PHY rev %u analog rev %u, radio %#x rev %u version %u\n",
	    sc->sc_phyrev, ver >> 12, id, sc->sc_radiorev, r[0] & 0xf);
	bcht_radio_off(sc);
	return (0);
}

static int
bcht_radio_rcal(struct bcht_softc *sc)
{
	u_int i;

	bcht_radio_mod(sc, 0x804, 0x1, 0x1);
	DELAY(10);
	bcht_radio_mod(sc, 0x8bf, 0x1, 0x1);
	bcht_radio_mod(sc, 0x99b, 0x3, 0x2);
	bcht_radio_mod(sc, 0x804, 0x2, 0x2);
	DELAY(100);
	bcht_radio_mod(sc, 0x804, 0x2, 0x0);
	for (i = 0; i < 10000; i++) {
		if (bcht_radio_read(sc, 0x945) & 0x1)
			break;
		DELAY(100);
	}
	if (i == 10000) {
		device_printf(sc->sc_dev, "RCAL timeout\n");
		return (ETIMEDOUT);
	}
	sc->sc_rcal = (bcht_radio_read(sc, 0x945) >> 1) & 0x1f;
	bcht_radio_mod(sc, 0x804, 0x1, 0x0);
	bcht_radio_mod(sc, 0x00a, 0xf0, sc->sc_rcal << 3);
	return (0);
}

static int
bcht_radio_rccal(struct bcht_softc *sc)
{
	static const uint8_t pass[3][3] = {
		{ 0x61, 0x6e, 0xe9 },
		{ 0x69, 0x6e, 0xd5 },
		{ 0x73, 0x6e, 0x99 },
	};
	u_int i;

	for (u_int p = 0; p < 3; p++) {
		bcht_radio_write(sc, 0x17f, pass[p][0]);
		bcht_radio_write(sc, 0x13d, pass[p][1]);
		bcht_radio_write(sc, 0x13e, pass[p][2]);
		DELAY(35);
		bcht_radio_write(sc, 0x13c, 0x55);
		DELAY(70);
		for (i = 0; i < 10000; i++) {
			if (bcht_radio_read(sc, 0x140) & 0x2)
				break;
			DELAY(25);
		}
		bcht_radio_write(sc, 0x13c, 0x15);
		if (i == 10000) {
			device_printf(sc->sc_dev, "RC-cal pass %u timeout\n",
			    p);
			return (ETIMEDOUT);
		}
	}
	bcht_radio_mod(sc, 0x17f, 0x1, 0x0);
	sc->sc_rccal[0] = bcht_radio_read(sc, 0x14c);
	sc->sc_rccal[1] = bcht_radio_read(sc, 0x14d);
	sc->sc_rccal[2] = bcht_radio_read(sc, 0x14e);
	return (0);
}

static void
bcht_radio_pulse(struct bcht_softc *sc)
{
	bcht_phy_mod(sc, BCHT_PHY_RADIOCTL, BCHT_PHY_RADIO_EN, 0);
	bcht_phy_mod(sc, BCHT_PHY_RADIOCTL, BCHT_PHY_RADIO_RST,
	    BCHT_PHY_RADIO_RST);
	bcht_phy_mod(sc, BCHT_PHY_RADIOCTL, BCHT_PHY_RADIO_RST, 0);
	bcht_phy_mod(sc, BCHT_PHY_RADIOCTL, BCHT_PHY_RADIO_EN,
	    BCHT_PHY_RADIO_EN);
}

static int
bcht_radio_on(struct bcht_softc *sc)
{
	int error;

	if (sc->sc_radio_on)
		return (0);

	bcht_radio_pulse(sc);
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		W2(sc, BCHT_RADIO_LADDR, 0x0039 | c << 12);
		W2(sc, BCHT_RADIO_LDATA, 0x0008);
	}
	bcht_radio_pulse(sc);

	for (size_t i = 0; i < sc->sc_tbl.nradio; i++)
		bcht_radio_write(sc, sc->sc_tbl.radio[i].addr,
		    sc->sc_tbl.radio[i].val);

	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_radio_mod(sc, 0x146 + BCHT_RADIO_CORE(c), 0x3, 0x3);

	bcht_radio_mod(sc, 0x02e, 0x78, 0x78);
	bcht_radio_mod(sc, 0x0c0, 0x80, 0x80);
	DELAY(20);
	bcht_radio_mod(sc, 0x02e, 0x78, 0x00);
	bcht_radio_mod(sc, 0x0c0, 0x80, 0x00);

	if (!sc->sc_rcal_valid) {
		if ((error = bcht_radio_rcal(sc)) != 0)
			return (error);
		if ((error = bcht_radio_rccal(sc)) != 0)
			return (error);
		sc->sc_rcal_valid = true;
		device_printf(sc->sc_dev, "RCAL %#x, RC-cal %#x %#x %#x\n",
		    sc->sc_rcal, sc->sc_rccal[0], sc->sc_rccal[1],
		    sc->sc_rccal[2]);
	}

	bcht_radio_write(sc, 0x00a, ((sc->sc_rcal << 3) | 0x6) & 0xfffe);
	bcht_radio_write(sc, 0x183, 0x40);
	bcht_radio_write(sc, 0xca1, sc->sc_rccal[2]);
	bcht_radio_write(sc, 0xd8d, 0x40);
	bcht_radio_write(sc, 0xd4f, 0x03);
	bcht_radio_write(sc, 0xcc2, sc->sc_rccal[0]);
	bcht_radio_write(sc, 0xcc3, sc->sc_rccal[1]);
	bcht_radio_mod(sc, 0x011, 0x8, 0x0);
	return (0);
}

static void
bcht_radio_vcocal(struct bcht_softc *sc, const struct bcht_chaninfo *ci)
{
	static const u_int wait[4] = { 272, 142, 177, 272 };

	bcht_radio_mod(sc, 0x02b, 0x1, 0x0);
	bcht_radio_mod(sc, 0x02e, 0x4, 0x0);
	bcht_radio_mod(sc, 0x02e, 0x4, 0x4);
	bcht_radio_mod(sc, 0x02b, 0x1, 0x1);
	DELAY(wait[(ci->common[2] >> 4) & 0x3]);
}

bool
bcht_phy_rfseq_wait(struct bcht_softc *sc, uint16_t bits, u_int n)
{
	for (u_int i = 0; i < n; i++) {
		if ((bcht_phy_read(sc, BCHT_PHY_RFSEQST) & bits) == 0)
			return (true);
		DELAY(10);
	}
	return (false);
}

void
bcht_phy_force_rfseq(struct bcht_softc *sc, u_int cmd)
{
	static const uint16_t bit[6] = { 0x01, 0x02, 0x20, 0x04, 0x08, 0x10 };
	uint16_t mode;
	bool idle;

	mode = bcht_phy_read(sc, BCHT_PHY_RFSEQMODE);
	bcht_phy_mod(sc, BCHT_PHY_RFSEQMODE, 0x3, 0x3);
	bcht_phy_mod(sc, BCHT_PHY_RFSEQTRIG, bit[cmd], bit[cmd]);
	idle = bcht_phy_rfseq_wait(sc, bit[cmd], 20000);
	bcht_phy_write(sc, BCHT_PHY_RFSEQMODE, mode);
	if (!idle)
		device_printf(sc->sc_dev, "RF sequence %u stuck\n", cmd);
}

static void
bcht_phy_cca_pulse(struct bcht_softc *sc)
{
	bcht_bus_ioctl(sc, BCHT_IOCTL_FGC, BCHT_IOCTL_FGC);
	bcht_phy_mod(sc, BCHT_PHY_BBCFG, BCHT_PHY_BBCFG_RSTCCA,
	    BCHT_PHY_BBCFG_RSTCCA);
	DELAY(1);
	bcht_phy_mod(sc, BCHT_PHY_BBCFG, BCHT_PHY_BBCFG_RSTCCA, 0);
	bcht_bus_ioctl(sc, 0, BCHT_IOCTL_FGC);
}

void
bcht_phy_resetcca(struct bcht_softc *sc)
{
	bcht_phy_cca_pulse(sc);
	bcht_phy_force_rfseq(sc, 2);
}

static void
bcht_phy_rxcore_set(struct bcht_softc *sc, u_int mask)
{
	uint16_t s801, s800, sc6, sc4, sc5, sc3;

	s801 = bcht_phy_read(sc, BCHT_PHY_RFSEQCORE);
	s800 = bcht_phy_read(sc, BCHT_PHY_RFSEQMODE);
	sc6 = bcht_phy_read(sc, 0x0c6);
	sc4 = bcht_phy_read(sc, 0x0c4);
	sc5 = bcht_phy_read(sc, 0x0c5);
	sc3 = bcht_phy_read(sc, 0x0c3);

	bcht_phy_mod(sc, 0x245, 0x7, mask);
	bcht_phy_mod(sc, BCHT_PHY_RFSEQCORE, 0x70, mask << 4);
	bcht_phy_mod(sc, BCHT_PHY_RFSEQCORE, 0x7007, 0x7000);
	bcht_phy_mod(sc, BCHT_PHY_RFSEQMODE, 0x1, 0x1);
	bcht_phy_write(sc, 0x0c6, 0);
	bcht_phy_write(sc, 0x0c4, 0xffff);
	bcht_phy_write(sc, 0x0c5, 0);
	bcht_phy_mod(sc, 0x0c3, 0x8, 0x0);
	bcht_phy_mod(sc, 0x0c3, 0x1, 0x1);
	DELAY(1);
	(void)bcht_phy_rfseq_wait(sc, 0x1, 100);
	bcht_phy_mod(sc, 0x0c3, 0x2, 0x2);
	bcht_phy_mod(sc, BCHT_PHY_RFSEQCORE, 0x7007, s801);
	bcht_phy_write(sc, BCHT_PHY_RFSEQMODE, s800);
	bcht_phy_write(sc, 0x0c6, sc6);
	bcht_phy_write(sc, 0x0c4, sc4);
	bcht_phy_write(sc, 0x0c5, sc5);
	bcht_phy_write(sc, 0x0c3, sc3);
}

static void
bcht_phy_pdetrange_2g(struct bcht_softc *sc)
{
	uint16_t a[3] = { 0x96, 0x96, 0x96 }, b[3] = { 0, 0, 0 };

	switch (sc->sc_pdetrange2g) {
	case 5:
		a[1] = 0x5a;
		b[1] = 2;
		break;
	case 6:
	case 7:
	case 8:
		return;
	case 9:
		a[0] = a[2] = 0x68;
		a[1] = 0x70;
		b[0] = b[2] = 3;
		b[1] = 2;
		break;
	case 10:
		a[0] = a[1] = a[2] = 0x68;
		b[0] = b[1] = b[2] = 3;
		break;
	}
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		bcht_tbl_w16(sc, BCHT_TBL_AFECTL, 16 * c + 0xb, a[c]);
		bcht_tbl_w16(sc, BCHT_TBL_AFECTL, 16 * c + 0xf, b[c]);
	}
}

static void
bcht_phy_pdetrange_5g(struct bcht_softc *sc)
{
	uint16_t a[3] = { 0x91, 0x91, 0x91 }, b[3] = { 0, 0, 0 };
	u_int f = 5000 + 5 * sc->sc_chan;
	bool lo = f >= 5180 && f <= 5240;

	switch (sc->sc_pdetrange5g) {
	case 5:
		a[1] = 0x15c;
		b[1] = 5;
		break;
	case 6:
		for (u_int c = 0; c < BCHT_NCORES; c++) {
			a[c] = lo && sc->sc_subband5gver == 2 ? 0x15 : 0x72;
			b[c] = lo && sc->sc_subband5gver == 2 ? 6 : 0;
		}
		break;
	case 7:
	case 8:
		for (u_int c = 0; c < BCHT_NCORES; c++)
			a[c] = sc->sc_pdetrange5g == 7 ? 0x80 : 0x72;
		break;
	case 9:
	case 10:
		if (!lo && f < 5260)
			break;
		for (u_int c = 0; c < BCHT_NCORES; c++) {
			a[c] = lo ? 0x60 : 0x84;
			b[c] = lo ? 4 : 1;
		}
		if (sc->sc_pdetrange5g == 9) {
			a[1] = lo ? 0x68 : 0x80;
			b[1] = lo ? 5 : 2;
		}
		break;
	}
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		bcht_tbl_w16(sc, BCHT_TBL_AFECTL, 16 * c + 0xb, a[c]);
		bcht_tbl_w16(sc, BCHT_TBL_AFECTL, 16 * c + 0xf, b[c]);
	}
}

static void
bcht_phy_pdetrange(struct bcht_softc *sc)
{
	if (BCHT_IS5G(sc))
		bcht_phy_pdetrange_5g(sc);
	else
		bcht_phy_pdetrange_2g(sc);
}

static void
bcht_phy_subband_tbl8(struct bcht_softc *sc)
{
	bcht_tbl_w16x3(sc, BCHT_TBL_AFECTL, 0x08, 0x8e, 0x96, 0x96);
	bcht_tbl_w16x3(sc, BCHT_TBL_AFECTL, 0x18, 0x8f, 0x9f, 0x9f);
	bcht_tbl_w16x3(sc, BCHT_TBL_AFECTL, 0x28, 0x8f, 0x9f, 0x9f);
	bcht_tbl_w16x3(sc, BCHT_TBL_AFECTL, 0x0c, 2, 2, 2);
	bcht_tbl_w16x3(sc, BCHT_TBL_AFECTL, 0x1c, 2, 2, 2);
	bcht_tbl_w16x3(sc, BCHT_TBL_AFECTL, 0x2c, 2, 2, 2);
}

static void
bcht_phy_subband_rev1_2g(struct bcht_softc *sc)
{
	static const uint8_t lna1[4] = { 0x09, 0x0f, 0x13, 0x18 };
	static const uint8_t lna2[4] = { 0xfd, 0x07, 0x0b, 0x0f };

	bcht_phy_mod(sc, 0x541, 0xff, 0x46);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_phy_write(sc, 0x410 + 0x40 * c, 0x7e);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_phy_write(sc, 0x411 + 0x40 * c, 0x614);
	bcht_tbl_w16x3(sc, BCHT_TBL_RFSEQ, 0x106, 0x613f, 0x613f, 0x613f);
	bcht_phy_subband_tbl8(sc);

	bcht_phy_mod(sc, 0x283, 0xff, 0x3f);
	bcht_phy_mod(sc, 0x280, 0xff, 0x3f);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_phy_mod(sc, 0x424 + 0x40 * c, 0x3f, 0x0d);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_phy_write(sc, 0x417 + 0x40 * c, 0x28);
	for (u_int t = 0; t < 3; t++)
		bcht_tbl_write(sc, bcht_gain_db[t], 0x08, 8, 4, lna1);
	for (u_int t = 0; t < 3; t++)
		bcht_tbl_write(sc, bcht_gain_db[t], 0x10, 8, 4, lna2);
}

static void
bcht_phy_subband_rev1_5g(struct bcht_softc *sc)
{
	static const uint16_t reg[8][2] = {
		{ 0x40d, 0xb4 }, { 0x412, 0x9e }, { 0x414, 0x82 },
		{ 0x415, 0x24 }, { 0x416, 0x8a }, { 0x417, 0x18 },
		{ 0x410, 0x9e }, { 0x411, 0x624 },
	};
	static const uint8_t gdb[10] = { 0, 0, 0, 0, 3, 3, 3, 3, 3, 3 };
	static const uint8_t gbits[10] = { 3, 3, 3, 3, 4, 4, 4, 4, 4, 4 };
	static const uint8_t crs[3] = { 0x3f, 0x3f, 0x41 };
	static const uint8_t lna1[3][4] = {
		{ 0x0b, 0x11, 0x15, 0x19 }, { 0x0a, 0x10, 0x14, 0x18 },
		{ 0x0a, 0x0f, 0x13, 0x17 },
	};
	static const uint8_t lna2[3][4] = {
		{ 0x00, 0x07, 0x0b, 0x0e }, { 0x00, 0x07, 0x0b, 0x0e },
		{ 0x02, 0x09, 0x0d, 0x10 },
	};
	u_int f = 5000 + 5 * sc->sc_chan, sb;

	for (u_int i = 0; i < nitems(reg); i++)
		for (u_int c = 0; c < BCHT_NCORES; c++)
			bcht_phy_write(sc, reg[i][0] + 0x40 * c, reg[i][1]);
	bcht_tbl_w16x3(sc, BCHT_TBL_RFSEQ, 0x106, 0x624f, 0x624f, 0x624f);
	for (u_int t = 0; t < 3; t++)
		bcht_tbl_write(sc, bcht_gain_db[t], 0x20, 8, nitems(gdb), gdb);
	for (u_int t = 0; t < 3; t++)
		bcht_tbl_write(sc, bcht_gain_bits[t], 0x20, 8, nitems(gbits),
		    gbits);
	bcht_phy_subband_tbl8(sc);

	if (f >= 4920 && f <= 5230)
		sb = 0;
	else if (f >= 5240 && f <= 5550)
		sb = 1;
	else if (f >= 5560 && f <= 5825)
		sb = 2;
	else
		return;
	bcht_phy_mod(sc, 0x283, 0xff, crs[sb]);
	bcht_phy_mod(sc, 0x280, 0xff, crs[sb]);
	bcht_phy_mod(sc, 0x2f2, 0xff, 0x1c);
	bcht_phy_mod(sc, 0x2f2, 0xff00, 0x1c00);
	bcht_phy_mod(sc, 0x2f3, 0xff, 0x1c);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_phy_mod(sc, 0x424 + 0x40 * c, 0x3f, 0x19);
	for (u_int t = 0; t < 3; t++)
		bcht_tbl_write(sc, bcht_gain_db[t], 0x08, 8, 4, lna1[sb]);
	for (u_int t = 0; t < 3; t++)
		bcht_tbl_write(sc, bcht_gain_db[t], 0x10, 8, 4, lna2[sb]);
}

static void
bcht_phy_subband_10f(struct bcht_softc *sc)
{
	u_int f = 5000 + 5 * sc->sc_chan;

	bcht_phy_mod(sc, 0x464, 0x3f, 0x12);
	if (f >= 5240 && f <= 5550) {
		bcht_phy_write(sc, 0x456, 0x8c);
		bcht_phy_mod(sc, 0x283, 0xff, 0x40);
		bcht_phy_mod(sc, 0x280, 0xff, 0x40);
	} else if (f >= 5560 && f <= 5825)
		bcht_phy_write(sc, 0x456, 0x8e);
}

static void
bcht_phy_subband(struct bcht_softc *sc)
{
	if (!BCHT_IS5G(sc)) {
		bcht_phy_subband_rev1_2g(sc);
		return;
	}
	bcht_phy_subband_rev1_5g(sc);
	if (sc->sc_boardtype == 0x10f)
		bcht_phy_subband_10f(sc);
}

static int
bcht_phy_gaincode_db(struct bcht_softc *sc, uint16_t code)
{
	uint8_t g1, g2, g3;
	int off;

	bcht_tbl_read(sc, BCHT_TBL_GAIN_DB0, 0x08 + (code & 0x3), 8, 1, &g1);
	bcht_tbl_read(sc, BCHT_TBL_GAIN_DB0, 0x10 + ((code >> 2) & 0x3), 8, 1,
	    &g2);
	bcht_tbl_read(sc, BCHT_TBL_GAIN_DB0, 0x20 + ((code >> 4) & 0xf), 8, 1,
	    &g3);
	off = bcht_phy_read(sc, BCHT_PHY_GAINOFF) & 0x7f;
	return ((int8_t)g1 + (int8_t)g2 + (int8_t)g3 - off +
	    3 * (((code >> 8) & 0xf) + ((code >> 12) & 0xf)));
}

static int
bcht_phy_ref_gain(struct bcht_softc *sc)
{
	switch (sc->sc_boardtype) {
	case 0xec:
	case 0xed:
	case 0x5b7:
	case 0x59b:
		return (BCHT_IS5G(sc) ? 65 : 66);
	case 0xef:
	case 0x5c6:
		return (BCHT_IS5G(sc) ? 65 : 68);
	}
	return (62);
}

u_int
bcht_txpwr_sb(struct bcht_softc *sc, u_int chan)
{
	u_int f = 5000 + 5 * chan;

	if (chan <= 14)
		return (0);
	switch (sc->sc_subband5gver) {
	case 0:
		return (f < 5500 ? 1 : f < 5745 ? 2 : 3);
	case 1:
		return (f < 5250 ? 1 : f < 5745 ? 2 : 3);
	case 4:
		return (f < 5250 ? 1 : f < 5500 ? 2 : 3);
	default:
		return (f < 5100 ? 1 : f < 5500 ? 2 : 3);
	}
}

u_int
bcht_rxgrp(u_int chan)
{
	if (chan <= 14)
		return (0);
	if (chan <= 48)
		return (1);
	if (chan <= 64)
		return (2);
	return (chan <= 128 ? 3 : 4);
}

static void
bcht_phy_rxgainerr(struct bcht_softc *sc)
{
	u_int grp = bcht_rxgrp(sc->sc_chan);
	uint32_t elna = BCHT_IS5G(sc) ? 1u << 28 : 1u << 12;
	uint16_t code[3];
	int g, t;

	if ((sc->sc_rxgainerr_valid & (1u << grp)) == 0) {
		memset(sc->sc_rssi_off, 0, sizeof(sc->sc_rssi_off));
		return;
	}
	bcht_tbl_read(sc, BCHT_TBL_RFSEQ, 0x106, 16, 3, code);
	t = bcht_phy_ref_gain(sc);
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		g = bcht_phy_gaincode_db(sc, code[c]);
		if (sc->sc_boardflags & elna) {
			uint8_t e;

			bcht_tbl_read(sc, bcht_gain_db[c],
			    bcht_phy_read(sc, 0x410 + 0x40 * c) & 0x1, 8, 1,
			    &e);
			g += (int8_t)e;
		}
		sc->sc_rssi_off[c] = 2 * (t - g) + sc->sc_rxgainerr[grp][c];
	}
}

static void
bcht_phy_spur_notch(struct bcht_softc *sc, u_int freq)
{
	static const uint32_t zero[2] = { 0, 0 };
	const uint32_t val[2] = { 0x0a, 0x0a };
	const uint16_t *spur = bcht_spur2g;
	u_int len, n = nitems(bcht_spur2g);
	int d, tone;

	for (u_int i = 0; i < sc->sc_nspur; i++)
		bcht_tbl_write(sc, BCHT_TBL_NOISESHAPE, sc->sc_spur_off[i], 32,
		    sc->sc_spur_len[i], zero);
	sc->sc_nspur = 0;

	if (BCHT_IS5G(sc)) {
		spur = bcht_spur5g;
		n = sc->sc_phyrev >= 1 &&
		    (sc->sc_boardflags & (1u << 28)) == 0 ? 1 : 0;
	}
	for (u_int i = 0; i < n; i++) {
		d = (int)spur[i] - (int)freq;
		if (d <= -10 || d >= 10)
			continue;
		tone = d * 65536 / 20480;
		if (tone <= 0)
			tone += 64;
		len = (abs(d) == 5 || abs(d) == 10 || abs(d) == 15) ? 1 : 2;
		bcht_tbl_write(sc, BCHT_TBL_NOISESHAPE, tone, 32, len, val);
		if (sc->sc_nspur < BCHT_NSPUR) {
			sc->sc_spur_off[sc->sc_nspur] = tone;
			sc->sc_spur_len[sc->sc_nspur] = len;
			sc->sc_nspur++;
		}
	}
}

static int
bcht_phy_spurmode(struct bcht_softc *sc, int mode)
{
	static const uint16_t frac[3] = { 0x6666, 0x3e70, 0x1862 };
	int error;

	if ((error = bcht_bus_phypll(sc, false)) != 0)
		return (error);
	if ((error = bcht_bus_spuravoid(sc, mode)) != 0)
		return (error);
	if ((error = bcht_bus_phypll(sc, true)) != 0)
		return (error);
	W2(sc, BCHT_MACFREQ_FRAC, frac[mode]);
	W2(sc, BCHT_MACFREQ_INT, 6);
	bcht_bus_pmu_chipctl(sc, 0, 0x4, false);
	DELAY(1);
	bcht_bus_pmu_chipctl(sc, 0, 0x4, true);
	DELAY(1);
	bcht_bus_pmu_chipctl(sc, 0, 0x4, false);
	DELAY(1);
	bcht_phy_mod(sc, BCHT_PHY_BBCFG, BCHT_PHY_BBCFG_SPUR,
	    mode != 0 ? BCHT_PHY_BBCFG_SPUR : 0);
	if (mode != 0)
		bcht_phy_mod(sc, BCHT_PHY_BBCFG, BCHT_PHY_BBCFG_SPUR2,
		    mode == 2 ? BCHT_PHY_BBCFG_SPUR2 : 0);
	return (0);
}

static void
bcht_radio_5g(struct bcht_softc *sc)
{
	bcht_radio_write(sc, 0xc7d, 0xfe);
	bcht_radio_write(sc, 0xc7e, 0xc0);
	if ((sc->sc_boardflags2 & (1u << 26)) == 0) {
		bcht_radio_write(sc, 0xc6f, 0x09);
		bcht_radio_write(sc, 0xc75, 0x0a);
	}
	bcht_radio_write(sc, 0x448, 0x0d);
	bcht_radio_write(sc, 0x042, 0x3c);
	if (sc->sc_boardtype == 0xe4) {
		bcht_radio_write(sc, 0x46a, sc->sc_chan <= 64 ? 0x03 : 0x0f);
		bcht_radio_write(sc, 0x46e, sc->sc_chan <= 64 ? 0x13 : 0x33);
	}
}

int
bcht_phy_tune(struct bcht_softc *sc, uint16_t chanspec)
{
	const struct bcht_chaninfo *ci;
	bool a = BCHT_CHANSPEC_IS5G(chanspec);
	u_int chan;
	uint16_t v;
	int error;

	chan = BCHT_CHANSPEC_CHAN(chanspec);
	if ((ci = bcht_chan_lookup(&sc->sc_tbl, chan)) == NULL)
		return (EINVAL);

	if (!a)
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_CHAN, chan);
	sc->sc_chanspec = chanspec;
	sc->sc_chan = chan;

	for (u_int i = 0; i < nitems(bcht_radio_common); i++)
		bcht_radio_write(sc, bcht_radio_common[i], ci->common[i]);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		for (u_int i = 0; i < nitems(bcht_radio_percore); i++)
			bcht_radio_write(sc, bcht_radio_percore[i] +
			    BCHT_RADIO_CORE(c), ci->core[c][i]);
	bcht_radio_vcocal(sc, ci);

	bcht_phy_mod(sc, BCHT_PHY_BAND, 0x1, 0x0);
	v = R2(sc, BCHT_BPHY_492);
	W2(sc, BCHT_BPHY_492, v | 0x4);
	bcht_phy_mod(sc, BCHT_PHY_BPHY_C01, 0xc000, a ? 0xc000 : 0x0000);
	W2(sc, BCHT_BPHY_492, v);
	if (a)
		bcht_phy_mod(sc, BCHT_PHY_BAND, 0x1, 0x1);

	for (u_int i = 0; i < nitems(ci->phy); i++)
		bcht_phy_write(sc, 0x1ce + i, ci->phy[i]);

	if (a) {
		bcht_phy_mod(sc, BCHT_PHY_CLASSCTL, BCHT_PHY_CLASS_OFDM,
		    BCHT_PHY_CLASS_OFDM);
	} else if (chan != 14) {
		bcht_phy_mod(sc, BCHT_PHY_CLASSCTL, BCHT_PHY_CLASS_OFDM,
		    BCHT_PHY_CLASS_OFDM);
		bcht_phy_mod(sc, BCHT_PHY_BPHY_C0A, 0x0840, 0x0000);
	} else {
		bcht_phy_mod(sc, BCHT_PHY_CLASSCTL, BCHT_PHY_CLASS_OFDM, 0);
		bcht_phy_mod(sc, BCHT_PHY_BPHY_C0A, 0x0800, 0x0800);
	}

	error = bcht_phy_spurmode(sc,
	    (chan == 13 || chan == 14 || chan == 153) ? 1 : 0);
	if (error != 0)
		return (error);

	bcht_phy_resetcca(sc);
	bcht_phy_subband(sc);
	bcht_phy_rxgainerr(sc);
	for (u_int i = 0; i < nitems(bcht_txfilt_186); i++)
		bcht_phy_write(sc, 0x186 + i, bcht_txfilt_186[i]);

	bcht_phy_fixpower(sc);
	bcht_phy_spur_notch(sc, (a ? 5000 : 2407) + 5 * chan);
	bcht_phy_pdetrange(sc);
	if (a) {
		bcht_radio_5g(sc);
		bcht_shm_write(sc, BCHT_OBJ_SHM, BCHT_SHM_CHAN, chan | 0x100);
	}
	return (0);
}

void
bcht_phy_fixpower(struct bcht_softc *sc)
{
	if (sc->sc_txidx < 0)
		return;
	bcht_phy_mod(sc, 0x1e7, 0xe000, 0);
	bcht_phy_txpower_index(sc, 0x7, sc->sc_txidx);
}

static void
bcht_phy_fem(struct bcht_softc *sc)
{
	uint32_t bf = sc->sc_boardflags, bf2 = sc->sc_boardflags2;
	uint32_t set = 0, mask = 0x01000000;
	bool e2, e5, fem = false;

	e2 = (bf2 & (1u << 20)) == 0 && sc->sc_devid != 0x4333 &&
	    sc->sc_extpagain2g != 2;
	e5 = (bf2 & (1u << 21)) == 0 && sc->sc_devid != 0x4332 &&
	    sc->sc_extpagain5g != 2;
	if (bf2 & 0x00300000)
		set |= 0x01000000;

	if ((sc->sc_chippkg | 2) == 0xb) {
		mask |= 0x10 | 0x04 | 0x80;
		if (e2)
			set |= 0x10;
		else if ((bf & (1u << 12)) || (bf2 & (1u << 28)))
			set |= 0x04;
		if (e5)
			set |= 0x80;
		fem = (bf2 & (1u << 28)) != 0;
	} else {
		mask |= 0x10 | 0x1000;
		if (e2)
			set |= 0x10;
		if (e5)
			set |= 0x1000;
		if ((bf & (1u << 12)) && !e2) {
			set |= 0x04;
			mask |= 0x04;
		}
		if ((bf & (1u << 12)) && e2 && !e5) {
			set |= 0x2000;
			mask |= 0x2000 | 0x04;
			fem = true;
		}
		if ((bf2 & (1u << 28)) && !e5) {
			set |= 0x2000;
			mask |= 0x2000;
		}
		if ((bf2 & (1u << 28)) && e5 && !e2) {
			set |= 0x04;
			mask |= 0x2000 | 0x04;
			fem = true;
		}
	}
	bcht_bus_chipctl(sc, set, mask);
	if (fem)
		bcht_phy_mod(sc, 0x828, 0x7, 0x7);
	if (sc->sc_boardtype == 0x10e || sc->sc_boardtype == 0xe4) {
		bcht_phy_mod(sc, 0x812, 0x30, 0x10);
		bcht_phy_mod(sc, 0x812, 0xc0, 0x80);
	}
}

static void
bcht_phy_init_body(struct bcht_softc *sc)
{
	static const uint16_t seq130[9] = {
		0x0777, 0x0111, 0x0111, 0x0777, 0x0111, 0x0111, 0x0777, 0x0111,
		0x0111,
	};
	uint16_t base, v;

	if (!sc->sc_tables_loaded) {
		for (size_t i = 0; i < sc->sc_tbl.nphytbl; i++) {
			const struct bcht_phytbl *t = &sc->sc_tbl.phytbl[i];

			bcht_tbl_write_le(sc, t->id, t->offset, t->width, t->len,
			    t->data);
		}
		sc->sc_tables_loaded = true;
	}

	bcht_phy_mod(sc, 0x0be, 0x2, 0x0);
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		for (u_int r = 0; r < 4; r++)
			bcht_phy_write(sc, 0x840 + 0x20 * c + r, 0);
		bcht_phy_write(sc, 0x84c + 0x20 * c, 0);
	}
	bcht_phy_mod(sc, BCHT_PHY_RFSEQMODE, 0x3, 0x0);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_phy_write(sc, BCHT_PHY_AFE_OVR(c), 0);

	bcht_phy_write(sc, 0x903, 0x20);
	bcht_phy_write(sc, 0x901, 0x20);
	bcht_phy_write(sc, 0x20d, 0xb8);
	bcht_phy_write(sc, 0x94f, 0xc8);
	bcht_phy_write(sc, 0x070, 0x50);
	bcht_phy_write(sc, 0x1ff, 0x30);
	bcht_phy_mod(sc, 0x217, 0x40, 0x40);

	for (u_int i = 0; i < 15; i++) {
		bcht_phy_write(sc, 0x2ca + i, bcht_txfilt_2ca[i]);
		bcht_phy_write(sc, 0x195 + i, bcht_txfilt_195[i]);
		bcht_phy_write(sc, 0x186 + i, bcht_txfilt_186[i]);
	}
	bcht_phy_write(sc, 0x98f, 0);

	bcht_phy_mod(sc, BCHT_PHY_CLASSCTL, BCHT_PHY_CLASS_CCK,
	    BCHT_IS5G(sc) ? 0 : BCHT_PHY_CLASS_CCK);
	bcht_phy_mod(sc, 0x0b1, 0x91, 0x91);
	bcht_phy_write(sc, 0x32f, 0x3);
	bcht_phy_write(sc, 0x077, 0x10);
	bcht_phy_write(sc, 0x0b4, 0x258);
	bcht_phy_write(sc, 0x0b9, 0x72);

	for (u_int c = 0; c < BCHT_NCORES; c++) {
		const uint16_t v2[2] = { 0x010f, 0x010f };

		bcht_tbl_write(sc, BCHT_TBL_RFSEQ, 0x14e + 16 * c, 16, 2, v2);
	}

	for (u_int c = 0; c < BCHT_NCORES; c++) {
		bcht_phy_mod(sc, BCHT_PHY_AFE_CTL(c), 0x4, 0x4);
		bcht_phy_mod(sc, BCHT_PHY_AFE_OVR(c), 0x4, 0x4);
		bcht_phy_mod(sc, BCHT_PHY_AFE_CTL(c), 0x1, 0x1);
		bcht_phy_mod(sc, BCHT_PHY_AFE_OVR(c), 0x1, 0x1);
		bcht_tbl_w16(sc, BCHT_TBL_AFECTL, 16 * c + 4, 0xa840);
		bcht_tbl_w16(sc, BCHT_TBL_AFECTL, 16 * c + 5, 0x0008);
		bcht_phy_mod(sc, BCHT_PHY_AFE_OVR(c), 0x4, 0x0);
	}

	bcht_tbl_write(sc, BCHT_TBL_RFSEQ, 0x130, 16, nitems(seq130), seq130);
	bcht_tbl_w16(sc, BCHT_TBL_RFSEQ, 0x120, 0x0777);
	bcht_tbl_w16(sc, BCHT_TBL_RFSEQ, 0x124, 0x0777);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_tbl_w16(sc, BCHT_TBL_AFECTL, 16 * c, 0x0002);

	bcht_phy_pdetrange(sc);

	bcht_phy_mod(sc, 0x1dd, 0x20, 0x00);
	bcht_phy_mod(sc, 0x1db, 0xff, 0x55);
	bcht_phy_mod(sc, 0x1d9, 0x20, 0x00);
	bcht_phy_mod(sc, 0x1d7, 0xff, 0x55);
	bcht_phy_write(sc, 0x06a, 0x2);
	bcht_phy_mod(sc, 0x324, 0x3f00, 0x0f00);
	for (u_int c = 0; c < BCHT_NCORES; c++)
		bcht_phy_mod(sc, 0x404 + 0x40 * c, 0x2000, 0x2000);

	base = bcht_shm_read(sc, BCHT_OBJ_SHM, BCHT_SHM_AFETBL);
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		bcht_shm_write(sc, BCHT_OBJ_SHM, (base + 2 * c) * 2,
		    BCHT_PHY_AFE_OVR(c));
		bcht_shm_write(sc, BCHT_OBJ_SHM, (base + 2 * c) * 2 + 2,
		    BCHT_PHY_AFE_CTL(c));
	}
	bcht_mhf(sc, BCHT_MHF5, BCHT_MHF5_HTPHY, BCHT_MHF5_HTPHY);
	if (BCHT_IS5G(sc)) {
		bcht_radio_write(sc, 0xd82, 2);
		bcht_mhf_band(sc, BCHT_BAND_5G, BCHT_MHF5, 0x1000, 0x1000);
	}

	for (u_int c = 0; c < BCHT_NCORES; c++) {
		v = bcht_tbl_r16(sc, BCHT_TBL_RFSEQ, 0x144 + 16 * c);
		bcht_tbl_w16(sc, BCHT_TBL_RFSEQ, 0x14a + 16 * c, v);
	}

	bcht_phy_cca_pulse(sc);
	bcht_bus_ioctl(sc, BCHT_IOCTL_MPCLKE, BCHT_IOCTL_MPCLKE);

	if (!BCHT_IS5G(sc)) {
		for (u_int i = 0; i < 16; i++) {
			bcht_phy_write(sc, 0xc88 + i, 0x1e1f - i * 0x0202);
			bcht_phy_write(sc, 0xc98 + i, 0x3e3f - i * 0x0202);
		}
		bcht_phy_write(sc, 0xc38, 0x0668);
	}

	bcht_tbl_write_le(sc, BCHT_TBL_TXPWR0, 0xc0, 32, BCHT_TXGAIN_LEN,
	    BCHT_IS5G(sc) ? sc->sc_tbl.txgain_5g : sc->sc_tbl.txgain_2g);
	bcht_phy_fixpower(sc);

	v = (bcht_phy_read(sc, BCHT_PHY_RFSEQCORE) >> 4) & 0x7;
	if (v != sc->sc_rxchain) {
		device_printf(sc->sc_dev, "RX core mask %#x, setting %#x\n", v,
		    sc->sc_rxchain);
		bcht_phy_rxcore_set(sc, sc->sc_rxchain);
	}

	bcht_phy_fem(sc);
}

int
bcht_phy_init(struct bcht_softc *sc)
{
	int error;

	if ((bcht_bus_iost(sc) & BCHT_IOST_FCLKA) == 0)
		device_printf(sc->sc_dev,
		    "fast clock not available (iost %#x)\n", bcht_bus_iost(sc));
	bcht_phy_anacore(sc, true);
	if (!sc->sc_radio_on) {
		if ((error = bcht_radio_on(sc)) != 0)
			return (error);
		if ((error = bcht_phy_tune(sc, sc->sc_chanspec)) != 0)
			return (error);
		sc->sc_radio_on = true;
	}
	bcht_phy_init_body(sc);
	return (0);
}

void
bcht_phy_txpower_index(struct bcht_softc *sc, u_int coremask, u_int idx)
{
	uint32_t g;

	bcht_tbl_read(sc, BCHT_TBL_TXPWR0, 0xc0 + idx, 32, 1, &g);
	for (u_int c = 0; c < BCHT_NCORES; c++) {
		if ((coremask & (1u << c)) == 0)
			continue;
		bcht_phy_mod(sc, BCHT_PHY_DACGAIN, 0x7 << (4 * c),
		    ((g >> 8) & 0x7) << (4 * c));
		bcht_tbl_w16(sc, BCHT_TBL_RFSEQ, 0x110 + c, g >> 16);
		bcht_tbl_w16(sc, BCHT_TBL_BBMULT, bcht_bbslot[c][0], g & 0xff);
		bcht_tbl_w16(sc, BCHT_TBL_BBMULT, bcht_bbslot[c][1], g & 0xff);
	}
}

static u_int
bcht_verify(struct bcht_softc *sc, const char *what, u_int reg, u_int got,
    u_int want)
{
	if (got == want)
		return (0);
	device_printf(sc->sc_dev, "verify: %s %#x = %#x, expected %#x\n", what,
	    reg, got, want);
	return (1);
}

u_int
bcht_phy_verify_chan(struct bcht_softc *sc, u_int chan)
{
	const struct bcht_chaninfo *ci;
	u_int bad = 0, reg;

	if ((ci = bcht_chan_lookup(&sc->sc_tbl, chan)) == NULL)
		return (~0u);
	for (u_int i = 0; i < nitems(bcht_radio_common); i++) {
		reg = bcht_radio_common[i];
		bad += bcht_verify(sc, "radio", reg,
		    bcht_radio_read(sc, reg) & 0xff, ci->common[i]);
	}
	for (u_int c = 0; c < BCHT_NCORES; c++)
		for (u_int i = 0; i < nitems(bcht_radio_percore); i++) {
			if (chan > 14 && sc->sc_boardtype == 0xe4 && c == 1 &&
			    (i == 3 || i == 5))
				continue;
			reg = bcht_radio_percore[i] + BCHT_RADIO_CORE(c);
			bad += bcht_verify(sc, "radio", reg,
			    bcht_radio_read(sc, reg) & 0xff, ci->core[c][i]);
		}
	for (u_int i = 0; i < nitems(ci->phy); i++)
		bad += bcht_verify(sc, "phy", 0x1ce + i,
		    bcht_phy_read(sc, 0x1ce + i), ci->phy[i]);
	return (bad);
}
