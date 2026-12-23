/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _MTHM_PCI_H_
#define	_MTHM_PCI_H_

#define	MTHM_SNDQ_MAX	512
#define	MTHM_UNIT_MAX	64
#define	MTHM_MBSS_MAX	16
#define	MTHM_MBSS_AGE_MS	120000

struct mthm_mbss_ent {
	sbintime_t	seen;
	sbintime_t	dtim_seen;
	uint8_t		bssid[6];
	uint8_t		tx[6];
	uint8_t		chan;
	uint8_t		max;
	uint8_t		idx;
	uint8_t		dtim;
};

struct mthm_pci {
	device_t		 dev;
	struct resource		*mem;
	int			 mem_rid;
	struct resource		*irq;
	int			 irq_rid;
	void			*ih;
	bool			 msi;
	bool			 busmaster;
	bool			 ready;
	struct taskqueue	*tq;
	struct task		 intr_task;
	struct taskqueue	*evtq;
	struct task		 event_task;
	struct task		 start_task;
	struct timeout_task	 scan_task;
	struct timeout_task	 roc_task;
	struct timeout_task	 tx_task;
	struct task		 join_task;
	uint32_t		 join_gen;
	bool			 join_armed;
	bool			 start_pending;
	bool			 shutdown;
	bool			 suspending;
	int			 start_error;
	u_int			 starting;
	bool			 detaching;
	eventhandler_tag	 mountroot_tag;
	struct sysctl_ctx_list	 sysctl_ctx;
	bool			 sysctl_up;
	bool			 locks;
	bool			 chip_init;
	bool			 resume_up;
	bool			 aspm_saved;
	device_t		 bridge;
	uint16_t		 aspm_dev;
	uint16_t		 aspm_bridge;
	const struct firmware	*fw_patch;
	const struct firmware	*fw_ram;
	struct ieee80211com	 ic;
	struct mbufq		 rxq;
	struct mbufq		 unitq;
	bool			 unit_bad;
	struct mthm_mbss_ent	 mbss[MTHM_MBSS_MAX];
	u_int			 mbss_next;
	struct mbufq		 sndq;
	struct mbufq		 txdoneq;
	bool			 net_attached;
	bool			 net_up;
	bool			 deleting;
	bool			 inject_logged;
	u_int			 busy;
};

#define	MTHM_BUS(sc)	((struct mthm_pci *)(sc)->sc_bus)

int	mthm_pci_bringup(struct mthm_softc *);
void	mthm_pci_scan_sync(struct mthm_softc *);
void	mthm_pci_intr_kick(struct mthm_softc *);

void	mthm_net80211_attach(struct mthm_softc *);
void	mthm_net80211_detach(struct mthm_softc *);
void	mthm_net80211_rx_flush(struct mthm_softc *);
void	mthm_net80211_tx_flush(struct mthm_softc *);
void	mthm_net80211_start(struct mthm_softc *);
void	mthm_net80211_suspend(struct mthm_softc *);
bool	mthm_net80211_vap_up(struct mthm_softc *, uint8_t *);
void	mthm_net80211_restore(struct mthm_softc *);
void	mthm_net80211_stats(struct mthm_softc *, struct sbuf *);

#endif
