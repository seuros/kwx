/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include "mthm.h"

CTASSERT(sizeof(struct mthm_txp) == MTHM_TXP_SIZE);
CTASSERT(MTHM_TXD_SIZE + MTHM_TXP_SIZE == MTHM_TXD_BUF_SIZE);
CTASSERT(MTHM_TX_FRAME_MAX <= MTHM_TXP_LEN_MASK);
CTASSERT(MTHM_NTOKENS <= MTHM_TXFREE_INFO_MSDU_ID);
CTASSERT(MTHM_DMA_CHUNK % MTHM_TXBUF_SIZE == 0);
CTASSERT(MTHM_NTOKENS < MTHM_NTXD_DATA);
CTASSERT(MTHM_NTOKENS < UINT16_MAX);

#define	MTHM_TOK_PER_CHUNK	(MTHM_DMA_CHUNK / MTHM_TXBUF_SIZE)
#define	MTHM_TOK_NONE		0
#define	MTHM_TOK_ORPHAN		UINT16_MAX
#define	MTHM_TXS_LOG_BYTES	32
#define	MTHM_TXS_LOG_MAX	64
#define	MTHM_TX_LATE_LOG	8

static void *
mthm_tok_buf(struct mthm_softc *sc, u_int id, struct mthm_dmamem **memp,
    uint32_t *pap)
{
	struct mthm_dmamem *m = &sc->sc_tx.bufmem[id / MTHM_TOK_PER_CHUNK];
	size_t off = (size_t)(id % MTHM_TOK_PER_CHUNK) * MTHM_TXBUF_SIZE;

	*memp = m;
	*pap = (uint32_t)(m->paddr + off);
	return ((uint8_t *)m->va + off);
}

static const char *
mthm_tx_name(uint8_t fc0, bool eapol)
{
	switch (fc0 & 0xfc) {
	case 0x00:
		return ("assoc request");
	case 0x20:
		return ("reassoc request");
	case 0x40:
		return ("probe request");
	case 0xa0:
		return ("disassoc");
	case 0xb0:
		return ("auth");
	case 0xc0:
		return ("deauth");
	case 0xd0:
		return ("action");
	default:
		if ((fc0 & MTHM_FC0_TYPE_MASK) != MTHM_FC0_TYPE_DATA)
			return ("frame");
		return (eapol ? "eapol" : "data");
	}
}

static void
mthm_tx_init(struct mthm_softc *sc)
{
	struct mthm_tx *tx = &sc->sc_tx;

	MTHM_ASSERT_LOCKED(sc);
	memset(tx->tok, 0, MTHM_NTOKENS * sizeof(*tx->tok));
	for (u_int i = 0; i < MTHM_NTOKENS; i++)
		tx->freeq[i] = i;
	tx->free_head = 0;
	tx->nfree = MTHM_NTOKENS;
	tx->inuse = tx->late = 0;
	tx->pid = MTHM_PID_FIRST;
	memset(tx->pid_tok, 0, sizeof(tx->pid_tok));
	tx->txs_logged = 0;
	tx->free_logged = false;
	tx->wd_armed = false;
}

int
mthm_tx_alloc(struct mthm_softc *sc)
{
	struct mthm_tx *tx = &sc->sc_tx;
	int error;

	tx->tok = mallocarray(MTHM_NTOKENS, sizeof(*tx->tok), M_MTHM,
	    M_WAITOK | M_ZERO);
	tx->freeq = mallocarray(MTHM_NTOKENS, sizeof(*tx->freeq), M_MTHM,
	    M_WAITOK | M_ZERO);
	tx->nchunk = howmany(MTHM_NTOKENS, MTHM_TOK_PER_CHUNK);
	tx->bufmem = mallocarray(tx->nchunk, sizeof(*tx->bufmem), M_MTHM,
	    M_WAITOK | M_ZERO);
	for (u_int i = 0; i < tx->nchunk; i++) {
		error = mthm_bus_dma_alloc(sc, &tx->bufmem[i], MTHM_DMA_CHUNK,
		    PAGE_SIZE);
		if (error != 0) {
			mthm_tx_free(sc);
			return (error);
		}
	}
	MTHM_LOCK(sc);
	mthm_tx_init(sc);
	MTHM_UNLOCK(sc);
	return (0);
}

void
mthm_tx_free(struct mthm_softc *sc)
{
	struct mthm_tx *tx = &sc->sc_tx;

	if (tx->bufmem != NULL) {
		for (u_int i = tx->nchunk; i > 0; i--)
			mthm_bus_dma_free(sc, &tx->bufmem[i - 1]);
		free(tx->bufmem, M_MTHM);
	}
	free(tx->freeq, M_MTHM);
	free(tx->tok, M_MTHM);
	memset(tx, 0, sizeof(*tx));
}

static void
mthm_tok_release(struct mthm_softc *sc, u_int id)
{
	struct mthm_tx *tx = &sc->sc_tx;
	struct mthm_token *tok = &tx->tok[id];

	if (tok->pid >= MTHM_PID_FIRST && tx->pid_tok[tok->pid] == id + 1)
		tx->pid_tok[tok->pid] = MTHM_TOK_ORPHAN;
	if ((tok->flags & MTHM_TOK_LATE) != 0)
		tx->late--;
	memset(tok, 0, sizeof(*tok));
	tx->freeq[(tx->free_head + tx->nfree) % MTHM_NTOKENS] = id;
	tx->nfree++;
	tx->inuse--;
}

void
mthm_tx_reset(struct mthm_softc *sc)
{
	struct mthm_tx *tx = &sc->sc_tx;

	MTHM_ASSERT_LOCKED(sc);
	if (tx->tok == NULL)
		return;
	for (u_int i = 0; i < MTHM_NTOKENS; i++) {
		if ((tx->tok[i].flags & MTHM_TOK_INUSE) == 0 ||
		    tx->tok[i].cookie == NULL)
			continue;
		sc->sc_stats.tx_fail++;
		mthm_bus_tx_done(sc, tx->tok[i].cookie, false);
	}
	mthm_tx_init(sc);
	mthm_bus_tx_timer(sc, 0);
	wakeup(tx);
}

static uint8_t
mthm_tx_pid(struct mthm_softc *sc)
{
	struct mthm_tx *tx = &sc->sc_tx;
	uint8_t pid;

	for (u_int n = MTHM_PID_FIRST; n <= MTHM_PID_LAST; n++) {
		pid = tx->pid;
		tx->pid = pid == MTHM_PID_LAST ? MTHM_PID_FIRST : pid + 1;
		if (tx->pid_tok[pid] == MTHM_TOK_NONE)
			return (pid);
	}
	return (MTHM_PID_NO_STATUS);
}

int
mthm_tx_frame(struct mthm_softc *sc, void *cookie, const uint8_t *hdr,
    size_t hdr_avail, size_t len, u_int ac, uint32_t flags)
{
	struct mthm_tx *tx = &sc->sc_tx;
	struct mthm_bss *bss = &sc->sc_bss;
	struct mthm_ring *r = &sc->sc_ring[MTHM_TXQ_DATA];
	struct mthm_txd_req req;
	struct mthm_txd_info ti;
	struct mthm_token *tok;
	struct mthm_dmamem *mem;
	uint8_t *buf;
	uint32_t pa;
	u_int id;
	bool data, eapol, show, status;
	int error;

	MTHM_ASSERT_LOCKED(sc);
	if (tx->tok == NULL || bss->state == MTHM_JOIN_NONE ||
	    bss->state == MTHM_JOIN_UNDO || bss->tx_closed || !sc->sc_intr_on)
		return (ENETDOWN);
	if (hdr_avail < 16) {
		sc->sc_stats.tx_drop++;
		return (EINVAL);
	}
	if (len > MTHM_TX_FRAME_MAX) {
		sc->sc_stats.tx_toobig++;
		return (EMSGSIZE);
	}
	mthm_tx_complete(sc, MTHM_TXQ_DATA);
	if (r->queued + 1 >= r->ndesc - 1) {
		sc->sc_stats.tx_ring_full++;
		return (ENOBUFS);
	}
	data = (hdr[0] & MTHM_FC0_TYPE_MASK) == MTHM_FC0_TYPE_DATA;
	eapol = data && (flags & MTHM_TXF_FIXED_RATE) != 0;
	status = !data || eapol;
	if (data && bss->state != MTHM_JOIN_RUN) {
		sc->sc_stats.tx_drop++;
		return (ENETDOWN);
	}
	if (tx->nfree <= (data ? MTHM_TOK_RESERVE : 0)) {
		sc->sc_stats.tx_no_token++;
		return (ENOBUFS);
	}
	id = tx->freeq[tx->free_head];
	buf = mthm_tok_buf(sc, id, &mem, &pa);

	memset(&req, 0, sizeof(req));
	req.hdr = hdr;
	req.hdr_avail = hdr_avail;
	req.len = len;
	req.flags = flags;
	req.paddr = pa + MTHM_TXD_BUF_SIZE;
	req.token = id;
	req.wcid = memcmp(hdr + 4, bss->conf.bssid, 6) == 0 ? bss->wcid :
	    sc->sc_vif.wcid;
	req.omac_idx = sc->sc_vif.omac_idx;
	req.wmm_idx = sc->sc_vif.wmm_idx;
	req.band_idx = sc->sc_vif.band_idx;
	req.ac = ac;
	req.rate_idx = bss->rate_idx;
	if ((hdr[4] & 1) != 0 || (flags & MTHM_TXF_NO_ACK) != 0) {
		req.flags |= MTHM_TXF_NO_ACK;
		req.pid = MTHM_PID_NO_ACK;
	} else {
		req.pid = status ? mthm_tx_pid(sc) : MTHM_PID_NO_STATUS;
	}
	if (!mthm_txd_build(&req, buf, &ti)) {
		sc->sc_stats.tx_drop++;
		return (EINVAL);
	}
	mthm_bus_tx_copy(sc, cookie, buf + MTHM_TXD_BUF_SIZE, len);
	mthm_bus_dma_sync(sc, mem, MTHM_SYNC_PREWRITE);
	error = mthm_tx_enqueue_buf(sc, MTHM_TXQ_DATA, pa, MTHM_TXD_BUF_SIZE);
	if (error != 0)
		return (error == ENOBUFS ? ENOBUFS : ENETDOWN);

	tx->free_head = (tx->free_head + 1) % MTHM_NTOKENS;
	tx->nfree--;
	tx->inuse++;
	if (tx->inuse > tx->hiwat)
		tx->hiwat = tx->inuse;
	tok = &tx->tok[id];
	tok->cookie = cookie;
	tok->t0 = sbinuptime();
	tok->flags = MTHM_TOK_INUSE | (eapol ? MTHM_TOK_EAPOL : 0);
	tok->pid = req.pid;
	tok->subtype = hdr[0];
	sc->sc_stats.tx_q[ti.qidx == MTHM_LMAC_ALTX0 ? MTHM_TXQ_STATS - 1 :
	    ti.qidx % MTHM_WMM_SETS]++;
	show = status;
	if (!show && tx->dbg_data != 0 && (sc->sc_debug & MTHM_DBG_TX) != 0) {
		tx->dbg_data--;
		show = true;
	}
	if (show) {
		MTHM_DPRINTF(sc, MTHM_DBG_TX, "tx: token %u txd %08x %08x "
		    "%08x %08x %08x %08x %08x %08x\n", id, le32dec(buf),
		    le32dec(buf + 4), le32dec(buf + 8), le32dec(buf + 12),
		    le32dec(buf + 16), le32dec(buf + 20), le32dec(buf + 24),
		    le32dec(buf + 28));
		MTHM_DPRINTF(sc, MTHM_DBG_TX, "tx: token %u txp %*D, %s, %zu "
		    "bytes: %*D\n", id, 16, buf + MTHM_TXD_SIZE, " ",
		    mthm_tx_name(hdr[0], eapol), len,
		    (int)MIN(len, MTHM_TX_DBG_BYTES),
		    buf + MTHM_TXD_BUF_SIZE, " ");
	}
	if (req.pid >= MTHM_PID_FIRST) {
		tx->pid_tok[req.pid] = id + 1;
		tx->note.token = id;
		tx->note.wcid = req.wcid;
		tx->note.pid = req.pid;
		tx->note.qidx = ti.qidx;
		tx->note.tid = ti.tid;
		tx->note.type = ti.type;
		tx->note.subtype = ti.subtype;
		tx->note.rate_idx = req.rate_idx;
		tx->note.band_idx = req.band_idx;
	}
	if (!data)
		tok->flags |= MTHM_TOK_NOTE;
	if (status)
		MTHM_DPRINTF(sc, MTHM_DBG_TX, "%s sent (token %u), pid %u "
		    "queue %#x tid %u rate index %u wcid %u band %u\n",
		    mthm_tx_name(hdr[0], eapol), id, req.pid, ti.qidx, ti.tid,
		    req.rate_idx, req.wcid, req.band_idx);
	if (!tx->wd_armed) {
		tx->wd_armed = true;
		mthm_bus_tx_timer(sc, MTHM_TX_WATCHDOG_MS);
	}
	return (0);
}

static void
mthm_tx_free_token(void *arg, u_int id, u_int wcid, bool failed, u_int tries)
{
	struct mthm_softc *sc = arg;
	struct mthm_tx *tx = &sc->sc_tx;
	struct mthm_token *tok;
	bool ok;

	if (id >= MTHM_NTOKENS ||
	    (tx->tok[id].flags & MTHM_TOK_INUSE) == 0) {
		sc->sc_stats.tx_free_stale++;
		MTHM_DPRINTF(sc, MTHM_DBG_TX, "tx: TX-free of token %u, not "
		    "in flight\n", id);
		return;
	}
	tok = &tx->tok[id];
	ok = !failed && (tok->flags & MTHM_TOK_FAILED) == 0;
	MTHM_DPRINTF(sc, MTHM_DBG_TX, "tx: token %u freed, wcid %u, %s, %u "
	    "attempts%s\n", id, wcid, ok ? "ok" : "failed", tries,
	    (tok->flags & MTHM_TOK_LATE) != 0 ? ", late" : "");
	if (tok->cookie != NULL) {
		if (ok)
			sc->sc_stats.tx_ok++;
		else
			sc->sc_stats.tx_fail++;
		mthm_bus_tx_done(sc, tok->cookie, ok);
	}
	mthm_tok_release(sc, id);
}

void
mthm_tx_free_rx(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	struct mthm_tx *tx = &sc->sc_tx;
	enum mthm_txfree_err e;
	u_int n;

	MTHM_ASSERT_LOCKED(sc);
	if (tx->tok == NULL)
		return;
	mthm_tx_complete(sc, MTHM_TXQ_DATA);
	e = mthm_txfree_parse(buf, len, mthm_tx_free_token, sc, &n);
	sc->sc_stats.tx_free++;
	if (e != MTHM_TXFREE_OK) {
		sc->sc_stats.tx_free_bad++;
		if (!tx->free_logged) {
			tx->free_logged = true;
			mthm_bus_log(sc, "tx: TX-free refused, cause %u, %zu "
			    "bytes: %*D\n", e, len,
			    (int)MIN(len, MTHM_TXS_LOG_BYTES), buf, " ");
		}
	}
	MTHM_DPRINTF(sc, MTHM_DBG_TX, "tx: TX-free, %zu bytes, %u tokens, %u "
	    "in flight\n", len, n, tx->inuse);
	wakeup(tx);
}

void
mthm_tx_status(struct mthm_softc *sc, const uint8_t *rec, size_t len)
{
	struct mthm_tx *tx = &sc->sc_tx;
	struct mthm_token *tok;
	uint32_t err, w0, w2, w3;
	u_int id, pid, wcid;
	bool say;

	MTHM_ASSERT_LOCKED(sc);
	if (tx->tok == NULL || len < MTHM_TXS_MIN_SIZE)
		return;
	w0 = le32dec(rec);
	w2 = le32dec(rec + 8);
	w3 = le32dec(rec + 12);
	tx->txs_last[0] = w0;
	tx->txs_last[1] = le32dec(rec + 4);
	tx->txs_last[2] = w2;
	tx->txs_last[3] = w3;
	sc->sc_stats.txs++;
	pid = MTHM_TXS3_PID(w3);
	wcid = MTHM_TXS2_WCID(w2);
	id = pid >= MTHM_PID_FIRST && pid <= MTHM_PID_LAST ?
	    tx->pid_tok[pid] : MTHM_TOK_NONE;
	if (MTHM_TXS0_TXS_FORMAT(w0) > 1 || wcid >= MTHM_WTBL_SIZE ||
	    id == MTHM_TOK_NONE) {
		sc->sc_stats.txs_stale++;
		MTHM_DPRINTF(sc, MTHM_DBG_TXS, "tx: status for nothing in "
		    "flight: %08x %08x %08x %08x\n", w0, tx->txs_last[1], w2,
		    w3);
		return;
	}
	err = w0 & MTHM_TXS0_ACK_ERROR_MASK;
	tx->pid_tok[pid] = MTHM_TOK_NONE;
	if (id == MTHM_TOK_ORPHAN) {
		sc->sc_stats.txs_orphan++;
		MTHM_DPRINTF(sc, MTHM_DBG_TXS, "tx: status pid %u after its "
		    "frame, %s\n", pid, err == 0 ? "acked" : "not acked");
		return;
	}
	tok = &tx->tok[--id];
	if (err != 0) {
		tok->flags |= MTHM_TOK_FAILED;
		sc->sc_stats.txs_fail++;
	} else {
		sc->sc_stats.txs_ok++;
	}
	say = (err != 0 && (tok->flags & MTHM_TOK_NOTE) != 0) ||
	    (sc->sc_debug & MTHM_DBG_TX) != 0;
	if (say)
		mthm_bus_log(sc, "%s (token %u) %s, error mask %#x%s%s%s, "
		    "rate %#x tid %u wcid %u\n", mthm_tx_name(tok->subtype,
		    (tok->flags & MTHM_TOK_EAPOL) != 0), id,
		    err == 0 ? "acked" : "not acked", err >> 16,
		    (err & MTHM_TXS0_ACK_TIMEOUT) != 0 ? " ack timeout" : "",
		    (err & MTHM_TXS0_RTS_TIMEOUT) != 0 ? " rts timeout" : "",
		    (err & MTHM_TXS0_QUEUE_TIMEOUT) != 0 ? " queue timeout" :
		    "", MTHM_TXS0_TX_RATE(w0), MTHM_TXS0_TID(w0), wcid);
	MTHM_DPRINTF(sc, MTHM_DBG_TXS, "tx: status pid %u token %u: %08x "
	    "%08x %08x %08x\n", pid, id, w0, tx->txs_last[1], w2, w3);
}

void
mthm_tx_status_rx(struct mthm_softc *sc, const uint8_t *buf, size_t len)
{
	struct mthm_tx *tx = &sc->sc_tx;
	size_t hdr = MTHM_TXS_HDR_SIZE, size = MTHM_TXS_SIZE;

	MTHM_ASSERT_LOCKED(sc);
	if (tx->tok == NULL)
		return;
	if (tx->txs_logged < MTHM_TXS_LOG_FIRST &&
	    (sc->sc_debug & MTHM_DBG_TXS) != 0) {
		tx->txs_logged++;
		for (size_t off = 0; off < len && off < MTHM_TXS_LOG_MAX;
		    off += MTHM_TXS_LOG_BYTES)
			mthm_bus_log(sc, "tx: status packet %u, %zu bytes, at "
			    "%zu: %*D\n", tx->txs_logged, len, off,
			    (int)MIN(len - off, MTHM_TXS_LOG_BYTES), buf + off,
			    " ");
	}
	if ((len < hdr + size || (len - hdr) % size != 0) &&
	    len >= MTHM_TXS_ALT_HDR_SIZE + MTHM_TXS_ALT_SIZE &&
	    (len - MTHM_TXS_ALT_HDR_SIZE) % MTHM_TXS_ALT_SIZE == 0) {
		hdr = MTHM_TXS_ALT_HDR_SIZE;
		size = MTHM_TXS_ALT_SIZE;
	}
	tx->txs_stride = size;
	for (; len >= hdr + size; hdr += size)
		mthm_tx_status(sc, buf + hdr, size);
}

void
mthm_tx_watchdog(struct mthm_softc *sc)
{
	struct mthm_tx *tx = &sc->sc_tx;
	struct mthm_token *tok;
	sbintime_t now;

	now = sbinuptime();
	MTHM_LOCK(sc);
	tx->wd_armed = false;
	if (tx->tok == NULL || tx->inuse == tx->late) {
		MTHM_UNLOCK(sc);
		return;
	}
	for (u_int i = 0; i < MTHM_NTOKENS; i++) {
		tok = &tx->tok[i];
		if ((tok->flags & (MTHM_TOK_INUSE | MTHM_TOK_LATE)) !=
		    MTHM_TOK_INUSE ||
		    now - tok->t0 < mstosbt(MTHM_TX_TIMEOUT_MS))
			continue;
		tok->flags |= MTHM_TOK_LATE | MTHM_TOK_FAILED;
		tx->late++;
		if (sc->sc_stats.tx_late++ < MTHM_TX_LATE_LOG)
			mthm_bus_log(sc, "tx: token %u (%s, pid %u) not "
			    "released in %u ms%s, reported failed\n", i,
			    mthm_tx_name(tok->subtype,
			    (tok->flags & MTHM_TOK_EAPOL) != 0), tok->pid,
			    MTHM_TX_TIMEOUT_MS, sc->sc_stats.tx_free == 0 ?
			    ", no TX-free seen yet" : "");
		sc->sc_stats.tx_fail++;
		mthm_bus_tx_done(sc, tok->cookie, false);
		tok->cookie = NULL;
	}
	if (tx->inuse != tx->late) {
		tx->wd_armed = true;
		mthm_bus_tx_timer(sc, MTHM_TX_WATCHDOG_MS);
	}
	if (tx->late >= MTHM_TX_LATE_MAX) {
		sc->sc_evpend |= MTHM_EV_TX_STUCK;
		mthm_bus_event_kick(sc);
	}
	wakeup(tx);
	MTHM_UNLOCK(sc);
}

int
mthm_tx_drain(struct mthm_softc *sc, u_int ms)
{
	struct mthm_tx *tx = &sc->sc_tx;
	int deadline = ticks + howmany(ms * hz, 1000), error = 0, left;

	MTHM_LOCK(sc);
	while (tx->tok != NULL && sc->sc_intr_on && tx->inuse != 0) {
		if ((left = deadline - ticks) <= 0) {
			error = ETIMEDOUT;
			break;
		}
		(void)mtx_sleep(tx, &sc->sc_mtx, 0, "mthmdr", left);
	}
	MTHM_UNLOCK(sc);
	return (error);
}

void
mthm_tx_diag(struct mthm_softc *sc, struct sbuf *sb)
{
	struct mthm_tx *tx = &sc->sc_tx;
	struct mthm_tx_note *n = &tx->note;

	MTHM_ASSERT_LOCKED(sc);
	if (tx->tok == NULL)
		return;
	sbuf_printf(sb, "tx tokens %u in flight (%u late) of %u, high water "
	    "%u, TX-free %ju, status stride %u\n", tx->inuse, tx->late,
	    MTHM_NTOKENS, tx->hiwat, (uintmax_t)sc->sc_stats.tx_free,
	    tx->txs_stride);
	sbuf_printf(sb, "last tx status %08x %08x %08x %08x, for token %u pid "
	    "%u type %u subtype %u queue %#x tid %u rate index %u wcid %u "
	    "band %u\n", tx->txs_last[0], tx->txs_last[1], tx->txs_last[2],
	    tx->txs_last[3], n->token, n->pid, n->type, n->subtype, n->qidx,
	    n->tid, n->rate_idx, n->wcid, n->band_idx);
}
