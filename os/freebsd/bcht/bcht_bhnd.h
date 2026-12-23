/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#ifndef _BCHT_BHND_H_
#define	_BCHT_BHND_H_

struct bcht_dmamem {
	bus_dma_tag_t	tag;
	bus_dmamap_t	map;
	void		*va;
	bool		loaded;
};

struct bcht_bhnd {
	struct bhnd_resource		*mem;
	struct resource			*irq;
	int				 irq_rid;
	void				*ih;
	device_t			 pmu;
	device_t			 chipc;
	bool				 pmu_alloc;
	bool				 phypll;
	struct bhnd_dma_translation	 dt;
	struct bcht_dmamem		 rxring;
	struct bcht_dmamem		 rxbuf;
	struct bcht_dmamem		 txring[BCHT_NTXQ];
	struct bcht_dmamem		 txbuf[BCHT_NTXQ];
	const struct firmware		*fw[4];
	struct ieee80211com		 ic;
	struct mbufq			 rxq;
	struct mbufq			 txdone_ok;
	struct mbufq			 txdone_fail;
	struct mbufq			 txdone_ps;
	uint8_t				 txscratch[BCHT_TXBUF_STRIDE];
	bool				 net_up;
	bool				 creating;
	u_int				 busy;
	bool				 deleting;
	struct callout			 coex_co;
	bool				 chip_init;
	bool				 resume_up;
	struct sysctl_ctx_list		 rc_ctx;
	bool				 rc_ctx_up;
};

#define	BCHT_BUS(sc)	((struct bcht_bhnd *)(sc)->sc_bus)

struct sbuf;

int	bcht_fw_load(struct bcht_softc *);
int	bcht_net80211_attach(struct bcht_softc *);
void	bcht_net80211_detach(struct bcht_softc *);
int	bcht_net80211_rc_dump(struct bcht_softc *, struct sbuf *);

#endif
