KWXTOP=	${.CURDIR}/../../..

.PATH:	${.CURDIR} ${KWXTOP}/drivers/bcht/wifi ${KWXTOP}/drivers/bcht/coex \
	${KWXTOP}/kwx \
	${KWXTOP}/contrib/libstatemachines/src

KMOD=	bcht
SRCS=	bcht_bhnd.c bcht_net80211.c
SRCS+=	bcht_coex.c bcht_core.c bcht_life.c bcht_phy.c bcht_rx.c \
	bcht_tables.c bcht_tx.c
SRCS+=	kwx_chip.c kwx_coex.c state_machine.c
SRCS+=	device_if.h bus_if.h pci_if.h gpio_if.h opt_wlan.h
SRCS+=	bhnd_bus_if.h bhnd_chipc_if.h bhnd_nvram_if.h bhnd_pmu_if.h

CFLAGS+=	-I${KWXTOP} -I${KWXTOP}/kwx \
		-I${KWXTOP}/contrib/libstatemachines/include
CFLAGS+=	-DSTATE_MACHINE_FREESTANDING

.include <bsd.kmod.mk>
