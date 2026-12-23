/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/callout.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/rman.h>
#include <sys/sbuf.h>
#include <sys/socket.h>
#include <sys/sysctl.h>

#include <machine/bus.h>
#include <machine/resource.h>

#include <net/if.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>

#include <dev/bhnd/bhnd.h>
#include <dev/bhnd/bhnd_ids.h>
#include <dev/bhnd/cores/chipc/chipc.h>
#include <dev/bhnd/cores/pmu/bhnd_pmu.h>

#include <sys/gpio.h>

#include "bhnd_chipc_if.h"
#include "gpio_if.h"

#include "drivers/bcht/wifi/bcht.h"
#include "os/freebsd/bcht/bcht_bhnd.h"

MALLOC_DEFINE(M_BCHT, "bcht", "bcht driver");

uint16_t
bcht_bus_read_2(struct bcht_softc *sc, bus_size_t o)
{
	return (bhnd_bus_read_2(BCHT_BUS(sc)->mem, o));
}

uint32_t
bcht_bus_read_4(struct bcht_softc *sc, bus_size_t o)
{
	return (bhnd_bus_read_4(BCHT_BUS(sc)->mem, o));
}

void
bcht_bus_write_2(struct bcht_softc *sc, bus_size_t o, uint16_t v)
{
	bhnd_bus_write_2(BCHT_BUS(sc)->mem, o, v);
}

void
bcht_bus_write_4(struct bcht_softc *sc, bus_size_t o, uint32_t v)
{
	bhnd_bus_write_4(BCHT_BUS(sc)->mem, o, v);
}

int
bcht_bus_ioctl(struct bcht_softc *sc, uint16_t val, uint16_t mask)
{
	return (bhnd_write_ioctl(sc->sc_dev, val, mask));
}

uint16_t
bcht_bus_iost(struct bcht_softc *sc)
{
	uint16_t v;

	if (bhnd_read_iost(sc->sc_dev, &v) != 0)
		return (0);
	return (v);
}

int
bcht_bus_core_reset(struct bcht_softc *sc, uint16_t flags)
{
	BCHT_BUS(sc)->phypll = false;
	return (bhnd_reset_hw(sc->sc_dev, flags, flags));
}

void
bcht_bus_core_disable(struct bcht_softc *sc)
{
	(void)bhnd_suspend_hw(sc->sc_dev, 0);
}

int
bcht_bus_clk_ht(struct bcht_softc *sc)
{
	return (bhnd_request_clock(sc->sc_dev, BHND_CLOCK_HT));
}

int
bcht_bus_phypll(struct bcht_softc *sc, bool on)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	int error;

	if (on == b->phypll)
		return (0);
	if (on) {
		if ((error = bhnd_request_ext_rsrc(sc->sc_dev, 0)) != 0)
			return (error);
		if ((error = bhnd_request_ext_rsrc(sc->sc_dev, 1)) != 0) {
			bhnd_release_ext_rsrc(sc->sc_dev, 0);
			return (error);
		}
	} else {
		bhnd_release_ext_rsrc(sc->sc_dev, 1);
		bhnd_release_ext_rsrc(sc->sc_dev, 0);
	}
	b->phypll = on;
	return (0);
}

int
bcht_bus_spuravoid(struct bcht_softc *sc, int mode)
{
	return (bhnd_pmu_request_spuravoid(BCHT_BUS(sc)->pmu, mode));
}

void
bcht_bus_pmu_chipctl(struct bcht_softc *sc, u_int reg, uint32_t bits,
    bool on)
{
	device_t pmu = BCHT_BUS(sc)->pmu;
	uint32_t v;

	v = bhnd_pmu_read_chipctrl(pmu, reg);
	v = on ? v | bits : v & ~bits;
	bhnd_pmu_write_chipctrl(pmu, reg, v, UINT32_MAX);
}

void
bcht_bus_chipctl(struct bcht_softc *sc, uint32_t value, uint32_t mask)
{
	if (mask != 0)
		BHND_CHIPC_WRITE_CHIPCTRL(BCHT_BUS(sc)->chipc, value, mask);
}

int
bcht_bus_seci_init(struct bcht_softc *sc)
{
	return (BHND_CHIPC_SECI_INIT(BCHT_BUS(sc)->chipc, 1));
}

int
bcht_bus_seci_band(struct bcht_softc *sc, bool is_2g)
{
	return (BHND_CHIPC_SECI_UPDATE_BAND(BCHT_BUS(sc)->chipc, is_2g));
}

int
bcht_bus_seci_chan(struct bcht_softc *sc, u_int chan)
{
	return (BHND_CHIPC_SECI_NOTIFY_CHAN(BCHT_BUS(sc)->chipc, chan, false));
}

int
bcht_bus_seci_down(struct bcht_softc *sc)
{
	return (BHND_CHIPC_SECI_DOWN(BCHT_BUS(sc)->chipc));
}

void
bcht_bus_rx_sync(struct bcht_softc *sc, bool post)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	if (post) {
		bus_dmamap_sync(b->rxbuf.tag, b->rxbuf.map,
		    BUS_DMASYNC_POSTREAD);
	} else {
		bus_dmamap_sync(b->rxring.tag, b->rxring.map,
		    BUS_DMASYNC_PREWRITE);
		bus_dmamap_sync(b->rxbuf.tag, b->rxbuf.map,
		    BUS_DMASYNC_PREREAD);
	}
}

void
bcht_bus_tx_sync(struct bcht_softc *sc, u_int q, bool post)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	int op = post ? BUS_DMASYNC_POSTWRITE : BUS_DMASYNC_PREWRITE;

	bus_dmamap_sync(b->txbuf[q].tag, b->txbuf[q].map, op);
	bus_dmamap_sync(b->txring[q].tag, b->txring[q].map, op);
}

static int
bcht_bhnd_probe(device_t dev)
{
	if (bhnd_get_vendor(dev) != BHND_MFGID_BCM ||
	    bhnd_get_device(dev) != BHND_COREID_D11 ||
	    bhnd_get_hwrev(dev) != 29)
		return (ENXIO);
	device_set_desc(dev, "Broadcom BCM4331 802.11n MAC (bcht)");
	return (BUS_PROBE_DEFAULT);
}

static void
bcht_dma_cb(void *arg, bus_dma_segment_t *segs, int nseg, int error)
{
	if (error == 0 && nseg == 1)
		*(bus_addr_t *)arg = segs[0].ds_addr;
}

static int
bcht_dmamem_alloc(struct bcht_softc *sc, bus_dma_tag_t parent,
    struct bcht_dmamem *d, bus_size_t size, bus_size_t align, void **va,
    uint64_t *daddr)
{
	bus_addr_t pa = 0;
	int error;

	error = bus_dma_tag_create(parent, align, 0, BUS_SPACE_MAXADDR,
	    BUS_SPACE_MAXADDR, NULL, NULL, size, 1, size, 0, NULL, NULL,
	    &d->tag);
	if (error != 0)
		return (error);
	error = bus_dmamem_alloc(d->tag, &d->va,
	    BUS_DMA_WAITOK | BUS_DMA_ZERO | BUS_DMA_COHERENT, &d->map);
	if (error != 0)
		return (error);
	error = bus_dmamap_load(d->tag, d->map, d->va, size, bcht_dma_cb, &pa,
	    BUS_DMA_NOWAIT);
	if (error != 0 || pa == 0)
		return (error != 0 ? error : ENOMEM);
	d->loaded = true;
	*va = d->va;
	*daddr = pa + BCHT_BUS(sc)->dt.base_addr;
	return (0);
}

static void
bcht_dmamem_free(struct bcht_dmamem *d)
{
	if (d->loaded)
		bus_dmamap_unload(d->tag, d->map);
	if (d->va != NULL)
		bus_dmamem_free(d->tag, d->va, d->map);
	if (d->tag != NULL)
		bus_dma_tag_destroy(d->tag);
	memset(d, 0, sizeof(*d));
}

static int
bcht_dma_alloc(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);
	bus_dma_tag_t parent;
	u_int width;
	int error;

	width = (bcht_bus_iost(sc) & BCHT_IOST_DMA64) ? BHND_DMA_ADDR_64BIT :
	    BHND_DMA_ADDR_32BIT;
	error = bhnd_get_dma_translation(sc->sc_dev, width, 0, &parent,
	    &b->dt);
	if (error != 0) {
		device_printf(sc->sc_dev, "no %u-bit DMA translation: %d\n",
		    width, error);
		return (error);
	}

	error = bcht_dmamem_alloc(sc, parent, &b->rxring,
	    BCHT_NRXD * sizeof(struct bcht_desc), 0x2000,
	    (void **)&sc->sc_rxring, &sc->sc_rxring_daddr);
	if (error != 0)
		return (error);
	error = bcht_dmamem_alloc(sc, parent, &b->rxbuf, BCHT_RXBUF_SIZE,
	    PAGE_SIZE, (void **)&sc->sc_rxbuf, &sc->sc_rxbuf_daddr);
	if (error != 0)
		return (error);
	for (u_int q = 0; q < BCHT_NTXQ; q++) {
		struct bcht_txq *tq = &sc->sc_txq[q];

		error = bcht_dmamem_alloc(sc, parent, &b->txring[q],
		    BCHT_NTXD * sizeof(struct bcht_desc), 0x2000,
		    (void **)&tq->ring, &tq->ring_daddr);
		if (error != 0)
			return (error);
		error = bcht_dmamem_alloc(sc, parent, &b->txbuf[q],
		    BCHT_TXBUF_SIZE, PAGE_SIZE, (void **)&tq->buf,
		    &tq->buf_daddr);
		if (error != 0)
			return (error);
	}

	W4(sc, BCHT_DMA_TX(0) + BCHT_DMA_ADDRLO, 0xff0);
	sc->sc_dma_align16 = R4(sc, BCHT_DMA_TX(0) + BCHT_DMA_ADDRLO) != 0;
	W4(sc, BCHT_DMA_TX(0) + BCHT_DMA_ADDRLO, 0);
	device_printf(sc->sc_dev,
	    "%u-bit DMA, translation %#jx, ring %#jx, buffers %#jx%s\n", width,
	    (uintmax_t)b->dt.base_addr, (uintmax_t)sc->sc_rxring_daddr,
	    (uintmax_t)sc->sc_rxbuf_daddr,
	    sc->sc_dma_align16 ? ", 16-byte ring alignment" : "");
	return (0);
}

static void
bcht_dma_free(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	for (u_int q = 0; q < BCHT_NTXQ; q++) {
		bcht_dmamem_free(&b->txbuf[q]);
		bcht_dmamem_free(&b->txring[q]);
		sc->sc_txq[q].ring = NULL;
		sc->sc_txq[q].buf = NULL;
	}
	bcht_dmamem_free(&b->rxbuf);
	bcht_dmamem_free(&b->rxring);
	sc->sc_rxbuf = NULL;
	sc->sc_rxring = NULL;
}

static void
bcht_sign_extend(int8_t *v, u_int bits)
{
	int x = *v & ((1 << bits) - 1);

	if (x & (1 << (bits - 1)))
		x -= 1 << bits;
	*v = x;
}

static uint8_t
bcht_nvram_u8(struct bcht_softc *sc, const char *name, uint8_t def)
{
	uint8_t v;

	if (bhnd_nvram_getvar_uint8(sc->sc_dev, name, &v) != 0)
		return (def);
	return (v);
}

static const char *const bcht_rxgrp_name[BCHT_NRXGRP] = {
	"2g", "5gl", "5gm", "5gh", "5gu",
};

static void
bcht_read_srom_5g(struct bcht_softc *sc)
{
	static const char *const maxp[3] = { "5gl", "5g", "5gh" };
	static const char *const po[3] = { "5gl", "5gm", "5gh" };
	char name[24];
	uint16_t v;

	sc->sc_pdetrange5g = bcht_nvram_u8(sc, "pdetrange5g", 0);
	sc->sc_tssipos5g = bcht_nvram_u8(sc, "tssipos5g", 0);
	sc->sc_antswctl5g = bcht_nvram_u8(sc, "antswctl5g", 0);
	sc->sc_subband5gver = bcht_nvram_u8(sc, "subband5gver", 7);
	for (u_int sb = 0; sb < nitems(sc->sc_txpwr5g); sb++) {
		struct bcht_txpwr *t = &sc->sc_txpwr5g[sb];

		for (u_int c = 0; c < BCHT_NCORES; c++) {
			snprintf(name, sizeof(name), "maxp%sa%u", maxp[sb], c);
			t->maxp[c] = bcht_nvram_u8(sc, name, 0);
			for (u_int w = 0; w < 3; w++) {
				snprintf(name, sizeof(name), "pa%sw%ua%u",
				    maxp[sb], w, c);
				v = 0xffff;
				(void)bhnd_nvram_getvar_uint16(sc->sc_dev, name,
				    &v);
				t->pa[c][w] = (int16_t)v;
			}
		}
		snprintf(name, sizeof(name), "legofdmbw20%spo", po[sb]);
		(void)bhnd_nvram_getvar_uint32(sc->sc_dev, name, &t->ofdmpo);
		snprintf(name, sizeof(name), "mcsbw20%spo", po[sb]);
		(void)bhnd_nvram_getvar_uint32(sc->sc_dev, name, &t->mcspo);
	}
	device_printf(sc->sc_dev,
	    "5 GHz: subband5gver %u pdetrange5g %u tssipos5g %u antswctl5g %u "
	    "extpagain5g %u maxp %#x/%#x/%#x ofdmpo %#x/%#x/%#x mcspo "
	    "%#x/%#x/%#x rxgainerr groups %#x\n", sc->sc_subband5gver,
	    sc->sc_pdetrange5g, sc->sc_tssipos5g, sc->sc_antswctl5g,
	    sc->sc_extpagain5g, sc->sc_txpwr5g[0].maxp[0],
	    sc->sc_txpwr5g[1].maxp[0], sc->sc_txpwr5g[2].maxp[0],
	    sc->sc_txpwr5g[0].ofdmpo, sc->sc_txpwr5g[1].ofdmpo,
	    sc->sc_txpwr5g[2].ofdmpo, sc->sc_txpwr5g[0].mcspo,
	    sc->sc_txpwr5g[1].mcspo, sc->sc_txpwr5g[2].mcspo,
	    sc->sc_rxgainerr_valid);
}

static int
bcht_read_srom(struct bcht_softc *sc)
{
	struct bhnd_board_info bi;
	uint8_t antswctl2g, sw, aa2g, aa5g, txchain, sr;
	int8_t e[3];
	u_int c;
	int error;

	if ((error = bhnd_read_board_info(sc->sc_dev, &bi)) != 0) {
		device_printf(sc->sc_dev, "no board info: %d\n", error);
		return (error);
	}
	sc->sc_boardtype = bi.board_type;
	sc->sc_devid = bi.board_devid;
	sc->sc_boardflags = bi.board_flags;
	sc->sc_boardflags2 = bi.board_flags2;
	sc->sc_boardvendor = bi.board_vendor;
	sc->sc_boardrev = bi.board_rev;
	sc->sc_chippkg = bhnd_get_chipid(sc->sc_dev)->chip_pkg;
	if (sc->sc_chippkg == 9)
		(void)bhnd_nvram_getvar_uint16(sc->sc_dev, "subvid",
		    &sc->sc_boardvendor);

	if (bi.board_vendor == 0x106b &&
	    ((bi.board_type == 0xe4 && bi.board_rev <= 0x1500) ||
	    (bi.board_type == 0xef && bi.board_rev <= 0x1201))) {
		sc->sc_boardflags |= 0x00400000;
		sc->sc_boardflags2 = 0;
	}

	antswctl2g = bcht_nvram_u8(sc, "antswctl2g", 0);
	sc->sc_pdetrange2g = bcht_nvram_u8(sc, "pdetrange2g", 0);
	sc->sc_extpagain2g = bcht_nvram_u8(sc, "extpagain2g", 0);
	sc->sc_extpagain5g = bcht_nvram_u8(sc, "extpagain5g", 0);
	sc->sc_rxchain = bcht_nvram_u8(sc, "rxchain", 7);
	if (sc->sc_rxchain == 0 || sc->sc_rxchain > 7)
		sc->sc_rxchain = 7;

	sr = bi.board_srom_rev;
	sw = bcht_nvram_u8(sc, "antswitch", 0);
	aa2g = bcht_nvram_u8(sc, "aa2g", 0);
	aa5g = bcht_nvram_u8(sc, "aa5g", 0);
	txchain = bcht_nvram_u8(sc, "txchain", 7);
	if (txchain == 0 || txchain == 0xf)
		txchain = 7;
	if (sr < 4)
		sc->sc_antsel = (sc->sc_boardflags & 0x8) ? 1 : 0;
	else if (sw >= 1 && sw <= 3)
		sc->sc_antsel = 2;
	else if (sw == 4)
		sc->sc_antsel = 3;
	else if (sr == 4 && aa2g == 7 && aa5g == 0)
		sc->sc_antsel = 2;
	else
		sc->sc_antsel = (sc->sc_boardflags & 0x8) ? 1 : 0;
	sc->sc_txcore = txchain == 6 ? 0x2 : 0x1;
	sc->sc_aa2g = aa2g;
	device_printf(sc->sc_dev,
	    "SROM rev %u vendor %#x boardrev %#x antswitch %u aa2g %#x "
	    "aa5g %#x txchain %#x antsel type %u\n", sr, bi.board_vendor,
	    bi.board_rev, sw, aa2g, aa5g, txchain, sc->sc_antsel);

	for (u_int g = 0; g < BCHT_NRXGRP; g++) {
		char name[24];
		uint8_t v;

		for (c = 0; c < BCHT_NCORES; c++) {
			snprintf(name, sizeof(name), "rxgainerr%sa%u",
			    bcht_rxgrp_name[g], c);
			if (bhnd_nvram_getvar_int8(sc->sc_dev, name,
			    &e[c]) != 0)
				break;
		}
		if (c == BCHT_NCORES) {
			bcht_sign_extend(&e[0], 6);
			bcht_sign_extend(&e[1], 5);
			bcht_sign_extend(&e[2], 5);
			if (!(e[0] == -1 && e[1] == -1 && e[2] == -1))
				sc->sc_rxgainerr_valid |= 1u << g;
			sc->sc_rxgainerr[g][0] = e[0];
			sc->sc_rxgainerr[g][1] = e[0] + e[1];
			sc->sc_rxgainerr[g][2] = e[0] + e[2];
		}
		for (c = 0; c < BCHT_NCORES; c++) {
			snprintf(name, sizeof(name), "noiselvl%sa%u",
			    bcht_rxgrp_name[g], c);
			sc->sc_noise[g][c] = -95;
			if (bhnd_nvram_getvar_uint8(sc->sc_dev, name, &v) == 0)
				sc->sc_noise[g][c] = (int8_t)(0xba - v);
		}
	}
	bcht_read_srom_5g(sc);

	error = bhnd_nvram_getvar_array(sc->sc_dev, "macaddr", sc->sc_macaddr,
	    sizeof(sc->sc_macaddr), BHND_NVRAM_TYPE_UINT8_ARRAY);
	if (error != 0)
		device_printf(sc->sc_dev, "no macaddr: %d\n", error);

	device_printf(sc->sc_dev,
	    "board %#x devid %#x flags %#x/%#x pkg %u antswctl2g %u "
	    "pdetrange2g %u rxchain %#x rxgainerr2g %d/%d/%d%s noise %d/%d/%d "
	    "mac %6D\n",
	    sc->sc_boardtype, sc->sc_devid, sc->sc_boardflags,
	    sc->sc_boardflags2, sc->sc_chippkg, antswctl2g,
	    sc->sc_pdetrange2g, sc->sc_rxchain, sc->sc_rxgainerr[0][0],
	    sc->sc_rxgainerr[0][1], sc->sc_rxgainerr[0][2],
	    (sc->sc_rxgainerr_valid & 1) ? "" : " (absent)", sc->sc_noise[0][0],
	    sc->sc_noise[0][1], sc->sc_noise[0][2], sc->sc_macaddr, ":");
	return (0);
}

/* VAP creation serializes callers and pins the device during firmware I/O. */
int
bcht_fw_load(struct bcht_softc *sc)
{
	static const char *const names[4] = {
		"bcm4331_ucode29", "bcm4331_initvals29", "bcm4331_bsinitvals29",
		"bcm4331_htphy",
	};
	struct bcht_bhnd *b = BCHT_BUS(sc);
	struct bcht_fw *fw = &sc->sc_fw;
	const struct firmware *images[nitems(names)] = { NULL };
	int error = 0;

	if (fw->ucode != NULL)
		return (0);

	/* firmware_get_flags() can sleep while reading /boot/firmware. */
	for (u_int i = 0; i < nitems(names); i++) {
		images[i] = firmware_get_flags(names[i], FIRMWARE_GET_NOWARN);
		if (images[i] == NULL) {
			device_printf(sc->sc_dev,
			    "firmware %s not found; run bcm4331fw\n", names[i]);
			error = ENOENT;
			goto release;
		}
	}
	BCHT_LOCK(sc);
	error = bcht_tables_parse(&sc->sc_tbl, images[3]->data,
	    images[3]->datasize);
	if (error != 0) {
		memset(&sc->sc_tbl, 0, sizeof(sc->sc_tbl));
		BCHT_UNLOCK(sc);
		device_printf(sc->sc_dev, "bad bcm4331_htphy; run bcm4331fw\n");
		goto release;
	}
	memcpy(b->fw, images, sizeof(images));
	fw->ucode = b->fw[0]->data;
	fw->ucode_len = b->fw[0]->datasize;
	fw->initvals = b->fw[1]->data;
	fw->initvals_len = b->fw[1]->datasize;
	fw->bsinitvals = b->fw[2]->data;
	fw->bsinitvals_len = b->fw[2]->datasize;
	fw->htphy = b->fw[3]->data;
	fw->htphy_len = b->fw[3]->datasize;
	BCHT_UNLOCK(sc);
	return (0);

release:
	for (u_int i = 0; i < nitems(images); i++)
		if (images[i] != NULL)
			firmware_put(images[i], FIRMWARE_UNLOAD);
	return (error);
}

static void
bcht_fw_release(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	for (u_int i = 0; i < nitems(b->fw); i++) {
		if (b->fw[i] != NULL)
			firmware_put(b->fw[i], FIRMWARE_UNLOAD);
		b->fw[i] = NULL;
	}
}

static device_t
bcht_pci_dev(struct bcht_softc *sc)
{
	device_t d, p;

	for (d = sc->sc_dev; (p = device_get_parent(d)) != NULL; d = p)
		if (strcmp(device_get_name(p), "pci") == 0)
			return (d);
	return (NULL);
}

static void
bcht_pcie_mrrs(struct bcht_softc *sc)
{
	device_t d = bcht_pci_dev(sc);
	int mrrs = 0;

	if (d != NULL)
		mrrs = pci_get_max_read_req(d);
	sc->sc_tx_split = mrrs > 128;
	device_printf(sc->sc_dev, "PCIe max read request %d, TX split %s\n",
	    mrrs, sc->sc_tx_split ? "on" : "off");
}

int
bcht_bus_antsw_gpio(struct bcht_softc *sc, int v)
{
	device_t gpio;
	int error;

	gpio = device_find_child(BCHT_BUS(sc)->chipc, "gpio", DEVICE_UNIT_ANY);
	if (gpio == NULL)
		return (ENXIO);
	if (v < 0)
		return (GPIO_PIN_SETFLAGS(gpio, 4, GPIO_PIN_INPUT));
	if ((error = GPIO_PIN_SETFLAGS(gpio, 4, GPIO_PIN_OUTPUT)) != 0)
		return (error);
	return (GPIO_PIN_SET(gpio, 4, v != 0));
}

static int
bcht_sysctl_coex(SYSCTL_HANDLER_ARGS)
{
	struct bcht_softc *sc = arg1;
	struct kwx_coex_view v;
	struct bcht_coex c;
	uint32_t maccap, seci_cfg;
	int rssi;
	bool psprot;
	char buf[192];

	BCHT_LOCK(sc);
	kwx_coex_view_get(sc->sc_coex.coex, &v);
	c = sc->sc_coex;
	maccap = sc->sc_maccap;
	seci_cfg = BHND_CHIPC_READ_SECI_CFG(BCHT_BUS(sc)->chipc);
	psprot = (sc->sc_mhf[BCHT_BAND_2G][BCHT_MHF3] & 0x0008) != 0;
	rssi = sc->sc_bss_rssi;
	BCHT_UNLOCK(sc);
	snprintf(buf, sizeof(buf),
	    "mode %u wire %u flags %#x maccap %#x seci_cfg %#x intr %ju "
	    "psprot %u rssi %d btact %u period %u", c.mode, c.wire, c.flags,
	    maccap, seci_cfg, (uintmax_t)c.intr, psprot, rssi, v.bt.level,
	    v.bt.period);
	return (sysctl_handle_string(oidp, buf, 0, req));
}

static void
bcht_coex_callout(void *arg)
{
	struct bcht_softc *sc = arg;

	BCHT_ASSERT_LOCKED(sc);
	if (bcht_chip_state(sc) != BCHT_CHIP_UP || !sc->sc_up)
		return;
	kwx_coex_poll(sc->sc_coex.coex);
	callout_reset(&BCHT_BUS(sc)->coex_co, hz, bcht_coex_callout, sc);
}

void
bcht_bus_coex_timer(struct bcht_softc *sc, bool on)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	if (on)
		callout_reset(&b->coex_co, hz, bcht_coex_callout, sc);
	else
		callout_stop(&b->coex_co);
}

static void
bcht_coex_attach(struct bcht_softc *sc)
{
	device_t cc = BCHT_BUS(sc)->chipc;
	uint32_t cap = R4(sc, BCHT_MACCAP);
	bool seci = BHND_CHIPC_GET_CAPS(cc)->seci;
	int coex = 1;

	TUNABLE_INT_FETCH("hw.bcht.coex", &coex);
	BCHT_LOCK(sc);
	bcht_coex_wire(sc, coex != 0 && seci && bhnd_get_hwrev(cc) >= 35 &&
	    (sc->sc_boardflags & 0x1) != 0 &&
	    (sc->sc_boardflags2 & 0x80) == 0 &&
	    (cap & BCHT_MACCAP_BTC) != 0 && sc->sc_boardtype != 0xd6, cap);
	BCHT_UNLOCK(sc);
	device_printf(sc->sc_dev,
	    "SECI %s, MAC capability %#x (bit 29 %u), BT coex mode %u "
	    "wire %u\n",
	    seci ? "present" : "absent", cap, (cap >> 29) & 1,
	    sc->sc_coex.mode, sc->sc_coex.wire);
}

static void
bcht_bhnd_intr(void *arg)
{
	bcht_intr(arg);
}

static int
bcht_sysctl_rc(SYSCTL_HANDLER_ARGS)
{
	struct bcht_softc *sc = arg1;
	struct sbuf sb;
	int error;

	sbuf_new_for_sysctl(&sb, NULL, 256, req);
	error = bcht_net80211_rc_dump(sc, &sb);
	if (error == 0)
		error = sbuf_finish(&sb);
	sbuf_delete(&sb);
	return (error);
}

static int
bcht_sysctl_txpwr(SYSCTL_HANDLER_ARGS)
{
	struct bcht_softc *sc = arg1;
	const struct bcht_txpwr *t;
	struct sbuf sb;
	u_int s;
	int error, max;

	sbuf_new_for_sysctl(&sb, NULL, 128, req);
	BCHT_LOCK(sc);
	s = bcht_txpwr_sb(sc, sc->sc_chan);
	if (s == 0) {
		sbuf_printf(&sb, "2.4 GHz");
	} else {
		t = &sc->sc_txpwr5g[s - 1];
		max = MIN(t->maxp[0], MIN(t->maxp[1], t->maxp[2]));
		sbuf_printf(&sb, "subband %u max %d ofdm", s, max);
		for (u_int k = 0; k < 8; k++)
			sbuf_printf(&sb, " %d", max - 2 *
			    (int)((t->ofdmpo >> (4 * k)) & 0xf));
		sbuf_printf(&sb, " mcs");
		for (u_int k = 0; k < 8; k++)
			sbuf_printf(&sb, " %d", max - 2 *
			    (int)((t->mcspo >> (4 * k)) & 0xf));
	}
	BCHT_UNLOCK(sc);
	error = sbuf_finish(&sb);
	sbuf_delete(&sb);
	return (error);
}

static int
bcht_sysctl_state(SYSCTL_HANDLER_ARGS)
{
	struct bcht_softc *sc = arg1;
	const char *name;

	BCHT_LOCK(sc);
	name = bcht_chip_state_name(sc);
	BCHT_UNLOCK(sc);
	return (sysctl_handle_string(oidp, __DECONST(char *, name), 0, req));
}

static int
bcht_sysctl_board(SYSCTL_HANDLER_ARGS)
{
	struct bcht_softc *sc = arg1;
	char buf[96];

	snprintf(buf, sizeof(buf),
	    "vendor %#x type %#x rev %#x flags %#x/%#x pkg %u",
	    sc->sc_boardvendor, sc->sc_boardtype, sc->sc_boardrev,
	    sc->sc_boardflags, sc->sc_boardflags2, sc->sc_chippkg);
	return (sysctl_handle_string(oidp, buf, 0, req));
}

static void
bcht_sysctl_rc_attach(struct bcht_softc *sc)
{
	struct bcht_bhnd *b = BCHT_BUS(sc);

	sysctl_ctx_init(&b->rc_ctx);
	b->rc_ctx_up = true;
	SYSCTL_ADD_PROC(&b->rc_ctx,
	    SYSCTL_CHILDREN(device_get_sysctl_tree(sc->sc_dev)), OID_AUTO, "rc",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    bcht_sysctl_rc, "A", "Data rates, success per attempt of 1024");
	SYSCTL_ADD_PROC(&b->rc_ctx,
	    SYSCTL_CHILDREN(device_get_sysctl_tree(sc->sc_dev)), OID_AUTO,
	    "coex", CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    bcht_sysctl_coex, "A", "Bluetooth coexistence mode and SECI state");
	kwx_coex_sysctl_attach(&b->rc_ctx,
	    device_get_sysctl_tree(sc->sc_dev), sc->sc_coex.coex);
}

static void
bcht_sysctl_attach(struct bcht_softc *sc)
{
	struct sysctl_ctx_list *ctx = device_get_sysctl_ctx(sc->sc_dev);
	struct sysctl_oid_list *top =
	    SYSCTL_CHILDREN(device_get_sysctl_tree(sc->sc_dev));
	struct sysctl_oid_list *s;
	struct bcht_stats *st = &sc->sc_stats;

	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "state",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    bcht_sysctl_state, "A", "Chip state");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "txpwr_max",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    bcht_sysctl_txpwr, "A", "SROM per-rate TX power limits, 0.25 dB");
	SYSCTL_ADD_UINT(ctx, top, OID_AUTO, "data_rate", CTLFLAG_RW,
	    &sc->sc_data_rate, 0,
	    "Fixed unicast data rate, 500 kb/s or 128 + MCS; 0 rate control");
	SYSCTL_ADD_U32(ctx, top, OID_AUTO, "ucode_rev", CTLFLAG_RD,
	    &sc->sc_ucode_rev, 0, "Microcode revision");
	SYSCTL_ADD_UINT(ctx, top, OID_AUTO, "phy_rev", CTLFLAG_RD,
	    &sc->sc_phyrev, 0, "HT-PHY revision");
	SYSCTL_ADD_UINT(ctx, top, OID_AUTO, "radio_rev", CTLFLAG_RD,
	    &sc->sc_radiorev, 0, "Radio 2059 revision");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "board",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    bcht_sysctl_board, "A", "Board identification from SROM");

	s = SYSCTL_CHILDREN(SYSCTL_ADD_NODE(ctx, top, OID_AUTO, "stats",
	    CTLFLAG_RD | CTLFLAG_MPSAFE, NULL, "Statistics"));
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_good", CTLFLAG_RD,
	    &st->rx_good, 0, "Frames received with good FCS");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_fcserr", CTLFLAG_RD,
	    &st->rx_fcserr, 0, "Frames received with bad FCS");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_drop", CTLFLAG_RD,
	    &st->rx_drop, 0, "Good frames not passed up");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_oversize", CTLFLAG_RD,
	    &st->rx_oversize, 0, "Frames longer than one RX buffer, dropped");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_cont", CTLFLAG_RD,
	    &st->rx_cont, 0, "Continuation buffers of those, skipped");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_queued", CTLFLAG_RD,
	    &st->tx_queued, 0, "Frames posted");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_ok", CTLFLAG_RD,
	    &st->tx_ok, 0, "Frames acknowledged");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_fail", CTLFLAG_RD,
	    &st->tx_fail, 0, "Frames not acknowledged");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_retry", CTLFLAG_RD,
	    &st->tx_retry, 0, "Frames that needed more than one attempt");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_fallback", CTLFLAG_RD,
	    &st->tx_fallback, 0, "Frames that reached the fallback rate");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_full", CTLFLAG_RD,
	    &st->tx_full, 0, "Frames refused, ring full");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_suppress", CTLFLAG_RD,
	    &st->tx_suppress, 0, "Frames suppressed by the microcode");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "bcn_fail", CTLFLAG_RD,
	    &st->bcn_fail, 0, "Beacon updates the template could not take");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "pmq", CTLFLAG_RD, &st->pmq, 0,
	    "Power save changes reported by the microcode");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_phyerr", CTLFLAG_RD,
	    &st->tx_phyerr, 0, "Frames ended by a PHY error");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "intr", CTLFLAG_RD, &st->intr, 0,
	    "Interrupts handled");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "dma_err", CTLFLAG_RD,
	    &st->dma_err, 0, "DMA error interrupts");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "psm_wdog", CTLFLAG_RD,
	    &st->psm_wdog, 0, "Microcode watchdog interrupts");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tune_bad", CTLFLAG_RD,
	    &st->tune_bad, 0, "Channel changes that failed readback");
}

static int bcht_bhnd_detach(device_t);

static int
bcht_bhnd_attach(device_t dev)
{
	struct bcht_softc *sc = device_get_softc(dev);
	struct bcht_bhnd *b;
	int error;

	sc->sc_dev = dev;
	sc->sc_corerev = bhnd_get_hwrev(dev);
	TUNABLE_BOOL_FETCH("hw.bcht.antsw_auto", &sc->sc_antsw_auto);
	sc->sc_coex.psprot = true;
	TUNABLE_BOOL_FETCH("hw.bcht.coex_psprot", &sc->sc_coex.psprot);
	sc->sc_txidx = 40;
	mtx_init(&sc->sc_mtx, device_get_nameunit(dev), NULL, MTX_DEF);
	b = malloc(sizeof(*b), M_BCHT, M_WAITOK | M_ZERO);
	sc->sc_bus = b;
	callout_init_mtx(&b->coex_co, &sc->sc_mtx, 0);
	if ((error = bcht_coex_init(sc)) != 0) {
		device_printf(dev, "coexistence machine: %d\n", error);
		goto fail;
	}
	if ((error = bcht_chip_init(sc)) != 0) {
		device_printf(dev, "chip machine: %d\n", error);
		goto fail;
	}
	b->chip_init = true;
	sc->sc_chan = 6;
	sc->sc_chanspec = BCHT_CHANSPEC(6);

	b->mem = bhnd_alloc_resource_any(dev, SYS_RES_MEMORY, 0, RF_ACTIVE);
	if (b->mem == NULL) {
		device_printf(dev, "cannot map core registers\n");
		error = ENXIO;
		goto fail;
	}
	if ((error = bhnd_alloc_pmu(dev)) != 0) {
		device_printf(dev, "PMU allocation failed: %d\n", error);
		goto fail;
	}
	b->pmu_alloc = true;
	b->pmu = bhnd_retain_provider(dev, BHND_SERVICE_PMU);
	b->chipc = bhnd_retain_provider(dev, BHND_SERVICE_CHIPC);
	if (b->pmu == NULL || b->chipc == NULL) {
		device_printf(dev, "no PMU or ChipCommon provider\n");
		error = ENXIO;
		goto fail;
	}
	if ((error = bcht_read_srom(sc)) != 0)
		goto fail;
	sc->sc_tx_armed = sc->sc_antsel == 0;
	bcht_pcie_mrrs(sc);

	b->irq_rid = 0;
	b->irq = bus_alloc_resource_any(dev, SYS_RES_IRQ, &b->irq_rid,
	    RF_ACTIVE | RF_SHAREABLE);
	if (b->irq == NULL) {
		device_printf(dev, "no interrupt\n");
		error = ENXIO;
		goto fail;
	}

	BCHT_LOCK(sc);
	error = bcht_chip_event(sc, BCHT_CHIP_ATTACH);
	BCHT_UNLOCK(sc);
	if (error != 0)
		goto fail;
	bcht_coex_attach(sc);
	if ((error = bcht_dma_alloc(sc)) != 0)
		goto fail;
	/* The radio is not needed again until the interface starts. */
	bcht_bus_phypll(sc, false);
	bcht_bus_core_disable(sc);
	error = bus_setup_intr(dev, b->irq, INTR_TYPE_NET | INTR_MPSAFE, NULL,
	    bcht_bhnd_intr, sc, &b->ih);
	if (error != 0) {
		device_printf(dev, "cannot set up interrupt: %d\n", error);
		goto fail;
	}

	bcht_sysctl_attach(sc);
	if ((error = bcht_net80211_attach(sc)) != 0)
		goto fail;
	bcht_sysctl_rc_attach(sc);
	return (0);

fail:
	bcht_bhnd_detach(dev);
	return (error);
}

static int
bcht_bhnd_detach(device_t dev)
{
	struct bcht_softc *sc = device_get_softc(dev);
	struct bcht_bhnd *b = BCHT_BUS(sc);

	if (b == NULL)
		return (0);
	BCHT_LOCK(sc);
	if (b->creating) {
		BCHT_UNLOCK(sc);
		return (EBUSY);
	}
	b->net_up = false;
	BCHT_UNLOCK(sc);
	if (b->chip_init) {
		BCHT_LOCK(sc);
		(void)bcht_chip_event(sc, BCHT_CHIP_DETACH);
		BCHT_UNLOCK(sc);
		bcht_bus_tx_flush(sc);
		state_machine_destroy(&sc->sc_chip);
	}
	callout_drain(&b->coex_co);
	if (b->ih != NULL)
		bus_teardown_intr(dev, b->irq, b->ih);
	b->ih = NULL;
	if (b->rc_ctx_up) {
		(void)sysctl_ctx_free(&b->rc_ctx);
		b->rc_ctx_up = false;
	}
	bcht_net80211_detach(sc);
	if (b->irq != NULL)
		bus_release_resource(dev, SYS_RES_IRQ, b->irq_rid, b->irq);
	bcht_dma_free(sc);
	bcht_fw_release(sc);
	if (b->pmu_alloc)
		bhnd_release_pmu(dev);
	if (b->mem != NULL)
		bhnd_suspend_hw(dev, 0);
	if (b->pmu != NULL)
		bhnd_release_provider(dev, b->pmu, BHND_SERVICE_PMU);
	if (b->chipc != NULL)
		bhnd_release_provider(dev, b->chipc, BHND_SERVICE_CHIPC);
	if (b->mem != NULL)
		bhnd_release_resource(dev, b->mem);
	bcht_coex_fini(sc);
	free(b, M_BCHT);
	sc->sc_bus = NULL;
	mtx_destroy(&sc->sc_mtx);
	return (0);
}

static int
bcht_bhnd_suspend(device_t dev)
{
	struct bcht_softc *sc = device_get_softc(dev);
	struct bcht_bhnd *b = BCHT_BUS(sc);
	int error;

	ieee80211_suspend_all(&b->ic);
	BCHT_LOCK(sc);
	b->resume_up = bcht_chip_state(sc) == BCHT_CHIP_UP;
	error = bcht_chip_event(sc, BCHT_CHIP_SUSPEND);
	BCHT_UNLOCK(sc);
	bcht_bus_tx_flush(sc);
	if (error != 0) {
		ieee80211_resume_all(&b->ic);
		return (error);
	}
	bus_teardown_intr(dev, b->irq, b->ih);
	b->ih = NULL;
	return (0);
}

static bool
bcht_chip_present(struct bcht_softc *sc)
{
	device_t pd = bcht_pci_dev(sc);
	uint32_t bar = 0;

	if (pd == NULL)
		return (true);
	for (u_int i = 0; i < 50; i++) {
		bar = pci_read_config(pd, PCIR_BAR(0), 4);
		if (pci_read_config(pd, PCIR_VENDOR, 2) == 0x14e4 &&
		    bar != 4 && bar != 0xffffffff)
			return (true);
		pause("bchtwk", MAX(1, hz / 50));
	}
	device_printf(sc->sc_dev, "chip absent after resume: vendor %#x "
	    "BAR0 %#x\n", pci_read_config(pd, PCIR_VENDOR, 2), bar);
	return (false);
}

static int
bcht_bhnd_resume(device_t dev)
{
	struct bcht_softc *sc = device_get_softc(dev);
	struct bcht_bhnd *b = BCHT_BUS(sc);
	int error;

	if (!bcht_chip_present(sc))
		return (0);
	error = bus_setup_intr(dev, b->irq, INTR_TYPE_NET | INTR_MPSAFE, NULL,
	    bcht_bhnd_intr, sc, &b->ih);
	if (error != 0) {
		device_printf(dev, "cannot set up interrupt: %d\n", error);
		return (0);
	}
	BCHT_LOCK(sc);
	error = bcht_chip_event(sc, BCHT_CHIP_RESUME);
	if (error == 0 && b->resume_up && !b->deleting)
		(void)bcht_chip_event(sc, BCHT_CHIP_START);
	BCHT_UNLOCK(sc);
	if (error == 0)
		ieee80211_resume_all(&b->ic);
	return (0);
}

static device_method_t bcht_bhnd_methods[] = {
	DEVMETHOD(device_probe,		bcht_bhnd_probe),
	DEVMETHOD(device_attach,	bcht_bhnd_attach),
	DEVMETHOD(device_detach,	bcht_bhnd_detach),
	DEVMETHOD(device_suspend,	bcht_bhnd_suspend),
	DEVMETHOD(device_resume,	bcht_bhnd_resume),
	DEVMETHOD_END
};

DEFINE_CLASS_0(bcht, bcht_bhnd_driver, bcht_bhnd_methods,
    sizeof(struct bcht_softc));
DRIVER_MODULE(bcht, bhnd, bcht_bhnd_driver, NULL, NULL);
MODULE_DEPEND(bcht, bhnd, 1, 1, 1);
MODULE_DEPEND(bcht, firmware, 1, 1, 1);
MODULE_DEPEND(bcht, wlan, 1, 1, 1);
MODULE_DEPEND(bcht, gpiobus, 1, 1, 1);
MODULE_VERSION(bcht, 1);
