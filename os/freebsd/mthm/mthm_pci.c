/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/eventhandler.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/module.h>
#include <sys/priority.h>
#include <sys/rman.h>
#include <sys/sbuf.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/taskqueue.h>

#include <machine/bus.h>
#include <machine/resource.h>
#include <machine/stdarg.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/ethernet.h>

#include <net80211/ieee80211_var.h>

#include <dev/pci/pcireg.h>
#include <dev/pci/pcivar.h>

#include "drivers/mthm/wifi/mthm.h"
#include "os/freebsd/mthm/mthm_pci.h"

MALLOC_DEFINE(M_MTHM, "mthm", "mthm driver");

struct mthm_pci_dma {
	bus_dma_tag_t	tag;
	bus_dmamap_t	map;
	bool		loaded;
};

#define	MTHM_FW_PATCH	"mtfm7925fw"
#define	MTHM_FW_RAM	"mtfm7925ram"

static const struct mthm_pci_id {
	uint16_t	 vendor;
	uint16_t	 device;
	const char	*desc;
} mthm_pci_ids[] = {
	{ 0x14c3, 0x7925, "MediaTek MT7925 Wi-Fi" },
	{ 0x14c3, 0x0717, "MediaTek MT7925 Wi-Fi" },
};

static int	mthm_pci_detach(device_t);

uint32_t
mthm_bus_read_4(struct mthm_softc *sc, uint32_t o)
{
	return (bus_read_4(MTHM_BUS(sc)->mem, o));
}

void
mthm_bus_write_4(struct mthm_softc *sc, uint32_t o, uint32_t v)
{
	bus_write_4(MTHM_BUS(sc)->mem, o, v);
}

static void
mthm_pci_dma_cb(void *arg, bus_dma_segment_t *segs, int nseg, int error)
{
	if (error == 0 && nseg == 1)
		*(bus_addr_t *)arg = segs[0].ds_addr;
}

int
mthm_bus_dma_alloc(struct mthm_softc *sc, struct mthm_dmamem *m, size_t size,
    size_t align)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct mthm_pci_dma *d;
	bus_addr_t pa = 0;
	int error;

	d = malloc(sizeof(*d), M_MTHM, M_WAITOK | M_ZERO);
	m->cookie = d;
	error = bus_dma_tag_create(bus_get_dma_tag(b->dev), align, 0,
	    BUS_SPACE_MAXADDR_32BIT, BUS_SPACE_MAXADDR, NULL, NULL, size, 1,
	    size, 0, NULL, NULL, &d->tag);
	if (error != 0)
		goto fail;
	error = bus_dmamem_alloc(d->tag, &m->va,
	    BUS_DMA_WAITOK | BUS_DMA_ZERO | BUS_DMA_COHERENT, &d->map);
	if (error != 0) {
		m->va = NULL;
		goto fail;
	}
	error = bus_dmamap_load(d->tag, d->map, m->va, size, mthm_pci_dma_cb,
	    &pa, BUS_DMA_NOWAIT);
	if (error != 0)
		goto fail;
	d->loaded = true;
	if (pa == 0 || (uint64_t)pa + size > (uint64_t)1 << 32) {
		error = EFBIG;
		goto fail;
	}
	m->paddr = pa;
	return (0);

fail:
	mthm_bus_dma_free(sc, m);
	return (error);
}

void
mthm_bus_dma_free(struct mthm_softc *sc __unused, struct mthm_dmamem *m)
{
	struct mthm_pci_dma *d = m->cookie;

	if (d == NULL)
		return;
	if (d->loaded)
		bus_dmamap_unload(d->tag, d->map);
	if (m->va != NULL)
		bus_dmamem_free(d->tag, m->va, d->map);
	if (d->tag != NULL)
		bus_dma_tag_destroy(d->tag);
	free(d, M_MTHM);
	memset(m, 0, sizeof(*m));
}

void
mthm_bus_dma_sync(struct mthm_softc *sc __unused, struct mthm_dmamem *m,
    int ops)
{
	struct mthm_pci_dma *d = m->cookie;
	bus_dmasync_op_t op = 0;

	if ((ops & MTHM_SYNC_PREREAD) != 0)
		op |= BUS_DMASYNC_PREREAD;
	if ((ops & MTHM_SYNC_POSTREAD) != 0)
		op |= BUS_DMASYNC_POSTREAD;
	if ((ops & MTHM_SYNC_PREWRITE) != 0)
		op |= BUS_DMASYNC_PREWRITE;
	if ((ops & MTHM_SYNC_POSTWRITE) != 0)
		op |= BUS_DMASYNC_POSTWRITE;
	bus_dmamap_sync(d->tag, d->map, op);
}

void
mthm_bus_pause(struct mthm_softc *sc __unused, u_int ms)
{
	pause_sbt("mthmp", mstosbt(ms), 0, 0);
}

void
mthm_bus_intr_drain(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b->tq != NULL)
		taskqueue_drain(b->tq, &b->intr_task);
}

static void
mthm_pci_fw_put(struct mthm_pci *b)
{
	if (b->fw_ram != NULL)
		firmware_put(b->fw_ram, FIRMWARE_UNLOAD);
	if (b->fw_patch != NULL)
		firmware_put(b->fw_patch, FIRMWARE_UNLOAD);
	b->fw_ram = NULL;
	b->fw_patch = NULL;
}

int
mthm_bus_fw_get(struct mthm_softc *sc, struct mthm_fwimg *patch,
    struct mthm_fwimg *ram)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b->fw_patch == NULL)
		b->fw_patch = firmware_get_flags(MTHM_FW_PATCH,
		    FIRMWARE_GET_NOWARN);
	if (b->fw_patch != NULL && b->fw_ram == NULL)
		b->fw_ram = firmware_get_flags(MTHM_FW_RAM,
		    FIRMWARE_GET_NOWARN);
	if (b->fw_ram == NULL) {
		device_printf(b->dev, "firmware image %s not found in mtfm7925fw\n",
		    b->fw_patch == NULL ? MTHM_FW_PATCH : MTHM_FW_RAM);
		mthm_pci_fw_put(b);
		return (ENOENT);
	}
	patch->data = b->fw_patch->data;
	patch->size = b->fw_patch->datasize;
	ram->data = b->fw_ram->data;
	ram->size = b->fw_ram->datasize;
	return (0);
}

void
mthm_bus_log(struct mthm_softc *sc, const char *fmt, ...)
{
	char buf[192];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	device_printf(MTHM_BUS(sc)->dev, "%s", buf);
}

void
mthm_bus_event_kick(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b->evtq != NULL)
		taskqueue_enqueue(b->evtq, &b->event_task);
}

static void
mthm_pci_timer(struct mthm_softc *sc, struct timeout_task *t, u_int ms)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b->evtq == NULL)
		return;
	if (ms == 0)
		(void)taskqueue_cancel_timeout(b->evtq, t, NULL);
	else
		(void)taskqueue_enqueue_timeout(b->evtq, t,
		    MAX(1, howmany(ms * hz, 1000)));
}

void
mthm_bus_scan_timer(struct mthm_softc *sc, u_int ms)
{
	mthm_pci_timer(sc, &MTHM_BUS(sc)->scan_task, ms);
}

void
mthm_bus_roc_timer(struct mthm_softc *sc, u_int ms)
{
	mthm_pci_timer(sc, &MTHM_BUS(sc)->roc_task, ms);
}

void
mthm_bus_tx_timer(struct mthm_softc *sc, u_int ms)
{
	mthm_pci_timer(sc, &MTHM_BUS(sc)->tx_task, ms);
}

void
mthm_pci_scan_sync(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b->evtq == NULL)
		return;
	if (taskqueue_cancel_timeout(b->evtq, &b->scan_task, NULL) != 0)
		(void)taskqueue_drain_timeout(b->evtq, &b->scan_task);
	taskqueue_drain(b->evtq, &b->event_task);
}

void
mthm_pci_intr_kick(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b->tq != NULL)
		taskqueue_enqueue(b->tq, &b->intr_task);
}

static int
mthm_pci_filter(void *arg)
{
	struct mthm_softc *sc = arg;
	struct mthm_pci *b = MTHM_BUS(sc);

	if (!mthm_intr_mask(sc, !b->msi))
		return (FILTER_STRAY);
	taskqueue_enqueue(b->tq, &b->intr_task);
	return (FILTER_HANDLED);
}

static void
mthm_pci_intr_task(void *arg, int pending __unused)
{
	struct mthm_softc *sc = arg;
	struct mthm_pci *b = MTHM_BUS(sc);

	if (mthm_intr(sc))
		taskqueue_enqueue(b->tq, &b->intr_task);
	mthm_net80211_rx_flush(sc);
	mthm_net80211_tx_flush(sc);
	mthm_net80211_start(sc);
}

static void
mthm_pci_event_task(void *arg, int pending __unused)
{
	mthm_event_task(arg);
	mthm_net80211_start(arg);
	mthm_net80211_tx_flush(arg);
}

static void
mthm_pci_scan_task(void *arg, int pending __unused)
{
	mthm_scan_timeout(arg);
}

static void
mthm_pci_roc_task(void *arg, int pending __unused)
{
	mthm_roc_timeout(arg);
}

static void
mthm_pci_tx_task(void *arg, int pending __unused)
{
	mthm_tx_watchdog(arg);
	mthm_net80211_tx_flush(arg);
}

static bool
mthm_pci_has_pcie(device_t dev)
{
	int off;

	return (pci_find_cap(dev, PCIY_EXPRESS, &off) == 0);
}

static void
mthm_pci_aspm_disable(struct mthm_pci *b)
{
	device_t pcib = device_get_parent(device_get_parent(b->dev));

	if (!mthm_pci_has_pcie(b->dev))
		return;
	b->aspm_dev = pcie_adjust_config(b->dev, PCIER_LINK_CTL,
	    PCIEM_LINK_CTL_ASPMC, 0, 2) & PCIEM_LINK_CTL_ASPMC;
	if (pcib != NULL &&
	    device_get_devclass(device_get_parent(pcib)) ==
	    devclass_find("pci") && mthm_pci_has_pcie(pcib)) {
		b->bridge = pcib;
		b->aspm_bridge = pcie_adjust_config(pcib, PCIER_LINK_CTL,
		    PCIEM_LINK_CTL_ASPMC, 0, 2) & PCIEM_LINK_CTL_ASPMC;
	}
	b->aspm_saved = true;
	device_printf(b->dev, "ASPM off, was %#x (bridge %#x)\n", b->aspm_dev,
	    b->aspm_bridge);
}

static void
mthm_pci_aspm_restore(struct mthm_pci *b)
{
	if (!b->aspm_saved)
		return;
	if (b->bridge != NULL)
		(void)pcie_adjust_config(b->bridge, PCIER_LINK_CTL,
		    PCIEM_LINK_CTL_ASPMC, b->aspm_bridge, 2);
	(void)pcie_adjust_config(b->dev, PCIER_LINK_CTL, PCIEM_LINK_CTL_ASPMC,
	    b->aspm_dev, 2);
	b->aspm_saved = false;
}

void
mthm_bus_busmaster(struct mthm_softc *sc, bool on)
{
	struct mthm_pci *b = MTHM_BUS(sc);

	if (on == b->busmaster)
		return;
	if (on)
		pci_enable_busmaster(b->dev);
	else
		pci_disable_busmaster(b->dev);
	b->busmaster = on;
}

int
mthm_pci_bringup(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	int error = 0;

	MTHM_SX_ASSERT(sc);
	if (!b->ready || b->shutdown || b->suspending)
		return (ENXIO);
	if (mthm_chip_state(sc) == MTHM_CHIP_DEAD)
		error = mthm_chip_event(sc, MTHM_CHIP_RECOVER);
	if (error == 0 && mthm_chip_state(sc) == MTHM_CHIP_DOWN)
		error = mthm_chip_event(sc, MTHM_CHIP_START);
	if (error == 0)
		return (mthm_chip_state(sc) == MTHM_CHIP_UP ? 0 : ENXIO);
	if (mthm_chip_state(sc) != MTHM_CHIP_DEAD)
		(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
	device_printf(b->dev, "bring-up failed: %d\n", error);
	return (error);
}

static void
mthm_pci_start(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	bool up;
	int error;

	MTHM_SX_LOCK(sc);
	if (b->start_pending && !b->shutdown && !b->suspending &&
	    mthm_chip_state(sc) != MTHM_CHIP_SUSPENDED) {
		b->start_pending = false;
		error = mthm_pci_bringup(sc);
		MTHM_LOCK(sc);
		b->start_error = error;
		MTHM_UNLOCK(sc);
	}
	up = mthm_chip_state(sc) == MTHM_CHIP_UP;
	MTHM_SX_UNLOCK(sc);
	if (up)
		mthm_net80211_attach(sc);
}

static void
mthm_pci_start_task(void *arg, int pending)
{
	struct mthm_softc *sc = arg;
	struct mthm_pci *b = MTHM_BUS(sc);

	mthm_pci_start(sc);
	MTHM_LOCK(sc);
	b->starting -= pending;
	MTHM_UNLOCK(sc);
}

static bool
mthm_pci_start_queue(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	bool ok;

	MTHM_LOCK(sc);
	ok = !b->detaching;
	if (ok)
		b->starting++;
	MTHM_UNLOCK(sc);
	if (ok)
		taskqueue_enqueue(b->evtq, &b->start_task);
	return (ok);
}

static void
mthm_pci_mountroot(void *arg)
{
	(void)mthm_pci_start_queue(arg);
}

static int
mthm_pci_sysctl_state(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;

	return (sysctl_handle_string(oidp,
	    __DECONST(char *, mthm_chip_state_name(sc)), 0, req));
}

static int
mthm_pci_sysctl_chip(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	char buf[32];

	snprintf(buf, sizeof(buf), "0x%04x rev 0x%04x", sc->sc_chipid,
	    sc->sc_chiprev);
	return (sysctl_handle_string(oidp, buf, 0, req));
}

static int
mthm_pci_sysctl_irq_mode(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	struct mthm_pci *b = MTHM_BUS(sc);

	return (sysctl_handle_string(oidp, __DECONST(char *,
	    b->irq == NULL ? "none" : b->msi ? "msi" : "intx"), 0, req));
}

static int
mthm_pci_sysctl_fw_version(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	struct mthm_fwinfo info, *fi = &info;
	struct mthm_caps caps, *c = &caps;
	char buf[192];
	struct sbuf sb;

	MTHM_LOCK(sc);
	info = sc->sc_fwinfo;
	caps = sc->sc_caps;
	MTHM_UNLOCK(sc);
	sbuf_new(&sb, buf, sizeof(buf), SBUF_FIXEDLEN);
	if (fi->ram_regions == 0)
		sbuf_cat(&sb, "none");
	else
		sbuf_printf(&sb, "ram %s build %s, patch build %s %s hw/sw "
		    "%#x", fi->ram_ver, fi->ram_build, fi->patch_build,
		    fi->patch_platform, fi->patch_hw_sw_ver);
	if (c->hw_ver_len != 0)
		sbuf_printf(&sb, ", chip hw_ver %*D", c->hw_ver_len, c->hw_ver,
		    "");
	if (c->sw_ver_len != 0)
		sbuf_printf(&sb, ", chip sw_ver %*D", c->sw_ver_len, c->sw_ver,
		    "");
	(void)sbuf_finish(&sb);
	return (sysctl_handle_string(oidp, sbuf_data(&sb), 0, req));
}

static int
mthm_pci_sysctl_address(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	struct mthm_caps caps;
	char buf[24];

	MTHM_LOCK(sc);
	caps = sc->sc_caps;
	MTHM_UNLOCK(sc);
	if (!caps.valid)
		strlcpy(buf, "unknown", sizeof(buf));
	else
		snprintf(buf, sizeof(buf), "%6D", caps.macaddr, ":");
	return (sysctl_handle_string(oidp, buf, 0, req));
}

static int
mthm_pci_sysctl_caps(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	struct mthm_caps caps, *c = &caps;
	struct mthm_phy_cap *p = &c->phy;
	char buf[160];

	MTHM_LOCK(sc);
	caps = sc->sc_caps;
	MTHM_UNLOCK(sc);
	if (!c->valid)
		strlcpy(buf, "unknown", sizeof(buf));
	else
		snprintf(buf, sizeof(buf), "bands%s%s%s nss %u max_bw %u "
		    "dbdc %u ht %u vht %u he %u eht %u ldpc %u/%u stbc %u/%u "
		    "chip_cap %#jx", (p->hw_path & MTHM_PHY_PATH_2G) != 0 ?
		    " 2.4" : "", (p->hw_path & MTHM_PHY_PATH_5G) != 0 ?
		    " 5" : "", c->has_6g ? " 6" : "", p->nss, p->max_bw,
		    p->dbdc, p->ht, p->vht, p->he, p->eht, p->tx_ldpc,
		    p->rx_ldpc, p->tx_stbc, p->rx_stbc, (uintmax_t)c->chip_cap);
	return (sysctl_handle_string(oidp, buf, 0, req));
}

static int
mthm_pci_sysctl_diag(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	struct sbuf sb;
	char *buf;
	int error;

	buf = malloc(MTHM_DIAG_SIZE, M_MTHM, M_WAITOK);
	sbuf_new(&sb, buf, MTHM_DIAG_SIZE, SBUF_FIXEDLEN);
	MTHM_LOCK(sc);
	mthm_diag(sc, &sb);
	MTHM_UNLOCK(sc);
	(void)sbuf_finish(&sb);
	error = SYSCTL_OUT(req, sbuf_data(&sb), sbuf_len(&sb) + 1);
	sbuf_delete(&sb);
	free(buf, M_MTHM);
	return (error);
}

static int
mthm_pci_sysctl_rx_types(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	char buf[256];
	struct sbuf sb;

	sbuf_new(&sb, buf, sizeof(buf), SBUF_FIXEDLEN);
	MTHM_LOCK(sc);
	mthm_rx_types(sc, &sb);
	MTHM_UNLOCK(sc);
	(void)sbuf_finish(&sb);
	return (sysctl_handle_string(oidp, sbuf_data(&sb), 0, req));
}

static int
mthm_pci_sysctl_net80211(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	char buf[320];
	struct sbuf sb;

	sbuf_new(&sb, buf, sizeof(buf), SBUF_FIXEDLEN);
	mthm_net80211_stats(sc, &sb);
	(void)sbuf_finish(&sb);
	return (sysctl_handle_string(oidp, sbuf_data(&sb), 0, req));
}

static int
mthm_pci_sysctl_scan(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	struct mthm_pci *b = MTHM_BUS(sc);
	struct mthm_scan_req *sr;
	int error, val;

	MTHM_LOCK(sc);
	val = sc->sc_scan.state != MTHM_SCAN_IDLE;
	MTHM_UNLOCK(sc);
	error = sysctl_handle_int(oidp, &val, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	if (b->net_attached)
		return (EBUSY);
	sr = malloc(sizeof(*sr), M_MTHM, M_WAITOK);
	mthm_scan_all(sr);
	MTHM_SX_LOCK(sc);
	error = val != 0 ? mthm_scan_start(sc, sr) :
	    mthm_scan_cancel(sc, MTHM_SCAN_OWNER_RAW);
	MTHM_SX_UNLOCK(sc);
	free(sr, M_MTHM);
	return (error);
}

static int
mthm_pci_sysctl_scan_last(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	char buf[192];
	struct sbuf sb;

	sbuf_new(&sb, buf, sizeof(buf), SBUF_FIXEDLEN);
	MTHM_LOCK(sc);
	mthm_scan_last(sc, &sb);
	MTHM_UNLOCK(sc);
	(void)sbuf_finish(&sb);
	return (sysctl_handle_string(oidp, sbuf_data(&sb), 0, req));
}

static int
mthm_pci_sysctl_restart(SYSCTL_HANDLER_ARGS)
{
	struct mthm_softc *sc = arg1;
	struct mthm_pci *b = MTHM_BUS(sc);
	int error, val = 0;

	error = sysctl_handle_int(oidp, &val, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	if (val == 0)
		return (0);
	if (!b->ready)
		return (EOPNOTSUPP);
	MTHM_SX_LOCK(sc);
	if (mthm_chip_state(sc) == MTHM_CHIP_UP) {
		if (sc->sc_vif.active) {
			MTHM_SX_UNLOCK(sc);
			return (EBUSY);
		}
		(void)mthm_chip_event(sc, MTHM_CHIP_STOP);
	}
	b->start_pending = true;
	MTHM_SX_UNLOCK(sc);
	return (mthm_pci_start_queue(sc) ? 0 : EBUSY);
}

static void
mthm_pci_sysctl_tx(struct mthm_softc *sc, struct sysctl_oid_list *s)
{
	static const char *const qname[MTHM_TXQ_STATS] = {
		"bk", "be", "vi", "vo", "mgmt"
	};
	struct sysctl_ctx_list *ctx = &MTHM_BUS(sc)->sysctl_ctx;
	struct mthm_stats *st = &sc->sc_stats;
	const struct {
		const char	*name;
		uint64_t	*val;
		const char	*desc;
	} stats[] = {
		{ "tx_ok", &st->tx_ok, "Frames the chip released as sent" },
		{ "tx_fail", &st->tx_fail,
		    "Frames failed: TX-free, TX status, timeout or chip stop" },
		{ "tx_late", &st->tx_late,
		    "Frames whose token the chip did not release in time" },
		{ "tx_free", &st->tx_free, "TX-free notifications" },
		{ "tx_free_bad", &st->tx_free_bad,
		    "TX-free notifications refused whole: length, version or "
		    "id count" },
		{ "tx_free_stale", &st->tx_free_stale,
		    "TX-free tokens that were not in flight" },
		{ "tx_qfull", &st->tx_qfull,
		    "Frames refused, send queue full" },
		{ "tx_ring_full", &st->tx_ring_full,
		    "Sends put off, TX ring 0 full" },
		{ "tx_no_token", &st->tx_no_token,
		    "Sends put off, no token free" },
		{ "tx_toobig", &st->tx_toobig,
		    "Frames longer than a TX buffer" },
		{ "tx_drop", &st->tx_drop, "Frames the TXD cannot describe" },
		{ "txs", &st->txs, "TX status records" },
		{ "txs_ok", &st->txs_ok, "TX status: acknowledged" },
		{ "txs_fail", &st->txs_fail, "TX status: not acknowledged" },
		{ "txs_stale", &st->txs_stale,
		    "TX status records for no frame in flight" },
		{ "txs_orphan", &st->txs_orphan,
		    "TX status records after their frame was released" },
		{ "roc_grant", &st->roc_grant, "Channel grants" },
		{ "roc_timeout", &st->roc_timeout,
		    "Channel requests not granted in time" },
		{ "roc_abort", &st->roc_abort, "Channels given back" },
		{ "roc_expire", &st->roc_expire,
		    "Channels given back at the end of the grant" },
		{ "roc_stale", &st->roc_stale, "Grants nobody waited for" },
		{ "ev_bcn_loss", &st->ev_bcn_loss, "Beacon loss events" },
		{ "join", &st->join, "Joins started" },
		{ "join_run", &st->join_run, "Associations completed" },
		{ "join_leave", &st->join_leave, "BSSs left" },
		{ "key_set", &st->key_set, "Keys installed in the firmware" },
		{ "key_del", &st->key_del, "Keys removed from the firmware" },
		{ "rx_decrypted", &st->rx_decrypted,
		    "Frames decrypted by the hardware" },
		{ "rx_dec_nokey", &st->rx_dec_nokey,
		    "Frames marked decrypted with no hardware key" },
		{ "rx_sw_protected", &st->rx_sw_protected,
		    "Software crypto: protected data frames left to net80211" },
		{ "rx_undecrypted", &st->rx_undecrypted,
		    "Protected frames the hardware did not decrypt, dropped" },
		{ "rx_replay", &st->rx_replay, "Frames dropped for their PN" },
		{ "rx_nopn", &st->rx_nopn,
		    "Decrypted frames that came without a PN" },
	};
	char name[32];

	for (u_int i = 0; i < MTHM_TXQ_STATS; i++) {
		snprintf(name, sizeof(name), "tx_%s", qname[i]);
		SYSCTL_ADD_U64(ctx, s, OID_AUTO, name, CTLFLAG_RD,
		    &st->tx_q[i], 0, "Frames sent on this queue");
	}
	for (u_int i = 0; i < nitems(stats); i++)
		SYSCTL_ADD_U64(ctx, s, OID_AUTO, stats[i].name, CTLFLAG_RD,
		    stats[i].val, 0, stats[i].desc);
	for (u_int i = 0; i < MTHM_JOIN_NFAIL; i++) {
		snprintf(name, sizeof(name), "join_fail_%s",
		    mthm_join_fail_name[i]);
		SYSCTL_ADD_U64(ctx, s, OID_AUTO, name, CTLFLAG_RD,
		    &st->join_fail[i], 0, "Joins that failed at this step");
	}
	SYSCTL_ADD_UINT(ctx, s, OID_AUTO, "tx_tokens", CTLFLAG_RD,
	    &sc->sc_tx.inuse, 0, "Tokens in flight");
	SYSCTL_ADD_UINT(ctx, s, OID_AUTO, "tx_tokens_max", CTLFLAG_RD,
	    &sc->sc_tx.hiwat, 0, "Most tokens in flight at once");
}

static void
mthm_pci_sysctl_attach(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	struct sysctl_ctx_list *ctx = &b->sysctl_ctx;
	struct sysctl_oid_list *top =
	    SYSCTL_CHILDREN(device_get_sysctl_tree(b->dev));
	struct sysctl_oid_list *s;
	struct mthm_stats *st = &sc->sc_stats;
	char name[32];

	sysctl_ctx_init(ctx);
	b->sysctl_up = true;
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "state",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_state, "A", "Chip state");
	if (sc->sc_coex.chip != NULL)
		kwx_coex_sysctl_attach(ctx, device_get_sysctl_tree(b->dev),
		    kwx_chip_coex(sc->sc_coex.chip));
	SYSCTL_ADD_INT(ctx, top, OID_AUTO, "start_error", CTLFLAG_RD,
	    &b->start_error, 0, "Result of the last deferred start");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "chip",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_chip, "A", "Chip id and revision");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "irq_mode",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_irq_mode, "A", "Interrupt type");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "diag",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_diag, "A",
	    "Interrupt, ownership and ring index registers, join, ROC and TX "
	    "state");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "fw_version",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_fw_version, "A", "Firmware versions and builds");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "address",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_address, "A", "MAC address from the firmware");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "caps",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_caps, "A", "PHY capability from the firmware");
	SYSCTL_ADD_U32(ctx, top, OID_AUTO, "debug", CTLFLAG_RW, &sc->sc_debug,
	    0, "Debug mask: 1 registers, 2 MCU, 4 interrupts, 8 DMA, "
	    "16 firmware, 32 RX, 64 scan, 128 MAC commands, 256 TX, "
	    "512 TX status, 1024 ROC, 2048 keys");
	SYSCTL_ADD_BOOL(ctx, top, OID_AUTO, "hwcrypto", CTLFLAG_RD,
	    &sc->sc_hwcrypto, 0, "CCMP in the firmware (hw.mthm.hwcrypto)");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "restart",
	    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_restart, "I",
	    "Write 1 to start the chip again, also from dead");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "scan",
	    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_scan, "I",
	    "Write 1 for a firmware scan of every channel, 0 to cancel");
	SYSCTL_ADD_PROC(ctx, top, OID_AUTO, "scan_last",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_scan_last, "A", "How the last scan ended");
	SYSCTL_ADD_U32(ctx, top, OID_AUTO, "scan_watchdog_ms", CTLFLAG_RW,
	    &sc->sc_scan_watchdog_ms, 0,
	    "Time allowed for the scan done event");

	s = SYSCTL_CHILDREN(SYSCTL_ADD_NODE(ctx, top, OID_AUTO, "stats",
	    CTLFLAG_RD | CTLFLAG_MPSAFE, NULL, "Statistics"));
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "intr", CTLFLAG_RD, &st->intr, 0,
	    "Interrupts taken");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "intr_pass", CTLFLAG_RD,
	    &st->intr_pass, 0, "Deferred interrupt passes");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mcu2host", CTLFLAG_RD,
	    &st->mcu2host, 0, "MCU software interrupts");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_data", CTLFLAG_RD,
	    &sc->sc_ring[MTHM_TXQ_DATA].count, 0, "TX ring 0 completions");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_mcu", CTLFLAG_RD,
	    &sc->sc_ring[MTHM_TXQ_MCU].count, 0, "TX ring 15 completions");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_fwdl", CTLFLAG_RD,
	    &sc->sc_ring[MTHM_TXQ_FWDL].count, 0, "TX ring 16 completions");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_mcu", CTLFLAG_RD,
	    &sc->sc_ring[MTHM_RXQ_MCU].count, 0, "RX ring 0 frames");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_data", CTLFLAG_RD,
	    &sc->sc_ring[MTHM_RXQ_DATA].count, 0, "RX ring 2 frames");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "tx_full", CTLFLAG_RD, &st->tx_full,
	    0, "MCU commands refused, TX ring 15 full");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_chain", CTLFLAG_RD,
	    &st->rx_chain, 0, "Multi-descriptor frames dropped");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_drop", CTLFLAG_RD, &st->rx_drop,
	    0, "Oversize and truncated RX packets");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mcu_cmd", CTLFLAG_RD, &st->mcu_cmd,
	    0, "MCU commands sent");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mcu_event", CTLFLAG_RD,
	    &st->mcu_event, 0, "MCU events received");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mcu_timeout", CTLFLAG_RD,
	    &st->mcu_timeout, 0, "MCU commands not answered");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mcu_stale", CTLFLAG_RD,
	    &st->mcu_stale, 0, "MCU replies nobody waited for");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mcu_unsol", CTLFLAG_RD,
	    &st->mcu_unsol, 0, "Unsolicited MCU events");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mcu_dead", CTLFLAG_RD,
	    &st->mcu_dead, 0, "MCU commands refused after a timeout");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "mac_fail", CTLFLAG_RD,
	    &st->mac_fail, 0, "MAC commands failed or refused");
	SYSCTL_ADD_PROC(ctx, s, OID_AUTO, "rx_types",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_rx_types, "A", "RX packets by type, type:count");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_frames", CTLFLAG_RD,
	    &st->rx_frames, 0, "802.11 frames received");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_unknown", CTLFLAG_RD,
	    &st->rx_unknown, 0, "RX packets of an unknown type");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_len_diff", CTLFLAG_RD,
	    &st->rx_len_diff, 0,
	    "Frames whose RXD length is not the ring's length");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_qdrop", CTLFLAG_RD,
	    &st->rx_qdrop, 0, "Frames dropped, net80211 receive queue full");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_nombuf", CTLFLAG_RD,
	    &st->rx_nombuf, 0, "Frames dropped, no mbuf");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_notag", CTLFLAG_RD,
	    &st->rx_notag, 0, "Frames dropped, no receive parameter tag");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_amsdu", CTLFLAG_RD,
	    &st->rx_amsdu, 0, "A-MSDU subframes passed up");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "rx_amsdu_lost", CTLFLAG_RD,
	    &st->rx_amsdu_lost, 0,
	    "A-MSDUs dropped whole, a subframe missing or refused");
	SYSCTL_ADD_PROC(ctx, s, OID_AUTO, "net80211",
	    CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_MPSAFE, sc, 0,
	    mthm_pci_sysctl_net80211, "A",
	    "Receive drops net80211 counted for the vap");
	for (u_int e = MTHM_RXE_NONE + 1; e < MTHM_RXE_COUNT; e++) {
		snprintf(name, sizeof(name), "rx_err_%s", mthm_rxe_name[e]);
		SYSCTL_ADD_U64(ctx, s, OID_AUTO, name, CTLFLAG_RD,
		    &st->rx_err[e], 0, "RX frames dropped for this reason");
	}
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "ev_scan_done", CTLFLAG_RD,
	    &st->ev_scan_done, 0, "Scan done events");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "ev_fwlog", CTLFLAG_RD,
	    &st->ev_fwlog, 0, "Firmware log events");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "ev_assert", CTLFLAG_RD,
	    &st->ev_assert, 0, "Firmware assert (coredump) events");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "ev_other", CTLFLAG_RD,
	    &st->ev_other, 0, "Unsolicited events not handled");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "scan_start", CTLFLAG_RD,
	    &st->scan_start, 0, "Scans requested");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "scan_event", CTLFLAG_RD,
	    &st->scan_event, 0, "Scans ended by the done event");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "scan_watchdog", CTLFLAG_RD,
	    &st->scan_watchdog, 0, "Scans ended by the watchdog");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "scan_cancel", CTLFLAG_RD,
	    &st->scan_cancel, 0, "Scans cancelled, stopped or not started");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "scan_stale", CTLFLAG_RD,
	    &st->scan_stale, 0, "Scan done events with no scan running");
	mthm_pci_sysctl_tx(sc, s);
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "fwdl_chunks", CTLFLAG_RD,
	    &st->fwdl_chunks, 0, "Firmware scatter chunks sent");
	SYSCTL_ADD_U64(ctx, s, OID_AUTO, "fwdl_wait", CTLFLAG_RD,
	    &st->fwdl_wait, 0, "Waits for space on TX ring 16");
}

static int
mthm_pci_probe(device_t dev)
{
	for (u_int i = 0; i < nitems(mthm_pci_ids); i++) {
		if (pci_get_vendor(dev) == mthm_pci_ids[i].vendor &&
		    pci_get_device(dev) == mthm_pci_ids[i].device) {
			device_set_desc(dev, mthm_pci_ids[i].desc);
			return (BUS_PROBE_DEFAULT);
		}
	}
	return (ENXIO);
}

static int
mthm_pci_attach(device_t dev)
{
	struct mthm_softc *sc = device_get_softc(dev);
	struct mthm_pci *b;
	int count, debug, error, hwcrypto, passive, unit;

	b = malloc(sizeof(*b), M_MTHM, M_WAITOK | M_ZERO);
	b->dev = dev;
	sc->sc_bus = b;
	debug = 0;
	passive = 1;
	hwcrypto = 0;
	TUNABLE_INT_FETCH("hw.mthm.debug", &debug);
	TUNABLE_INT_FETCH("hw.mthm.passive_5g", &passive);
	TUNABLE_INT_FETCH("hw.mthm.hwcrypto", &hwcrypto);
	sc->sc_debug = debug;
	sc->sc_passive_5g = passive != 0;
	sc->sc_hwcrypto = hwcrypto != 0;
	sc->sc_scan_watchdog_ms = MTHM_SCAN_WATCHDOG_MS;
	sx_init(&sc->sc_sx, "mthm lifecycle");
	mtx_init(&sc->sc_mtx, device_get_nameunit(dev), MTX_NETWORK_LOCK,
	    MTX_DEF);
	b->locks = true;
	TASK_INIT(&b->intr_task, 0, mthm_pci_intr_task, sc);
	TASK_INIT(&b->event_task, 0, mthm_pci_event_task, sc);
	TASK_INIT(&b->start_task, 0, mthm_pci_start_task, sc);
	if ((error = mthm_chip_init(sc)) != 0) {
		device_printf(dev, "chip machine: %d\n", error);
		goto fail;
	}
	b->chip_init = true;
	unit = 0;
	(void)resource_int_value(device_get_name(dev), device_get_unit(dev),
	    "chip", &unit);
	if ((error = mthm_coex_attach(&sc->sc_coex, sc, unit)) != 0)
		device_printf(dev, "no coexistence report: %d\n", error);

	b->mem_rid = PCIR_BAR(0);
	b->mem = bus_alloc_resource_any(dev, SYS_RES_MEMORY, &b->mem_rid,
	    RF_ACTIVE);
	if (b->mem == NULL) {
		device_printf(dev, "cannot map BAR0\n");
		error = ENXIO;
		goto fail;
	}
	if (rman_get_size(b->mem) < MTHM_BAR0_DIRECT) {
		device_printf(dev, "BAR0 is %#jx bytes, need %#x\n",
		    (uintmax_t)rman_get_size(b->mem), MTHM_BAR0_DIRECT);
		error = ENXIO;
		goto fail;
	}
	sc->sc_mapsize = rman_get_size(b->mem);
	if (sc->sc_debug != 0)
		device_printf(dev, "debug %#x BAR0 %#jx bytes\n",
		    sc->sc_debug, (uintmax_t)rman_get_size(b->mem));
	mthm_pci_sysctl_attach(sc);

	mthm_pci_aspm_disable(b);
	count = 1;
	if (pci_msi_count(dev) >= 1 &&
	    pci_alloc_msi(dev, &count) == 0) {
		b->msi = true;
		b->irq_rid = 1;
	}
	b->irq = bus_alloc_resource_any(dev, SYS_RES_IRQ, &b->irq_rid,
	    RF_ACTIVE | (b->msi ? 0 : RF_SHAREABLE));
	if (b->irq == NULL) {
		device_printf(dev, "no interrupt\n");
		error = ENXIO;
		goto fail;
	}
	b->tq = taskqueue_create_fast("mthm", M_WAITOK,
	    taskqueue_thread_enqueue, &b->tq);
	error = taskqueue_start_threads(&b->tq, 1, PI_NET, "%s taskq",
	    device_get_nameunit(dev));
	if (error == 0) {
		b->evtq = taskqueue_create("mthm events", M_WAITOK,
		    taskqueue_thread_enqueue, &b->evtq);
		TIMEOUT_TASK_INIT(b->evtq, &b->scan_task, 0,
		    mthm_pci_scan_task, sc);
		TIMEOUT_TASK_INIT(b->evtq, &b->roc_task, 0,
		    mthm_pci_roc_task, sc);
		TIMEOUT_TASK_INIT(b->evtq, &b->tx_task, 0,
		    mthm_pci_tx_task, sc);
		error = taskqueue_start_threads(&b->evtq, 1, PI_NET,
		    "%s events", device_get_nameunit(dev));
	}
	if (error != 0) {
		device_printf(dev, "no task thread: %d\n", error);
		goto fail;
	}
	if ((error = mthm_rings_alloc(sc)) != 0)
		goto fail;
	error = bus_setup_intr(dev, b->irq,
	    INTR_TYPE_NET | INTR_MPSAFE, mthm_pci_filter, NULL, sc,
	    &b->ih);
	if (error != 0) {
		device_printf(dev, "cannot set up interrupt: %d\n",
		    error);
		goto fail;
	}
	device_printf(dev, "%s interrupt\n", b->msi ? "msi" : "intx");
	b->ready = true;

	MTHM_SX_LOCK(sc);
	error = mthm_chip_event(sc, MTHM_CHIP_ATTACH);
	if (error != 0) {
		(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
		device_printf(dev, "bring-up failed: %d\n", error);
	}
	b->start_pending = b->ready;
	MTHM_SX_UNLOCK(sc);
	if (!b->ready)
		return (0);
	if (root_mounted()) {
		mthm_pci_start(sc);
		return (0);
	}
	b->mountroot_tag = EVENTHANDLER_REGISTER(mountroot, mthm_pci_mountroot,
	    sc, EVENTHANDLER_PRI_ANY);
	if (root_mounted())
		(void)mthm_pci_start_queue(sc);
	return (0);

fail:
	mthm_pci_detach(dev);
	return (error);
}

static int
mthm_pci_detach(device_t dev)
{
	struct mthm_softc *sc = device_get_softc(dev);
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b == NULL)
		return (0);
	if (b->locks) {
		MTHM_LOCK(sc);
		if (b->starting != 0) {
			MTHM_UNLOCK(sc);
			return (EBUSY);
		}
		b->detaching = true;
		MTHM_UNLOCK(sc);
	}
	if (b->sysctl_up) {
		(void)sysctl_ctx_free(&b->sysctl_ctx);
		b->sysctl_up = false;
	}
	if (b->mountroot_tag != NULL)
		EVENTHANDLER_DEREGISTER(mountroot, b->mountroot_tag);
	if (b->evtq != NULL)
		taskqueue_drain(b->evtq, &b->start_task);
	mthm_net80211_detach(sc);
	if (b->chip_init) {
		MTHM_SX_LOCK(sc);
		(void)mthm_chip_event(sc, MTHM_CHIP_DETACH);
		MTHM_SX_UNLOCK(sc);
	}
	if (b->ih != NULL)
		bus_teardown_intr(dev, b->irq, b->ih);
	b->ih = NULL;
	if (b->tq != NULL) {
		taskqueue_drain(b->tq, &b->intr_task);
		taskqueue_free(b->tq);
		b->tq = NULL;
	}
	if (b->evtq != NULL) {
		taskqueue_drain(b->evtq, &b->event_task);
		(void)taskqueue_drain_timeout(b->evtq, &b->scan_task);
		(void)taskqueue_drain_timeout(b->evtq, &b->roc_task);
		(void)taskqueue_drain_timeout(b->evtq, &b->tx_task);
		taskqueue_free(b->evtq);
		b->evtq = NULL;
	}
	mthm_coex_detach(&sc->sc_coex);
	mthm_bus_busmaster(sc, false);
	mthm_pci_fw_put(b);
	mthm_rings_free(sc);
	if (b->chip_init) {
		MTHM_SX_LOCK(sc);
		(void)mthm_hw_release(sc);
		MTHM_SX_UNLOCK(sc);
		state_machine_destroy(&sc->sc_chip);
		b->chip_init = false;
	}
	if (b->irq != NULL)
		bus_release_resource(dev, SYS_RES_IRQ, b->irq_rid, b->irq);
	if (b->msi)
		pci_release_msi(dev);
	mthm_pci_aspm_restore(b);
	if (b->mem != NULL)
		bus_release_resource(dev, SYS_RES_MEMORY, b->mem_rid, b->mem);
	if (b->locks) {
		mtx_destroy(&sc->sc_mtx);
		sx_destroy(&sc->sc_sx);
	}
	free(b, M_MTHM);
	sc->sc_bus = NULL;
	return (0);
}

static int
mthm_pci_wake(struct mthm_softc *sc, bool run, const uint8_t *addr)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	int error;

	MTHM_SX_ASSERT(sc);
	if (mthm_chip_state(sc) == MTHM_CHIP_SUSPENDED &&
	    (error = mthm_chip_event(sc, MTHM_CHIP_RESUME)) != 0) {
		(void)mthm_chip_event(sc, MTHM_CHIP_FAIL);
		device_printf(b->dev, "resume failed: %d\n", error);
		return (error);
	}
	if (!run || !b->ready)
		return (0);
	if (b->fw_ram == NULL)
		return (ENXIO);
	if ((error = mthm_pci_bringup(sc)) == 0 && addr != NULL)
		error = mthm_vif_add(sc, addr);
	if (error != 0)
		device_printf(b->dev, "not restored after suspend: %d\n",
		    error);
	return (error);
}

static int
mthm_pci_restore(struct mthm_softc *sc)
{
	struct mthm_pci *b = MTHM_BUS(sc);
	uint8_t addr[IEEE80211_ADDR_LEN];
	bool queue, up;
	int error;

	MTHM_SX_LOCK(sc);
	b->suspending = false;
	up = mthm_net80211_vap_up(sc, addr);
	error = mthm_pci_wake(sc, b->net_attached ? up : b->resume_up,
	    up ? addr : NULL);
	queue = error == 0 && b->start_pending && b->ready;
	MTHM_SX_UNLOCK(sc);
	if (error != 0)
		return (error);
	if (queue && !mthm_pci_start_queue(sc))
		return (EBUSY);
	mthm_net80211_restore(sc);
	return (0);
}

static int
mthm_pci_suspend(device_t dev)
{
	struct mthm_softc *sc = device_get_softc(dev);
	struct mthm_pci *b = MTHM_BUS(sc);
	int error;

	MTHM_SX_LOCK(sc);
	b->suspending = true;
	b->resume_up = mthm_chip_state(sc) == MTHM_CHIP_UP;
	MTHM_SX_UNLOCK(sc);
	mthm_net80211_suspend(sc);
	MTHM_SX_LOCK(sc);
	error = mthm_chip_event(sc, MTHM_CHIP_SUSPEND);
	if (error == 0 && (error = mthm_hw_release(sc)) != 0)
		device_printf(dev, "suspend refused, the chip kept its "
		    "ownership: %d\n", error);
	else if (error != 0)
		device_printf(dev, "suspend refused: %d\n", error);
	MTHM_SX_UNLOCK(sc);
	if (error != 0)
		(void)mthm_pci_restore(sc);
	return (error);
}

static int
mthm_pci_resume(device_t dev)
{
	return (mthm_pci_restore(device_get_softc(dev)));
}

static int
mthm_pci_shutdown(device_t dev)
{
	struct mthm_softc *sc = device_get_softc(dev);
	struct mthm_pci *b = MTHM_BUS(sc);

	if (b == NULL || !b->chip_init)
		return (0);
	MTHM_SX_LOCK(sc);
	b->shutdown = true;
	if (mthm_chip_state(sc) == MTHM_CHIP_UP)
		(void)mthm_chip_event(sc, MTHM_CHIP_STOP);
	(void)mthm_hw_release(sc);
	MTHM_SX_UNLOCK(sc);
	return (0);
}

static int
mthm_pci_quiesce(device_t dev)
{
	struct mthm_softc *sc = device_get_softc(dev);
	struct mthm_pci *b = MTHM_BUS(sc);
	bool starting;

	if (b == NULL)
		return (0);
	MTHM_LOCK(sc);
	starting = b->starting != 0;
	MTHM_UNLOCK(sc);
	return (starting ? EBUSY : 0);
}

static device_method_t mthm_pci_methods[] = {
	DEVMETHOD(device_probe,		mthm_pci_probe),
	DEVMETHOD(device_attach,	mthm_pci_attach),
	DEVMETHOD(device_detach,	mthm_pci_detach),
	DEVMETHOD(device_suspend,	mthm_pci_suspend),
	DEVMETHOD(device_resume,	mthm_pci_resume),
	DEVMETHOD(device_shutdown,	mthm_pci_shutdown),
	DEVMETHOD(device_quiesce,	mthm_pci_quiesce),
	DEVMETHOD_END
};

DEFINE_CLASS_0(mthm, mthm_pci_driver, mthm_pci_methods,
    sizeof(struct mthm_softc));
DRIVER_MODULE(mthm, pci, mthm_pci_driver, NULL, NULL);
MODULE_PNP_INFO("U16:vendor;U16:device;D:#", pci, mthm, mthm_pci_ids,
    nitems(mthm_pci_ids));
MODULE_DEPEND(mthm, pci, 1, 1, 1);
MODULE_DEPEND(mthm, firmware, 1, 1, 1);
MODULE_DEPEND(mthm, mtfm7925fw_fw, 1, 1, 1);
MODULE_DEPEND(mthm, wlan, 1, 1, 1);
MODULE_DEPEND(mthm, kwx_chip, 1, 1, 1);
MODULE_VERSION(mthm, 1);
