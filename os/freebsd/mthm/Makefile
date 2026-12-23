KWXTOP=	${.CURDIR}/../../..

.PATH:	${.CURDIR} ${KWXTOP}/drivers/mthm/wifi ${KWXTOP}/drivers/mthm/coex \
	${KWXTOP}/contrib/libstatemachines/src

KMOD=	mthm
SRCS=	mthm_net80211.c mthm_pci.c
SRCS+=	mthm_coex.c mthm_fw.c mthm_hw.c mthm_life.c mthm_mac.c mthm_mcu.c \
	mthm_rx.c mthm_rxd.c mthm_tx.c mthm_txd.c
SRCS+=	state_machine.c
SRCS+=	device_if.h bus_if.h pci_if.h opt_wlan.h

CFLAGS+=	-I${KWXTOP} -I${KWXTOP}/kwx \
		-I${KWXTOP}/contrib/libstatemachines/include
CFLAGS+=	-DSTATE_MACHINE_FREESTANDING

.include <bsd.kmod.mk>
