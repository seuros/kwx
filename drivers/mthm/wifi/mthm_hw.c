/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

CTASSERT(sizeof(struct mthm_desc) == 16);
CTASSERT(MTHM_GLO_CFG_SETUP == 0x5020b870);
CTASSERT(MTHM_GLO_CFG_DISABLE == 0x18208005);
CTASSERT(MTHM_INT_ALL == 0x2e07fff5);

#define	MTHM_OWN_RETRIES	10
#define	MTHM_RX_BATCH		32
#define	MTHM_RX_BUDGET		256

struct mthm_regmap {
	uint32_t	phys;
	uint32_t	maps;
	uint32_t	size;
};

static const struct mthm_regmap mthm_fixed_map[] = {
#define	MTHM_MAP_ENTRY(p, m, s)	{ (p), (m), (s) },
	MTHM_FIXED_MAP(MTHM_MAP_ENTRY)
#undef MTHM_MAP_ENTRY
};

static const struct {
	const char	*name;
	bool		 rx;
	u_int		 hwidx;
	u_int		 ndesc;
	u_int		 bufsz;
} mthm_ring_cfg[MTHM_NRINGS] = {
	[MTHM_TXQ_DATA] = { "tx0", false, MTHM_TXQ_DATA_HW, MTHM_NTXD_DATA,
	    0 },
	[MTHM_TXQ_MCU] = { "tx15", false, MTHM_TXQ_MCU_HW, MTHM_NTXD_MCU,
	    MTHM_MCU_BUF_SIZE },
	[MTHM_TXQ_FWDL] = { "tx16", false, MTHM_TXQ_FWDL_HW, MTHM_NTXD_FWDL,
	    MTHM_FWDL_BUF_SIZE },
	[MTHM_RXQ_MCU] = { "rx0", true, MTHM_RXQ_MCU_HW, MTHM_NRXD_MCU,
	    MTHM_RXBUF_SIZE },
	[MTHM_RXQ_DATA] = { "rx2", true, MTHM_RXQ_DATA_HW, MTHM_NRXD_DATA,
	    MTHM_RXBUF_SIZE },
};

static const struct {
	uint32_t	reg;
	uint32_t	val;
} mthm_prefetch[] = {
	{ MTHM_RX_RING_EXT_CTRL(0), MTHM_PREFETCH(0x0000, 0x4) },
	{ MTHM_RX_RING_EXT_CTRL(1), MTHM_PREFETCH(0x0040, 0x4) },
	{ MTHM_RX_RING_EXT_CTRL(2), MTHM_PREFETCH(0x0080, 0x4) },
	{ MTHM_RX_RING_EXT_CTRL(3), MTHM_PREFETCH(0x00c0, 0x4) },
	{ MTHM_TX_RING_EXT_CTRL(0), MTHM_PREFETCH(0x0100, 0x10) },
	{ MTHM_TX_RING_EXT_CTRL(1), MTHM_PREFETCH(0x0200, 0x10) },
	{ MTHM_TX_RING_EXT_CTRL(2), MTHM_PREFETCH(0x0300, 0x10) },
	{ MTHM_TX_RING_EXT_CTRL(3), MTHM_PREFETCH(0x0400, 0x10) },
	{ MTHM_TX_RING_EXT_CTRL(15), MTHM_PREFETCH(0x0500, 0x4) },
	{ MTHM_TX_RING_EXT_CTRL(16), MTHM_PREFETCH(0x0540, 0x4) },
};

enum mthm_regpath {
	MTHM_REG_FIXED,
	MTHM_REG_L1,
	MTHM_REG_NONE,
};

static bool
mthm_reg_l1(uint32_t addr)
{
	return ((addr >= 0x18000000 && addr < 0x18c00000) ||
	    (addr >= 0x70000000 && addr < 0x78000000) ||
	    (addr >= 0x7c000000 && addr < 0x7c400000));
}

static enum mthm_regpath
mthm_reg_path(struct mthm_softc *sc, uint32_t addr, uint32_t *off)
{
	bool found = addr < MTHM_BAR0_DIRECT;

	*off = addr;
	for (u_int i = 0; !found && i < nitems(mthm_fixed_map); i++) {
		const struct mthm_regmap *e = &mthm_fixed_map[i];

		if (addr >= e->phys && addr - e->phys < e->size) {
			*off = e->maps + (addr - e->phys);
			found = true;
		}
	}
	if (found)
		return ((uint64_t)*off + 4 <= sc->sc_mapsize ?
		    MTHM_REG_FIXED : MTHM_REG_NONE);
	return (mthm_reg_l1(addr) ? MTHM_REG_L1 : MTHM_REG_NONE);
}

static void
mthm_reg_refuse(struct mthm_softc *sc, uint32_t addr, const char *what)
{
	if (sc->sc_badreg)
		return;
	sc->sc_badreg = true;
	mthm_bus_log(sc, "%s of unmapped register %#x refused\n", what, addr);
}

static uint32_t
mthm_reg_remap(struct mthm_softc *sc, uint32_t addr, bool write,
    uint32_t val, uint32_t *offp)
{
	uint32_t l1, off;

	MTHM_ASSERT_UNLOCKED(sc);
	off = MTHM_HIF_REMAP_BASE_L1 + (addr & MTHM_HIF_REMAP_L1_OFFSET);
	MTHM_LOCK(sc);
	l1 = mthm_bus_read_4(sc, MTHM_HIF_REMAP_L1);
	mthm_bus_write_4(sc, MTHM_HIF_REMAP_L1,
	    (l1 & ~MTHM_HIF_REMAP_L1_MASK) | (addr & MTHM_HIF_REMAP_L1_MASK));
	(void)mthm_bus_read_4(sc, MTHM_HIF_REMAP_L1);
	if (write)
		mthm_bus_write_4(sc, off, val);
	else
		val = mthm_bus_read_4(sc, off);
	mthm_bus_write_4(sc, MTHM_HIF_REMAP_L1, l1);
	MTHM_UNLOCK(sc);
	*offp = off;
	return (val);
}

uint32_t
mthm_rr(struct mthm_softc *sc, uint32_t addr)
{
	uint32_t off, val;

	switch (mthm_reg_path(sc, addr, &off)) {
	case MTHM_REG_FIXED:
		val = mthm_bus_read_4(sc, off);
		break;
	case MTHM_REG_L1:
		val = mthm_reg_remap(sc, addr, false, 0, &off);
		break;
	default:
		mthm_reg_refuse(sc, addr, "read");
		return (0xffffffff);
	}
	if (addr == off)
		MTHM_DPRINTF(sc, MTHM_DBG_REG, "reg_rr %x=%08x\n", off, val);
	else
		MTHM_DPRINTF(sc, MTHM_DBG_REG, "reg_rr %x=%08x [%08x]\n", off,
		    val, addr);
	return (val);
}

void
mthm_wr(struct mthm_softc *sc, uint32_t addr, uint32_t val)
{
	uint32_t off;

	switch (mthm_reg_path(sc, addr, &off)) {
	case MTHM_REG_FIXED:
		mthm_bus_write_4(sc, off, val);
		break;
	case MTHM_REG_L1:
		(void)mthm_reg_remap(sc, addr, true, val, &off);
		break;
	default:
		mthm_reg_refuse(sc, addr, "write");
		return;
	}
	if (addr == off)
		MTHM_DPRINTF(sc, MTHM_DBG_REG, "reg_wr %x=%08x\n", off, val);
	else
		MTHM_DPRINTF(sc, MTHM_DBG_REG, "reg_wr %x=%08x [%08x]\n", off,
		    val, addr);
}

void
mthm_set(struct mthm_softc *sc, uint32_t addr, uint32_t bits)
{
	mthm_wr(sc, addr, mthm_rr(sc, addr) | bits);
}

void
mthm_clear(struct mthm_softc *sc, uint32_t addr, uint32_t bits)
{
	mthm_wr(sc, addr, mthm_rr(sc, addr) & ~bits);
}

static uint32_t
mthm_rr_fixed(struct mthm_softc *sc, uint32_t addr)
{
	uint32_t off;

	if (mthm_reg_path(sc, addr, &off) != MTHM_REG_FIXED)
		return (0xffffffff);
	return (mthm_bus_read_4(sc, off));
}

bool
mthm_poll(struct mthm_softc *sc, uint32_t addr, uint32_t mask, uint32_t val,
    u_int timeout_ms, u_int tick_ms)
{
	for (u_int n = timeout_ms / tick_ms + 1; n > 0; n--) {
		if ((mthm_rr(sc, addr) & mask) == val)
			return (true);
		if (n > 1)
			mthm_bus_pause(sc, tick_ms);
	}
	return (false);
}

int
mthm_fw_own(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	for (u_int i = 0; i < MTHM_OWN_RETRIES; i++) {
		mthm_wr(sc, MTHM_CONN_ON_LPCTL, MTHM_LPCTL_HOST_SET_OWN);
		if (mthm_poll(sc, MTHM_CONN_ON_LPCTL, MTHM_LPCTL_OWN_SYNC,
		    MTHM_LPCTL_OWN_SYNC, 50, 1)) {
			sc->sc_drv_own = false;
			return (0);
		}
	}
	mthm_bus_log(sc, "firmware own failed, LPCTL %#x\n",
	    mthm_rr_fixed(sc, MTHM_CONN_ON_LPCTL));
	return (EIO);
}

int
mthm_drv_own(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	for (u_int i = 0; i < MTHM_OWN_RETRIES; i++) {
		mthm_wr(sc, MTHM_CONN_ON_LPCTL, MTHM_LPCTL_HOST_CLR_OWN);
		if (mthm_poll(sc, MTHM_CONN_ON_LPCTL, MTHM_LPCTL_OWN_SYNC, 0,
		    50, 1)) {
			sc->sc_drv_own = true;
			return (0);
		}
	}
	mthm_bus_log(sc, "driver own failed, LPCTL %#x\n",
	    mthm_rr_fixed(sc, MTHM_CONN_ON_LPCTL));
	return (EIO);
}

static int
mthm_wfsys_reset(struct mthm_softc *sc)
{
	sbintime_t t0 = sbinuptime();

	mthm_set(sc, MTHM_HW_EMI_CTL, MTHM_EMI_CTL_SLPPROT_EN);
	mthm_clear(sc, MTHM_WFSYS_SW_RST_B, MTHM_WFSYS_SW_RST_B_EN);
	mthm_bus_pause(sc, 50);
	mthm_set(sc, MTHM_WFSYS_SW_RST_B, MTHM_WFSYS_SW_RST_B_EN);
	if (!mthm_poll(sc, MTHM_WFSYS_SW_RST_B, MTHM_WFSYS_SW_INIT_DONE,
	    MTHM_WFSYS_SW_INIT_DONE, 500, 10)) {
		mthm_bus_log(sc, "wfsys reset timeout, RST_B %#x\n",
		    mthm_rr_fixed(sc, MTHM_WFSYS_SW_RST_B));
		return (ETIMEDOUT);
	}
	mthm_bus_log(sc, "wfsys reset done in %u ms\n",
	    (u_int)sbttoms(sbinuptime() - t0));
	return (0);
}

int
mthm_hw_attach(struct mthm_softc *sc)
{
	int error;

	MTHM_SX_ASSERT(sc);
	if ((error = mthm_fw_own(sc)) != 0 ||
	    (error = mthm_drv_own(sc)) != 0)
		return (error);
	sc->sc_chipid = mthm_rr(sc, MTHM_HW_CHIPID);
	sc->sc_chiprev = mthm_rr(sc, MTHM_HW_REV);
	mthm_bus_log(sc, "chip 0x%04x rev 0x%04x\n", sc->sc_chipid,
	    sc->sc_chiprev);
	if (sc->sc_chipid == 0 || sc->sc_chipid == 0xffffffff) {
		mthm_bus_log(sc, "no chip behind BAR0\n");
		return (ENXIO);
	}
	if ((error = mthm_wfsys_reset(sc)) != 0)
		return (error);
	mthm_wr(sc, MTHM_WFDMA0_HOST_INT_ENA, 0);
	return (0);
}

static int
mthm_dma_disable(struct mthm_softc *sc, bool teardown)
{
	mthm_clear(sc, MTHM_WFDMA0_GLO_CFG, MTHM_GLO_CFG_DISABLE);
	if (!mthm_poll(sc, MTHM_WFDMA0_GLO_CFG, MTHM_GLO_CFG_BUSY, 0, 100,
	    1)) {
		mthm_bus_log(sc, "DMA still busy, GLO_CFG %#x\n",
		    mthm_rr_fixed(sc, MTHM_WFDMA0_GLO_CFG));
		if (!teardown)
			return (ETIMEDOUT);
	}
	if (!teardown) {
		mthm_clear(sc, MTHM_WFDMA0_GLO_CFG_EXT0,
		    MTHM_GLO_CFG_EXT0_TX_DMASHDL_EN);
		mthm_set(sc, MTHM_DMASHDL_SW_CONTROL, MTHM_DMASHDL_BYPASS);
	}
	mthm_clear(sc, MTHM_WFDMA0_RST,
	    MTHM_WFDMA0_RST_LOGIC | MTHM_WFDMA0_RST_DMASHDL_ALL);
	mthm_set(sc, MTHM_WFDMA0_RST,
	    MTHM_WFDMA0_RST_LOGIC | MTHM_WFDMA0_RST_DMASHDL_ALL);
	return (0);
}

static void *
mthm_ring_buf(struct mthm_ring *r, u_int i, struct mthm_dmamem **memp,
    uint32_t *pap)
{
	u_int per = MTHM_DMA_CHUNK / r->bufsz;
	struct mthm_dmamem *m = &r->bufmem[i / per];
	size_t off = (size_t)(i % per) * r->bufsz;

	*memp = m;
	*pap = (uint32_t)(m->paddr + off);
	return ((uint8_t *)m->va + off);
}

static void
mthm_ring_scrub(struct mthm_softc *sc, struct mthm_ring *r, u_int slot)
{
	struct mthm_dmamem *m;
	uint32_t pa;
	void *buf;

	r->scrub[slot] = false;
	buf = mthm_ring_buf(r, slot, &m, &pa);
	explicit_bzero(buf, r->bufsz);
	mthm_bus_dma_sync(sc, m, MTHM_SYNC_PREWRITE);
}

static void
mthm_ring_scrub_all(struct mthm_softc *sc, struct mthm_ring *r)
{
	if (r->scrub == NULL)
		return;
	for (u_int i = 0; i < r->ndesc; i++)
		if (r->scrub[i])
			mthm_ring_scrub(sc, r, i);
}

static void
mthm_ring_free(struct mthm_softc *sc, struct mthm_ring *r)
{
	if (r->bufmem != NULL)
		mthm_ring_scrub_all(sc, r);
	free(r->scrub, M_MTHM);
	free(r->frame, M_MTHM);
	if (r->bufmem != NULL) {
		for (u_int i = r->nchunk; i > 0; i--)
			mthm_bus_dma_free(sc, &r->bufmem[i - 1]);
		free(r->bufmem, M_MTHM);
	}
	mthm_bus_dma_free(sc, &r->descmem);
	memset(r, 0, sizeof(*r));
}

static int
mthm_ring_alloc(struct mthm_softc *sc, enum mthm_ring_id id)
{
	struct mthm_ring *r = &sc->sc_ring[id];
	int error;

	r->name = mthm_ring_cfg[id].name;
	r->rx = mthm_ring_cfg[id].rx;
	r->ndesc = mthm_ring_cfg[id].ndesc;
	r->bufsz = mthm_ring_cfg[id].bufsz;
	r->regs = MTHM_RING_REGS(r->rx ? MTHM_RX_RING_BASE :
	    MTHM_TX_RING_BASE, mthm_ring_cfg[id].hwidx);

	error = mthm_bus_dma_alloc(sc, &r->descmem,
	    r->ndesc * sizeof(struct mthm_desc), 4);
	if (error != 0)
		return (error);
	r->desc = r->descmem.va;
	if (r->bufsz == 0)
		return (0);
	if (id == MTHM_RXQ_MCU)
		r->frame = malloc(MTHM_MCU_EVT_MAX, M_MTHM, M_WAITOK);
	if (id == MTHM_TXQ_MCU)
		r->scrub = mallocarray(r->ndesc, sizeof(*r->scrub), M_MTHM,
		    M_WAITOK | M_ZERO);
	r->nchunk = howmany(r->ndesc, MTHM_DMA_CHUNK / r->bufsz);
	r->bufmem = mallocarray(r->nchunk, sizeof(*r->bufmem), M_MTHM,
	    M_WAITOK | M_ZERO);
	for (u_int i = 0; i < r->nchunk; i++) {
		error = mthm_bus_dma_alloc(sc, &r->bufmem[i], MTHM_DMA_CHUNK,
		    PAGE_SIZE);
		if (error != 0)
			return (error);
	}
	return (0);
}

int
mthm_rings_alloc(struct mthm_softc *sc)
{
	int error;

	for (u_int id = 0; id < MTHM_NRINGS; id++) {
		if ((error = mthm_ring_alloc(sc, id)) != 0) {
			mthm_bus_log(sc, "ring %s: no DMA memory: %d\n",
			    mthm_ring_cfg[id].name, error);
			mthm_rings_free(sc);
			return (error);
		}
	}
	if ((error = mthm_tx_alloc(sc)) != 0) {
		mthm_bus_log(sc, "no memory for the TX buffers: %d\n", error);
		mthm_rings_free(sc);
		return (error);
	}
	return (0);
}

void
mthm_rings_free(struct mthm_softc *sc)
{
	mthm_tx_free(sc);
	for (u_int id = MTHM_NRINGS; id > 0; id--)
		mthm_ring_free(sc, &sc->sc_ring[id - 1]);
}

static void
mthm_ring_program(struct mthm_softc *sc, struct mthm_ring *r)
{
	uint32_t base, size, cpu, dma;

	MTHM_ASSERT_LOCKED(sc);
	mthm_ring_scrub_all(sc, r);
	for (u_int i = 0; i < r->ndesc; i++) {
		r->desc[i].buf0 = 0;
		r->desc[i].ctrl = htole32(MTHM_DMA_CTL_DMA_DONE);
		r->desc[i].buf1 = 0;
		r->desc[i].info = 0;
	}
	mthm_bus_dma_sync(sc, &r->descmem,
	    MTHM_SYNC_PREREAD | MTHM_SYNC_PREWRITE);
	mthm_wr(sc, r->regs + MTHM_RING_CPU_IDX, 0);
	mthm_wr(sc, r->regs + MTHM_RING_DMA_IDX, 0);
	mthm_wr(sc, r->regs + MTHM_RING_DESC_BASE, (uint32_t)r->descmem.paddr);
	mthm_wr(sc, r->regs + MTHM_RING_SIZE, r->ndesc);

	base = mthm_rr(sc, r->regs + MTHM_RING_DESC_BASE);
	size = mthm_rr(sc, r->regs + MTHM_RING_SIZE);
	cpu = mthm_rr(sc, r->regs + MTHM_RING_CPU_IDX);
	dma = mthm_rr(sc, r->regs + MTHM_RING_DMA_IDX);
	if (base != (uint32_t)r->descmem.paddr || size != r->ndesc ||
	    cpu != 0 || dma != 0)
		mthm_bus_log(sc, "ring %s readback mismatch: base %#x "
		    "(wrote %#x) size %u (wrote %u) cpu %u dma %u\n", r->name,
		    base, (uint32_t)r->descmem.paddr, size, r->ndesc, cpu,
		    dma);
	else
		MTHM_DPRINTF(sc, MTHM_DBG_DMA, "ring %s at %#x: base %#x "
		    "size %u\n", r->name, r->regs, base, size);
	r->head = r->tail = dma < r->ndesc ? dma : 0;
	r->queued = 0;
	r->chain = false;
	r->frame_len = 0;
	r->frame_bad = false;
}

static void
mthm_rx_arm(struct mthm_softc *sc, struct mthm_ring *r, u_int i)
{
	struct mthm_desc *d = &r->desc[i];
	struct mthm_dmamem *m;
	uint32_t pa;

	(void)mthm_ring_buf(r, i, &m, &pa);
	mthm_bus_dma_sync(sc, m, MTHM_SYNC_PREREAD);
	d->buf0 = htole32(pa);
	d->buf1 = 0;
	d->info = 0;
	d->ctrl = htole32((uint32_t)r->bufsz << MTHM_DMA_CTL_SD_LEN0_SHIFT);
}

static void
mthm_rx_fill(struct mthm_softc *sc, struct mthm_ring *r)
{
	bool filled = false;

	MTHM_ASSERT_LOCKED(sc);
	while (r->queued < r->ndesc - 1) {
		mthm_rx_arm(sc, r, r->head);
		r->head = (r->head + 1) % r->ndesc;
		r->queued++;
		filled = true;
	}
	if (!filled)
		return;
	mthm_bus_dma_sync(sc, &r->descmem,
	    MTHM_SYNC_PREREAD | MTHM_SYNC_PREWRITE);
	mthm_wr(sc, r->regs + MTHM_RING_CPU_IDX, r->head);
}

static void
mthm_rx_cpu_idx_check(struct mthm_softc *sc, const char *when)
{
	MTHM_ASSERT_LOCKED(sc);
	for (u_int id = 0; id < MTHM_NRINGS; id++) {
		struct mthm_ring *r = &sc->sc_ring[id];
		uint32_t found, back;

		if (!r->rx)
			continue;
		found = mthm_rr(sc, r->regs + MTHM_RING_CPU_IDX);
		mthm_wr(sc, r->regs + MTHM_RING_CPU_IDX, r->head);
		back = mthm_rr(sc, r->regs + MTHM_RING_CPU_IDX);
		if (found == r->head && back == r->head)
			continue;
		mthm_bus_log(sc, "ring %s cpu_idx %u %s, rewrote %u, reads "
		    "%u\n", r->name, found, when, r->head, back);
	}
}

static void
mthm_dma_enable(struct mthm_softc *sc)
{
	for (u_int i = 0; i < nitems(mthm_prefetch); i++)
		mthm_wr(sc, mthm_prefetch[i].reg, mthm_prefetch[i].val);
	mthm_wr(sc, MTHM_WFDMA0_RST_DTX_PTR, 0xffffffff);
	mthm_wr(sc, MTHM_WFDMA0_RST_DRX_PTR, 0xffffffff);
	MTHM_LOCK(sc);
	mthm_rx_cpu_idx_check(sc, "after RST_DRX_PTR");
	MTHM_UNLOCK(sc);
	mthm_wr(sc, MTHM_WFDMA0_PRI_DLY_INT_CFG0, 0);
	mthm_set(sc, MTHM_WFDMA0_GLO_CFG, MTHM_GLO_CFG_SETUP);
	mthm_set(sc, MTHM_WFDMA0_GLO_CFG, MTHM_GLO_CFG_DMA_EN);
	mthm_set(sc, MTHM_UWFDMA0_GLO_CFG_EXT1, MTHM_GLO_CFG_EXT1_BIT28);
	mthm_set(sc, MTHM_WFDMA0_INT_RX_PRI, 0x0f00);
	mthm_set(sc, MTHM_WFDMA0_INT_TX_PRI, 0x7f00);
	mthm_set(sc, MTHM_WFDMA_DUMMY_CR, MTHM_WFDMA_NEED_REINIT);
	MTHM_LOCK(sc);
	mthm_rx_cpu_idx_check(sc, "after DMA enable");
	sc->sc_int_mask = MTHM_INT_ALL;
	sc->sc_intr_on = true;
	mthm_wr(sc, MTHM_WFDMA0_HOST_INT_ENA, sc->sc_int_mask);
	MTHM_UNLOCK(sc);
	mthm_set(sc, MTHM_MCU2HOST_SW_INT_ENA, MTHM_MCU_CMD_WAKE_RX_PCIE);
}

int
mthm_hw_up(struct mthm_softc *sc)
{
	int error;

	MTHM_SX_ASSERT(sc);
	mthm_bus_busmaster(sc, true);
	mthm_wr(sc, MTHM_PCIE_MAC_INT_ENABLE, 0xff);
	if ((error = mthm_dma_disable(sc, false)) != 0)
		return (error);
	MTHM_LOCK(sc);
	memset(&sc->sc_mcu, 0, sizeof(sc->sc_mcu));
	sc->sc_rx_logged = 0;
	sc->sc_assert_logged = false;
	sc->sc_diag_logged = false;
	for (u_int id = 0; id < MTHM_NRINGS; id++) {
		mthm_ring_program(sc, &sc->sc_ring[id]);
		if (id == MTHM_TXQ_DATA)
			mthm_wr(sc, MTHM_TX_RING_EXT_CTRL(0),
			    MTHM_PREFETCH(0, 0x4));
	}
	mthm_rx_fill(sc, &sc->sc_ring[MTHM_RXQ_MCU]);
	mthm_rx_fill(sc, &sc->sc_ring[MTHM_RXQ_DATA]);
	MTHM_UNLOCK(sc);
	mthm_dma_enable(sc);
	mthm_bus_log(sc, "DMA enabled, GLO_CFG %#x\n",
	    mthm_rr_fixed(sc, MTHM_WFDMA0_GLO_CFG));
	if ((error = mthm_mcu_power_on(sc)) != 0)
		return (error);
	if ((error = mthm_fw_load(sc)) != 0)
		return (error);
	if ((error = mthm_mcu_postboot(sc)) != 0)
		return (error);
	return (mthm_mac_start(sc));
}

static void
mthm_intr_off(struct mthm_softc *sc)
{
	MTHM_LOCK(sc);
	sc->sc_intr_on = false;
	sc->sc_int_mask = 0;
	mthm_wr(sc, MTHM_WFDMA0_HOST_INT_ENA, 0);
	MTHM_UNLOCK(sc);
}

static void
mthm_hw_quiesce(struct mthm_softc *sc, bool failed)
{
	mthm_wr(sc, MTHM_PCIE_MAC_INT_ENABLE, 0);
	(void)mthm_dma_disable(sc, true);
	mthm_bus_intr_drain(sc);
	if (sc->sc_fw_dirty) {
		(void)mthm_wfsys_reset(sc);
		mthm_wr(sc, MTHM_WFDMA0_HOST_INT_ENA, 0);
		sc->sc_fw_dirty = false;
	}
	mthm_mac_reset(sc, failed);
	mthm_bus_busmaster(sc, false);
	MTHM_LOCK(sc);
	for (u_int id = 0; id < MTHM_NRINGS; id++)
		mthm_ring_scrub_all(sc, &sc->sc_ring[id]);
	MTHM_UNLOCK(sc);
}

void
mthm_hw_stop(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	if (!sc->sc_drv_own)
		(void)mthm_drv_own(sc);
	mthm_intr_off(sc);
	mthm_hw_quiesce(sc, false);
}

void
mthm_hw_fail(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	mthm_intr_off(sc);
	if (!sc->sc_diag_logged)
		mthm_diag_log(sc);
	mthm_hw_quiesce(sc, true);
}

int
mthm_hw_release(struct mthm_softc *sc)
{
	MTHM_SX_ASSERT(sc);
	if (!sc->sc_drv_own)
		return (0);
	return (mthm_fw_own(sc));
}

static void
mthm_tx_publish(struct mthm_softc *sc, struct mthm_ring *r, uint32_t pa,
    size_t len)
{
	struct mthm_desc *d = &r->desc[r->head];

	d->buf0 = htole32(pa);
	d->buf1 = 0;
	d->info = 0;
	d->ctrl = htole32((uint32_t)len << MTHM_DMA_CTL_SD_LEN0_SHIFT |
	    MTHM_DMA_CTL_LAST_SEC0);
	mthm_bus_dma_sync(sc, &r->descmem,
	    MTHM_SYNC_PREREAD | MTHM_SYNC_PREWRITE);
	r->head = (r->head + 1) % r->ndesc;
	r->queued++;
	mthm_wr(sc, r->regs + MTHM_RING_CPU_IDX, r->head);
}

int
mthm_tx_enqueue(struct mthm_softc *sc, enum mthm_ring_id id, const void *data,
    size_t len)
{
	struct mthm_ring *r = &sc->sc_ring[id];
	struct mthm_dmamem *m;
	uint32_t pa;
	void *buf;

	MTHM_ASSERT_LOCKED(sc);
	if (!sc->sc_intr_on)
		return (ENXIO);
	if (r->bufsz == 0 || len == 0 || len > r->bufsz)
		return (EINVAL);
	if (r->queued + 1 >= r->ndesc - 1)
		return (ENOBUFS);
	buf = mthm_ring_buf(r, r->head, &m, &pa);
	memcpy(buf, data, len);
	mthm_bus_dma_sync(sc, m, MTHM_SYNC_PREWRITE);
	mthm_tx_publish(sc, r, pa, len);
	return (0);
}

void
mthm_tx_scrub_mark(struct mthm_softc *sc, enum mthm_ring_id id, u_int slot)
{
	struct mthm_ring *r = &sc->sc_ring[id];

	MTHM_ASSERT_LOCKED(sc);
	if (r->scrub != NULL && slot < r->ndesc)
		r->scrub[slot] = true;
}

int
mthm_tx_enqueue_buf(struct mthm_softc *sc, enum mthm_ring_id id, uint32_t pa,
    size_t len)
{
	struct mthm_ring *r = &sc->sc_ring[id];

	MTHM_ASSERT_LOCKED(sc);
	if (!sc->sc_intr_on)
		return (ENXIO);
	if (r->bufsz != 0 || len == 0 || len > MTHM_DMA_CTL_SD_LEN_MAX)
		return (EINVAL);
	if (r->queued + 1 >= r->ndesc - 1)
		return (ENOBUFS);
	mthm_tx_publish(sc, r, pa, len);
	return (0);
}

void
mthm_tx_complete(struct mthm_softc *sc, enum mthm_ring_id id)
{
	struct mthm_ring *r = &sc->sc_ring[id];
	struct mthm_dmamem *m;
	uint32_t dma, pa;
	bool freed = false;

	MTHM_ASSERT_LOCKED(sc);
	dma = mthm_rr(sc, r->regs + MTHM_RING_DMA_IDX);
	if (dma >= r->ndesc) {
		mthm_bus_log(sc, "ring %s dma_idx %u out of range\n", r->name,
		    dma);
		return;
	}
	while (r->queued > 0 && r->tail != dma) {
		if (r->bufsz != 0) {
			(void)mthm_ring_buf(r, r->tail, &m, &pa);
			mthm_bus_dma_sync(sc, m, MTHM_SYNC_POSTWRITE);
			if (r->scrub != NULL && r->scrub[r->tail])
				mthm_ring_scrub(sc, r, r->tail);
		}
		r->tail = (r->tail + 1) % r->ndesc;
		r->queued--;
		r->count++;
		freed = true;
	}
	if (freed)
		wakeup(r);
}

int
mthm_tx_wait(struct mthm_softc *sc, enum mthm_ring_id id, int deadline)
{
	struct mthm_ring *r = &sc->sc_ring[id];

	MTHM_ASSERT_LOCKED(sc);
	for (;;) {
		mthm_tx_complete(sc, id);
		if (r->queued + 1 < r->ndesc - 1)
			return (0);
		if (deadline - ticks <= 0)
			return (ETIMEDOUT);
		(void)mtx_sleep(r, &sc->sc_mtx, 0, "mthmtx", MAX(1, hz / 100));
	}
}

static void
mthm_rx_chain(struct mthm_softc *sc, struct mthm_ring *r, const uint8_t *buf,
    u_int len, bool last)
{
	if (r->frame == NULL || len > r->bufsz ||
	    r->frame_len + len > MTHM_MCU_EVT_MAX)
		r->frame_bad = true;
	if (!r->frame_bad) {
		memcpy(r->frame + r->frame_len, buf, len);
		r->frame_len += len;
	}
	r->chain = !last;
	if (!last)
		return;
	if (r->frame_bad) {
		sc->sc_stats.rx_chain++;
		mthm_rx_unit_drop(sc);
	} else {
		r->count++;
		mthm_rx_packet(sc, r->frame, r->frame_len);
	}
	r->frame_len = 0;
	r->frame_bad = false;
}

static bool
mthm_rx_ready(struct mthm_softc *sc, struct mthm_ring *r)
{
	MTHM_ASSERT_LOCKED(sc);
	mthm_bus_dma_sync(sc, &r->descmem,
	    MTHM_SYNC_POSTREAD | MTHM_SYNC_POSTWRITE);
	return (r->queued > 0 &&
	    (le32toh(r->desc[r->tail].ctrl) & MTHM_DMA_CTL_DMA_DONE) != 0);
}

static void
mthm_rx_process(struct mthm_softc *sc, struct mthm_ring *r)
{
	struct mthm_dmamem *m;
	uint32_t ctrl, pa;
	const uint8_t *buf;
	u_int len, n;
	bool last;

	MTHM_ASSERT_LOCKED(sc);
	for (n = 0; n < MTHM_RX_BUDGET && mthm_rx_ready(sc, r); n++) {
		if (n != 0 && n % MTHM_RX_BATCH == 0)
			mthm_rx_fill(sc, r);
		ctrl = le32toh(r->desc[r->tail].ctrl);
		len = (ctrl & MTHM_DMA_CTL_SD_LEN0) >>
		    MTHM_DMA_CTL_SD_LEN0_SHIFT;
		last = (ctrl & MTHM_DMA_CTL_LAST_SEC0) != 0;
		buf = mthm_ring_buf(r, r->tail, &m, &pa);
		mthm_bus_dma_sync(sc, m, MTHM_SYNC_POSTREAD);
		if (r->chain || !last) {
			mthm_rx_chain(sc, r, buf, len, last);
		} else if (len > r->bufsz) {
			sc->sc_stats.rx_drop++;
			mthm_rx_unit_drop(sc);
		} else {
			r->count++;
			mthm_rx_packet(sc, buf, len);
		}
		r->tail = (r->tail + 1) % r->ndesc;
		r->queued--;
	}
	mthm_rx_fill(sc, r);
}

bool
mthm_intr_mask(struct mthm_softc *sc, bool shared)
{
	uint32_t ena;

	if (!sc->sc_intr_on)
		return (false);
	if (shared) {
		ena = mthm_bus_read_4(sc, MTHM_WFDMA0_HOST_INT_ENA);
		if ((mthm_bus_read_4(sc, MTHM_WFDMA0_HOST_INT_STA) & ena) == 0)
			return (false);
	}
	mthm_bus_write_4(sc, MTHM_WFDMA0_HOST_INT_ENA, 0);
	sc->sc_stats.intr++;
	return (true);
}

bool
mthm_intr(struct mthm_softc *sc)
{
	uint32_t intr, sw, mask, pend = 0;

	MTHM_LOCK(sc);
	if (!sc->sc_intr_on) {
		MTHM_UNLOCK(sc);
		return (false);
	}
	sc->sc_stats.intr_pass++;
	mthm_wr(sc, MTHM_WFDMA0_HOST_INT_ENA, 0);
	intr = mthm_rr(sc, MTHM_WFDMA0_HOST_INT_STA) & sc->sc_int_mask;
	mthm_wr(sc, MTHM_WFDMA0_HOST_INT_STA, intr);
	if ((intr & MTHM_INT_MCU_CMD) != 0) {
		sw = mthm_rr(sc, MTHM_MCU_CMD);
		mthm_wr(sc, MTHM_MCU_CMD, sw);
		sc->sc_stats.mcu2host++;
		if ((sw & MTHM_MCU_CMD_WAKE_RX_PCIE) != 0)
			intr |= MTHM_INT_RX_DATA;
	}
	intr |= sc->sc_rx_pend;
	mask = intr & MTHM_INT_RX_ALL;
	if ((intr & MTHM_INT_TX_MCU_GROUP) != 0)
		mask |= MTHM_INT_TX_MCU_GROUP;
	sc->sc_int_mask &= ~mask;
	mthm_wr(sc, MTHM_WFDMA0_HOST_INT_ENA, sc->sc_int_mask);
	MTHM_DPRINTF(sc, MTHM_DBG_INTR, "intr %08x soft mask %08x\n", intr,
	    sc->sc_int_mask);

	if ((intr & MTHM_INT_TX_MCU_GROUP) != 0) {
		mthm_tx_complete(sc, MTHM_TXQ_MCU);
		mthm_tx_complete(sc, MTHM_TXQ_FWDL);
	}
	if ((intr & MTHM_INT_TX_DATA) != 0)
		mthm_tx_complete(sc, MTHM_TXQ_DATA);
	if ((intr & MTHM_INT_RX_MCU) != 0)
		mthm_rx_process(sc, &sc->sc_ring[MTHM_RXQ_MCU]);
	if ((intr & MTHM_INT_RX_DATA) != 0)
		mthm_rx_process(sc, &sc->sc_ring[MTHM_RXQ_DATA]);
	if (mask != 0) {
		sc->sc_int_mask |= mask;
		mthm_wr(sc, MTHM_WFDMA0_HOST_INT_ENA, sc->sc_int_mask);
	}
	if (mthm_rx_ready(sc, &sc->sc_ring[MTHM_RXQ_MCU]))
		pend |= MTHM_INT_RX_MCU;
	if (mthm_rx_ready(sc, &sc->sc_ring[MTHM_RXQ_DATA]))
		pend |= MTHM_INT_RX_DATA;
	sc->sc_rx_pend = pend;
	MTHM_UNLOCK(sc);
	return (pend != 0);
}

void
mthm_diag(struct mthm_softc *sc, struct sbuf *sb)
{
	MTHM_ASSERT_LOCKED(sc);
	sbuf_printf(sb, "state %s HOST_INT_STA %#x HOST_INT_ENA %#x "
	    "soft %#x MCU_CMD %#x\n", mthm_chip_state_name(sc),
	    mthm_rr_fixed(sc, MTHM_WFDMA0_HOST_INT_STA),
	    mthm_rr_fixed(sc, MTHM_WFDMA0_HOST_INT_ENA), sc->sc_int_mask,
	    mthm_rr_fixed(sc, MTHM_MCU_CMD));
	sbuf_printf(sb, "LPCTL %#x CONN_ON_MISC %#x GLO_CFG %#x mcu seq %u "
	    "wait %u\n", mthm_rr_fixed(sc, MTHM_CONN_ON_LPCTL),
	    mthm_rr_fixed(sc, MTHM_CONN_ON_MISC),
	    mthm_rr_fixed(sc, MTHM_WFDMA0_GLO_CFG), sc->sc_mcu.seq,
	    sc->sc_mcu.wait_seq);
	sbuf_printf(sb, "mcu %s, vif %s, scan state %u seq %u, %ju unsolicited "
	    "events, last eid 0x%02x\n", sc->sc_mcu.dead ? "dead" : "ok",
	    sc->sc_vif.active ? "active" : "none", sc->sc_scan.state,
	    sc->sc_scan.seq, (uintmax_t)sc->sc_ev_count, sc->sc_ev_last);
	for (u_int id = 0; id < MTHM_NRINGS; id++) {
		struct mthm_ring *r = &sc->sc_ring[id];

		if (r->desc == NULL)
			continue;
		sbuf_printf(sb, "%s cpu %u dma %u head %u tail %u queued %u\n",
		    r->name,
		    mthm_rr_fixed(sc, r->regs + MTHM_RING_CPU_IDX),
		    mthm_rr_fixed(sc, r->regs + MTHM_RING_DMA_IDX), r->head,
		    r->tail, r->queued);
	}
	mthm_mac_diag(sc, sb);
	mthm_tx_diag(sc, sb);
}

void
mthm_diag_log(struct mthm_softc *sc)
{
	struct sbuf sb;
	char *p, *line;

	MTHM_SX_ASSERT(sc);
	sc->sc_diag_logged = true;
	sbuf_new(&sb, sc->sc_diag, sizeof(sc->sc_diag), SBUF_FIXEDLEN);
	MTHM_LOCK(sc);
	mthm_diag(sc, &sb);
	MTHM_UNLOCK(sc);
	(void)sbuf_finish(&sb);
	p = sbuf_data(&sb);
	while ((line = strsep(&p, "\n")) != NULL) {
		if (*line != '\0')
			mthm_bus_log(sc, "diag: %s\n", line);
	}
	sbuf_delete(&sb);
}
